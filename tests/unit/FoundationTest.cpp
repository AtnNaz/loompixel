// Selections, previews, generic state changes, groups and operations.

#include "document/Document.h"
#include "operations/Operation.h"
#include "rendering/Compositor.h"

#include <gtest/gtest.h>

using namespace loom;

namespace {

constexpr Rgba8 kInk{200, 10, 20, 255};

std::shared_ptr<const MaskGrid> maskOf(Size size, const Rect& rect, std::uint8_t coverage = 255)
{
    auto mask = std::make_shared<MaskGrid>(size);
    for (int y = rect.top(); y < rect.bottom(); ++y)
        mask->fillSpan(y, rect.left(), rect.right(), coverage);
    return mask;
}

Rgba8 pixel(const Document& document, int x, int y) { return document.activeLayer()->pixels.pixel(x, y); }

class Recorder final : public DocumentObserver {
public:
    void documentChanged(const DocumentChange& change) override { last = change; ++count; }
    DocumentChange last;
    int count = 0;
};

} // namespace

TEST(Selection, LimitsPixelEdits)
{
    DocumentState state = DocumentState::create({300, 40}, kWhite);
    state.selection = maskOf(state.size, {100, 5, 80, 10});
    Document document(state);
    const auto edit = document.beginPixelEdit(1, "x");
    for (int y = 0; y < 40; ++y)
        edit->fillSpan(y, 0, 300, kInk);
    edit->commit();
    for (int y = 0; y < 40; ++y) {
        for (int x = 0; x < 300; ++x)
            ASSERT_EQ(pixel(document, x, y) == kInk, (Rect{100, 5, 80, 10}.contains(Point{x, y})));
    }
}

TEST(Selection, PartialCoverageMixesOnceHoweverOftenItIsPainted)
{
    DocumentState state = DocumentState::create({50, 10}, kWhite);
    state.selection = maskOf(state.size, {0, 0, 50, 10}, 128);
    Document document(state);
    const auto edit = document.beginPixelEdit(1, "x");
    for (int i = 0; i < 5; ++i)
        edit->fillSpan(3, 0, 50, kBlack);
    edit->commit();
    EXPECT_NEAR(pixel(document, 7, 3).r, 127, 1);
    EXPECT_EQ(pixel(document, 7, 4), kWhite);
}

TEST(Color, MixingIgnoresTheColorOfTransparentPixels)
{
    EXPECT_EQ(mixColors(kWhite, kInk, 0), kWhite);
    EXPECT_EQ(mixColors(kWhite, kInk, 255), kInk);
    const Rgba8 half = mixColors({0, 255, 0, 0}, kInk, 128);
    EXPECT_EQ((Rgba8{half.r, half.g, half.b, 255}), kInk);
    EXPECT_EQ(half.a, 128);
}

TEST(Document, ApplyIsOneUndoStepAndReportsWhatChanged)
{
    Document document(DocumentState::create({300, 300}, kWhite));
    Recorder recorder;
    document.addObserver(&recorder);
    DocumentState next = document.snapshot();
    next.layers[0].pixels.setPixel(200, 10, kInk);
    ASSERT_TRUE(document.apply(next, "Dot"));
    EXPECT_EQ(recorder.last.pixels, (Rect{128, 0, 128, 128}));
    EXPECT_FALSE(recorder.last.layers);
    EXPECT_FALSE(document.apply(document.snapshot(), "Nothing"));
    ASSERT_TRUE(document.undo());
    EXPECT_EQ(pixel(document, 200, 10), kWhite);
    ASSERT_TRUE(document.redo());
    EXPECT_EQ(pixel(document, 200, 10), kInk);
    document.removeObserver(&recorder);
}

TEST(Document, ApplyRefusesInconsistentStates)
{
    Document document(DocumentState::create({30, 30}, kWhite));
    const auto refused = [&](auto change) {
        DocumentState next = document.snapshot();
        change(next);
        return !document.apply(std::move(next), "x");
    };
    EXPECT_TRUE(refused([](DocumentState& s) { s.layers.clear(); }));
    EXPECT_TRUE(refused([](DocumentState& s) { s.size = {31, 30}; }));
    EXPECT_TRUE(refused([](DocumentState& s) { s.layers.push_back(s.layers[0]); }));
    EXPECT_TRUE(refused([](DocumentState& s) { s.activeLayer = 5; }));
    EXPECT_TRUE(refused([](DocumentState& s) { s.layers[0].group = 3; }));
    EXPECT_TRUE(refused([](DocumentState& s) { s.selection = std::make_shared<MaskGrid>(Size{5, 5}); }));
}

TEST(Document, PreviewLeavesTheDocumentAlone)
{
    Document document(DocumentState::create({300, 300}, kWhite));
    Recorder recorder;
    document.addObserver(&recorder);
    DocumentState shown = document.snapshot();
    shown.layers[0].pixels.fill(kInk);
    document.setPreview(shown);
    EXPECT_TRUE(recorder.last.display);
    EXPECT_EQ(document.displayState().layers[0].pixels.pixel(1, 1), kInk);
    EXPECT_EQ(pixel(document, 1, 1), kWhite);
    EXPECT_FALSE(document.canUndo());
    EXPECT_FALSE(document.isModified());
    document.clearPreview();
    EXPECT_TRUE(recorder.last.display);
    EXPECT_EQ(recorder.last.pixels, (Rect{0, 0, 300, 300}));
    EXPECT_EQ(&document.displayState(), &document.state());

    document.setPreview(shown);
    ASSERT_TRUE(document.beginPixelEdit(1, "x")) << "editing ends a preview";
    EXPECT_FALSE(document.hasPreview());
    document.removeObserver(&recorder);
}

TEST(Document, LockedDocumentRefusesEveryChange)
{
    Document document(DocumentState::create({30, 30}, kWhite));
    DocumentState next = document.snapshot();
    next.layers[0].pixels.fill(kInk);
    ASSERT_TRUE(document.apply(next, "Fill"));
    document.setLocked(true);
    EXPECT_FALSE(document.canUndo());
    EXPECT_FALSE(document.undo());
    EXPECT_FALSE(document.beginPixelEdit(1, "x"));
    EXPECT_FALSE(document.setPalette({}, "x"));
    EXPECT_FALSE(document.resizeCanvas({5, 5}, {}));
    document.setLocked(false);
    EXPECT_TRUE(document.undo());
}

TEST(Document, RapportViewIsNotHistoryButTheRepeatIs)
{
    Document document(DocumentState::create({30, 30}, kWhite));
    RapportSettings settings = document.state().rapport;
    settings.preview = true;
    ASSERT_TRUE(document.setRapport(settings));
    EXPECT_FALSE(document.canUndo());
    settings.shiftMode = RapportShift::HalfDrop;
    ASSERT_TRUE(document.setRapport(settings));
    EXPECT_TRUE(document.canUndo());
    settings.repeatsX = 7;
    ASSERT_TRUE(document.setRapport(settings));
    ASSERT_TRUE(document.undo());
    EXPECT_EQ(document.state().rapport.shiftMode, RapportShift::None);
    EXPECT_EQ(document.state().rapport.repeatsX, 7);
    EXPECT_TRUE(document.state().rapport.preview);
}

TEST(Groups, CombineWithTheLayerSettings)
{
    DocumentState state = DocumentState::create({20, 20}, kBlack);
    state.groups.push_back({1, "G", true, false, 0.5F});
    state.layers[0].group = 1;
    std::vector<Rgba8> out(400);
    compositeStraight(state, {0, 0, 20, 20}, out.data(), 20);
    EXPECT_NEAR(out[0].a, 128, 1);
    state.groups[0].visible = false;
    compositeStraight(state, {0, 0, 20, 20}, out.data(), 20);
    EXPECT_EQ(out[0], kTransparent);
    EXPECT_FALSE(Document(state).beginPixelEdit(1, "x"));
    state.groups[0].visible = true;
    state.groups[0].locked = true;
    EXPECT_FALSE(Document(state).beginPixelEdit(1, "x"));
}

TEST(Parameters, ValidationFillsDefaultsAndRejectsNonsense)
{
    const std::vector<ParamSpec> specs{ParamSpec::integer("count", "Colours", 16, 2, 256),
                                       ParamSpec::real("amount", "Amount", 0.5, 0, 1),
                                       ParamSpec::choice("mode", "Mode", "a", {{"a", "A"}, {"b", "B"}}),
                                       ParamSpec::colorList("list", "List", {kWhite})};
    const auto defaults = validate(specs, {});
    ASSERT_TRUE(defaults.ok());
    EXPECT_EQ(defaults.value().integer("count"), 16);
    EXPECT_EQ(defaults.value().colors("list"), std::vector<Rgba8>{kWhite});
    EXPECT_EQ(validate(specs, {{"count", 8.0}, {"amount", std::int64_t{1}}}).value().integer("count"), 8);
    EXPECT_FALSE(validate(specs, {{"count", std::int64_t{1}}}).ok());
    EXPECT_FALSE(validate(specs, {{"count", 8.5}}).ok());
    EXPECT_FALSE(validate(specs, {{"mode", std::string("c")}}).ok());
    EXPECT_FALSE(validate(specs, {{"other", true}}).ok());
    EXPECT_FALSE(validate(specs, {{"list", std::vector<std::string>{"red"}}}).ok());
}

TEST(Operations, LayerFilterRespectsSelectionAndMargin)
{
    DocumentState state = DocumentState::create({300, 300}, kWhite);
    state.selection = maskOf(state.size, {120, 120, 30, 20});
    EXPECT_EQ(selectionBounds(state), (Rect{120, 120, 30, 20}));
    const auto result = filterActiveLayer(state, 3, [](PixelImage& image) {
        EXPECT_EQ(image.size, (Size{36, 26}));
        std::fill(image.pixels.begin(), image.pixels.end(), kInk);
        return okStatus();
    });
    ASSERT_TRUE(result.ok());
    const TileGrid& pixels = result.value().layers[0].pixels;
    for (int y = 100; y < 160; ++y) {
        for (int x = 100; x < 170; ++x)
            ASSERT_EQ(pixels.pixel(x, y) == kInk, (Rect{120, 120, 30, 20}.contains(Point{x, y})));
    }
    state.layers[0].locked = true;
    EXPECT_FALSE(filterActiveLayer(state, 0, [](PixelImage&) { return okStatus(); }).ok());
}

TEST(Selection, DisappearsWhenItsPixelsAreCroppedAway)
{
    DocumentState state = DocumentState::create({100, 100}, kWhite);
    state.selection = maskOf(state.size, {80, 80, 10, 10});
    Document document(state);
    ASSERT_TRUE(document.resizeCanvas({50, 50}, {0, 0}));
    EXPECT_FALSE(document.state().selection) << "an invisible, empty selection would block drawing";
    ASSERT_TRUE(document.undo());
    ASSERT_TRUE(document.state().selection);
    EXPECT_TRUE(selectsAnything(*document.state().selection));
}

TEST(Document, CentredResizeOfAPlainDesignStaysSmallAndUndoable)
{
    Document document(DocumentState::create({8000, 8000}, kWhite), std::size_t{16} * 1024 * 1024);
    const auto edit = document.beginPixelEdit(1, "Dot");
    edit->fillSpan(4000, 4000, 4001, kInk);
    ASSERT_TRUE(edit->commit());
    ASSERT_TRUE(document.resizeCanvas({8192, 8192}, {96, 96}));
    const TileGrid& pixels = document.activeLayer()->pixels;
    EXPECT_LT(pixels.uniqueBytes(), std::size_t{20} * 1024 * 1024) << "edges and the dot only";
    EXPECT_EQ(pixels.pixel(4096, 4096), kInk);
    EXPECT_EQ(pixels.pixel(95, 95), kTransparent);
    EXPECT_EQ(pixels.pixel(96, 96), kWhite);
    EXPECT_EQ(pixels.pixel(8095, 8095), kWhite);
    EXPECT_EQ(pixels.pixel(8096, 8095), kTransparent);
}
