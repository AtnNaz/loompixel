#include "tools/Tool.h"

#include <gtest/gtest.h>

using namespace loom;

namespace {

constexpr Rgba8 kInk{200, 10, 20, 255};

ToolContext contextFor(Document& document, BrushTip tip = {})
{
    ToolContext context{.document = document, .color = kInk, .tip = tip};
    return context;
}

PointerSample at(int x, int y) { return {.position = {x + 0.5, y + 0.5}}; }

std::unique_ptr<ToolInteraction> begin(const char* tool, const ToolContext& context, int x, int y)
{
    ToolRegistry registry;
    registerBasicTools(registry);
    return registry.find(tool)->begin(context, at(x, y));
}

int inkedPixels(const Document& document)
{
    int count = 0;
    for (int y = 0; y < document.size().height; ++y) {
        for (int x = 0; x < document.size().width; ++x)
            count += document.activeLayer()->pixels.pixel(x, y) == kInk;
    }
    return count;
}

int area(const BrushStamp& stamp)
{
    int pixels = 0;
    for (const auto& run : stamp.runs())
        pixels += run.x1 - run.x0;
    return pixels;
}

} // namespace

TEST(BrushStamp, SquareCoversItsSize)
{
    for (const int size : {1, 2, 3, 8, 17})
        EXPECT_EQ(area(BrushStamp({size, BrushShape::Square})), size * size);
}

TEST(BrushStamp, RoundIsSymmetricAndCloseToACircle)
{
    EXPECT_EQ(area(BrushStamp({1, BrushShape::Round})), 1);
    EXPECT_EQ(area(BrushStamp({2, BrushShape::Round})), 4);
    EXPECT_EQ(area(BrushStamp({3, BrushShape::Round})), 5);
    for (const int size : {4, 5, 9, 32, 101, kMaxBrushSize}) {
        const BrushStamp stamp({size, BrushShape::Round});
        ASSERT_EQ(static_cast<int>(stamp.runs().size()), size);
        for (int i = 0; i < size; ++i) {
            const auto& top = stamp.runs()[static_cast<std::size_t>(i)];
            const auto& bottom = stamp.runs()[static_cast<std::size_t>(size - 1 - i)];
            EXPECT_EQ(top.x0, bottom.x0);
            EXPECT_EQ(top.x1, bottom.x1);
            EXPECT_EQ(top.x0 - stamp.bounds().left(), stamp.bounds().right() - top.x1);
        }
        const double circle = 3.14159265 * size * size / 4.0;
        EXPECT_NEAR(area(stamp), circle, circle * 0.12 + 2) << size;
    }
}

TEST(Pencil, ClickPaintsOnePixel)
{
    Document document(DocumentState::create({50, 50}, kWhite));
    begin("pencil", contextFor(document), 10, 12)->finish();
    EXPECT_EQ(inkedPixels(document), 1);
    EXPECT_EQ(document.activeLayer()->pixels.pixel(10, 12), kInk);
}

TEST(Pencil, FastMovementLeavesNoGaps)
{
    Document document(DocumentState::create({300, 300}, kWhite));
    const auto stroke = begin("pencil", contextFor(document), 5, 7);
    stroke->dragged(at(250, 90));
    stroke->dragged(at(3, 280));
    stroke->finish();
    // A one-pixel Bresenham line has max(|dx|, |dy|) + 1 pixels; the corner is
    // shared, and the two lines meet nowhere else.
    EXPECT_EQ(inkedPixels(document), (245 + 1) + (247 + 1) - 1);
    EXPECT_EQ(document.activeLayer()->pixels.pixel(250, 90), kInk);
    EXPECT_EQ(document.activeLayer()->pixels.pixel(3, 280), kInk);
}

TEST(Pencil, StrokeIsOneUndoStep)
{
    Document document(DocumentState::create({300, 300}, kWhite));
    const auto stroke = begin("pencil", contextFor(document, {9, BrushShape::Round}), 5, 5);
    for (int i = 0; i < 50; ++i)
        stroke->dragged(at(5 + i * 5, 5 + (i * 37) % 200));
    stroke->finish();
    EXPECT_GT(inkedPixels(document), 1000);
    ASSERT_TRUE(document.undo());
    EXPECT_EQ(inkedPixels(document), 0);
    EXPECT_FALSE(document.canUndo());
}

TEST(Pencil, StrokeMayLeaveAndReenterTheCanvas)
{
    Document document(DocumentState::create({50, 50}, kWhite));
    const auto stroke = begin("pencil", contextFor(document), -20, 25);
    stroke->dragged(at(80, 25));
    stroke->finish();
    EXPECT_EQ(inkedPixels(document), 50);
}

TEST(Pencil, CancelRestoresTheDesign)
{
    Document document(DocumentState::create({50, 50}, kWhite));
    const auto stroke = begin("pencil", contextFor(document), 5, 5);
    stroke->dragged(at(40, 40));
    stroke->cancel();
    EXPECT_EQ(inkedPixels(document), 0);
    EXPECT_FALSE(document.canUndo());
}

TEST(Eraser, MakesPixelsTransparent)
{
    Document document(DocumentState::create({50, 50}, kWhite));
    begin("eraser", contextFor(document, {3, BrushShape::Square}), 10, 10)->finish();
    EXPECT_EQ(document.activeLayer()->pixels.pixel(9, 9), kTransparent);
    EXPECT_EQ(document.activeLayer()->pixels.pixel(11, 11), kTransparent);
    EXPECT_EQ(document.activeLayer()->pixels.pixel(12, 11), kWhite);
}

TEST(Tools, ReportWhyALayerCannotBeEdited)
{
    DocumentState state = DocumentState::create({50, 50}, kWhite);
    state.layers[0].locked = true;
    Document document(state);
    std::optional<ToolRefusal> refusal;
    ToolContext context = contextFor(document);
    context.refused = [&](ToolRefusal reason) { refusal = reason; };
    EXPECT_FALSE(begin("pencil", context, 1, 1));
    EXPECT_EQ(refusal, ToolRefusal::LayerLocked);
}

TEST(ColorPicker, TakesTheTopmostVisibleColor)
{
    DocumentState state = DocumentState::create({50, 50}, kWhite);
    Layer upper = state.layers[0];
    upper.id = 2;
    upper.pixels = TileGrid({50, 50});
    upper.pixels.setPixel(3, 3, kInk);
    state.layers.push_back(upper);
    EXPECT_EQ(pickColor(state, {3, 3}), kInk);
    EXPECT_EQ(pickColor(state, {4, 3}), kWhite);
    EXPECT_FALSE(pickColor(state, {50, 3}));
    state.layers[1].visible = false;
    EXPECT_EQ(pickColor(state, {3, 3}), kWhite);
}
