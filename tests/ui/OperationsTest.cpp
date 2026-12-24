#include "ui/UiTest.h"

#include "application/OperationRunner.h"
#include "macros/Macro.h"
#include "macros/MacroFile.h"

#include <algorithm>
#include <cstdint>
#include <string>
#include <utility>
#include <variant>
#include <vector>

using namespace loom;
using namespace loom::ui;
using namespace loom::test;
using namespace Qt::StringLiterals;

/// Every operation the program offers, as a step of a macro: with its defaults, with
/// each choice and with the ends of each range, in ordinary and in odd designs.
class OperationsTest final : public UiTest {
    Q_OBJECT

    static DocumentState striped(Size size)
    {
        DocumentState state = DocumentState::create(size, kWhite);
        const Rgba8 colors[] = {kInk, {28, 43, 79, 255}, {206, 160, 80, 255}, {28, 43, 79, 128}, {0, 0, 0, 0}};
        for (int y = 0; y < size.height; ++y) {
            for (int x = 0; x < size.width; ++x) {
                if ((x / 3 + y / 5) % 3 == 0)
                    state.layers.front().pixels.setPixel(x, y, colors[(x + 2 * y) / 7 % 5]);
            }
        }
        return state;
    }
    static std::vector<std::pair<QString, DocumentState>> designs()
    {
        std::vector<std::pair<QString, DocumentState>> result;
        result.emplace_back(u"ordinary"_s, striped({23, 17}));
        result.emplace_back(u"one pixel"_s, DocumentState::create({1, 1}, kInk));
        result.emplace_back(u"one row"_s, striped({40, 1}));
        result.emplace_back(u"one column"_s, striped({1, 40}));
        result.emplace_back(u"transparent"_s, DocumentState::create({16, 12}, {0, 0, 0, 0}));
        DocumentState selected = striped({30, 20});
        auto mask = std::make_shared<MaskGrid>(selected.size);
        for (int y = 4; y < 9; ++y) {
            for (int x = 6; x < 20; ++x)
                mask->setPixel(x, y, static_cast<std::uint8_t>(x < 10 ? 100 : 255));
        }
        selected.selection = mask;
        result.emplace_back(u"selection"_s, std::move(selected));
        DocumentState repeated = striped({24, 18});
        repeated.rapport.drawAcross = true;
        repeated.palette.entries.clear();
        result.emplace_back(u"no palette"_s, std::move(repeated));
        DocumentState layered = striped({20, 15});
        layered.groups.push_back({.id = 1, .name = "Group"});
        for (int i = 0; i < 3; ++i) {
            Layer layer = layered.layers.front();
            layer.id = layered.nextLayerId();
            layer.name = "Layer " + std::to_string(i);
            layer.group = 1;
            layered.layers.push_back(std::move(layer));
        }
        layered.activeLayer = layered.layers[2].id; // others above and below it
        result.emplace_back(u"layers"_s, std::move(layered));
        return result;
    }
    template <typename Grid, typename Pixel>
    static bool samePixels(const Grid& a, const Grid& b, Pixel empty)
    {
        if (a.size() != b.size())
            return false;
        std::vector<Pixel> one(static_cast<std::size_t>(a.size().width), empty);
        std::vector<Pixel> other = one;
        for (int y = 0; y < a.size().height; ++y) {
            a.readRect({0, y, a.size().width, 1}, one.data(), a.size().width);
            b.readRect({0, y, a.size().width, 1}, other.data(), a.size().width);
            if (one != other)
                return false;
        }
        return true;
    }
    static bool sameContent(const DocumentState& a, const DocumentState& b)
    {
        if (a.size != b.size || a.layers.size() != b.layers.size() || !(a.palette == b.palette) || !a.selection != !b.selection)
            return false;
        if (a.selection && !samePixels(*a.selection, *b.selection, std::uint8_t{0}))
            return false;
        return std::equal(a.layers.begin(), a.layers.end(), b.layers.begin(), [](const Layer& one, const Layer& other) {
            return one.id == other.id && one.name == other.name && one.group == other.group && samePixels(one.pixels, other.pixels, Rgba8{});
        });
    }
    /// Values worth trying besides the default.
    static std::vector<ParamValue> valuesOf(const ParamSpec& spec)
    {
        // Sizes go up to what a loom can weave; the time that takes tests nothing here.
        const double top = std::min(spec.maximum, std::max(spec.minimum, 400.0));
        switch (spec.type) {
        case ParamType::Bool: return {true, false};
        case ParamType::Integer: return {static_cast<std::int64_t>(spec.minimum), static_cast<std::int64_t>(top)};
        case ParamType::Real: return {spec.minimum, top};
        case ParamType::Choice: {
            std::vector<ParamValue> all;
            for (const ParamChoice& choice : spec.choices)
                all.emplace_back(choice.id);
            return all;
        }
        case ParamType::Color: return {std::string("#00000000"), std::string("#C80A14")};
        case ParamType::ColorList:
            return {std::vector<std::string>{}, std::vector<std::string>{"#C80A14"}, std::vector<std::string>{"#1C2B4F", "#FFFFFF", "#1C2B4F"}};
        case ParamType::Text: return {std::string(), std::string("İplik ışığı")};
        }
        return {};
    }

private Q_SLOTS:
    void initTestCase() { prepareApplication(); }
    void init() { openWindow(); }
    void cleanup() { closeWindow(); }

    void everyOperation_data()
    {
        QTest::addColumn<QString>("id");
        openWindow();
        for (const Operation& operation : m_window->operations().registry().all())
            QTest::newRow(operation.id.c_str()) << QString::fromStdString(operation.id);
        closeWindow();
    }
    void everyOperation()
    {
        QFETCH(const QString, id);
        const OperationRegistry& registry = m_window->operations().registry();
        const Operation* operation = registry.find(id.toStdString());
        QVERIFY(operation);
        QVERIFY(!operation->label.empty());

        std::vector<ParamSet> attempts{defaultParameters(operation->parameters)};
        for (const ParamSpec& spec : operation->parameters) {
            for (const ParamValue& value : valuesOf(spec)) {
                attempts.push_back(attempts.front());
                attempts.back().set(spec.id, value);
            }
        }
        int succeeded = 0;
        QString refusal;
        for (const auto& [name, design] : designs()) {
            ParamSet suggested = attempts.front();
            if (operation->suggest) {
                operation->suggest(design, suggested);
                const Result<ParamSet> valid = validate(operation->parameters, suggested);
                QVERIFY2(valid.ok(), qPrintable(u"%1: suggestion for %2: %3"_s.arg(id, name, valid.ok() ? QString() : QString::fromStdString(valid.error().message))));
            }
            std::vector<ParamSet> all = attempts;
            all.push_back(suggested);
            for (std::size_t i = 0; i < all.size(); ++i) {
                const QString what = u"%1, %2, attempt %3"_s.arg(id, name).arg(i);
                // Through a file, as a macro that somebody else recorded.
                Macro macro;
                macro.name = u"Trial"_s;
                macro.steps = {{operation->id, all[i], true}};
                const Result<QByteArray> written = macro_file::serialize(macro);
                QVERIFY2(written.ok(), qPrintable(what));
                const Result<Macro> read = macro_file::parse(written.value());
                QVERIFY2(read.ok(), qPrintable(what));
                const Result<DocumentState> first = runMacro(registry, read.value(), design);
                if (!first) {
                    refusal = QString::fromStdString(first.error().message);
                    QVERIFY2(!first.error().message.empty(), qPrintable(what));
                    QVERIFY2(first.error().code != ErrorCode::Internal, qPrintable(what + u": "_s + QString::fromStdString(first.error().message)));
                    continue;
                }
                ++succeeded;
                if (i == 0) {
                    const Result<DocumentState> second = runMacro(registry, macro, design);
                    QVERIFY2(second.ok() && sameContent(first.value(), second.value()), qPrintable(what + u": not the same twice"_s));
                }
                QCOMPARE(read.value().steps, macro.steps);
                QVERIFY2(!first.value().size.isEmpty(), qPrintable(what));
                for (const Layer& layer : first.value().layers)
                    QVERIFY2(layer.pixels.size() == first.value().size, qPrintable(what));
            }
        }
        // These need something chosen first, and say so.
        if (id == u"image.cutOut" || id == u"fill.pattern" || id == u"motif.arrange")
            QVERIFY2(succeeded == 0 && refusal.contains(u" first."), qPrintable(refusal));
        else
            QVERIFY2(succeeded > 0, qPrintable(refusal));
    }

    /// One that was cancelled must not give half a result.
    void everyOperationCanBeCancelled_data() { everyOperation_data(); }
    void everyOperationCanBeCancelled()
    {
        QFETCH(const QString, id);
        const OperationRegistry& registry = m_window->operations().registry();
        const Operation* operation = registry.find(id.toStdString());
        const DocumentState design = striped({700, 600});
        ParamSet values = defaultParameters(operation->parameters);
        if (operation->suggest)
            operation->suggest(design, values);
        const OperationContext cancelled{{}, [] { return true; }};
        const Result<DocumentState> result = registry.run(operation->id, design, values, cancelled);
        if (!result) // short ones may finish; others say why they did not
            QVERIFY(!result.error().message.empty());
        else
            QVERIFY(!result.value().size.isEmpty());
    }
};

QTEST_MAIN(OperationsTest)
#include "OperationsTest.moc"
