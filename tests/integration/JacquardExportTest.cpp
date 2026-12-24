// Files written for weaving, read back with readers of their own, and the JSON
// kept with a design and in the library.

#include "database/Database.h"
#include "fileio/ProjectFile.h"
#include "textile/JacquardExporter.h"
#include "textile/JacquardFiles.h"
#include "textile/JacquardJob.h"
#include "textile/TextileJson.h"
#include "textile/TextileLibrary.h"
#include "textile/WeaveTools.h"

#include <QByteArray>
#include <QDir>
#include <QFile>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QStandardPaths>
#include <QTemporaryDir>

#include <gtest/gtest.h>

#include <cstddef>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace loom {
namespace {

using namespace Qt::StringLiterals;

constexpr Rgba8 kRed{255, 0, 0, 255};
constexpr Rgba8 kBlue{0, 0, 255, 255};
constexpr Rgba8 kGreen{0, 160, 0, 255};

TextileData sampleData()
{
    TextileData data;
    data.endsPerCm = 32.5;
    data.picksPerCm = 20.0;
    data.warp = {{kBlack, 1}, {kGreen, 2}};
    data.weft = {{kWhite, 2}, {kBlue, 1}};
    data.weaves.push_back({"own-1", "Diagonal “ş”", Weave::fromText("1100/0110/0011/1001").value()});
    data.assign(kRed, "own-1");
    data.assign(kBlue, "sateen5");
    data.origin = WeaveOrigin::Area;
    data.groundWeave = "twill21s";
    data.hooks = 80;
    data.repeatsAcross = 2;
    data.machine = {"Loom 3", 1344, 4, 12, 10, 2, 8, 10, 60, 8, 45.5, 180};
    return data;
}

/// 71 x 34 pixels: neither a multiple of 8 nor of 32.
JacquardJob sampleJob(TextileData data = sampleData())
{
    DocumentState state = DocumentState::create({71, 34}, kRed);
    for (int y = 10; y < 30; ++y)
        state.layers[0].pixels.fillSpan(y, 20, 50, y < 20 ? kBlue : kTransparent);
    state.metadata.title = "Sample\r\n[WIF]";
    return prepareJacquard(state, data).value();
}

std::string exported(const char* id, const JacquardJob& job, const ParamSet& settings = {})
{
    registerFileExporters(jacquardExporters());
    std::string out;
    const JacquardExporter* exporter = jacquardExporters().find(id);
    EXPECT_TRUE(exporter) << id;
    const Status written = exportJacquard(*exporter, job, settings, [&](std::string_view bytes) {
        out += bytes;
        return true;
    });
    EXPECT_TRUE(written) << written.error().message;
    return out;
}

const ParamSet kTurned{{"firstPick", std::string("bottom")}, {"side", std::string("back")}};

bool expectedLift(const JacquardJob& job, bool turned, int end, int row)
{
    return turned ? !job.plan.isWarpUp(end, job.plan.picks() - 1 - row) : job.plan.isWarpUp(end, row);
}

/// A small, separate reader for WIF 1.1, strict about what the format demands.
class WifFile {
public:
    explicit WifFile(const std::string& text)
    {
        std::istringstream stream(text);
        std::string line;
        std::string section;
        while (std::getline(stream, line)) {
            EXPECT_TRUE(!line.empty() && line.back() == '\r') << line;
            line.pop_back();
            if (line.empty())
                continue;
            if (line.front() == '[') {
                section = line.substr(1, line.find(']') - 1);
                EXPECT_FALSE(m_sections.contains(section)) << section << " twice";
                m_sections[section];
                continue;
            }
            const std::size_t equals = line.find('=');
            EXPECT_NE(equals, std::string::npos) << line;
            EXPECT_TRUE(m_sections[section].emplace(line.substr(0, equals), line.substr(equals + 1)).second) << line;
        }
        // Every section but these two is announced, and every announced one exists.
        std::set<std::string> present;
        for (const auto& [name, values] : m_sections) {
            if (name != "WIF" && name != "CONTENTS")
                present.insert(name);
        }
        std::set<std::string> announced;
        for (const auto& [name, value] : m_sections["CONTENTS"]) {
            EXPECT_EQ(value, "true");
            announced.insert(name);
        }
        EXPECT_EQ(present, announced);
    }

    [[nodiscard]] bool has(const std::string& section) const { return m_sections.contains(section); }
    [[nodiscard]] std::string value(const std::string& section, const std::string& key) const
    {
        const auto found = m_sections.find(section);
        if (found == m_sections.end())
            return {};
        const auto entry = found->second.find(key);
        return entry == found->second.end() ? std::string() : entry->second;
    }
    [[nodiscard]] int number(const std::string& section, const std::string& key) const
    {
        const std::string text = value(section, key);
        return text.empty() ? 0 : std::stoi(text);
    }
    [[nodiscard]] std::set<int> numbers(const std::string& section, int key) const
    {
        std::set<int> result;
        std::istringstream stream(value(section, std::to_string(key)));
        std::string item;
        while (std::getline(stream, item, ','))
            result.insert(std::stoi(item));
        return result;
    }

    [[nodiscard]] int ends() const { return number("WARP", "Threads"); }
    [[nodiscard]] int picks() const { return number("WEFT", "Threads"); }
    /// From the threading and either the lift plan or tie-up and treadling.
    [[nodiscard]] bool isWarpUp(int end, int pick) const
    {
        const int shaft = number("THREADING", std::to_string(end));
        EXPECT_GE(shaft, 1);
        EXPECT_LE(shaft, number("WEAVING", "Shafts"));
        std::set<int> shafts;
        if (has("LIFTPLAN")) {
            shafts = numbers("LIFTPLAN", pick);
        } else {
            const int treadle = number("TREADLING", std::to_string(pick));
            EXPECT_GE(treadle, 1);
            EXPECT_LE(treadle, number("WEAVING", "Treadles"));
            shafts = numbers("TIEUP", treadle);
        }
        const bool lifted = shafts.contains(shaft);
        return value("WEAVING", "Rising Shed") == "true" ? lifted : !lifted;
    }
    [[nodiscard]] std::string color(const std::string& threads, const std::string& list, int thread) const
    {
        const int index = has(list) ? number(list, std::to_string(thread)) : number(threads, "Color");
        return value("COLOR TABLE", std::to_string(index));
    }

private:
    std::map<std::string, std::map<std::string, std::string>> m_sections;
};

// -------------------------------------------------------------------- formats

TEST(JacquardExport, WifGivesTheSamePlan)
{
    const JacquardJob job = sampleJob();
    for (const char* lifting : {"tieUp", "liftPlan"}) {
        for (const bool turned : {false, true}) {
            SCOPED_TRACE(std::string(lifting) + (turned ? ", turned" : ""));
            ParamSet settings = turned ? kTurned : ParamSet{};
            settings.set("lifting", lifting);
            settings.set("maxShafts", 80);
            const WifFile file(exported("lift.wif", job, settings));
            EXPECT_EQ(file.value("WIF", "Version"), "1.1");
            EXPECT_EQ(file.value("WIF", "Date"), "April 20, 1997");
            EXPECT_EQ(file.value("TEXT", "Title"), "Sample  [WIF]") << "a title cannot add lines";
            EXPECT_EQ(file.has("LIFTPLAN"), std::string(lifting) == "liftPlan");
            EXPECT_NE(file.has("LIFTPLAN"), file.has("TIEUP"));
            EXPECT_EQ(file.has("TREADLING"), file.has("TIEUP"));
            if (file.has("LIFTPLAN"))
                EXPECT_EQ(file.number("WEAVING", "Treadles"), 0);
            ASSERT_EQ(file.ends(), 71);
            ASSERT_EQ(file.picks(), 34);
            for (int pick = 0; pick < 34; ++pick) {
                for (int end = 0; end < 71; ++end)
                    ASSERT_EQ(file.isWarpUp(end + 1, pick + 1), expectedLift(job, turned, end, pick)) << end << "," << pick;
            }
            EXPECT_EQ(file.color("WARP", "WARP COLORS", 1), "0,0,0");
            EXPECT_EQ(file.color("WARP", "WARP COLORS", 3), "0,160,0");
            // 34 picks of two white and one blue: the last one is white.
            EXPECT_EQ(file.color("WEFT", "WEFT COLORS", turned ? 32 : 3), "0,0,255");
            EXPECT_EQ(file.color("WEFT", "WEFT COLORS", 1), "255,255,255");
            EXPECT_EQ(file.value("COLOR PALETTE", "Range"), "0,255");
            EXPECT_EQ(file.value("WARP", "Units"), "Centimeters");
            EXPECT_EQ(file.value("WARP", "Spacing"), "0.030769");
            EXPECT_EQ(file.value("WEFT", "Spacing"), "0.050000");
        }
    }
}

TEST(JacquardExport, WifOfAPlainWeaveIsMinimal)
{
    TextileData data;
    const WifFile file(exported("lift.wif", sampleJob(data)));
    EXPECT_EQ(file.number("WEAVING", "Shafts"), 2);
    EXPECT_EQ(file.number("WEAVING", "Treadles"), 2);
    EXPECT_FALSE(file.has("WARP COLORS")) << "one colour needs no list";
    EXPECT_EQ(file.color("WARP", "WARP COLORS", 5), "0,0,0");
    EXPECT_EQ(file.color("WEFT", "WEFT COLORS", 5), "255,255,255");
}

TEST(JacquardExport, WifRefusesTrueJacquardDesigns)
{
    const JacquardJob job = sampleJob();
    const JacquardExporter& exporter = *jacquardExporters().find("lift.wif");
    std::string out;
    const auto sink = [&](std::string_view bytes) {
        out += bytes;
        return true;
    };
    const Status refused = exportJacquard(exporter, job, {{"maxShafts", std::int64_t{4}}}, sink);
    ASSERT_FALSE(refused);
    EXPECT_NE(refused.error().message.find("more than 4 shafts"), std::string::npos);
    EXPECT_TRUE(out.empty());
}

TEST(JacquardExport, ImagesMarkLiftedEndsWithIndexOne)
{
    const JacquardJob job = sampleJob();
    for (const char* id : {"lift.png", "lift.bmp"}) {
        for (const bool turned : {false, true}) {
            for (const bool black : {true, false}) {
                SCOPED_TRACE(std::string(id) + (turned ? " turned" : "") + (black ? " black" : " white"));
                ParamSet settings = turned ? kTurned : ParamSet{};
                settings.set("black", black ? "lifted" : "down");
                const std::string data = exported(id, job, settings);
                QImage image;
                ASSERT_TRUE(image.loadFromData(QByteArray::fromStdString(data)));
                EXPECT_EQ(image.depth(), 1);
                ASSERT_EQ(image.size(), QSize(71, 34));
                EXPECT_NEAR(image.dotsPerMeterX(), 3250, 1);
                EXPECT_NEAR(image.dotsPerMeterY(), 2000, 1);
                for (int y = 0; y < 34; ++y) {
                    for (int x = 0; x < 71; ++x) {
                        const bool lifted = expectedLift(job, turned, x, y);
                        ASSERT_EQ(image.pixel(x, y), lifted == black ? qRgb(0, 0, 0) : qRgb(255, 255, 255)) << x << "," << y;
                    }
                }
            }
        }
    }
    // The raw bits, too: 14 + 40 + 8 bytes of header, then the last pick first.
    const std::string bmp = exported("lift.bmp", job);
    EXPECT_EQ(bmp.size(), 62U + 12U * 34U);
    EXPECT_EQ(static_cast<unsigned char>(bmp[28]), 1) << "bits per pixel";
    EXPECT_EQ((static_cast<unsigned char>(bmp[62]) & 0x80) != 0, job.plan.isWarpUp(0, 33));
    // PNG: one bit per pixel, palette.
    const std::string png = exported("lift.png", job);
    EXPECT_EQ(png[24], 1);
    EXPECT_EQ(png[25], 3);
    QImage image;
    ASSERT_TRUE(image.loadFromData(QByteArray::fromStdString(png)));
    EXPECT_TRUE(image.text(u"Description"_s).contains(u"Black (index 1): end lifted"_s));
}

TEST(JacquardExport, TablesHoldOneLinePerPick)
{
    const JacquardJob job = sampleJob();
    const auto lines = [](const std::string& text) {
        std::vector<std::string> list;
        std::istringstream stream(text);
        for (std::string line; std::getline(stream, line);) {
            EXPECT_EQ(line.back(), '\r');
            line.pop_back();
            list.push_back(line);
        }
        return list;
    };
    const std::vector<std::string> table = lines(exported("lift.csv", job));
    ASSERT_EQ(table.size(), 35U);
    EXPECT_TRUE(table[0].starts_with("pick,1,2,3,"));
    EXPECT_TRUE(table[0].ends_with(",70,71"));
    EXPECT_TRUE(table[34].starts_with("34,"));
    const std::vector<std::string> marks = lines(exported("lift.csv", job, {{"numbers", false}}));
    ASSERT_EQ(marks.size(), 34U);
    EXPECT_EQ(marks[5].size(), 71U * 2U - 1U);
    EXPECT_EQ("6," + marks[5], table[6]);
    for (int end = 0; end < 71; ++end)
        EXPECT_EQ(marks[5][static_cast<std::size_t>(end) * 2], job.plan.isWarpUp(end, 5) ? '1' : '0');

    // The plain text is what the weave editor reads.
    const Weave weave = Weave::fromText(exported("lift.text", job, kTurned)).value();
    ASSERT_EQ(weave.ends(), 71);
    ASSERT_EQ(weave.picks(), 34);
    for (int pick = 0; pick < 34; ++pick) {
        for (int end = 0; end < 71; ++end)
            ASSERT_EQ(weave.isWarpUp(end, pick), expectedLift(job, true, end, pick));
    }
}

TEST(JacquardExport, DataSheetDescribesTheCloth)
{
    const JacquardJob job = sampleJob();
    const QJsonObject root = QJsonDocument::fromJson(QByteArray::fromStdString(exported("sheet.json", job))).object();
    EXPECT_EQ(root["format"_L1].toString(), u"loompixel-weaving-sheet"_s);
    EXPECT_EQ(root["repeat"_L1]["ends"_L1].toInt(), 71);
    EXPECT_NEAR(root["repeat"_L1]["heightCm"_L1].toDouble(), 1.7, 1e-9);
    EXPECT_EQ(root["hooks"_L1].toInt(), 80);
    EXPECT_EQ(root["warp"_L1][1]["count"_L1].toInt(), 2);
    EXPECT_EQ(root["colors"_L1][0]["weave"_L1]["draft"_L1].toString(), u"1100/0110/0011/1001"_s);
    const double shares = root["colors"_L1][0]["share"_L1].toDouble() + root["colors"_L1][1]["share"_L1].toDouble()
        + root["ground"_L1]["share"_L1].toDouble();
    EXPECT_NEAR(shares, 1.0, 1e-9);
    EXPECT_NEAR(root["colors"_L1][1]["share"_L1].toDouble(), 300.0 / (71 * 34), 1e-9);
    EXPECT_EQ(root["floats"_L1]["warpFace"_L1].toInt(), job.floats.summary.warpFace);
    EXPECT_EQ(root["machine"_L1]["name"_L1].toString(), u"Loom 3"_s);
    EXPECT_EQ(root["findings"_L1].toArray().size(), static_cast<qsizetype>(job.findings.size()));
}

TEST(JacquardExport, FailedExportKeepsTheOldFile)
{
    registerFileExporters(jacquardExporters());
    const QTemporaryDir folder;
    const QString path = folder.filePath(u"plan ş.wif"_s);
    const JacquardExporter& exporter = *jacquardExporters().find("lift.wif");
    const JacquardJob job = sampleJob();
    ASSERT_TRUE(exportJacquardFile(exporter, job, {{"maxShafts", std::int64_t{80}}}, path));
    const auto content = [&] {
        QFile file(path);
        EXPECT_TRUE(file.open(QIODevice::ReadOnly));
        return file.readAll();
    };
    const QByteArray before = content();
    EXPECT_GT(before.size(), 500);
    EXPECT_FALSE(exportJacquardFile(exporter, job, {{"maxShafts", std::int64_t{2}}}, path));
    OperationContext context;
    context.cancelled = [] { return true; };
    EXPECT_EQ(exportJacquardFile(exporter, job, {{"maxShafts", std::int64_t{80}}}, path, context).error().code,
              ErrorCode::Cancelled);
    EXPECT_EQ(content(), before);
    EXPECT_EQ(exportJacquardFile(exporter, job, {{"maxShafts", std::int64_t{80}}}, folder.filePath(u"no/x.wif"_s)).error().code,
              ErrorCode::WriteFailed);
    EXPECT_EQ(QDir(folder.path()).entryList(QDir::Files).size(), 1) << "no temporary files stay";
}

TEST(JacquardExport, OffersOnlyNeutralFormats)
{
    registerFileExporters(jacquardExporters());
    registerFileExporters(jacquardExporters()); // the second window
    std::set<std::string> suffixes;
    for (const auto& exporter : jacquardExporters().all()) {
        EXPECT_FALSE(exporter->description().empty());
        suffixes.insert(exporter->suffix());
    }
    EXPECT_EQ(jacquardExporters().all().size(), 6U);
    EXPECT_EQ(suffixes, (std::set<std::string>{"bmp", "csv", "json", "png", "txt", "wif"}));
}

// ----------------------------------------------------------------------- JSON

TEST(TextileJson, SurvivesAProjectFile)
{
    const TextileData data = sampleData();
    ASSERT_TRUE(checkTextileData(data));
    EXPECT_EQ(readTextileData(writeTextileData(data)).value(), data);

    DocumentState state = DocumentState::create({20, 10}, kRed);
    EXPECT_EQ(textileDataOf(state).value(), defaultTextileData(state));
    state.extensions[kTextileExtension] = writeTextileData(data);
    const QTemporaryDir folder;
    const QString path = folder.filePath(u"cloth.loompixel"_s);
    ASSERT_TRUE(project::save(state, path));
    EXPECT_EQ(textileDataOf(project::load(path).value().state).value(), data);
}

TEST(TextileJson, SeveralThreadSystemsSurvive)
{
    TextileData data;
    data.warpName = "Ön";
    addWarpSystem(data, {"Arka", {{{1, 2, 3, 255}, 2}, {{9, 9, 9, 255}, 1}}});
    addWeftSystem(data, {"", {{{4, 5, 6, 255}, 1}}});
    setWarpOrder(data, {0, 0, 1});
    CompoundWeave compound = doubleCloth({0, 0, 1, 1, "twill22z", "plain", "sateen5", "sateen8", 2, -3}, 2, 2);
    compound.id = "c";
    compound.name = "Çift kat";
    data.compounds.push_back(compound);
    data.groundWeave = "c";
    data.machine.maxWarpFloatBack = 7;
    data.bindings = {{0, 0, true}, {299, 199, false}};
    data.bindingsSize = {300, 200};
    data.yarnRules = {{{1, 1, 1, 255}, true, 1, {2, 2, 2, 255}}, {{1, 1, 1, 255}, false, 0, {3, 3, 3, 255}}};
    ASSERT_TRUE(checkTextileData(data).ok());
    const std::string json = writeTextileData(data);
    EXPECT_NE(json.find("\"version\":2"), std::string::npos);
    EXPECT_EQ(readTextileData(json).value(), data);
}

HarnessPlan sampleHarness()
{
    HarnessPlan plan;
    plan.name = "Döşemelik";
    plan.hooks = 48;
    plan.sections = {{HarnessSection::Kind::Selvedge, 0, 2, 1, false, false, "", "warpRib2"},
                     {HarnessSection::Kind::Pointed, 2, 40, 2, true, true, "", "plain"},
                     {HarnessSection::Kind::Manual, 0, 1, 1, false, false, "1-2 0 3x2", "plain"}};
    plan.reserved = {{"Seçici", ReservedHooks::Content::WeftColor, 42, 1, "plain", {1, 2, 3, 255}},
                     {"", ReservedHooks::Content::Weave, 43, 2, "twill22z", kBlack},
                     {"", ReservedHooks::Content::Empty, 45, 3, "plain", kBlack}};
    return plan;
}

TEST(HarnessJson, SurvivesADesignAndTheLibrary)
{
    TextileData data;
    data.harness = sampleHarness();
    ASSERT_TRUE(checkTextileData(data).ok());
    EXPECT_EQ(readTextileData(writeTextileData(data)).value(), data);
    for (const char* wrong : {R"({"version": 2, "harness": 3})", R"({"version": 2, "harness": {"sections": [{"kind": "round"}]}})",
                              R"({"version": 2, "harness": {"sections": [{"kind": "straight", "firstHook": 0}]}})",
                              R"({"version": 2, "harness": {"sections": [{"kind": "manual", "order": "x"}]}})",
                              R"({"version": 2, "harness": {"reserved": [{"content": "sometimes"}]}})"})
        EXPECT_FALSE(readTextileData(wrong).ok()) << wrong;

    for (const LibraryHarness& item : loadHarnesses())
        ASSERT_TRUE(deleteHarness(item.file).ok());
    ASSERT_TRUE(saveHarness({{}, sampleHarness()}).ok());
    QList<LibraryHarness> list = loadHarnesses();
    ASSERT_EQ(list.size(), 1);
    EXPECT_EQ(list[0].plan, sampleHarness());
    list[0].plan.hooks = 60;
    ASSERT_TRUE(saveHarness(list[0]).ok());
    EXPECT_EQ(loadHarnesses().size(), 1) << "replaced, not added";
    ASSERT_TRUE(deleteHarness(list[0].file).ok());
    EXPECT_TRUE(loadHarnesses().isEmpty());
}

TEST(HarnessExport, WritesHooksOrTheWholeCloth)
{
    TextileData data;
    data.groundWeave = "twill21s";
    data.harness = HarnessPlan{};
    data.harness->sections = {{HarnessSection::Kind::Pointed, 1, 3, 1, false, true, "", "plain"}};
    const JacquardJob job = prepareJacquard(DocumentState::create({3, 3}, kTransparent), data).value();
    const auto text = [&](const char* columns) {
        std::string out;
        EXPECT_TRUE(exportJacquard(*jacquardExporters().find("lift.text"), job, {{"columns", std::string(columns)}},
                                   [&](std::string_view bytes) {
                                       out += bytes;
                                       return true;
                                   })
                        .ok());
        return out;
    };
    const std::string design = text("design");
    std::string hooks;
    std::string cloth;
    for (std::size_t row = 0; row < 3; ++row) {
        const std::string line = design.substr(row * 5, 3);
        hooks += "0" + line + "\r\n";
        cloth += line + std::string(line.rbegin(), line.rend()) + "\r\n";
    }
    EXPECT_EQ(text("hooks"), hooks);
    EXPECT_EQ(text("cloth"), cloth);
    JacquardJob without = job;
    without.data.harness.reset();
    EXPECT_FALSE(checkExport(*jacquardExporters().find("lift.text"), without, {{"columns", std::string("hooks")}}).empty());
}

TEST(TextileJson, OldProgramsCanReadWhatTheyUnderstand)
{
    TextileData data;
    data.warp = {{{1, 2, 3, 255}, 2}};
    const std::string json = writeTextileData(data);
    EXPECT_NE(json.find("\"version\":1"), std::string::npos);
    EXPECT_EQ(json.find("extraWarps"), std::string::npos);
}

TEST(TextileJson, MissingMembersKeepDefaults)
{
    const TextileData data = readTextileData(R"({"version": 1, "picksPerCm": 12.5})").value();
    EXPECT_EQ(data.picksPerCm, 12.5);
    EXPECT_EQ(data.groundWeave, "plain");
    EXPECT_EQ(data.warp, TextileData{}.warp);
}

TEST(TextileJson, RefusesWhatIsNotValid)
{
    EXPECT_EQ(readTextileData(R"({"version": 3})").error().code, ErrorCode::UnsupportedVersion);
    for (const char* text : {
             "", "[]", "{", R"({"picksPerCm": 12})", R"({"version": "1"})", R"({"version": 0})",
             R"({"version": 1, "picksPerCm": "12"})", R"({"version": 1, "picksPerCm": -1})",
             R"({"version": 1, "endsPerPixel": 1.5})", R"({"version": 1, "endsPerPixel": 1e300})",
             R"({"version": 1, "origin": "middle"})", R"({"version": 1, "warp": []})", R"({"version": 1, "warp": {}})",
             R"({"version": 1, "warp": [{"color": "red", "count": 1}]})",
             R"({"version": 1, "warp": [{"color": "#FF0000", "count": 99999}]})",
             R"({"version": 1, "weaves": [{"id": "a", "name": "A", "draft": "10/1"}]})",
             R"({"version": 1, "weaves": [{"id": "", "name": "A", "draft": "10/01"}]})",
             R"({"version": 1, "weaves": [{"id": "plain", "name": "A", "draft": "10/01"}]})",
             R"({"version": 1, "weaves": [7]})", R"({"version": 1, "assignments": [{"color": "#FF0000"}]})",
             R"({"version": 2, "warpOrder": [0, 1]})", R"({"version": 2, "warpOrder": []})", R"({"version": 2, "warpOrder": [0.5]})",
             R"({"version": 2, "extraWarps": [{"name": "x"}]})", R"({"version": 2, "extraWarps": [{"colors": 3}]})",
             R"({"version": 2, "extraWarps": [{"colors": [{"color": "#000000", "count": 1}]}]})",
             R"({"version": 2, "compounds": [{"id": "a", "name": "a", "crossings": []}]})",
             R"({"version": 2, "compounds": [{"id": "a", "name": "a", "crossings": ["middle"]}]})",
             R"({"version": 2, "compounds": [{"id": "a", "name": "a", "crossings": [{"weave": "plain", "shiftEnds": 1e9}]}]})",
             R"({"version": 2, "bindings": {"ends": 4, "picks": 4, "points": [1, 2]}})",
             R"({"version": 2, "bindings": {"ends": 4, "picks": 4, "points": [1, 4, 0]}})",
             R"({"version": 2, "bindings": {"ends": 4, "picks": 4, "points": [1, 2, 3]}})",
             R"({"version": 1, "machine": []})", R"({"version": 1, "machine": {"hooks": -5}})",
         })
        EXPECT_EQ(readTextileData(text).error().code, ErrorCode::CorruptData) << text;
    const std::string draft(300, '1');
    EXPECT_FALSE(readTextileData(R"({"version": 1, "weaves": [{"id": "a", "name": "A", "draft": ")" + draft + R"("}]})"));
}

TEST(TextileLibrary, KeepsWeavesAndMachines)
{
    QStandardPaths::setTestModeEnabled(true); // stay away from real libraries
    for (const QString& name : {u"/weaves"_s, u"/machines"_s})
        QDir(libraryDirectory() + name).removeRecursively();
    EXPECT_TRUE(loadWeaves().isEmpty());
    const Weave weave = Weave::twill(5, 3, TwillLine::S);
    ASSERT_TRUE(saveWeave({{}, u"Twill ş"_s, weave}));
    ASSERT_TRUE(saveWeave({{}, u"Another"_s, Weave::plain()}));
    QFile broken(libraryDirectory() + u"/weaves/broken.json"_s);
    ASSERT_TRUE(broken.open(QIODevice::WriteOnly));
    broken.write(R"({"format": "loompixel-weave", "version": 1, "name": "x", "draft": "12"})");
    broken.close();
    QList<LibraryWeave> weaves = loadWeaves();
    ASSERT_EQ(weaves.size(), 2);
    EXPECT_EQ(weaves[1].name, u"Twill ş"_s);
    EXPECT_EQ(weaves[1].weave, weave);
    weaves[1].weave = Weave::plain();
    ASSERT_TRUE(saveWeave(weaves[1]));
    EXPECT_EQ(loadWeaves().size(), 2) << "replaced";
    ASSERT_TRUE(deleteWeave(weaves[0].file));
    weaves = loadWeaves();
    ASSERT_EQ(weaves.size(), 1);
    EXPECT_EQ(weaves[0].weave, Weave::plain());

    const MachineProfile machine = sampleData().machine;
    ASSERT_TRUE(saveMachine({{}, machine}));
    const QList<LibraryMachine> machines = loadMachines();
    ASSERT_EQ(machines.size(), 1);
    EXPECT_EQ(machines[0].profile, machine);
    ASSERT_TRUE(deleteMachine(machines[0].file));
    EXPECT_TRUE(loadMachines().isEmpty());
    QStandardPaths::setTestModeEnabled(false);
}

} // namespace
} // namespace loom
