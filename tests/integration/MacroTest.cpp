#include "fileio/ImageFile.h"
#include "fileio/ProjectFile.h"
#include "macros/BatchFiles.h"
#include "macros/BatchRunner.h"
#include "macros/Macro.h"
#include "macros/MacroFile.h"
#include "macros/MacroLibrary.h"
#include "macros/MacroRecorder.h"
#include "macros/MacroTemplates.h"

#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QTemporaryDir>
#include <QThread>

#include <gtest/gtest.h>

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <functional>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

using namespace loom;
using namespace Qt::StringLiterals;

namespace {

/// Every pixel's red, plus `amount`. Fails above 200 to have a failing step.
Result<DocumentState> addRed(DocumentState state, const ParamSet& values, const OperationContext& context)
{
    TileGrid& pixels = state.layers.front().pixels;
    Rgba8 color = pixels.pixel(0, 0);
    const int red = color.r + values.integer("amount");
    if (red > 200)
        return Error{ErrorCode::InvalidArgument, "Too red."};
    color.r = static_cast<std::uint8_t>(red);
    const std::vector<Rgba8> row(static_cast<std::size_t>(state.size.width), color);
    for (int y = 0; y < state.size.height; ++y)
        pixels.writeRect({0, y, state.size.width, 1}, row.data(), state.size.width);
    context.report(1.0);
    return state;
}

void addOperations(OperationRegistry& registry)
{
    Operation red;
    red.id = "test.red";
    red.label = "Add Red";
    red.parameters = {ParamSpec::integer("amount", "Amount", 10, 0, 255), ParamSpec::real("weight", "Weight", 1.0, 0.0, 2.0),
                      ParamSpec::colorList("colors", "Colours", {})};
    red.run = addRed;
    registry.add(std::move(red));

    Operation layer;
    layer.id = "test.layer";
    layer.label = "Add Layer";
    layer.run = [](DocumentState state, const ParamSet&, const OperationContext&) -> Result<DocumentState> {
        Layer added;
        added.id = state.nextLayerId();
        added.name = "Added";
        added.pixels = TileGrid(state.size);
        state.activeLayer = added.id;
        state.layers.push_back(std::move(added));
        return state;
    };
    registry.add(std::move(layer));

    Operation crop;
    crop.id = "test.crop";
    crop.label = "Cut Off";
    crop.destructive = true;
    crop.run = [](DocumentState state, const ParamSet&, const OperationContext&) -> Result<DocumentState> { return state; };
    registry.add(std::move(crop));

    Operation broken;
    broken.id = "test.broken";
    broken.label = "Broken";
    broken.run = [](DocumentState state, const ParamSet&, const OperationContext&) -> Result<DocumentState> {
        state.size.width += 1; // no longer fits the layers
        return state;
    };
    registry.add(std::move(broken));
}

OperationRegistry testRegistry()
{
    OperationRegistry registry;
    addOperations(registry);
    return registry;
}

MacroStep redStep(int amount, bool enabled = true) { return {"test.red", {{"amount", std::int64_t{amount}}}, enabled}; }

bool waitFor(const std::function<bool()>& condition)
{
    QElapsedTimer timer;
    timer.start();
    while (!condition()) {
        if (timer.elapsed() > 20000)
            return false;
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    }
    return true;
}

QString message(const Error& error) { return QString::fromStdString(error.message); }

void writeImage(const QString& path, Rgba8 color = {10, 20, 30, 255})
{
    ASSERT_TRUE(QDir().mkpath(QFileInfo(path).absolutePath()));
    QImage image(6, 4, QImage::Format_RGBA8888);
    image.fill(QColor(color.r, color.g, color.b, color.a));
    ASSERT_TRUE(image.save(path));
}

QStringList relative(const std::vector<BatchFile>& files, const QString& root)
{
    QStringList result;
    for (const BatchFile& file : files)
        result << QDir(root).relativeFilePath(file.path);
    result.sort();
    return result;
}

} // namespace

// ------------------------------------------------------------------ running

TEST(Macro, RunsActiveStepsInOrder)
{
    const OperationRegistry registry = testRegistry();
    const Macro macro{u"M"_s, {}, {redStep(5), redStep(100, false), redStep(7)}};
    std::vector<double> progress;
    OperationContext context;
    context.progress = [&](double fraction) { progress.push_back(fraction); };
    const Result<DocumentState> result = runMacro(registry, macro, DocumentState::create({4, 4}, {10, 0, 0, 255}), context);
    ASSERT_TRUE(result.ok());
    EXPECT_EQ(result.value().layers.front().pixels.pixel(3, 3), (Rgba8{22, 0, 0, 255}));
    ASSERT_FALSE(progress.empty());
    EXPECT_TRUE(std::is_sorted(progress.begin(), progress.end()));
    EXPECT_DOUBLE_EQ(progress.back(), 1.0);
}

TEST(Macro, ErrorsNameTheStep)
{
    const OperationRegistry registry = testRegistry();
    const DocumentState state = DocumentState::create({4, 4}, {150, 0, 0, 255});
    const Result<DocumentState> failed = runMacro(registry, {u"M"_s, {}, {redStep(0, false), redStep(20), redStep(60)}}, state);
    ASSERT_FALSE(failed.ok());
    EXPECT_EQ(message(failed.error()), u"Step 3, “Add Red”: Too red."_s);

    const Result<DocumentState> unknown = runMacro(registry, {u"M"_s, {}, {{"no.such", {}, true}}}, state);
    ASSERT_FALSE(unknown.ok());
    EXPECT_TRUE(message(unknown.error()).startsWith(u"Step 1, “no.such”:"_s));

    const Result<DocumentState> invalid = runMacro(registry, {u"M"_s, {}, {{"test.broken", {}, true}}}, state);
    ASSERT_FALSE(invalid.ok());
    EXPECT_EQ(invalid.error().code, ErrorCode::Internal);

    EXPECT_FALSE(runMacro(registry, {u"M"_s, {}, {redStep(1, false)}}, state).ok()) << "no active step";
}

TEST(Macro, ChecksAllStepsBeforeTheFirstOneRuns)
{
    OperationRegistry registry = testRegistry();
    int runs = 0;
    Operation count;
    count.id = "test.count";
    count.label = "Count";
    count.run = [&runs](DocumentState state, const ParamSet&, const OperationContext&) -> Result<DocumentState> {
        ++runs;
        return state;
    };
    registry.add(std::move(count));
    const DocumentState state = DocumentState::create({4, 4}, kWhite);
    EXPECT_FALSE(runMacro(registry, {u"M"_s, {}, {{"test.count", {}, true}, redStep(999)}}, state).ok());
    EXPECT_EQ(runs, 0);
    // What is switched off may be wrong.
    EXPECT_TRUE(runMacro(registry, {u"M"_s, {}, {{"test.count", {}, true}, redStep(999, false)}}, state).ok());
    EXPECT_EQ(runs, 1);
}

TEST(Macro, CanBeCancelledBetweenSteps)
{
    const OperationRegistry registry = testRegistry();
    int steps = 0;
    OperationContext context;
    context.progress = [&](double) { ++steps; };
    context.cancelled = [&] { return steps > 0; };
    const Result<DocumentState> result = runMacro(registry, {u"M"_s, {}, {redStep(1), redStep(1)}},
                                                  DocumentState::create({4, 4}, kBlack), context);
    ASSERT_FALSE(result.ok());
    EXPECT_EQ(result.error().code, ErrorCode::Cancelled);
}

TEST(Macro, FindsProblemsAndRepairsValues)
{
    const OperationRegistry registry = testRegistry();
    EXPECT_FALSE(stepProblem(registry, redStep(3)));
    EXPECT_TRUE(stepProblem(registry, {"no.such", {}, true}));
    const MacroStep wrong{"test.red", {{"amount", std::int64_t{999}}, {"weight", 1.5}, {"extra", true}}, true};
    EXPECT_TRUE(stepProblem(registry, wrong));
    const ParamSet repaired = repairedParameters(*registry.find("test.red"), wrong.parameters);
    EXPECT_EQ(repaired.integer("amount"), 10);
    EXPECT_EQ(repaired.real("weight"), 1.5);
    EXPECT_FALSE(repaired.contains("extra"));
    EXPECT_FALSE(stepProblem(registry, {"test.red", repaired, true}));

    const Macro macro{u"M"_s, {}, {{"test.crop", {}, true}, redStep(1), {"test.crop", {}, true}}};
    EXPECT_EQ(destructiveSteps(registry, macro), QStringList{u"Cut Off"_s});
    EXPECT_TRUE(destructiveSteps(registry, {u"M"_s, {}, {{"test.crop", {}, false}}}).isEmpty());
}

// -------------------------------------------------------------- file format

TEST(MacroFile, KeepsValuesAndTheirTypes)
{
    Macro macro{u"Grün & “neu”"_s, u"Line 1\nLine 2"_s, {}};
    MacroStep step{"image.some-thing_2", {}, false};
    step.parameters.set("bool", true);
    step.parameters.set("integer", ParamValue(std::int64_t{16}));
    step.parameters.set("big", ParamValue(std::numeric_limits<std::int64_t>::max()));
    step.parameters.set("least", ParamValue(std::numeric_limits<std::int64_t>::min()));
    step.parameters.set("real", 16.0); // must not come back as an integer
    step.parameters.set("fraction", 0.1);
    step.parameters.set("tiny", 1e-300);
    step.parameters.set("text", "ü \"quoted\"");
    step.parameters.set("empty", "");
    step.parameters.set("color", "#FF000080");
    step.parameters.setColors("colors", {kWhite, {1, 2, 3, 4}});
    step.parameters.setColors("none", {});
    macro.steps = {step, {"b", {}, true}};
    const Result<QByteArray> json = macro_file::serialize(macro);
    ASSERT_TRUE(json.ok()) << json.error().message;
    const Result<Macro> read = macro_file::parse(json.value());
    ASSERT_TRUE(read.ok()) << read.error().message;
    EXPECT_EQ(read.value(), macro);
}

TEST(MacroFile, RefusesWhatCannotBeRead)
{
    EXPECT_FALSE(macro_file::serialize({u""_s, {}, {}}).ok());
    EXPECT_FALSE(macro_file::serialize({u"two\nlines"_s, {}, {}}).ok());
    EXPECT_FALSE(
        macro_file::serialize({u"M"_s, {}, {{"a", {{"x", std::numeric_limits<double>::infinity()}}, true}}}).ok());
    EXPECT_FALSE(macro_file::serialize({u"M"_s, {}, {{"has space", {}, true}}}).ok());
    EXPECT_FALSE(macro_file::serialize({u"M"_s, {}, std::vector<MacroStep>(macro_file::kMaxSteps + 1, {"a", {}, true})}).ok());
}

TEST(MacroFile, RefusesDamagedAndForeignFiles)
{
    const auto file = [](const QByteArray& steps, const QByteArray& start = R"("format":"loompixel-macro","version":1)") {
        return "{" + start + R"(,"name":"M","description":"","steps":[)" + steps + "]}";
    };
    const auto step = [&](const QByteArray& parameters) {
        return file(R"({"operation":"a.b","enabled":true,"parameters":{)" + parameters + "}}");
    };
    ASSERT_TRUE(macro_file::parse(file({})).ok());
    ASSERT_TRUE(macro_file::parse(step(R"("x":{"type":"integer","value":1})")).ok());

    for (const QByteArray& json : std::vector<QByteArray>{
             "", "[]", "{}", "not json", file({}).chopped(1), file({}, R"("format":"other","version":1)"),
             file({}, R"("format":"loompixel-macro")"), file({}, R"("format":"loompixel-macro","version":"1")"),
             file({}, R"("format":"loompixel-macro","version":0)"),
             file({}, R"("format":"loompixel-macro","version":1,"more":1)"), file("1"), file("{}"),
             file(R"({"operation":"a b","enabled":true,"parameters":{}})"),
             file(R"({"operation":"a","enabled":1,"parameters":{}})"), file(R"({"operation":"a","parameters":{}})"),
             file(R"({"operation":"a","enabled":true,"parameters":[]})"),
             file(R"({"operation":"a","enabled":true,"parameters":{},"x":1})"), step(R"("x":1)"),
             step(R"("x":{"type":"integer"})"), step(R"("x":{"type":"integer","value":1,"y":2})"),
             step(R"("x":{"type":"integer","value":1.5})"), step(R"("x":{"type":"integer","value":1e30})"),
             step(R"("x":{"type":"integer","value":"1"})"), step(R"("x":{"type":"real","value":null})"),
             step(R"("x":{"type":"bool","value":0})"), step(R"("x":{"type":"text","value":3})"),
             step(R"("x":{"type":"colors","value":["red"]})"), step(R"("x":{"type":"colors","value":"#FFFFFF"})"),
             step(R"("x":{"type":"date","value":1})"), step(R"("":{"type":"integer","value":1})")}) {
        const Result<Macro> result = macro_file::parse(json);
        EXPECT_FALSE(result.ok()) << json.constData();
    }
    const Result<Macro> newer = macro_file::parse(file({}, R"("format":"loompixel-macro","version":2,"new":true)"));
    ASSERT_FALSE(newer.ok());
    EXPECT_EQ(newer.error().code, ErrorCode::UnsupportedVersion);
}

// ------------------------------------------------------------------ library

TEST(MacroLibrary, KeepsMacrosInFiles)
{
    const QTemporaryDir folder;
    const QString path = folder.filePath(u"library/macros"_s);
    QString kept;
    {
        MacroLibrary library(path);
        library.load();
        ASSERT_TRUE(waitFor([&] { return library.isLoaded(); }));
        EXPECT_TRUE(library.entries().empty());
        kept = library.add({u"B"_s, u"text"_s, {redStep(1)}});
        const QString second = library.add({u"b"_s, {}, {}});
        EXPECT_EQ(library.find(second)->macro.name, u"b (2)"_s) << "names differ in more than case";
        library.update(second, {u"  A \n x "_s, {}, {redStep(2)}});
        EXPECT_EQ(library.find(second)->macro.name, u"A x"_s);
        EXPECT_EQ(library.entries().front().id, second) << "sorted again";
        library.update(kept, {u"B"_s, u"text"_s, {redStep(3)}});
        library.remove(second);
        EXPECT_EQ(library.find(second), nullptr);
    }
    EXPECT_EQ(QDir(path).entryList(QDir::Files), QStringList{kept + u".loommacro"_s});
    QFile damaged(QDir(path).filePath(u"damaged.loommacro"_s));
    ASSERT_TRUE(damaged.open(QIODevice::WriteOnly));
    damaged.write("{");
    damaged.close();

    MacroLibrary library(path);
    library.load();
    ASSERT_TRUE(waitFor([&] { return library.isLoaded(); }));
    ASSERT_EQ(library.entries().size(), 2U);
    ASSERT_TRUE(library.find(kept));
    EXPECT_EQ(library.find(kept)->macro, (Macro{u"B"_s, u"text"_s, {redStep(3)}}));
    ASSERT_TRUE(library.find(u"damaged"_s));
    EXPECT_FALSE(library.find(u"damaged"_s)->problem.isEmpty());
    library.update(u"damaged"_s, {u"X"_s, {}, {}});
    EXPECT_FALSE(library.find(u"damaged"_s)->problem.isEmpty()) << "never overwritten";
    library.remove(u"damaged"_s);
    library.flush();
    EXPECT_FALSE(damaged.exists());
}

TEST(MacroLibrary, ReportsWhatCannotBeWritten)
{
    const QTemporaryDir folder;
    const QString blocked = folder.filePath(u"file"_s);
    QFile file(blocked);
    ASSERT_TRUE(file.open(QIODevice::WriteOnly));
    file.close();
    MacroLibrary library(blocked + u"/macros"_s);
    int failures = 0;
    QObject::connect(&library, &MacroLibrary::failed, &library, [&] { ++failures; });
    library.add({u"M"_s, {}, {}});
    EXPECT_TRUE(waitFor([&] { return failures == 1; }));
}

TEST(MacroTemplates, AreValidMacros)
{
    for (const MacroTemplate& entry : macroTemplates()) {
        EXPECT_TRUE(entry.id.startsWith(u"template."_s));
        EXPECT_TRUE(entry.macro.hasActiveSteps());
        EXPECT_FALSE(entry.macro.description.isEmpty());
        const Result<QByteArray> json = macro_file::serialize(entry.macro);
        ASSERT_TRUE(json.ok()) << json.error().message;
        EXPECT_EQ(macro_file::parse(json.value()).value(), entry.macro);
    }
}

// ---------------------------------------------------------------- recording

class MacroRecording : public testing::Test {
protected:
    MacroRecording()
    {
        addOperations(runner.registry());
        recorder.start(session);
    }
    void apply(const std::string& id, const ParamSet& values = {}, DocumentSession* target = nullptr)
    {
        std::optional<bool> done;
        runner.run(target ? *target : session, id, values, [&](const Status& status) { done = status.ok(); });
        ASSERT_TRUE(waitFor([&] { return done.has_value(); }));
        EXPECT_TRUE(*done);
    }
    std::vector<std::string> steps() const
    {
        std::vector<std::string> ids;
        for (const MacroStep& step : recorder.recording().steps)
            ids.push_back(step.operation);
        return ids;
    }
    std::vector<MacroRecorder::Gap> gaps() const { return recorder.recording().gaps; }

    OperationRunner runner;
    DocumentSession session{DocumentState::create({4, 4}, kBlack), u"Test"_s};
    MacroRecorder recorder{runner};
};

TEST_F(MacroRecording, RecordsOperationsWithAllValues)
{
    apply("test.red", {{"amount", std::int64_t{5}}});
    apply("test.layer");
    recorder.stop();
    apply("test.layer");
    const MacroRecorder::Recording recording = recorder.recording();
    EXPECT_TRUE(recording.gaps.empty());
    ASSERT_EQ(recording.steps.size(), 2U);
    EXPECT_EQ(recording.steps[0].parameters.integer("amount"), 5);
    EXPECT_EQ(recording.steps[0].parameters.real("weight"), 1.0) << "defaults are written out";

    // The macro does the same again.
    const Result<DocumentState> again
        = runMacro(runner.registry(), {u"M"_s, {}, recording.steps}, DocumentState::create({4, 4}, kBlack));
    ASSERT_TRUE(again.ok());
    EXPECT_EQ(again.value().layers.size(), 2U);
    EXPECT_EQ(again.value().layers.front().pixels.pixel(0, 0).r, 5);
}

TEST_F(MacroRecording, NotesOtherChangesAtTheirPlace)
{
    apply("test.red");
    QStringList found;
    QObject::connect(&recorder, &MacroRecorder::gapFound, &recorder, [&](const QString& what) { found << what; });
    ASSERT_TRUE(session.document().setPalette({"Other", {{kWhite, "White"}}}, "Add Palette Colour"));
    ASSERT_TRUE(waitFor([&] { return !found.isEmpty(); }));
    apply("test.red");
    ASSERT_TRUE(session.document().resizeCanvas({5, 5}, {0, 0}));
    recorder.stop(); // at once
    EXPECT_EQ(steps(), (std::vector<std::string>{"test.red", "test.red"}));
    ASSERT_EQ(gaps().size(), 2U);
    EXPECT_EQ(gaps()[0], (MacroRecorder::Gap{1, u"Add Palette Colour"_s}));
    EXPECT_EQ(gaps()[1].afterStep, 2U);
    EXPECT_EQ(found.size(), 2);
}

TEST_F(MacroRecording, FollowsUndoAndRedo)
{
    apply("test.red");
    apply("test.layer");
    session.document().undo();
    EXPECT_EQ(steps(), std::vector<std::string>{"test.red"});
    session.document().redo();
    EXPECT_EQ(steps(), (std::vector<std::string>{"test.red", "test.layer"}));
    session.document().undo();
    session.document().undo();
    EXPECT_TRUE(steps().empty());
    apply("test.crop"); // changes nothing, so there is nothing to record
    apply("test.layer");
    EXPECT_EQ(steps(), std::vector<std::string>{"test.layer"});
    recorder.stop();
    EXPECT_TRUE(gaps().empty());
}

TEST_F(MacroRecording, NotesUndoingEarlierWork)
{
    recorder.stop();
    apply("test.layer");
    recorder.start(session);
    session.document().undo();
    ASSERT_EQ(waitFor([&] { return gaps().size() == 1; }), true);
    session.document().redo();
    EXPECT_TRUE(gaps().empty()) << "back where it began";
    recorder.stop();
}

TEST_F(MacroRecording, NotesThatAnotherLayerWasChosen)
{
    apply("test.layer");
    ASSERT_TRUE(session.document().setActiveLayer(1));
    EXPECT_TRUE(gaps().empty()) << "does no harm yet";
    ASSERT_TRUE(session.document().setPalette({"Other", {{kWhite, "White"}}}, "Palette"));
    apply("test.red");
    ASSERT_EQ(gaps().size(), 2U);
    EXPECT_EQ(gaps()[0].what, u"Palette"_s);
    EXPECT_EQ(gaps()[1], (MacroRecorder::Gap{1, u"Choosing another layer"_s}));
    apply("test.red");
    EXPECT_EQ(gaps().size(), 2U) << "told once";
}

TEST_F(MacroRecording, IgnoresOtherDesignsAndEndsWithItsOwn)
{
    DocumentSession other(DocumentState::create({4, 4}, kBlack), u"Other"_s);
    apply("test.red", {}, &other);
    EXPECT_TRUE(steps().empty());
    EXPECT_TRUE(gaps().empty());

    MacroRecorder second(runner);
    auto closing = std::make_unique<DocumentSession>(DocumentState::create({4, 4}, kBlack), u"C"_s);
    second.start(*closing);
    apply("test.red", {}, closing.get());
    int closed = 0;
    QObject::connect(&second, &MacroRecorder::sessionClosed, &second, [&] { ++closed; });
    closing.reset();
    EXPECT_EQ(closed, 1);
    EXPECT_FALSE(second.isRecording());
    EXPECT_EQ(second.recording().steps.size(), 1U);
}

TEST_F(MacroRecording, TakesOverTheStepsOfAMacro)
{
    const Macro macro{u"M"_s, {}, {redStep(3), redStep(4, false), {"test.layer", {}, true}}};
    bool done = false;
    runner.runWork(
        session, "Macro",
        [&](DocumentState state, const OperationContext& context) {
            return runMacro(runner.registry(), macro, std::move(state), context);
        },
        [&](const Status& status) {
            EXPECT_TRUE(status.ok());
            recorder.macroApplied(macro);
            done = true;
        });
    ASSERT_TRUE(waitFor([&] { return done; }));
    EXPECT_EQ(steps(), (std::vector<std::string>{"test.red", "test.layer"}));
    EXPECT_TRUE(gaps().empty());
    EXPECT_EQ(session.document().undoName(), "Macro");
    session.document().undo();
    EXPECT_FALSE(session.document().canUndo()) << "one undo step";
    EXPECT_EQ(session.document().state().layers.size(), 1U);
}

// -------------------------------------------------------------- batch: names

TEST(BatchNames, FillsInPlaceholders)
{
    FileNameValues values{u"rug"_s, 7, 120, u"To 16: a/b"_s, QDate(2026, 3, 9)};
    EXPECT_EQ(expandFileNamePattern(u"{index} {name}_{macro} {date}"_s, values), u"007 rug_To 16- a-b 2026-03-09"_s);
    values.name = u"{index}"_s; // not expanded again
    EXPECT_EQ(expandFileNamePattern(u"{name}"_s, values), u"{index}"_s);
    values.name = u"nul"_s;
    EXPECT_EQ(expandFileNamePattern(u"{name}"_s, values), u"_nul"_s);
    values.name = u" .. "_s;
    EXPECT_EQ(expandFileNamePattern(u"{name}"_s, values), u"_"_s);
    values.name = QString(500, u'x');
    EXPECT_LE(expandFileNamePattern(u"{name}"_s, values).size(), 200);

    EXPECT_FALSE(fileNamePatternProblem(u"{name} v2"_s));
    for (const QString& pattern : {u""_s, u"  "_s, u"{name"_s, u"name}"_s, u"{size}"_s, u"{}"_s, u"../{name}"_s, u"a:b"_s})
        EXPECT_TRUE(fileNamePatternProblem(pattern)) << pattern.toStdString();
}

TEST(BatchNames, FollowsThePolicy)
{
    const QTemporaryDir folder;
    const QString root = folder.path();
    writeImage(folder.filePath(u"taken.png"_s));
    writeImage(folder.filePath(u"input.png"_s));
    const QString input = folder.filePath(u"input.png"_s);
    const std::vector<BatchFile> inputs{{input, {}}};
    const auto name = [](const OutputNames::Target& target) { return QFileInfo(target.path).fileName(); };

    OutputNames number(CollisionPolicy::Number, false, inputs);
    EXPECT_EQ(name(number.next(root, u"new"_s, u"png"_s, input)), u"new.png"_s);
    EXPECT_EQ(name(number.next(root, u"new"_s, u"png"_s, input)), u"new-2.png"_s);
    EXPECT_EQ(name(number.next(root, u"taken"_s, u"png"_s, input)), u"taken-2.png"_s);
    EXPECT_EQ(name(number.next(root, u"50%2 %1"_s, u"png"_s, input)), u"50%2 %1.png"_s);

    OutputNames skip(CollisionPolicy::Skip, false, inputs);
    EXPECT_TRUE(skip.next(root, u"taken"_s, u"png"_s, input).exists);
    EXPECT_FALSE(skip.next(root, u"new"_s, u"png"_s, input).exists);
    EXPECT_EQ(name(skip.next(root, u"new"_s, u"png"_s, input)), u"new-2.png"_s) << "both results are kept";

    OutputNames overwrite(CollisionPolicy::Overwrite, false, inputs);
    EXPECT_EQ(name(overwrite.next(root, u"taken"_s, u"png"_s, input)), u"taken.png"_s);
    EXPECT_EQ(name(overwrite.next(root, u"taken"_s, u"png"_s, input)), u"taken-2.png"_s) << "not its own result";
    const OutputNames::Target safe = overwrite.next(root, u"input"_s, u"png"_s, input);
    EXPECT_EQ(name(safe), u"input-2.png"_s) << "inputs are protected";
    EXPECT_TRUE(safe.numbered);

    OutputNames replace(CollisionPolicy::Overwrite, true, inputs);
    EXPECT_EQ(name(replace.next(root, u"input"_s, u"png"_s, folder.filePath(u"taken.png"_s))), u"input-2.png"_s)
        << "the input of another result";
    EXPECT_EQ(name(replace.next(root, u"input"_s, u"png"_s, input)), u"input.png"_s);
}

TEST(BatchNames, FindsFilesOnce)
{
    const QTemporaryDir folder;
    const QString root = folder.path();
    for (const QString& path : {u"a.png"_s, u"sub/b.PNG"_s, u"sub/deep/c.bmp"_s, u"out/old.png"_s})
        writeImage(folder.filePath(path));
    QFile(folder.filePath(u"notes.txt"_s)).open(QIODevice::WriteOnly);

    EXPECT_EQ(relative(findBatchFiles({root}, false, {}), root), QStringList{u"a.png"_s});
    EXPECT_EQ(relative(findBatchFiles({root, folder.filePath(u"a.png"_s), folder.filePath(u"sub/../a.png"_s)}, true, {}), root),
              (QStringList{u"a.png"_s, u"out/old.png"_s, u"sub/b.PNG"_s, u"sub/deep/c.bmp"_s}));
    EXPECT_EQ(relative(findBatchFiles({root}, true, folder.filePath(u"out"_s)), root),
              (QStringList{u"a.png"_s, u"sub/b.PNG"_s, u"sub/deep/c.bmp"_s}))
        << "results of the last run";
    EXPECT_EQ(findBatchFiles({root}, false, root).size(), 1U) << "the folder itself may be the output folder";
    const std::vector<BatchFile> files = findBatchFiles({folder.filePath(u"sub"_s)}, true, {});
    ASSERT_EQ(files.size(), 2U);
    EXPECT_EQ(files[0].subfolder, QString());
    EXPECT_EQ(files[1].subfolder, u"deep"_s);
}

// ---------------------------------------------------------------- batch: run

class Batch : public testing::Test {
protected:
    void SetUp() override
    {
        settings.outputFolder = folder.filePath(u"out"_s);
        settings.fileName = u"{name}"_s;
        settings.macro = Macro{u"M"_s, {}, {redStep(5)}};
    }
    void run()
    {
        ASSERT_FALSE(batchProblem(registry, settings));
        bool finished = false;
        const auto connection
            = QObject::connect(&runner, &BatchRunner::finished, &runner, [&] { finished = true; });
        runner.start(tasks, registry, settings);
        ASSERT_TRUE(waitFor([&] { return finished; }));
        QObject::disconnect(connection);
    }
    QString out(const QString& name) const { return QDir(settings.outputFolder).filePath(name); }

    const QTemporaryDir folder;
    const OperationRegistry registry = testRegistry();
    BatchSettings settings;
    FileTasks tasks;
    BatchRunner runner;
};

TEST_F(Batch, GoesOnAfterAFailure)
{
    writeImage(folder.filePath(u"in/1.png"_s), {10, 0, 0, 255});
    writeImage(folder.filePath(u"in/2.png"_s), {200, 0, 0, 255}); // too red
    QFile damaged(folder.filePath(u"in/3.png"_s));
    ASSERT_TRUE(damaged.open(QIODevice::WriteOnly));
    damaged.write("no image");
    damaged.close();
    DocumentState project = DocumentState::create({3, 3}, {20, 0, 0, 255});
    project.metadata.author = "Me";
    ASSERT_TRUE(project::save(project, folder.filePath(u"in/4.loompixel"_s)).ok());
    settings.inputs = {folder.filePath(u"in"_s)};

    std::vector<int> started;
    QObject::connect(&runner, &BatchRunner::fileStarted, &runner, [&](int index) { started.push_back(index); });
    double progress = 0.0;
    QObject::connect(&runner, &BatchRunner::progressChanged, &runner, [&](double fraction) {
        EXPECT_GE(fraction, progress);
        progress = fraction;
    });
    run();
    EXPECT_EQ(started, (std::vector<int>{0, 1, 2, 3}));
    EXPECT_DOUBLE_EQ(progress, 1.0);
    const std::vector<BatchResult>& results = runner.results();
    ASSERT_EQ(results.size(), 4U);
    EXPECT_EQ(results[0].status, BatchStatus::Done);
    EXPECT_EQ(QFileInfo(results[0].output), QFileInfo(out(u"1.png"_s)));
    EXPECT_EQ(QImage(out(u"1.png"_s)).pixelColor(0, 0), QColor(15, 0, 0));
    EXPECT_EQ(results[1].status, BatchStatus::Failed);
    EXPECT_EQ(results[1].message, u"Step 1, “Add Red”: Too red."_s);
    EXPECT_EQ(results[2].status, BatchStatus::Failed);
    EXPECT_EQ(results[3].status, BatchStatus::Done);
    EXPECT_EQ(QDir(settings.outputFolder).entryList(QDir::Files), (QStringList{u"1.png"_s, u"4.png"_s}));
}

TEST_F(Batch, WritesEveryFormat)
{
    DocumentState project = DocumentState::create({3, 3}, {20, 0, 0, 255});
    project.metadata.author = "Me";
    ASSERT_TRUE(project::save(project, folder.filePath(u"p.loompixel"_s)).ok());
    settings.inputs = {folder.filePath(u"p.loompixel"_s)};
    const std::vector<std::pair<BatchFormat, QString>> formats{{BatchFormat::Png, u"p.png"_s},
                                                               {BatchFormat::Tiff, u"p.tif"_s},
                                                               {BatchFormat::Jpeg, u"p.jpg"_s},
                                                               {BatchFormat::Bmp, u"p.bmp"_s}};
    for (const auto& [format, name] : formats) {
        if (format == BatchFormat::Tiff && !isImageFormatAvailable(ImageFormat::Tiff))
            continue;
        settings.format = format;
        run();
        ASSERT_EQ(runner.results().size(), 1U);
        EXPECT_EQ(runner.results()[0].status, BatchStatus::Done) << runner.results()[0].message.toStdString();
        const Result<DocumentState> read = importImage(out(name));
        ASSERT_TRUE(read.ok()) << name.toStdString();
        EXPECT_NEAR(read.value().layers.front().pixels.pixel(1, 1).r, 25, format == BatchFormat::Jpeg ? 3 : 0);
    }
    settings.format = BatchFormat::Project;
    run();
    const Result<project::Loaded> read = project::load(out(u"p.loompixel"_s));
    ASSERT_TRUE(read.ok());
    EXPECT_EQ(read.value().state.metadata.author, "Me");
    EXPECT_EQ(read.value().state.layers.front().pixels.pixel(1, 1).r, 25);
}

TEST_F(Batch, KeepsSubfoldersAndInputs)
{
    writeImage(folder.filePath(u"in/a.png"_s), {1, 0, 0, 255});
    writeImage(folder.filePath(u"in/x/a.png"_s), {2, 0, 0, 255});
    settings.inputs = {folder.filePath(u"in"_s)};
    settings.subfolders = true;
    settings.outputFolder = folder.filePath(u"in"_s);
    settings.collisions = CollisionPolicy::Overwrite;
    run();
    ASSERT_EQ(runner.results().size(), 2U);
    EXPECT_EQ(QImage(folder.filePath(u"in/a.png"_s)).pixelColor(0, 0).red(), 1) << "input untouched";
    EXPECT_EQ(QImage(folder.filePath(u"in/a-2.png"_s)).pixelColor(0, 0).red(), 6);
    EXPECT_EQ(QImage(folder.filePath(u"in/x/a-2.png"_s)).pixelColor(0, 0).red(), 7);
    EXPECT_FALSE(runner.results()[0].message.isEmpty());

    settings.mayReplaceInputs = true;
    settings.inputs = {folder.filePath(u"in/a.png"_s)};
    run();
    EXPECT_EQ(QImage(folder.filePath(u"in/a.png"_s)).pixelColor(0, 0).red(), 6);

    settings.keepSubfolders = false;
    settings.outputFolder = folder.filePath(u"flat"_s);
    settings.inputs = {folder.filePath(u"in/a.png"_s), folder.filePath(u"in/x/a.png"_s)};
    run();
    EXPECT_EQ(QDir(settings.outputFolder).entryList(QDir::Files), (QStringList{u"a-2.png"_s, u"a.png"_s}));

    settings.collisions = CollisionPolicy::Skip;
    settings.inputs = {folder.filePath(u"in/a.png"_s)};
    run();
    EXPECT_EQ(runner.results()[0].status, BatchStatus::Skipped);
    EXPECT_TRUE(runner.results()[0].output.isEmpty());
}

TEST_F(Batch, ConvertsWithoutAMacro)
{
    writeImage(folder.filePath(u"a.bmp"_s), {1, 2, 3, 255});
    settings.inputs = {folder.filePath(u"a.bmp"_s)};
    settings.macro.reset();
    run();
    EXPECT_EQ(QImage(out(u"a.png"_s)).pixelColor(0, 0), QColor(1, 2, 3));
}

TEST_F(Batch, StopsWhenCancelled)
{
    for (int i = 0; i < 5; ++i)
        writeImage(folder.filePath(u"in/%1.png"_s.arg(i)));
    settings.inputs = {folder.filePath(u"in"_s)};
    // The worker waits in the first file until the run has been cancelled.
    OperationRegistry waiting = testRegistry();
    Operation wait;
    wait.id = "test.wait";
    wait.label = "Wait";
    std::atomic<bool> reached = false;
    wait.run = [&reached](DocumentState state, const ParamSet&, const OperationContext& context) -> Result<DocumentState> {
        reached = true;
        while (!context.isCancelled())
            QThread::msleep(1);
        return state;
    };
    waiting.add(std::move(wait));
    settings.macro = Macro{u"M"_s, {}, {{"test.wait", {}, true}}};
    bool finished = false;
    QObject::connect(&runner, &BatchRunner::finished, &runner, [&] { finished = true; });
    runner.start(tasks, waiting, settings);
    ASSERT_TRUE(waitFor([&] { return reached.load(); }));
    EXPECT_TRUE(runner.isRunning());
    runner.cancel();
    ASSERT_TRUE(waitFor([&] { return finished; }));
    EXPECT_EQ(runner.files().size(), 5U);
    ASSERT_EQ(runner.results().size(), 1U);
    EXPECT_EQ(runner.results()[0].status, BatchStatus::Cancelled);
    EXPECT_TRUE(QDir(settings.outputFolder).entryList(QDir::Files).isEmpty());

    // Deleting a runner at work ends it.
    reached = false;
    auto second = std::make_unique<BatchRunner>();
    second->start(tasks, waiting, settings);
    ASSERT_TRUE(waitFor([&] { return reached.load(); }));
    second.reset();
    EXPECT_TRUE(waitFor([&] { return !tasks.isBusy(); }));
}

TEST_F(Batch, FindsWrongSettings)
{
    EXPECT_TRUE(batchProblem(registry, settings)) << "no input";
    settings.inputs = {folder.path()};
    EXPECT_FALSE(batchProblem(registry, settings));
    settings.macro->steps.push_back({"no.such", {}, true});
    EXPECT_TRUE(batchProblem(registry, settings));
    settings.macro->steps = {redStep(1, false)};
    EXPECT_TRUE(batchProblem(registry, settings));
    settings.macro.reset();
    settings.fileName = u"{x}"_s;
    EXPECT_TRUE(batchProblem(registry, settings));
    settings.fileName = u"x"_s;
    settings.outputFolder = u"relative"_s;
    EXPECT_TRUE(batchProblem(registry, settings));
}

TEST(BatchLog, IsSafeCsv)
{
    const QByteArray csv = batchLog({{u"/in/a, \"b\".png"_s, {}, BatchStatus::Failed, u"=1+1"_s, 1.234}});
    EXPECT_TRUE(csv.startsWith("\xEF\xBB\xBF\"File\",\"Result\""));
    EXPECT_EQ(csv.count("\r\n"), 2);
    EXPECT_TRUE(csv.contains("a, \"\"b\"\".png\",\"Failed\",\"\",\"'=1+1\",\"1.23\"\r\n")) << csv.constData();
}
