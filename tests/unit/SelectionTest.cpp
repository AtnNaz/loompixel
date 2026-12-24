// Masks, selection tools and operations on selected pixels.

#include "document/Document.h"
#include "operations/Operation.h"
#include "rendering/Compositor.h"
#include "selection/ColorSelection.h"
#include "selection/Content.h"
#include "selection/Mask.h"
#include "selection/Selection.h"
#include "tools/Tool.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstdint>
#include <functional>
#include <limits>
#include <memory>
#include <set>
#include <string>
#include <utility>
#include <vector>

using namespace loom;
using namespace loom::selection;

namespace {

constexpr Rgba8 kInk{200, 10, 20, 255};
constexpr Rgba8 kBlue{0, 40, 180, 255};
constexpr Size kCanvas{300, 280}; // three by three tiles, the last ones cut off

int coverage(const MaskPtr& mask, int x, int y) { return mask ? mask->pixel(x, y) : 0; }

/// Compares a mask with a function that gives the expected coverage.
void expectMask(const MaskPtr& mask, Size canvas, const std::function<int(int, int)>& expected)
{
    if (mask) {
        ASSERT_EQ(mask->size(), canvas);
    }
    for (int y = 0; y < canvas.height; ++y) {
        for (int x = 0; x < canvas.width; ++x)
            ASSERT_EQ(coverage(mask, x, y), expected(x, y)) << "at " << x << ", " << y;
    }
}

void expectRect(const MaskPtr& mask, Size canvas, const Rect& rect)
{
    expectMask(mask, canvas, [&](int x, int y) { return rect.contains(Point{x, y}) ? 255 : 0; });
}

/// A repeatable pattern of hard and soft pixels in blobs.
MaskPtr irregular(Size canvas, bool soft)
{
    auto mask = std::make_shared<MaskGrid>(canvas);
    std::uint32_t random = 12345;
    const auto next = [&](int limit) {
        random = random * 1664525u + 1013904223u;
        return static_cast<int>((random >> 8) % static_cast<std::uint32_t>(limit));
    };
    for (int i = 0; i < 14; ++i) {
        const Rect blob{next(canvas.width) - 20, next(canvas.height) - 20, 1 + next(60), 1 + next(50)};
        const auto value = static_cast<std::uint8_t>(soft ? 40 + next(216) : 255);
        for (int y = blob.top(); y < blob.bottom(); ++y)
            mask->fillSpan(y, blob.left(), blob.right(), value);
    }
    return mask;
}

int clampedPixel(const MaskPtr& mask, int x, int y, Outside outside)
{
    if (outside == Outside::ContinuesEdge) {
        x = std::clamp(x, 0, mask->size().width - 1);
        y = std::clamp(y, 0, mask->size().height - 1);
    }
    return coverage(mask, x, y);
}

bool inElement(int dx, int dy, int radius, Corners corners)
{
    return corners == Corners::Square || dx * dx + dy * dy <= radius * radius + radius;
}

OperationRegistry& operations()
{
    static OperationRegistry registry = [] {
        OperationRegistry r;
        registerSelectionOperations(r);
        return r;
    }();
    return registry;
}

DocumentState selected(DocumentState state, const Rect& rect)
{
    state.selection = rectangle(state.size, rect);
    return state;
}

PointerSample at(double x, double y, bool shift = false, bool alt = false, int clicks = 1)
{
    PointerSample sample;
    sample.position = {x, y};
    sample.shift = shift;
    sample.alt = alt;
    sample.clicks = clicks;
    return sample;
}

/// Drives a tool the way the canvas does.
class ToolRun {
public:
    ToolRun(Document& document, const std::string& tool, ParamSet options = {}) : m_document(document)
    {
        static const ToolRegistry registry = [] {
            ToolRegistry r;
            registerSelectionTools(r);
            return r;
        }();
        m_tool = registry.find(tool);
        m_options = validate(m_tool->options, options).value();
    }
    void press(const PointerSample& sample)
    {
        if (m_interaction) {
            m_interaction->pressed(sample);
            return;
        }
        ToolContext context{.document = m_document, .tip = {}};
        context.options = m_options;
        m_interaction = m_tool->begin(std::move(context), sample);
    }
    void move(const PointerSample& sample) { m_interaction->dragged(sample); }
    void hover(const PointerSample& sample) { m_interaction->hovered(sample); }
    void release(const PointerSample& sample)
    {
        if (m_interaction->released(sample))
            finish();
    }
    void drag(const PointerSample& from, const PointerSample& to)
    {
        press(from);
        move(to);
        release(to);
    }
    void click(const PointerSample& sample)
    {
        press(sample);
        release(sample);
    }
    void finish() { std::exchange(m_interaction, nullptr)->finish(); }
    void cancel() { std::exchange(m_interaction, nullptr)->cancel(); }
    ToolInteraction* interaction() { return m_interaction.get(); }

private:
    Document& m_document;
    const ToolDescriptor* m_tool = nullptr;
    ParamSet m_options;
    std::unique_ptr<ToolInteraction> m_interaction;
};

} // namespace

// ------------------------------------------------------------------- shapes

TEST(Mask, RectangleIsExactAndClipped)
{
    expectRect(rectangle(kCanvas, {120, 5, 140, 200}), kCanvas, {120, 5, 140, 200});
    expectRect(rectangle(kCanvas, {-50, 270, 100, 100}), kCanvas, {0, 270, 50, 10});
    expectRect(everything(kCanvas), kCanvas, Rect::fromSize(kCanvas));
    EXPECT_EQ(rectangle(kCanvas, {300, 0, 10, 10}), nullptr);
    EXPECT_EQ(rectangle(kCanvas, {5, 5, 0, 10}), nullptr);
}

TEST(Mask, SolidTilesAreSharedOnTheLargestCanvas)
{
    const Size largest{kMaxCanvasDimension, kMaxCanvasDimension};
    // uniqueBytes() charges every tile, also one of a mask, with kTileBytes.
    const auto tiles = [](const MaskPtr& mask) { return mask->uniqueBytes() / kTileBytes; };
    constexpr std::size_t kSides = 4 * 256;
    EXPECT_EQ(tiles(everything(largest)), 1u);
    // One solid tile, four sides of 256 tiles, but no more.
    const MaskPtr inside = rectangle(largest, {10, 10, largest.width - 20, largest.height - 20});
    EXPECT_LE(tiles(inside), 1 + kSides);
    EXPECT_LE(tiles(moved(inside, {3, 3})), 1 + kSides);
    EXPECT_LE(tiles(contracted(inside, 5, Corners::Round, Outside::Unselected)), 1 + kSides);
}

TEST(Mask, EllipseSelectsPixelsWhoseCentreIsInside)
{
    for (const Rect box : {Rect{100, 100, 1, 1}, Rect{100, 100, 2, 2}, Rect{30, 40, 151, 90}, Rect{-40, -70, 300, 333},
                           Rect{10, 10, 50, 1}, Rect{120, 0, 10, 10}}) {
        const std::int64_t w = box.width;
        const std::int64_t h = box.height;
        expectMask(ellipse(kCanvas, box, false), kCanvas, [&](int x, int y) {
            const std::int64_t dx = 2 * (x - box.x) + 1 - w;
            const std::int64_t dy = 2 * (y - box.y) + 1 - h;
            return dx * dx * h * h + dy * dy * w * w <= w * w * h * h ? 255 : 0;
        });
    }
}

TEST(Mask, SoftEllipseCoversTheRightArea)
{
    const Rect box{20, 30, 200, 160};
    const MaskPtr mask = ellipse(kCanvas, box, true);
    double sum = 0;
    int partial = 0;
    for (int y = 0; y < kCanvas.height; ++y) {
        for (int x = 0; x < kCanvas.width; ++x) {
            const int value = coverage(mask, x, y);
            sum += value / 255.0;
            partial += value > 0 && value < 255;
            ASSERT_EQ(value, coverage(mask, 2 * box.x + box.width - 1 - x, y)) << "symmetric";
        }
    }
    EXPECT_NEAR(sum, 3.14159265 * 100 * 80, 25);
    EXPECT_GT(partial, 300);
    EXPECT_EQ(coverage(mask, 120, 110), 255);
}

TEST(Mask, PolygonOnPixelCornersIsExact)
{
    const std::vector<PointF> box{{100, 20}, {260, 20}, {260, 200}, {100, 200}};
    expectRect(polygon(kCanvas, box, false), kCanvas, {100, 20, 160, 180});
    expectRect(polygon(kCanvas, box, true), kCanvas, {100, 20, 160, 180});
    // Half a pixel further, soft edges cover half.
    const std::vector<PointF> shifted{{100.5, 20}, {110.5, 20}, {110.5, 30}, {100.5, 30}};
    const MaskPtr soft = polygon(kCanvas, shifted, true);
    EXPECT_EQ(coverage(soft, 100, 25), 128);
    EXPECT_EQ(coverage(soft, 105, 25), 255);
    EXPECT_EQ(coverage(soft, 110, 25), 128);
    EXPECT_EQ(coverage(soft, 111, 25), 0);
}

TEST(Mask, NeighbouringPolygonsNeitherOverlapNorLeaveGaps)
{
    const PointF middle{131.3, 127.9};
    const std::vector<PointF> corners{{10, 10}, {290, 25}, {270, 260}, {15.5, 240.25}};
    std::vector<MaskPtr> parts;
    for (std::size_t i = 0; i < corners.size(); ++i)
        parts.push_back(polygon(kCanvas, {middle, corners[i], corners[(i + 1) % corners.size()]}, false));
    const MaskPtr whole = polygon(kCanvas, corners, false);
    expectMask(whole, kCanvas, [&](int x, int y) {
        int sum = 0;
        for (const MaskPtr& part : parts)
            sum += coverage(part, x, y);
        return sum; // 510 where two overlap
    });
}

TEST(Mask, PolygonHandlesDoubleTurnsAndNonsense)
{
    // Going around twice does not make a hole.
    const std::vector<PointF> twice{{10, 10}, {60, 10}, {60, 60}, {10, 60}, {10, 10}, {60, 10}, {60, 60}, {10, 60}};
    expectRect(polygon(kCanvas, twice, false), kCanvas, {10, 10, 50, 50});
    EXPECT_EQ(polygon(kCanvas, {{10, 10}, {60, 10}}, false), nullptr);
    EXPECT_EQ(polygon(kCanvas, {{10, 10}, {60, 10}, {90, 10}}, true), nullptr);
    const double nan = std::numeric_limits<double>::quiet_NaN();
    const double huge = 1e300;
    expectRect(polygon(kCanvas, {{-huge, -huge}, {nan, 5}, {huge, -huge}, {huge, huge}, {-huge, huge}}, false), kCanvas,
               Rect::fromSize(kCanvas));
}

// -------------------------------------------------------------- combinations

TEST(Mask, CombinesPixelByPixel)
{
    const MaskPtr a = irregular(kCanvas, true);
    const MaskPtr b = rectangle(kCanvas, {60, 60, 200, 150});
    const auto check = [&](MaskMode mode, const std::function<int(int, int)>& rule) {
        expectMask(combine(a, b, mode), kCanvas, [&](int x, int y) { return rule(coverage(a, x, y), coverage(b, x, y)); });
    };
    check(MaskMode::Replace, [](int, int q) { return q; });
    check(MaskMode::Add, [](int p, int q) { return std::max(p, q); });
    check(MaskMode::Subtract, [](int p, int q) { return std::min(p, 255 - q); });
    check(MaskMode::Intersect, [](int p, int q) { return std::min(p, q); });
}

TEST(Mask, NothingSelectedIsAnEmptySet)
{
    const MaskPtr a = rectangle(kCanvas, {0, 0, 10, 10});
    EXPECT_EQ(combine(nullptr, a, MaskMode::Add), a);
    EXPECT_EQ(combine(nullptr, a, MaskMode::Subtract), nullptr);
    EXPECT_EQ(combine(nullptr, a, MaskMode::Intersect), nullptr);
    EXPECT_EQ(combine(a, nullptr, MaskMode::Subtract), a);
    EXPECT_EQ(combine(a, a, MaskMode::Subtract), nullptr);
    EXPECT_EQ(inverted(kCanvas, everything(kCanvas)), nullptr);
    EXPECT_TRUE(sameMask(inverted(kCanvas, nullptr), everything(kCanvas)));
}

TEST(Mask, InverseAndMoveAreExact)
{
    const MaskPtr a = irregular(kCanvas, true);
    expectMask(inverted(kCanvas, a), kCanvas, [&](int x, int y) { return 255 - coverage(a, x, y); });
    for (const Point offset : {Point{7, -3}, Point{128, 0}, Point{-200, 131}})
        expectMask(moved(a, offset), kCanvas, [&](int x, int y) { return coverage(a, x - offset.x, y - offset.y); });
    EXPECT_EQ(moved(a, {300, 0}), nullptr);
    EXPECT_EQ(moved(a, {std::numeric_limits<int>::min(), 0}), nullptr);
    EXPECT_TRUE(sameMask(a, moved(a, {0, 0})));
    EXPECT_FALSE(sameMask(a, moved(a, {1, 0})));
}

// ------------------------------------------------------------------ effects

TEST(Mask, ExpandAndContractMatchTheDefinition)
{
    const Size canvas{170, 150};
    for (const bool soft : {false, true}) {
        const MaskPtr mask = irregular(canvas, soft);
        for (const int radius : {1, 2, 7}) {
            for (const Corners corners : {Corners::Round, Corners::Square}) {
                const auto extreme = [&](int x, int y, Outside outside, bool highest) {
                    int value = highest ? 0 : 255;
                    for (int dy = -radius; dy <= radius; ++dy) {
                        for (int dx = -radius; dx <= radius; ++dx) {
                            if (!inElement(dx, dy, radius, corners))
                                continue;
                            const int other = clampedPixel(mask, x + dx, y + dy, outside);
                            value = highest ? std::max(value, other) : std::min(value, other);
                        }
                    }
                    return value;
                };
                expectMask(expanded(mask, radius, corners), canvas,
                           [&](int x, int y) { return extreme(x, y, Outside::Unselected, true); });
                for (const Outside outside : {Outside::Unselected, Outside::ContinuesEdge}) {
                    expectMask(contracted(mask, radius, corners, outside), canvas,
                               [&](int x, int y) { return extreme(x, y, outside, false); });
                }
            }
        }
    }
}

TEST(Mask, BorderIsABandAlongTheEdge)
{
    const Rect box{100, 100, 60, 50};
    const MaskPtr mask = rectangle(kCanvas, box);
    expectMask(border(mask, 0, 3, Corners::Square, Outside::Unselected), kCanvas, [&](int x, int y) {
        return box.contains(Point{x, y}) && !Rect{103, 103, 54, 44}.contains(Point{x, y}) ? 255 : 0;
    });
    expectMask(border(mask, 2, 1, Corners::Square, Outside::Unselected), kCanvas, [&](int x, int y) {
        return Rect{98, 98, 64, 54}.contains(Point{x, y}) && !Rect{101, 101, 58, 48}.contains(Point{x, y}) ? 255 : 0;
    });
    // A frame around the whole canvas.
    const MaskPtr frame = border(everything(kCanvas), 0, 10, Corners::Round, Outside::Unselected);
    expectMask(frame, kCanvas, [&](int x, int y) {
        return Rect{10, 10, kCanvas.width - 20, kCanvas.height - 20}.contains(Point{x, y}) ? 0 : 255;
    });
    EXPECT_EQ(border(everything(kCanvas), 0, 10, Corners::Round, Outside::ContinuesEdge), nullptr);
}

TEST(Mask, FeatherFadesWithinItsRadius)
{
    for (const int radius : {1, 2, 5, 12}) {
        const MaskPtr soft = feathered(rectangle(kCanvas, {100, 0, 200, 280}), radius, Outside::ContinuesEdge);
        for (const int y : {0, 127, 279}) {
            EXPECT_EQ(coverage(soft, 100 - radius - 1, y), 0);
            EXPECT_GT(coverage(soft, 100 - (radius + 1) / 2, y), 0);
            EXPECT_LT(coverage(soft, 100 + (radius - 1) / 2, y), 255);
            EXPECT_EQ(coverage(soft, 100 + radius, y), 255);
            EXPECT_EQ(coverage(soft, 299, y), 255) << "the canvas edge is not an edge of the selection";
            for (int x = 1; x < 300; ++x)
                ASSERT_GE(coverage(soft, x, y), coverage(soft, x - 1, y));
            EXPECT_NEAR(coverage(soft, 99, y) + coverage(soft, 100, y), 255, 1);
        }
    }
    const MaskPtr all = feathered(everything(kCanvas), 8, Outside::Unselected);
    EXPECT_NEAR(coverage(all, 0, 100), 140, 10);
    EXPECT_EQ(coverage(all, 8, 100), 255);
    EXPECT_TRUE(sameMask(feathered(everything(kCanvas), 8, Outside::ContinuesEdge), everything(kCanvas)));
}

TEST(Mask, EffectsAcceptMasksWithOwnUniformTiles)
{
    // A grid filled elsewhere does not use the shared tile.
    auto foreign = std::make_shared<MaskGrid>(kCanvas);
    foreign->fill(255);
    EXPECT_TRUE(sameMask(contracted(foreign, 4, Corners::Square, Outside::Unselected),
                         rectangle(kCanvas, {4, 4, kCanvas.width - 8, kCanvas.height - 8})));
    foreign->fill(1);
    foreign->fillSpan(0, 0, 300, 0);
    EXPECT_FALSE(sameMask(foreign, nullptr));
    EXPECT_NE(expanded(foreign, 1, Corners::Round), nullptr);
}

TEST(Mask, EffectsStopWhenCancelled)
{
    OperationContext context;
    context.cancelled = [] { return true; };
    EXPECT_FALSE(operations()
                     .run("selection.expand", selected(DocumentState::create(kCanvas, kWhite), {5, 5, 9, 9}), {}, context)
                     .ok());
}

// ------------------------------------------------------------------ colours

TEST(ColorSelection, DifferenceIsTheLargestChannel)
{
    EXPECT_EQ(colorDifference({10, 20, 30, 255}, {12, 15, 30, 255}), 5);
    EXPECT_EQ(colorDifference({10, 20, 30, 255}, {10, 20, 30, 200}), 55);
    EXPECT_EQ(colorDifference({10, 20, 30, 0}, {99, 99, 99, 0}), 0) << "both are invisible";
    EXPECT_EQ(colorDifference({10, 20, 30, 0}, kInk), 255);
}

TEST(ColorSelection, ByColorHonoursToleranceAndLayers)
{
    DocumentState state = DocumentState::create(kCanvas, kWhite);
    TileGrid& pixels = state.layers[0].pixels;
    pixels.setPixel(5, 5, kInk);
    pixels.setPixel(299, 279, {203, 10, 20, 255});
    expectMask(byColor(state, {kInk, 2}), kCanvas, [](int x, int y) { return x == 5 && y == 5 ? 255 : 0; });
    expectMask(byColor(state, {kInk, 3}), kCanvas,
               [](int x, int y) { return (x == 5 && y == 5) || (x == 299 && y == 279) ? 255 : 0; });
    EXPECT_EQ(byColor(state, {kBlue, 0}), nullptr);

    Layer empty = state.layers[0];
    empty.id = 2;
    empty.pixels = TileGrid(kCanvas);
    state.layers.push_back(empty);
    state.activeLayer = 2;
    EXPECT_EQ(byColor(state, {kInk, 0}), nullptr);
    EXPECT_TRUE(sameMask(byColor(state, {kTransparent, 0}), everything(kCanvas)));
    EXPECT_EQ(coverage(byColor(state, {kInk, 0, true}), 5, 5), 255);
}

TEST(ColorSelection, ConnectedMatchesABreadthFirstSearch)
{
    DocumentState state = DocumentState::create(kCanvas, kWhite);
    // A dense random maze, so that the region winds through many tiles.
    std::uint32_t random = 99;
    for (int y = 0; y < kCanvas.height; ++y) {
        for (int x = 0; x < kCanvas.width; ++x) {
            random = random * 1664525u + 1013904223u;
            if ((random >> 16) % 100 < 38)
                state.layers[0].pixels.setPixel(x, y, kInk);
        }
    }
    const Point seed{150, 140};
    state.layers[0].pixels.setPixel(seed.x, seed.y, kWhite);
    for (const bool diagonal : {false, true}) {
        std::set<std::pair<int, int>> reached{{seed.x, seed.y}};
        std::vector<Point> open{seed};
        while (!open.empty()) {
            const Point p = open.back();
            open.pop_back();
            for (int dy = -1; dy <= 1; ++dy) {
                for (int dx = -1; dx <= 1; ++dx) {
                    const Point q{p.x + dx, p.y + dy};
                    if ((dx != 0 && dy != 0 && !diagonal) || !Rect::fromSize(kCanvas).contains(q)
                        || state.layers[0].pixels.pixel(q.x, q.y) != kWhite)
                        continue;
                    if (reached.insert({q.x, q.y}).second)
                        open.push_back(q);
                }
            }
        }
        ASSERT_GT(reached.size(), 5000u);
        expectMask(connectedByColor(state, {kWhite, 0}, seed, diagonal), kCanvas,
                   [&](int x, int y) { return reached.contains({x, y}) ? 255 : 0; });
    }
}

TEST(ColorSelection, ConnectedStopsAtLinesAndFollowsDiagonals)
{
    DocumentState state = DocumentState::create({600, 600}, kWhite);
    for (int i = 0; i < 600; ++i)
        state.layers[0].pixels.setPixel(i, i, kInk);
    const MaskPtr upper = connectedByColor(state, {kWhite, 0}, {599, 0}, false);
    expectMask(upper, state.size, [](int x, int y) { return x > y ? 255 : 0; });
    EXPECT_EQ(coverage(connectedByColor(state, {kWhite, 0}, {599, 0}, true), 0, 599), 255);
    const MaskPtr line = connectedByColor(state, {kInk, 0}, {128, 128}, true);
    expectMask(line, state.size, [](int x, int y) { return x == y ? 255 : 0; });
    EXPECT_EQ(connectedByColor(state, {kInk, 0}, {5, 0}, true), nullptr);
}

TEST(ColorSelection, GrowsToTheContentItTouches)
{
    DocumentState state = DocumentState::create(kCanvas, kTransparent);
    TileGrid& pixels = state.layers[0].pixels;
    for (int i = 0; i < 40; ++i)
        pixels.setPixel(110 + i, 110 + i, kInk); // connected diagonally only
    pixels.setPixel(20, 20, kBlue);
    expectMask(grownToContent(state), kCanvas, [](int x, int y) {
        return (x == y && x >= 110 && x < 150) || (x == 20 && y == 20) ? 255 : 0;
    });
    state.selection = rectangle(kCanvas, {105, 110, 10, 1});
    expectMask(grownToContent(state), kCanvas, [](int x, int y) {
        return (x == y && x >= 110 && x < 150) || Rect{105, 110, 10, 1}.contains(Point{x, y}) ? 255 : 0;
    });
}

// ------------------------------------------------------------------ content

TEST(SelectedContent, CopyAndPasteAtTheOriginalPosition)
{
    DocumentState state = DocumentState::create(kCanvas, kWhite);
    state.layers[0].pixels.setPixel(121, 126, kInk);
    state = selected(state, {120, 125, 30, 10});
    const Result<Clip> clip = copySelected(state, false);
    ASSERT_TRUE(clip.ok());
    EXPECT_EQ(clip.value().area, (Rect{120, 125, 30, 10}));

    Result<DocumentState> pasted = pasteAsLayer(state, clip.value(), "Pasted");
    ASSERT_TRUE(pasted.ok());
    const DocumentState& next = pasted.value();
    ASSERT_TRUE(isValidState(next));
    ASSERT_EQ(next.layers.size(), 2u);
    EXPECT_EQ(next.layers[1].name, "Pasted");
    EXPECT_EQ(next.activeLayer, next.layers[1].id);
    EXPECT_EQ(next.selection, nullptr);
    for (int y = 0; y < kCanvas.height; ++y) {
        for (int x = 0; x < kCanvas.width; ++x) {
            const Rgba8 expected = !Rect{120, 125, 30, 10}.contains(Point{x, y}) ? kTransparent
                : x == 121 && y == 126                                          ? kInk
                                                                                : kWhite;
            ASSERT_EQ(next.layers[1].pixels.pixel(x, y), expected);
        }
    }

    // The place does not exist on a smaller canvas: centred.
    const DocumentState small = pasteAsLayer(DocumentState::create({40, 20}, kBlack), clip.value(), "P").value();
    EXPECT_EQ(small.layers[1].pixels.pixel(6, 6), kInk);
    EXPECT_EQ(small.layers[1].pixels.pixel(4, 6), kTransparent);
    EXPECT_EQ(small.layers[1].pixels.pixel(34, 14), kWhite);
    // Larger than the canvas: centred and cut off.
    const DocumentState tiny = pasteAsLayer(DocumentState::create({10, 4}, kBlack), clip.value(), "P").value();
    EXPECT_EQ(tiny.layers[1].pixels.pixel(0, 0), kWhite);
    EXPECT_FALSE(pasteAsLayer(state, Clip{}, "P").ok());
}

TEST(SelectedContent, UnspecifiedPixelsBeyondTheCanvasStayHidden)
{
    // The edge tile of the solid background goes on beyond 300 x 280.
    const Clip clip = copySelected(DocumentState::create(kCanvas, kWhite), false).value();
    EXPECT_EQ(clip.area, Rect::fromSize(kCanvas));
    const DocumentState large = pasteAsLayer(DocumentState::create({500, 500}, kTransparent), clip, "P").value();
    EXPECT_EQ(large.layers[1].pixels.pixel(299, 279), kWhite);
    EXPECT_EQ(large.layers[1].pixels.pixel(300, 100), kTransparent);
    EXPECT_EQ(large.layers[1].pixels.pixel(100, 280), kTransparent);
}

TEST(SelectedContent, MergedCopyAndSoftEdges)
{
    DocumentState state = DocumentState::create(kCanvas, kWhite);
    Layer top;
    top.id = 7;
    top.name = "Top";
    top.pixels = TileGrid(kCanvas);
    top.pixels.setPixel(50, 50, kInk);
    state.layers.push_back(top);
    state.activeLayer = 7;
    state = selected(state, {49, 50, 2, 1});
    const Clip merged = copySelected(state, true).value();
    EXPECT_EQ(merged.pixels.pixel(50, 50), kInk);
    EXPECT_EQ(merged.pixels.pixel(49, 50), kWhite);
    EXPECT_EQ(copySelected(state, false).value().pixels.pixel(49, 50), kTransparent);

    auto half = std::make_shared<MaskGrid>(kCanvas);
    half->setPixel(50, 50, 128);
    state.selection = half;
    EXPECT_EQ(copySelected(state, false).value().pixels.pixel(50, 50), (Rgba8{200, 10, 20, 128}));
    EXPECT_FALSE(copySelected(selected(state, {0, 0, 9, 9}), false).ok()) << "only transparent pixels";
}

TEST(SelectedContent, FillKeepsUnselectedPixelsAndSharesTiles)
{
    const DocumentState state = selected(DocumentState::create({1280, 1280}, kWhite), {100, 100, 900, 900});
    const DocumentState filled = fillSelected(state, kInk).value();
    const TileGrid& before = state.layers[0].pixels;
    const TileGrid& after = filled.layers[0].pixels;
    for (int y = 0; y < 1280; y += 7) {
        for (int x = 0; x < 1280; ++x)
            ASSERT_EQ(after.pixel(x, y), (Rect{100, 100, 900, 900}.contains(Point{x, y}) ? kInk : kWhite));
    }
    EXPECT_EQ(after.tileData({9, 9}), before.tileData({9, 9}));
    EXPECT_EQ(after.tileData({3, 3}), after.tileData({4, 5}));
    // Filling again changes nothing, so there is nothing to undo.
    Document document(filled);
    EXPECT_FALSE(document.apply(fillSelected(filled, kInk).value(), "Again"));

    const DocumentState cleared = fillSelected(state, {9, 9, 9, 0}).value();
    EXPECT_EQ(cleared.layers[0].pixels.tileData({3, 3}), nullptr);
    EXPECT_EQ(cleared.layers[0].pixels.pixel(100, 100), kTransparent);
    EXPECT_EQ(cleared.layers[0].pixels.pixel(99, 100), kWhite);
}

TEST(SelectedContent, CropMovesEveryLayerAndTheSelection)
{
    DocumentState state = DocumentState::create(kCanvas, kWhite);
    Layer hidden = state.layers[0];
    hidden.id = 2;
    hidden.visible = false;
    hidden.pixels.setPixel(150, 140, kInk);
    state.layers.push_back(hidden);
    const DocumentState cropped = cropToSelection(selected(state, {140, 130, 51, 33})).value();
    ASSERT_TRUE(isValidState(cropped));
    EXPECT_EQ(cropped.size, (Size{51, 33}));
    EXPECT_EQ(cropped.layers[1].pixels.pixel(10, 10), kInk);
    EXPECT_EQ(cropped.selection, nullptr) << "everything is left, so nothing needs to be selected";

    state.selection = ellipse(kCanvas, {140, 130, 51, 33}, false);
    const DocumentState oval = cropToSelection(state).value();
    EXPECT_EQ(oval.size, (Size{51, 33}));
    EXPECT_TRUE(sameMask(oval.selection, ellipse({51, 33}, {0, 0, 51, 33}, false)));
    state.selection = nullptr;
    EXPECT_FALSE(cropToSelection(state).ok());
}

TEST(SelectedContent, PlainTilesStaySharedWhenPixelsMove)
{
    const DocumentState state = selected(DocumentState::create({8192, 8192}, kWhite), {5, 5, 8000, 8000});
    const DocumentState cropped = cropToSelection(state).value();
    EXPECT_LE(cropped.layers[0].pixels.uniqueBytes(), kTileBytes * 200);
}

TEST(SelectedContent, NewLayersAvoidHiddenGroups)
{
    DocumentState state = DocumentState::create(kCanvas, kWhite);
    state.groups.push_back({1, "G"});
    state.layers[0].group = 1;
    Layer second = state.layers[0];
    second.id = 2;
    state.layers.push_back(second);
    const DocumentState inside = duplicateSelected(selected(state, {1, 1, 5, 5})).value();
    ASSERT_TRUE(isValidState(inside));
    EXPECT_EQ(inside.layers[1].group, 1u);
    EXPECT_EQ(inside.layers[1].name, state.layers[0].name + " copy");
    state.groups[0].locked = true;
    const DocumentState above = duplicateSelected(selected(state, {1, 1, 5, 5})).value();
    ASSERT_TRUE(isValidState(above));
    EXPECT_EQ(above.layers[2].group, 0u);
    EXPECT_EQ(above.activeLayer, above.layers[2].id);
}

// --------------------------------------------------------------- operations

TEST(SelectionOperations, WorkThroughTheRegistry)
{
    const DocumentState blank = DocumentState::create(kCanvas, kWhite);
    const auto run = [](const char* id, const DocumentState& state, const ParamSet& values = {}) {
        return operations().run(id, state, values);
    };
    const DocumentState all = run("selection.all", blank).value();
    EXPECT_TRUE(sameMask(all.selection, everything(kCanvas)));
    EXPECT_EQ(run("selection.all", all).value().selection, all.selection) << "no undo step without effect";
    EXPECT_EQ(run("selection.none", all).value().selection, nullptr);
    EXPECT_TRUE(run("selection.none", blank).ok()) << "a macro may deselect at any time";
    EXPECT_FALSE(run("selection.inverse", all).ok());
    EXPECT_FALSE(run("selection.inverse", blank).ok());
    EXPECT_FALSE(run("selection.expand", blank).ok());
    EXPECT_FALSE(run("selection.clear", blank).ok());
    EXPECT_FALSE(run("selection.crop", blank).ok());

    const DocumentState box = selected(blank, {100, 100, 20, 20});
    expectRect(run("selection.expand", box, {{"radius", std::int64_t{5}}, {"corners", std::string("square")}}).value().selection,
               kCanvas, {95, 95, 30, 30});
    EXPECT_FALSE(run("selection.contract", box, {{"radius", std::int64_t{10}}}).ok())
        << "an empty result must not free the whole canvas";
    EXPECT_FALSE(run("selection.expand", box, {{"radius", std::int64_t{0}}}).ok());

    DocumentState dotted = box;
    dotted.layers[0].pixels.setPixel(5, 5, kInk);
    ParamSet values{{"mode", std::string("add")}};
    values.setColor("color", kInk);
    const MaskPtr added = run("selection.byColor", dotted, values).value().selection;
    EXPECT_EQ(coverage(added, 5, 5), 255);
    EXPECT_EQ(coverage(added, 110, 110), 255);
    EXPECT_EQ(coverage(added, 50, 50), 0);
    values.setColor("color", kBlue);
    EXPECT_FALSE(run("selection.byColor", dotted, values).ok());

    DocumentState locked = box;
    locked.layers[0].locked = true;
    EXPECT_FALSE(run("selection.clear", locked).ok());
    EXPECT_FALSE(run("selection.fill", locked).ok());
}

// -------------------------------------------------------------------- tools

TEST(SelectionTools, RectangleIncludesBothPixelsAndIsOneStep)
{
    Document document(DocumentState::create(kCanvas, kWhite));
    ToolRun tool(document, "select-rectangle");
    tool.drag(at(130.5, 60.5), at(100.5, 40.5));
    expectRect(document.state().selection, kCanvas, {100, 40, 31, 21});
    EXPECT_EQ(document.undoName(), "Rectangle Selection");
    ASSERT_TRUE(document.undo());
    EXPECT_EQ(document.state().selection, nullptr);
    EXPECT_FALSE(document.canUndo());
    ASSERT_TRUE(document.redo());
    expectRect(document.state().selection, kCanvas, {100, 40, 31, 21});
}

TEST(SelectionTools, KeysAtTheStartChooseTheMode)
{
    Document document(DocumentState::create(kCanvas, kWhite));
    ToolRun tool(document, "select-rectangle");
    tool.drag(at(10, 10), at(29, 29));
    tool.drag(at(20, 20, true), at(49, 39, true));
    expectMask(document.state().selection, kCanvas, [](int x, int y) {
        return Rect{10, 10, 20, 20}.contains(Point{x, y}) || Rect{20, 20, 30, 20}.contains(Point{x, y}) ? 255 : 0;
    });
    tool.drag(at(0, 0, false, true), at(299, 19, false, true));
    EXPECT_EQ(coverage(document.state().selection, 15, 19), 0);
    EXPECT_EQ(coverage(document.state().selection, 15, 20), 255);
    tool.drag(at(40, 30, true, true), at(200, 200, true, true));
    expectRect(document.state().selection, kCanvas, {40, 30, 10, 10});

    ToolRun subtract(document, "select-rectangle", {{"mode", std::string("subtract")}});
    subtract.drag(at(45, 0), at(299, 279));
    expectRect(document.state().selection, kCanvas, {40, 30, 5, 10});
}

TEST(SelectionTools, ShiftPressedLaterMakesASquare)
{
    Document document(DocumentState::create(kCanvas, kWhite));
    ToolRun tool(document, "select-rectangle");
    tool.press(at(100, 100));
    tool.move(at(90, 105));
    tool.move(at(80, 105, true));
    tool.release(at(80, 105, true));
    expectRect(document.state().selection, kCanvas, {80, 100, 21, 21});

    // Held from the start, Shift only means "add" until it is let go once.
    tool.press(at(200, 200, true));
    tool.move(at(220, 205, true));
    EXPECT_EQ(tool.interaction()->overlay().paths[0].points[2], (PointF{221, 206}));
    tool.move(at(220, 205));
    tool.move(at(220, 205, true));
    EXPECT_EQ(tool.interaction()->overlay().paths[0].points[2], (PointF{221, 221}));
    tool.cancel();
}

TEST(SelectionTools, AClickDeselectsButAShakyHandDoesNotSelect)
{
    Document document(selected(DocumentState::create(kCanvas, kWhite), {10, 10, 50, 50}));
    ToolRun tool(document, "select-rectangle");
    tool.click(at(200, 200, true));
    EXPECT_NE(document.state().selection, nullptr) << "adding nothing";
    tool.click(at(200, 200, true, true));
    EXPECT_NE(document.state().selection, nullptr);
    tool.drag(at(200, 200), at(201.5, 201.5));
    EXPECT_EQ(document.state().selection, nullptr);
    tool.click(at(200, 200));
    ASSERT_TRUE(document.undo());
    EXPECT_FALSE(document.canUndo()) << "clicking on nothing is not a step";
    tool.click(at(20, 20)); // also inside the selection
    EXPECT_EQ(document.state().selection, nullptr);
}

TEST(SelectionTools, DraggingInsideMovesTheOutline)
{
    Document document(selected(DocumentState::create(kCanvas, kWhite), {10, 10, 50, 50}));
    for (const char* id : {"select-rectangle", "select-ellipse", "select-lasso", "select-polygon", "select-wand"}) {
        ToolRun tool(document, id);
        tool.press(at(30, 30));
        tool.move(at(130, 40));
        EXPECT_TRUE(document.hasPreview());
        EXPECT_EQ(coverage(document.displayState().selection, 110, 20), 255);
        EXPECT_TRUE(tool.interaction()->overlay().isEmpty());
        tool.release(at(131, 41));
        EXPECT_EQ(tool.interaction(), nullptr) << id;
        EXPECT_FALSE(document.hasPreview());
        expectRect(document.state().selection, kCanvas, {111, 21, 50, 50});
        EXPECT_EQ(document.undoName(), "Move Selection");
        ASSERT_TRUE(document.undo());

        tool.press(at(30, 30));
        tool.move(at(130, 40));
        tool.cancel();
        EXPECT_FALSE(document.hasPreview());
        EXPECT_FALSE(document.canUndo());
    }
    EXPECT_EQ(document.activeLayer()->pixels.pixel(111, 21), kWhite);
}

TEST(SelectionTools, EllipseIsHardUnlessAskedOtherwise)
{
    Document document(DocumentState::create(kCanvas, kWhite));
    ToolRun(document, "select-ellipse").drag(at(50, 50), at(149, 99));
    EXPECT_TRUE(sameMask(document.state().selection, ellipse(kCanvas, {50, 50, 100, 50}, false)));
    ToolRun(document, "select-ellipse", {{"antialias", true}, {"mode", std::string("intersect")}})
        .drag(at(50, 50), at(149, 99));
    const auto isSoft = [&] {
        for (int x = 0; x < kCanvas.width; ++x) {
            if (const int c = coverage(document.state().selection, x, 50); c != 0 && c != 255)
                return true;
        }
        return false;
    };
    EXPECT_TRUE(isSoft());
}

TEST(SelectionTools, LassoClosesTheLine)
{
    Document document(DocumentState::create(kCanvas, kWhite));
    ToolRun tool(document, "select-lasso");
    tool.press(at(10, 10));
    tool.move(at(110, 10));
    tool.move(at(110, 60));
    EXPECT_EQ(tool.interaction()->overlay().paths.size(), 2u);
    tool.release(at(10, 60));
    expectRect(document.state().selection, kCanvas, {10, 10, 100, 50});
}

TEST(SelectionTools, PolygonTakesClicks)
{
    Document document(DocumentState::create(kCanvas, kWhite));
    ToolRun tool(document, "select-polygon");
    tool.click(at(10, 10));
    tool.click(at(110, 10));
    tool.click(at(200, 200)); // a mistake
    EXPECT_TRUE(tool.interaction()->removeLast());
    tool.hover(at(100, 55));
    EXPECT_EQ(tool.interaction()->overlay().handles.size(), 2u);
    tool.click(at(110, 60));
    tool.click(at(10, 60));
    EXPECT_EQ(document.state().selection, nullptr);
    tool.click(at(10, 60, false, false, 2)); // the second half of a double click
    EXPECT_EQ(tool.interaction(), nullptr);
    expectRect(document.state().selection, kCanvas, {10, 10, 100, 50});

    // Closed at the first corner; Alt at the first click subtracts.
    tool.click(at(60, 0, false, true));
    tool.click(at(299, 0));
    tool.click(at(299, 279));
    tool.click(at(60, 279));
    tool.click(at(62, 1));
    EXPECT_EQ(tool.interaction(), nullptr);
    expectRect(document.state().selection, kCanvas, {10, 10, 50, 50});
}

TEST(SelectionTools, PolygonEndsCleanlyWithTooFewCorners)
{
    Document document(selected(DocumentState::create(kCanvas, kWhite), {200, 200, 9, 9}));
    ToolRun tool(document, "select-polygon");
    tool.click(at(10, 10));
    tool.click(at(10, 10, false, false, 2));
    ASSERT_NE(tool.interaction(), nullptr) << "one corner cannot be closed";
    EXPECT_EQ(tool.interaction()->overlay().handles.size(), 1u);
    tool.click(at(50, 10));
    tool.finish();
    expectRect(document.state().selection, kCanvas, {200, 200, 9, 9});
    EXPECT_FALSE(document.canUndo());
    tool.click(at(10, 10));
    EXPECT_FALSE(tool.interaction()->removeLast());
    tool.cancel();

    // A click inside the selection without moving sets a corner.
    tool.click(at(204, 204));
    ASSERT_NE(tool.interaction(), nullptr);
    EXPECT_EQ(tool.interaction()->overlay().handles, (std::vector<PointF>{{204, 204}}));
    tool.cancel();
}

TEST(SelectionTools, ShiftKeepsPolygonLinesStraight)
{
    Document document(DocumentState::create(kCanvas, kWhite));
    ToolRun tool(document, "select-polygon");
    tool.click(at(10, 10));
    tool.click(at(100, 14, true));
    tool.click(at(130, 45, true));
    const std::vector<PointF> corners = tool.interaction()->overlay().handles;
    ASSERT_EQ(corners.size(), 3u);
    EXPECT_EQ(corners[1], (PointF{100, 10}));
    EXPECT_EQ(corners[2], (PointF{135, 45}));
    tool.cancel();
}

TEST(SelectionTools, WandHonoursItsOptions)
{
    DocumentState state = DocumentState::create(kCanvas, kWhite);
    for (int y = 0; y < 50; ++y) {
        state.layers[0].pixels.fillSpan(y, 0, 50, kInk);
        state.layers[0].pixels.fillSpan(y + 200, 200, 250, {205, 10, 20, 255});
    }
    Document document(state);
    ToolRun(document, "select-wand").click(at(5, 5));
    expectRect(document.state().selection, kCanvas, {0, 0, 50, 50});
    ToolRun(document, "select-wand", {{"contiguous", false}}).click(at(5, 5));
    expectRect(document.state().selection, kCanvas, {0, 0, 50, 50});
    ToolRun(document, "select-wand", {{"contiguous", false}, {"tolerance", std::int64_t{5}}}).click(at(5, 5));
    expectMask(document.state().selection, kCanvas, [](int x, int y) {
        return Rect{0, 0, 50, 50}.contains(Point{x, y}) || Rect{200, 200, 50, 50}.contains(Point{x, y}) ? 255 : 0;
    });
    ToolRun(document, "select-wand").click(at(210, 210, false, true));
    expectRect(document.state().selection, kCanvas, {0, 0, 50, 50});
    ToolRun(document, "select-wand").click(at(-5, 5));
    EXPECT_EQ(document.state().selection, nullptr);
}

TEST(SelectionTools, WandInTheRepeatPreviewUsesTheShownPixel)
{
    DocumentState state = DocumentState::create(kCanvas, kWhite);
    state.layers[0].pixels.setPixel(5, 5, kInk);
    state.rapport.preview = true;
    Document document(state);
    ToolRun(document, "select-wand").click(at(305.5, 5.5));
    expectRect(document.state().selection, kCanvas, {5, 5, 1, 1});
}
