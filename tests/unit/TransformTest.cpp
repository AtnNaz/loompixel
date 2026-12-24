#include "document/Document.h"
#include "operations/Operation.h"
#include "tools/Tool.h"
#include "transforms/GridTransforms.h"
#include "transforms/Matrix.h"
#include "transforms/Placement.h"
#include "transforms/TransformBox.h"
#include "transforms/TransformOperations.h"
#include "transforms/TransformTools.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <random>
#include <string>
#include <vector>

using namespace loom;

namespace {

constexpr Rgba8 kInk{200, 10, 20, 255};
constexpr Rgba8 kBlue{0, 40, 220, 255};

/// A different opaque colour for every pixel of a small image.
Rgba8 numbered(int x, int y)
{
    return {static_cast<std::uint8_t>(x), static_cast<std::uint8_t>(y), static_cast<std::uint8_t>((x >> 8) * 16 + (y >> 8)), 255};
}

TileGrid numberedGrid(Size size)
{
    TileGrid grid(size);
    for (int y = 0; y < size.height; ++y) {
        for (int x = 0; x < size.width; ++x)
            grid.setPixel(x, y, numbered(x, y));
    }
    return grid;
}

DocumentState numberedDesign(Size size)
{
    DocumentState state = DocumentState::create(size, kTransparent);
    state.layers[0].pixels = numberedGrid(size);
    return state;
}

std::shared_ptr<const MaskGrid> maskOf(Size size, const Rect& rect, std::uint8_t coverage = 255)
{
    auto mask = std::make_shared<MaskGrid>(size);
    for (int y = rect.top(); y < rect.bottom(); ++y)
        mask->fillSpan(y, rect.left(), rect.right(), coverage);
    return mask;
}

void drawRect(TileGrid& grid, const Rect& rect, Rgba8 color)
{
    for (int y = rect.top(); y < rect.bottom(); ++y)
        grid.fillSpan(y, rect.left(), rect.right(), color);
}

template <typename Pixel>
void expectSame(const BasicTileGrid<Pixel>& a, const BasicTileGrid<Pixel>& b)
{
    ASSERT_EQ(a.size(), b.size());
    for (int y = 0; y < a.size().height; ++y) {
        for (int x = 0; x < a.size().width; ++x)
            ASSERT_EQ(a.pixel(x, y), b.pixel(x, y)) << x << ", " << y;
    }
}

const OperationRegistry& operations()
{
    static const OperationRegistry registry = [] {
        OperationRegistry r;
        registerTransformOperations(r);
        return r;
    }();
    return registry;
}

DocumentState apply(const std::string& id, const DocumentState& state, const ParamSet& parameters = {})
{
    Result<DocumentState> result = operations().run(id, state, parameters);
    EXPECT_TRUE(result.ok()) << id << ": " << (result.ok() ? "" : result.error().message);
    if (!result.ok())
        return state;
    EXPECT_TRUE(isValidState(result.value())) << id;
    return std::move(result).value();
}

const TileGrid& pixels(const DocumentState& state) { return state.layers[0].pixels; }

int countOf(const TileGrid& grid, Rgba8 color)
{
    int count = 0;
    for (int y = 0; y < grid.size().height; ++y) {
        for (int x = 0; x < grid.size().width; ++x)
            count += grid.pixel(x, y) == color;
    }
    return count;
}

PointerSample at(double x, double y)
{
    PointerSample sample;
    sample.position = {x, y};
    return sample;
}

struct ToolBench {
    Document document;
    ToolRegistry registry;
    std::vector<ToolRefusal> refusals;
    ParamSet options;

    explicit ToolBench(DocumentState state) : document(std::move(state)) { registerTransformTools(registry); }
    ToolContext context()
    {
        ToolContext c{document, kInk, {}, options, nullptr, nullptr, 1.0, {}, {}, {}};
        c.refused = [this](ToolRefusal refusal) { refusals.push_back(refusal); };
        return c;
    }
    std::unique_ptr<ToolInteraction> activate() { return registry.find("transform")->activate(context()); }
    static void drag(ToolInteraction& tool, PointF from, PointF to, bool shift = false, bool control = false)
    {
        PointerSample sample = at(from.x, from.y);
        sample.shift = shift;
        sample.control = control;
        tool.pressed(sample);
        sample.position = {(from.x + to.x) / 2, (from.y + to.y) / 2};
        tool.dragged(sample);
        sample.position = to;
        tool.dragged(sample);
        EXPECT_FALSE(tool.released(sample));
    }
};

} // namespace

// ----------------------------------------------------------------- matrices

TEST(TransformMatrix, QuarterTurnsAreExact)
{
    EXPECT_EQ(Matrix3::rotation(90, {}).map({3, 1}), (PointF{-1, 3})); // clockwise with y pointing down
    EXPECT_EQ(Matrix3::rotation(-270, {5, 5}), Matrix3::rotation(90, {5, 5}));
    EXPECT_EQ(Matrix3::rotation(360, {5, 7}), Matrix3{});
}

TEST(TransformMatrix, CornersAndInverseInPerspective)
{
    const Rect box{10, 20, 30, 40};
    const std::array<PointF, 4> target{PointF{0, 0}, PointF{100, 10}, PointF{80, 90}, PointF{-5, 60}};
    ASSERT_TRUE(isUsableQuad(target));
    const Matrix3 matrix = Matrix3::fromCorners(box, target);
    EXPECT_FALSE(matrix.isAffine());
    const Matrix3 inverse = matrix.inverted();
    for (std::size_t k = 0; k < 4; ++k) {
        const PointF there = matrix.map(cornersOf(box)[k]);
        EXPECT_NEAR(there.x, target[k].x, 1e-9);
        EXPECT_NEAR(there.y, target[k].y, 1e-9);
        const PointF back = inverse.map(there);
        EXPECT_NEAR(back.x, cornersOf(box)[k].x, 1e-9);
        EXPECT_NEAR(back.y, cornersOf(box)[k].y, 1e-9);
    }
    EXPECT_EQ(Matrix3::fromCorners(box, cornersOf(box)), Matrix3{});
}

TEST(TransformMatrix, FoldedAndFlatQuadsAreRefused)
{
    EXPECT_TRUE(isUsableQuad({PointF{9, 0}, PointF{0, 0}, PointF{0, 9}, PointF{9, 9}})) << "mirrored";
    EXPECT_FALSE(isUsableQuad({PointF{0, 0}, PointF{9, 9}, PointF{9, 0}, PointF{0, 9}})) << "crossed";
    EXPECT_FALSE(isUsableQuad({PointF{0, 0}, PointF{9, 0}, PointF{2, 2}, PointF{0, 9}})) << "concave";
    EXPECT_FALSE(isUsableQuad({PointF{0, 0}, PointF{9, 0}, PointF{9, 0}, PointF{0, 0}})) << "flat";
}

// -------------------------------------------------------------- whole grids

TEST(TransformGrid, OrientationsAreExactAcrossTiles)
{
    const Size size{300, 141};
    const TileGrid source = numberedGrid(size);
    struct Case {
        Orientation orientation;
        Point corner; ///< where the first pixel goes
        Point next;   ///< and the one to its right
    };
    for (const Case& c : {Case{Orientation::FlipHorizontal, {299, 0}, {298, 0}}, Case{Orientation::FlipVertical, {0, 140}, {1, 140}},
                          Case{Orientation::Rotate90, {140, 0}, {140, 1}}, Case{Orientation::Rotate180, {299, 140}, {298, 140}},
                          Case{Orientation::Rotate270, {0, 299}, {0, 298}}}) {
        const TileGrid result = oriented(source, c.orientation);
        ASSERT_EQ(result.size(), (swapsSides(c.orientation) ? Size{141, 300} : size));
        const Point right{c.next.x - c.corner.x, c.next.y - c.corner.y};
        const bool downAcross = right.x == 0;
        const Point last{downAcross ? (c.corner.x == 0 ? 1 : -1) : 0, downAcross ? 0 : (c.corner.y == 0 ? 1 : -1)};
        for (int y = 0; y < size.height; ++y) {
            for (int x = 0; x < size.width; ++x)
                ASSERT_EQ(result.pixel(c.corner.x + right.x * x + last.x * y, c.corner.y + right.y * x + last.y * y), numbered(x, y));
        }
    }
}

TEST(TransformGrid, GroundsStaySharedInHugeDesigns)
{
    TileGrid ground({kMaxCanvasDimension, 20001});
    ground.fill(kInk);
    EXPECT_LE(oriented(ground, Orientation::Rotate90).uniqueBytes(), kTileBytes);
    for (const Sampling sampling : {Sampling::Nearest, Sampling::Bilinear, Sampling::Bicubic, Sampling::Area}) {
        const TileGrid smaller = rescaled(ground, {9000, 7001}, sampling);
        EXPECT_LE(smaller.uniqueBytes(), kTileBytes);
        EXPECT_EQ(smaller.pixel(8999, 7000), kInk);
    }
}

TEST(TransformGrid, NearestEnlargesPixelsToBlocks)
{
    const TileGrid large = rescaled(numberedGrid({150, 90}), {450, 180}, Sampling::Nearest);
    for (int y = 0; y < 180; ++y) {
        for (int x = 0; x < 450; ++x)
            ASSERT_EQ(large.pixel(x, y), numbered(x / 3, y / 2));
    }
    expectSame(rescaled(large, {150, 90}, Sampling::Nearest), numberedGrid({150, 90}));
}

TEST(TransformGrid, AreaIsTheMeanOfWhatAPixelCovers)
{
    TileGrid source({6, 2});
    const std::uint8_t values[2][6] = {{0, 10, 20, 30, 40, 50}, {60, 70, 80, 90, 100, 110}};
    for (int y = 0; y < 2; ++y) {
        for (int x = 0; x < 6; ++x)
            source.setPixel(x, y, {values[y][x], 0, 0, 255});
    }
    const TileGrid third = rescaled(source, {2, 1}, Sampling::Area);
    EXPECT_EQ(third.pixel(0, 0), (Rgba8{40, 0, 0, 255})); // 0 10 20 60 70 80
    EXPECT_EQ(third.pixel(1, 0), (Rgba8{70, 0, 0, 255}));
    const TileGrid uneven = rescaled(source, {4, 2}, Sampling::Area); // 1.5 pixels each
    EXPECT_EQ(uneven.pixel(0, 0).r, 3);  // (0 + 10 / 2) / 1.5
    EXPECT_EQ(uneven.pixel(1, 0).r, 17); // (10 / 2 + 20) / 1.5
}

TEST(TransformGrid, TransparentPixelsDoNotTintTheirNeighbours)
{
    TileGrid source({2, 1});
    source.setPixel(0, 0, kInk);
    source.setPixel(1, 0, {0, 255, 0, 0});
    for (const Sampling sampling : {Sampling::Bilinear, Sampling::Area}) {
        const Rgba8 half = rescaled(source, {1, 1}, sampling).pixel(0, 0);
        EXPECT_EQ((Rgba8{half.r, half.g, half.b, 255}), kInk);
        EXPECT_EQ(half.a, 128);
    }
}

TEST(TransformGrid, SmoothFiltersKeepTheImageAtItsOwnSizeAndInTheMiddle)
{
    const TileGrid source = numberedGrid({200, 50});
    for (const Sampling sampling : {Sampling::Bilinear, Sampling::Bicubic, Sampling::Area})
        expectSame(rescaled(source, {200, 50}, sampling), source);
    // Pixel centres: a step in the middle stays in the middle.
    TileGrid step({4, 1});
    step.fillSpan(0, 0, 2, kBlack);
    step.fillSpan(0, 2, 4, kWhite);
    const TileGrid wide = rescaled(step, {8, 1}, Sampling::Bilinear);
    for (int x = 0; x < 4; ++x)
        EXPECT_NEAR(wide.pixel(x, 0).r + wide.pixel(7 - x, 0).r, 255, 1);
    EXPECT_EQ(wide.pixel(3, 0).r, 64);
}

// ------------------------------------------------------ selected pixels

TEST(TransformPixels, FlipChangesOnlyTheSelection)
{
    DocumentState state = numberedDesign({200, 150});
    state.selection = maskOf(state.size, {120, 5, 21, 130});
    const DocumentState flipped = apply("transform.flipHorizontal", state);
    for (int y = 0; y < 150; ++y) {
        for (int x = 0; x < 200; ++x) {
            const bool inside = Rect{120, 5, 21, 130}.contains(Point{x, y});
            ASSERT_EQ(pixels(flipped).pixel(x, y), inside ? numbered(260 - x, y) : numbered(x, y));
            ASSERT_EQ(flipped.selection->pixel(x, y), inside ? 255 : 0);
        }
    }
    expectSame(pixels(apply("transform.flipHorizontal", flipped)), pixels(state));
    const DocumentState vertical = apply("transform.flipVertical", state);
    EXPECT_EQ(pixels(vertical).pixel(125, 5), numbered(125, 134));
}

TEST(TransformPixels, FourQuarterTurnsRestoreEverything)
{
    for (const Rect box : {Rect{60, 70, 20, 31}, Rect{60, 70, 31, 20}, Rect{60, 70, 9, 9}, Rect{60, 70, 24, 40}}) {
        DocumentState state = DocumentState::create({200, 200}, kTransparent);
        for (int y = box.top(); y < box.bottom(); ++y) {
            for (int x = box.left(); x < box.right(); ++x)
                state.layers[0].pixels.setPixel(x, y, numbered(x, y));
        }
        for (const bool selected : {false, true}) {
            state.selection = selected ? maskOf(state.size, box) : nullptr;
            DocumentState turned = state;
            for (int i = 0; i < 4; ++i) {
                turned = apply("transform.rotate90", turned);
                if (i == 1)
                    expectSame(pixels(turned), pixels(apply("transform.rotate180", state)));
            }
            expectSame(pixels(turned), pixels(state));
            expectSame(pixels(apply("transform.rotate270", apply("transform.rotate90", state))), pixels(state));
            expectSame(pixels(apply("transform.rotate", state, {{"angle", -90.0}, {"resampling", std::string("bicubic")}})),
                       pixels(apply("transform.rotate270", state)));
        }
    }
}

TEST(TransformPixels, NearestNeverCreatesColors)
{
    DocumentState state = DocumentState::create({300, 300}, kWhite);
    drawRect(state.layers[0].pixels, {100, 110, 80, 50}, kInk);
    drawRect(state.layers[0].pixels, {120, 120, 10, 10}, kBlue);
    state.selection = maskOf(state.size, {100, 110, 80, 50});
    for (const DocumentState& result :
         {apply("transform.rotate", state, {{"angle", 33.3}}), apply("transform.scale", state, {{"width", 73.0}, {"height", 210.5}}),
          apply("transform.skew", state, {{"horizontal", 20.0}, {"vertical", -12.0}})}) {
        const TileGrid& grid = pixels(result);
        EXPECT_EQ(countOf(grid, kWhite) + countOf(grid, kInk) + countOf(grid, kBlue) + countOf(grid, kTransparent), 300 * 300);
        EXPECT_GT(countOf(grid, kBlue), 50);
        EXPECT_NE(pixels(result).pixel(5, 5), kTransparent);
    }
}

TEST(TransformPixels, RotationKeepsTheAreaAndTheCentre)
{
    DocumentState state = DocumentState::create({300, 300}, kTransparent);
    drawRect(state.layers[0].pixels, {100, 100, 100, 100}, kInk);
    const TileGrid turned = pixels(apply("transform.rotate", state, {{"angle", 45.0}}));
    EXPECT_NEAR(countOf(turned, kInk), 10000, 60);
    EXPECT_EQ(turned.pixel(150, 81), kInk); // the corners reach 70.7 pixels from the centre
    EXPECT_EQ(turned.pixel(150, 78), kTransparent);
    EXPECT_EQ(turned.pixel(102, 102), kTransparent);
}

TEST(TransformPixels, ScaleKeepsSharpEdgesOnWholePixels)
{
    DocumentState state = DocumentState::create({300, 300}, kTransparent);
    drawRect(state.layers[0].pixels, {100, 100, 20, 10}, kInk);
    for (const char* method : {"nearest", "bilinear", "bicubic"}) {
        const TileGrid grid = pixels(apply("transform.scale", state,
                                           {{"width", 300.0}, {"height", 200.0}, {"resampling", std::string(method)}}));
        for (int y = 80; y < 140; ++y) {
            for (int x = 60; x < 160; ++x)
                ASSERT_EQ(grid.pixel(x, y), (Rect{80, 95, 60, 20}.contains(Point{x, y}) ? kInk : kTransparent)) << method;
        }
    }
    // Reducing by smooth methods averages instead of skipping pixels.
    DocumentState stripes = DocumentState::create({64, 64}, kBlack);
    for (int x = 0; x < 64; x += 4)
        drawRect(stripes.layers[0].pixels, {x, 0, 1, 64}, kWhite);
    const TileGrid small = pixels(apply("transform.scale", stripes,
                                        {{"width", 25.0}, {"height", 25.0}, {"resampling", std::string("bilinear")}}));
    EXPECT_NEAR(small.pixel(30, 30).r, 64, 12);
}

TEST(TransformPixels, SmoothRotationFadesOnlyTheAlphaAtEdges)
{
    DocumentState state = DocumentState::create({200, 200}, kTransparent);
    drawRect(state.layers[0].pixels, {60, 60, 80, 80}, kInk);
    const TileGrid turned = pixels(apply("transform.rotate", state, {{"angle", 20.0}, {"resampling", std::string("bilinear")}}));
    int soft = 0;
    for (int y = 0; y < 200; ++y) {
        for (int x = 0; x < 200; ++x) {
            const Rgba8 p = turned.pixel(x, y);
            if (p.a == 0)
                continue;
            ASSERT_EQ((Rgba8{p.r, p.g, p.b, 255}), kInk);
            soft += p.a != 255;
        }
    }
    EXPECT_GT(soft, 200);
    EXPECT_LT(soft, 800);
}

TEST(TransformPixels, OnlyTransparentPixelsAreRefused)
{
    DocumentState state = DocumentState::create({100, 100}, kTransparent);
    EXPECT_FALSE(operations().run("transform.flipHorizontal", state, {}).ok());
    drawRect(state.layers[0].pixels, {0, 0, 10, 10}, kInk);
    state.selection = maskOf(state.size, {50, 50, 10, 10});
    EXPECT_FALSE(operations().run("transform.rotate90", state, {}).ok());
    state.selection.reset();
    EXPECT_TRUE(operations().run("transform.rotate90", state, {}).ok());
    state.layers[0].locked = true;
    EXPECT_FALSE(operations().run("transform.rotate90", state, {}).ok());
    EXPECT_FALSE(operations().run("transform.offset", state, {{"dx", std::int64_t{1}}}).ok());
    EXPECT_TRUE(operations().run("transform.offset", state, {{"dx", std::int64_t{1}}, {"allLayers", true}}).ok());
}

TEST(TransformPixels, CancellingReportsIt)
{
    OperationContext context;
    context.cancelled = [] { return true; };
    const auto result = operations().run("transform.canvasRotate90", numberedDesign({50, 50}), {}, context);
    ASSERT_FALSE(result.ok());
    EXPECT_EQ(result.error().code, ErrorCode::Cancelled);
    EXPECT_FALSE(operations().run("transform.flipVertical", numberedDesign({50, 50}), {}, context).ok());
}

// -------------------------------------------------------- moving, wrapping

TEST(TransformPixels, NudgeMovesPixelsAndSelectionAndUndoRestoresWhatWasCut)
{
    DocumentState state = DocumentState::create({200, 100}, kWhite);
    drawRect(state.layers[0].pixels, {150, 40, 30, 20}, kInk);
    state.selection = maskOf(state.size, {150, 40, 30, 20});
    Document document(state);
    ASSERT_TRUE(document.apply(apply("transform.nudge", state, {{"dx", std::int64_t{35}}, {"dy", std::int64_t{-3}}}), "Move"));
    EXPECT_EQ(countOf(pixels(document.state()), kInk), 15 * 20);
    EXPECT_EQ(pixels(document.state()).pixel(185, 37), kInk);
    EXPECT_EQ(pixels(document.state()).pixel(150, 40), kTransparent);
    EXPECT_EQ(selectionBounds(document.state()), (Rect{185, 37, 15, 20}));
    ASSERT_TRUE(document.undo());
    expectSame(pixels(document.state()), pixels(state));

    const DocumentState gone = apply("transform.nudge", state, {{"dx", std::int64_t{100}}});
    EXPECT_FALSE(gone.selection) << "an empty selection would block drawing";
}

TEST(TransformPixels, NudgeWithoutSelectionMovesTheLayerAndKeepsGroundsShared)
{
    DocumentState state = DocumentState::create({4000, 3000}, kWhite);
    const DocumentState moved = apply("transform.nudge", state, {{"dx", std::int64_t{1}}});
    EXPECT_EQ(pixels(moved).pixel(0, 10), kTransparent);
    EXPECT_EQ(pixels(moved).pixel(1, 10), kWhite);
    EXPECT_LT(pixels(moved).uniqueBytes(), 30 * kTileBytes); // only the left column of tiles differs
    // An empty layer: only the selection moves.
    DocumentState empty = DocumentState::create({100, 100}, kTransparent);
    empty.selection = maskOf(empty.size, {10, 10, 5, 5});
    EXPECT_EQ(selectionBounds(apply("transform.nudge", empty, {{"dy", std::int64_t{7}}})), (Rect{10, 17, 5, 5}));
}

TEST(TransformPixels, SoftSelectionMovesItsShareOfThePixels)
{
    DocumentState state = DocumentState::create({40, 10}, kTransparent);
    drawRect(state.layers[0].pixels, {0, 0, 10, 10}, kInk);
    state.selection = maskOf(state.size, {0, 0, 10, 10}, 100);
    const TileGrid moved = pixels(apply("transform.nudge", state, {{"dx", std::int64_t{20}}}));
    EXPECT_EQ(moved.pixel(5, 5), (Rgba8{200, 10, 20, 155}));
    EXPECT_EQ(moved.pixel(25, 5), (Rgba8{200, 10, 20, 100}));
}

TEST(TransformPixels, OffsetWrapsAroundWithoutLosingPixels)
{
    const DocumentState state = numberedDesign({300, 170});
    const DocumentState moved = apply("transform.offset", state, {{"dx", std::int64_t{-40}}, {"dy", std::int64_t{100}}});
    for (int y = 0; y < 170; ++y) {
        for (int x = 0; x < 300; ++x)
            ASSERT_EQ(pixels(moved).pixel((x + 260) % 300, (y + 100) % 170), numbered(x, y));
    }
    expectSame(pixels(apply("transform.offset", moved, {{"dx", std::int64_t{340}}, {"dy", std::int64_t{70}}})), pixels(state));

    DocumentState part = state;
    part.selection = maskOf(state.size, {100, 100, 50, 40});
    const TileGrid inside = pixels(apply("transform.offset", part, {{"dx", std::int64_t{25}}}));
    EXPECT_EQ(inside.pixel(100, 110), numbered(125, 110));
    EXPECT_EQ(inside.pixel(130, 110), numbered(105, 110));
    EXPECT_EQ(inside.pixel(99, 110), numbered(99, 110));
    EXPECT_EQ(inside.pixel(130, 140), numbered(130, 140));
}

TEST(TransformPixels, OffsetFollowsTheRepeatOfTheRapport)
{
    DocumentState state = numberedDesign({60, 40});
    for (const RapportShift mode : {RapportShift::HalfDrop, RapportShift::Brick, RapportShift::Columns, RapportShift::Rows}) {
        state.rapport.shiftMode = mode;
        state.rapport.shift = 13;
        const DocumentState moved = apply("transform.offset", state, {{"dx", std::int64_t{17}}, {"dy", std::int64_t{29}}});
        // The endless pattern is the same, only shifted.
        const RapportLayout layout(state.rapport, state.size);
        for (int y = -90; y < 90; ++y) {
            for (int x = -130; x < 130; ++x) {
                const Point before = layout.locate({x, y}).pixel;
                const Point after = layout.locate({x + 17, y + 29}).pixel;
                ASSERT_EQ(pixels(moved).pixel(after.x, after.y), numbered(before.x, before.y));
            }
        }
    }
}

TEST(TransformPixels, OffsetOfAllLayersMovesTheSelectionToo)
{
    DocumentState state = numberedDesign({50, 50});
    Layer second = state.layers[0];
    second.id = 2;
    second.locked = true;
    state.layers.push_back(second);
    state.selection = maskOf(state.size, {40, 0, 5, 50});
    const DocumentState moved = apply("transform.offset", state, {{"dx", std::int64_t{20}}, {"allLayers", true}});
    EXPECT_EQ(moved.layers[0].pixels.pixel(0, 0), numbered(30, 0));
    EXPECT_EQ(moved.layers[1].pixels.pixel(0, 0), numbered(30, 0));
    EXPECT_EQ(selectionBounds(moved), (Rect{10, 0, 5, 50}));
}

// ------------------------------------------------------------ whole designs

TEST(TransformDesign, RotationTurnsLayersSelectionDensityAndRepeat)
{
    DocumentState state = numberedDesign({300, 140});
    state.layers.push_back(state.layers[0]);
    state.layers[1].id = 2;
    state.layers[1].locked = true;
    state.properties.pixelsPerInchX = 50;
    state.properties.pixelsPerInchY = 80;
    state.selection = maskOf(state.size, {0, 0, 10, 20});
    const DocumentState turned = apply("transform.canvasRotate90", state);
    EXPECT_EQ(turned.size, (Size{140, 300}));
    EXPECT_EQ(turned.layers[1].pixels.pixel(139, 0), numbered(0, 0));
    EXPECT_EQ(turned.layers[0].pixels.pixel(0, 299), numbered(299, 139));
    EXPECT_EQ(selectionBounds(turned), (Rect{120, 0, 20, 10}));
    EXPECT_EQ(turned.properties.pixelsPerInchX, 80);
    EXPECT_EQ(turned.properties.pixelsPerInchY, 50);
    expectSame(pixels(apply("transform.canvasRotate270", turned)), pixels(state));
    expectSame(pixels(apply("transform.canvasFlipVertical", apply("transform.canvasFlipHorizontal", state))),
               pixels(apply("transform.canvasRotate180", state)));
}

TEST(TransformDesign, TheRepeatedPatternTurnsAsAWhole)
{
    struct Case {
        const char* id;
        Matrix3 matrix;
    };
    DocumentState state = numberedDesign({60, 40});
    const PointF center{30, 20};
    const Case cases[] = {{"transform.canvasRotate90", {0, -1, 40, 1, 0, 0, 0, 0, 1}},
                          {"transform.canvasRotate270", {0, 1, 0, -1, 0, 60, 0, 0, 1}},
                          {"transform.canvasRotate180", Matrix3::rotation(180, center)},
                          {"transform.canvasFlipHorizontal", Matrix3::scaling(-1, 1, center)},
                          {"transform.canvasFlipVertical", Matrix3::scaling(1, -1, center)}};
    for (const RapportShift mode : {RapportShift::None, RapportShift::HalfDrop, RapportShift::Brick, RapportShift::Columns, RapportShift::Rows}) {
        state.rapport.shiftMode = mode;
        state.rapport.shift = mode == RapportShift::Columns || mode == RapportShift::Rows ? 13 : 0;
        const RapportLayout before(state.rapport, state.size);
        for (const Case& c : cases) {
            const DocumentState turned = apply(c.id, state);
            const RapportLayout after(turned.rapport, turned.size);
            for (int y = -90; y < 90; y += 3) {
                for (int x = -130; x < 130; x += 3) {
                    const PointF there = c.matrix.map({x + 0.5, y + 0.5});
                    const Point from = before.locate({x, y}).pixel;
                    const Point to = after.locate({static_cast<int>(std::floor(there.x)), static_cast<int>(std::floor(there.y))}).pixel;
                    ASSERT_EQ(pixels(turned).pixel(to.x, to.y), numbered(from.x, from.y)) << c.id << " mode " << int(mode);
                }
            }
        }
    }
}

TEST(TransformDesign, ResizeKeepsThePhysicalSizeIfAsked)
{
    DocumentState state = numberedDesign({200, 100});
    state.selection = maskOf(state.size, {100, 0, 100, 100});
    const ParamSet twice{{"width", std::int64_t{400}}, {"height", std::int64_t{50}}};
    const DocumentState kept = apply("transform.canvasResize", state, twice);
    EXPECT_EQ(kept.size, (Size{400, 50}));
    EXPECT_EQ(kept.properties.pixelsPerInchX, 200);
    EXPECT_EQ(kept.properties.pixelsPerInchY, 50);
    EXPECT_EQ(selectionBounds(kept), (Rect{200, 0, 200, 50}));
    ParamSet other = twice;
    other.set("keepPhysicalSize", ParamValue(false));
    other.set("proportional", ParamValue(true));
    const DocumentState proportional = apply("transform.canvasResize", state, other);
    EXPECT_EQ(proportional.size, (Size{400, 200}));
    EXPECT_EQ(proportional.properties, state.properties);
    EXPECT_FALSE(operations().run("transform.canvasResize", state, {{"width", std::int64_t{40000}}}).ok());
    // 100 x 200 pixels made 32768 wide would be 65536 high.
    EXPECT_FALSE(operations().run("transform.canvasResize", numberedDesign({100, 200}),
                                  {{"width", std::int64_t{32768}}, {"proportional", true}}).ok());
}

// ---------------------------------------------------------------- placement

TEST(TransformPlacement, FlatWarpEqualsTheMatrixAlone)
{
    DocumentState state = numberedDesign({260, 200});
    const auto lifted = liftPixels(state);
    ASSERT_TRUE(lifted);
    const Placement plain{Matrix3::rotation(31, {130.3, 99.1}) * Matrix3::scaling(1.7, 0.6, {10, 20}), std::nullopt};
    Placement bent = plain;
    bent.warp = BezierSurface::flat(lifted->box);
    const DocumentState expected = place(*lifted, plain);
    const DocumentState meshed = place(*lifted, bent);
    // Triangles must leave no holes; on borders between pixels rounding may differ.
    int different = 0;
    for (int y = 0; y < 200; ++y) {
        for (int x = 0; x < 260; ++x)
            different += expected.layers[0].pixels.pixel(x, y) != meshed.layers[0].pixels.pixel(x, y);
    }
    EXPECT_LE(different, 3);
    // Unmoved, both ways of sampling give the original.
    Placement still;
    still.warp = BezierSurface::flat(lifted->box);
    for (const Sampling sampling : {Sampling::Nearest, Sampling::Bilinear, Sampling::Bicubic}) {
        PlaceOptions options;
        options.sampling = sampling;
        expectSame(place(*lifted, still, options).layers[0].pixels, pixels(state));
    }
}

TEST(TransformPlacement, WarpFollowsTheCurve)
{
    DocumentState state = DocumentState::create({300, 300}, kTransparent);
    drawRect(state.layers[0].pixels, {50, 100, 200, 100}, kInk);
    const auto lifted = liftPixels(state);
    Placement placement;
    placement.warp = BezierSurface::flat(lifted->box);
    for (std::size_t i : {1U, 2U, 5U, 6U, 9U, 10U, 13U, 14U})
        placement.warp->points[i].y -= 40.0; // the inner columns: an arch 30 pixels high
    const DocumentState arched = place(*lifted, placement);
    const TileGrid& grid = arched.layers[0].pixels;
    EXPECT_EQ(grid.pixel(150, 69), kTransparent);
    EXPECT_EQ(grid.pixel(150, 71), kInk);
    EXPECT_EQ(grid.pixel(150, 168), kInk);
    EXPECT_EQ(grid.pixel(150, 171), kTransparent);
    EXPECT_EQ(grid.pixel(50, 100), kInk);
    EXPECT_NEAR(countOf(grid, kInk), 20000, 150); // sheared in y only: the area stays
}

TEST(TransformPlacement, PerspectiveIsDenserWhereItIsNarrow)
{
    DocumentState state = DocumentState::create({400, 400}, kTransparent);
    drawRect(state.layers[0].pixels, {100, 100, 200, 100}, kInk);
    drawRect(state.layers[0].pixels, {100, 200, 200, 100}, kBlue);
    const auto lifted = liftPixels(state);
    const Placement placement{Matrix3::fromCorners(lifted->box, {PointF{150, 100}, PointF{250, 100}, PointF{300, 300}, PointF{100, 300}}),
                              std::nullopt};
    const DocumentState result = place(*lifted, placement);
    const TileGrid& grid = result.layers[0].pixels;
    // The middle of the source lies where the diagonals cross: one third down.
    EXPECT_EQ(grid.pixel(200, 165), kInk);
    EXPECT_EQ(grid.pixel(200, 168), kBlue);
    EXPECT_EQ(grid.pixel(120, 110), kTransparent);
    EXPECT_NEAR(countOf(grid, kInk) + countOf(grid, kBlue), 30000, 200);
}

TEST(TransformPlacement, PreviewsComputeOnlyWhatIsAsked)
{
    const DocumentState state = numberedDesign({400, 300});
    const auto lifted = liftPixels(state);
    const Placement placement{Matrix3::translation(8, 0), std::nullopt};
    PlaceOptions options;
    options.area = Rect{130, 0, 10, 10};
    options.step = 4;
    const DocumentState preview = place(*lifted, placement, options);
    const TileGrid& grid = preview.layers[0].pixels;
    EXPECT_FALSE(grid.tileData({0, 0}));
    ASSERT_TRUE(grid.tileData({1, 0}));
    EXPECT_FALSE(grid.tileData({1, 1}));
    EXPECT_EQ(grid.pixel(128, 0), numbered(122, 2)); // one sample for 4 x 4 pixels
    EXPECT_EQ(grid.pixel(131, 3), numbered(122, 2));
    EXPECT_EQ(grid.pixel(132, 3), numbered(126, 2));
}

// --------------------------------------------------------------------- box

TEST(TransformBoxTest, HandlesScaleFromTheOppositeSide)
{
    const TransformBox box({10, 10, 40, 20});
    using Mode = TransformBox::Mode;
    using Grip = TransformBox::Grip;
    EXPECT_EQ(box.hitTest({49, 31}, 4, Mode::Free).handle, 2);
    EXPECT_EQ(box.hitTest({30, 9}, 4, Mode::Free).handle, 4);
    EXPECT_EQ(box.hitTest({30, 20}, 10, Mode::Free).grip, Grip::Inside);
    EXPECT_EQ(box.hitTest({80, 80}, 4, Mode::Free).grip, Grip::Outside);

    const auto corner = box.dragged({Grip::Handle, 2}, {50, 30}, {90.3, 49.8}, Mode::Free, {});
    ASSERT_TRUE(corner);
    EXPECT_EQ(corner->corners(), cornersOf({10, 10, 80, 40})); // on whole pixels
    const auto edge = box.dragged({Grip::Handle, 7}, {10, 20}, {30, 90}, Mode::Free, {});
    EXPECT_EQ(edge->corners(), cornersOf({30, 10, 20, 20}));
    const auto even = box.dragged({Grip::Handle, 0}, {10, 10}, {-30, -10}, Mode::Free, {true, false, false});
    EXPECT_NEAR(even->corners()[0].x, -30, 1e-9);
    EXPECT_NEAR(even->corners()[0].y, -10, 1e-9);
    const auto centered = box.dragged({Grip::Handle, 5}, {50, 20}, {60, 20}, Mode::Free, {false, true, false});
    EXPECT_EQ(centered->corners(), cornersOf({0, 10, 60, 20}));
    const auto mirrored = box.dragged({Grip::Handle, 5}, {50, 20}, {-20, 20}, Mode::Free, {});
    EXPECT_EQ(mirrored->corners()[1], (PointF{-20, 10}));
    EXPECT_FALSE(box.dragged({Grip::Handle, 5}, {50, 20}, {10, 20}, Mode::Free, {})) << "no width left";
}

TEST(TransformBoxTest, SkewDistortRotateAndWarp)
{
    const TransformBox box({0, 0, 40, 20});
    using Mode = TransformBox::Mode;
    using Grip = TransformBox::Grip;
    const auto skewed = box.dragged({Grip::Handle, 4}, {20, 0}, {30, 7}, Mode::Skew, {});
    EXPECT_EQ(skewed->corners(), (std::array<PointF, 4>{PointF{10, 0}, PointF{50, 0}, PointF{40, 20}, PointF{0, 20}}));
    const auto distorted = box.dragged({Grip::Handle, 1}, {40, 0}, {45, -6}, Mode::Free, {false, false, true});
    EXPECT_EQ(distorted->corners()[1], (PointF{45, -6}));
    EXPECT_EQ(distorted->corners()[2], (PointF{40, 20}));
    EXPECT_FALSE(distorted->placement().matrix.isAffine());
    EXPECT_FALSE(box.dragged({Grip::Handle, 1}, {40, 0}, {-30, 40}, Mode::Perspective, {})) << "would fold";

    const auto turned = box.dragged({Grip::Outside, 0}, {60, 10}, {21, 70}, Mode::Free, {true, false, false});
    ASSERT_TRUE(turned);
    EXPECT_EQ(turned->corners()[0], (PointF{30, -10})); // exactly a quarter turn

    const auto warped = box.dragged({Grip::Handle, 0}, {0, 0}, {-5, -5}, Mode::Warp, {});
    ASSERT_TRUE(warped->placement().warp);
    EXPECT_EQ(warped->placement().warp->points[0], (PointF{-5, -5}));
    EXPECT_EQ(warped->placement().matrix, Matrix3{});
    EXPECT_TRUE(warped->dragged({Grip::Handle, 0}, {0, 0}, {5, 5}, Mode::Warp, {})->isUntouched());
    // A warp survives moving the box.
    const auto moved = warped->dragged({Grip::Inside, 0}, {5, 5}, {15, 5}, Mode::Free, {});
    EXPECT_EQ(moved->handles(Mode::Warp)[0], (PointF{5, -5}));
}

// ------------------------------------------------------------------- tools

TEST(TransformTools, MoveShowsAPreviewAndIsOneUndoStep)
{
    DocumentState state = DocumentState::create({200, 100}, kWhite);
    drawRect(state.layers[0].pixels, {20, 20, 10, 10}, kInk);
    state.selection = maskOf(state.size, {20, 20, 10, 10});
    ToolBench bench(state);
    auto move = bench.registry.find("move")->begin(bench.context(), at(25, 25));
    ASSERT_TRUE(move);
    move->dragged(at(60.4, 31));
    move->dragged(at(125.4, 26));
    EXPECT_TRUE(bench.document.hasPreview());
    EXPECT_EQ(bench.document.displayState().layers[0].pixels.pixel(125, 25), kInk);
    EXPECT_EQ(bench.document.state().layers[0].pixels.pixel(125, 25), kWhite);
    EXPECT_TRUE(move->released(at(125.4, 26)));
    move->finish();
    EXPECT_FALSE(bench.document.hasPreview());
    EXPECT_EQ(selectionBounds(bench.document.state()), (Rect{120, 21, 10, 10}));
    EXPECT_EQ(countOf(pixels(bench.document.state()), kInk), 100);
    EXPECT_EQ(pixels(bench.document.state()).pixel(20, 20), kTransparent);
    ASSERT_TRUE(bench.document.undo());
    EXPECT_FALSE(bench.document.canUndo());
    expectSame(pixels(bench.document.state()), pixels(state));

    // With Alt, a copy.
    PointerSample start = at(25, 25);
    start.alt = true;
    move = bench.registry.find("move")->begin(bench.context(), start);
    move->released(at(45, 25));
    move->finish();
    EXPECT_EQ(countOf(pixels(bench.document.state()), kInk), 200);
}

TEST(TransformTools, ClickingAndEscapeChangeNothing)
{
    ToolBench bench(numberedDesign({100, 100}));
    auto move = bench.registry.find("move")->begin(bench.context(), at(50, 50));
    move->released(at(50, 50));
    move->finish();
    EXPECT_FALSE(bench.document.isModified());
    move = bench.registry.find("move")->begin(bench.context(), at(50, 50));
    move->dragged(at(70, 50));
    move->cancel();
    EXPECT_FALSE(bench.document.isModified());
    EXPECT_FALSE(bench.document.hasPreview());
}

TEST(TransformTools, RefusalsNameTheReason)
{
    DocumentState state = DocumentState::create({100, 100}, kTransparent);
    ToolBench bench(state);
    EXPECT_FALSE(bench.activate());
    EXPECT_FALSE(bench.registry.find("move")->begin(bench.context(), at(5, 5)));
    EXPECT_EQ(bench.refusals, (std::vector{ToolRefusal::NothingSelected, ToolRefusal::NothingSelected}));
    state.layers[0].locked = true;
    ToolBench locked(state);
    EXPECT_FALSE(locked.activate());
    EXPECT_EQ(locked.refusals, std::vector{ToolRefusal::LayerLocked});
}

TEST(TransformTools, FreeTransformAlwaysWorksOnTheOriginalPixels)
{
    DocumentState state = DocumentState::create({200, 200}, kTransparent);
    for (int y = 0; y < 40; ++y) {
        for (int x = 0; x < 40; ++x)
            state.layers[0].pixels.setPixel(50 + x, 50 + y, numbered(x, y));
    }
    ToolBench bench(state);
    auto tool = bench.activate();
    ASSERT_TRUE(tool);
    EXPECT_EQ(tool->overlay().handles.size(), 8U);
    // Down to a tenth and back: nothing may be lost.
    ToolBench::drag(*tool, {90, 90}, {54, 54});
    EXPECT_TRUE(bench.document.hasPreview());
    ToolBench::drag(*tool, {54, 54}, {90, 90});
    EXPECT_FALSE(bench.document.hasPreview());
    tool->finish();
    EXPECT_FALSE(bench.document.isModified());

    tool = bench.activate();
    ToolBench::drag(*tool, {90, 90}, {130, 130});
    ToolBench::drag(*tool, {70, 70}, {80, 60});
    tool->finish();
    for (int y = 0; y < 80; ++y) {
        for (int x = 0; x < 80; ++x)
            ASSERT_EQ(pixels(bench.document.state()).pixel(60 + x, 40 + y), numbered(x / 2, y / 2));
    }
    EXPECT_EQ(bench.document.undoName(), "Free Transform");
    ASSERT_TRUE(bench.document.undo());
    EXPECT_FALSE(bench.document.canUndo());
    expectSame(pixels(bench.document.state()), pixels(state));
}

TEST(TransformTools, FreeTransformBackspaceEscapeAndModes)
{
    DocumentState state = DocumentState::create({200, 200}, kTransparent);
    drawRect(state.layers[0].pixels, {50, 50, 60, 60}, kInk);
    ToolBench bench(state);
    auto tool = bench.activate();
    EXPECT_FALSE(tool->removeLast());
    ToolBench::drag(*tool, {80, 80}, {90, 80});
    ToolBench::drag(*tool, {90, 80}, {100, 80});
    ASSERT_TRUE(tool->removeLast());
    EXPECT_EQ(bench.document.displayState().layers[0].pixels.pixel(60, 60), kInk);
    EXPECT_EQ(bench.document.displayState().layers[0].pixels.pixel(59, 60), kTransparent);
    // The mode may change on the way, without losing what was done.
    tool->optionsChanged({{"mode", "warp"}, {"resampling", "nearest"}});
    EXPECT_EQ(tool->overlay().handles.size(), 16U);
    ToolBench::drag(*tool, {60, 50}, {30, 20});
    EXPECT_EQ(bench.document.displayState().layers[0].pixels.pixel(34, 24), kInk);
    tool->cancel();
    EXPECT_FALSE(bench.document.hasPreview());
    EXPECT_FALSE(bench.document.isModified());

    tool = bench.activate();
    ToolBench::drag(*tool, {110, 50}, {150, 30}, false, true); // Ctrl on a corner
    tool->finish();
    EXPECT_EQ(pixels(bench.document.state()).pixel(145, 34), kInk);
    EXPECT_EQ(pixels(bench.document.state()).pixel(112, 109), kTransparent);
}

TEST(TransformTools, UndoDuringATransformDoesNotBringOldPixelsBack)
{
    DocumentState state = DocumentState::create({100, 100}, kTransparent);
    drawRect(state.layers[0].pixels, {10, 10, 20, 20}, kInk);
    ToolBench bench(state);
    DocumentState more = bench.document.snapshot();
    drawRect(more.layers[0].pixels, {60, 60, 20, 20}, kBlue);
    ASSERT_TRUE(bench.document.apply(more, "Blue"));
    auto tool = bench.activate();
    ToolBench::drag(*tool, {40, 40}, {45, 40});
    ASSERT_TRUE(bench.document.undo());
    EXPECT_TRUE(tool->overlay().isEmpty());
    tool->hovered(at(0, 0)); // starts again with the pixels that are there now
    EXPECT_EQ(tool->overlay().paths.at(0).points.at(2), (PointF{30, 30}));
    tool->finish();
    EXPECT_EQ(countOf(pixels(bench.document.state()), kBlue), 0);
    EXPECT_FALSE(bench.document.canUndo());
}

TEST(TransformTools, HugeLayersPreviewOnlyWhatIsVisible)
{
    ToolBench bench(DocumentState::create({kMaxCanvasDimension, kMaxCanvasDimension}, kWhite));
    auto tool = bench.activate();
    ASSERT_TRUE(tool);
    tool->viewChanged(1.0, {1000, 1000, 500, 400});
    ToolBench::drag(*tool, {1200, 1200}, {1300, 1210});
    ASSERT_TRUE(bench.document.hasPreview());
    const TileGrid& shown = bench.document.displayState().layers[0].pixels;
    EXPECT_EQ(shown.pixel(1200, 1200), kWhite);
    EXPECT_EQ(shown.pixel(20000, 20000), kTransparent) << "not computed";
    tool->viewChanged(1.0, {20000, 20000, 500, 400});
    EXPECT_EQ(bench.document.displayState().layers[0].pixels.pixel(20000, 20000), kWhite);
    tool->finish();
    EXPECT_EQ(pixels(bench.document.state()).pixel(99, 500), kTransparent);
    EXPECT_EQ(pixels(bench.document.state()).pixel(100, 500), kWhite);
}

namespace {

/// The first row of the design, one letter for each colour.
std::string firstRow(const loom::DocumentState& state, const std::map<std::uint32_t, char>& letters)
{
    std::string text;
    for (int x = 0; x < state.size.width; ++x) {
        const loom::Rgba8 c = state.layers[0].pixels.pixel(x, 0);
        text += letters.at(std::uint32_t{c.r} << 16 | std::uint32_t{c.g} << 8 | c.b);
    }
    return text;
}

loom::DocumentState letters(const std::string& row, int height, std::map<std::uint32_t, char>& names)
{
    loom::DocumentState state = loom::DocumentState::create({static_cast<int>(row.size()), height}, loom::kWhite);
    for (int y = 0; y < height; ++y) {
        for (std::size_t x = 0; x < row.size(); ++x) {
            const loom::Rgba8 color{static_cast<std::uint8_t>(row[x]), 7, 9, 255};
            names[std::uint32_t{color.r} << 16 | std::uint32_t{color.g} << 8 | color.b] = row[x];
            state.layers[0].pixels.setPixel(static_cast<int>(x), y, color);
        }
    }
    return state;
}

loom::ParamSet variant(int width, int height, int border, int period, const char* middle = "repeat")
{
    return {{"width", std::int64_t{width}}, {"height", std::int64_t{height}}, {"left", std::int64_t{border}}, {"right", std::int64_t{border}},
            {"top", std::int64_t{1}}, {"bottom", std::int64_t{1}}, {"periodX", std::int64_t{period}}, {"middle", std::string(middle)}};
}

} // namespace

TEST(SizeVariant, BordersStayAndTheMiddleRepeats)
{
    std::map<std::uint32_t, char> names;
    // Borders AB and YZ around three motifs of three pixels.
    const loom::DocumentState state = letters("ABpqrpqrpqrYZ", 4, names);
    const auto resized = [&](int width, int period, const char* middle = "repeat") {
        return firstRow(operations().run("transform.sizeVariant", state, variant(width, 4, 2, period, middle)).value(), names);
    };
    EXPECT_EQ(resized(19, 3), "ABpqrpqrpqrpqrpqrYZ") << "two motifs more";
    EXPECT_EQ(resized(10, 3), "ABpqrpqrYZ") << "one less";
    EXPECT_EQ(resized(22, 0), "ABpqrpqrpqrpqrpqrpqrYZ") << "the whole middle once more";
    EXPECT_EQ(resized(31, 0, "stretch"), "ABpppqqqrrrpppqqqrrrpppqqqrrrYZ");
    EXPECT_FALSE(operations().run("transform.sizeVariant", state, variant(4, 4, 2, 0)).ok()) << "no middle left";
    const loom::DocumentState higher = operations().run("transform.sizeVariant", state, variant(13, 9, 2, 0)).value();
    EXPECT_EQ(higher.size, (loom::Size{13, 9}));
    EXPECT_EQ(higher.properties.pixelsPerInchY, state.properties.pixelsPerInchY) << "the carpet gets longer";
}

TEST(ResizeDesign, SmoothOutlinesWithoutNewColours)
{
    // A slanting edge between two colours, eight times as large.
    loom::DocumentState state = loom::DocumentState::create({16, 16}, loom::kWhite);
    for (int y = 0; y < 16; ++y)
        state.layers[0].pixels.fillSpan(y, 0, y + 1, loom::kBlack);
    const auto resized = [&](const char* method) {
        return operations().run("transform.canvasResize", state, {{"width", std::int64_t{128}}, {"height", std::int64_t{128}}, {"resampling", std::string(method)}}).value();
    };
    const loom::DocumentState smooth = resized("majority");
    int steps = 0;
    int before = -1;
    for (int y = 16; y < 112; ++y) {
        int length = 0;
        while (length < 128 && smooth.layers[0].pixels.pixel(length, y) == loom::kBlack)
            ++length;
        for (int x = length; x < 128; ++x)
            ASSERT_EQ(smooth.layers[0].pixels.pixel(x, y), loom::kWhite) << "only the two colours";
        steps = std::max(steps, before < 0 ? 0 : length - before);
        before = length;
    }
    EXPECT_LE(steps, 4) << "nearest pixels give steps of eight";
    // Single pixels in a regular pattern stay.
    loom::DocumentState checks = loom::DocumentState::create({8, 8}, loom::kWhite);
    for (int i = 0; i < 64; ++i) {
        if ((i % 8 + i / 8) % 2 == 0)
            checks.layers[0].pixels.setPixel(i % 8, i / 8, loom::kBlack);
    }
    state = checks;
    const loom::DocumentState large = resized("majority");
    for (int i = 0; i < 64; ++i)
        EXPECT_EQ(large.layers[0].pixels.pixel(i % 8 * 16 + 8, i / 8 * 16 + 8), checks.layers[0].pixels.pixel(i % 8, i / 8));
}

TEST(Kaleidoscope, RepeatsOneSectorAround)
{
    loom::DocumentState state = loom::DocumentState::create({40, 40}, loom::kWhite);
    std::mt19937 random(11);
    for (int i = 0; i < 1600; ++i)
        state.layers[0].pixels.setPixel(i % 40, i / 40, {static_cast<std::uint8_t>(random() % 256), 0, 0, 255});
    // Two mirrors: the lower right quarter in all four corners.
    const loom::DocumentState result = operations().run("transform.kaleidoscope", state, {{"mirrors", std::int64_t{2}}}).value();
    for (int y = 20; y < 40; ++y) {
        for (int x = 20; x < 40; ++x) {
            const loom::Rgba8 wanted = state.layers[0].pixels.pixel(x, y);
            ASSERT_EQ(result.layers[0].pixels.pixel(x, y), wanted);
            ASSERT_EQ(result.layers[0].pixels.pixel(39 - x, y), wanted);
            ASSERT_EQ(result.layers[0].pixels.pixel(x, 39 - y), wanted);
            ASSERT_EQ(result.layers[0].pixels.pixel(39 - x, 39 - y), wanted);
        }
    }
}

TEST(Kaleidoscope, MirrorsExactlyInAreasOfAnySize)
{
    for (const loom::Size size : {loom::Size{100, 101}, loom::Size{37, 64}}) {
        loom::DocumentState state = loom::DocumentState::create(size, loom::kWhite);
        std::mt19937 random(3);
        for (int y = 0; y < size.height; ++y) {
            for (int x = 0; x < size.width; ++x)
                state.layers[0].pixels.setPixel(x, y, {static_cast<std::uint8_t>(random() % 256), static_cast<std::uint8_t>(random() % 256), 0, 255});
        }
        const loom::DocumentState result = operations().run("transform.kaleidoscope", state, {{"mirrors", std::int64_t{4}}}).value();
        const auto at = [&](int x, int y) { return result.layers[0].pixels.pixel(x, y); };
        for (int y = 0; y < size.height; ++y) {
            for (int x = 0; x < size.width; ++x) {
                ASSERT_EQ(at(x, y), at(size.width - 1 - x, y)) << x << "," << y;
                ASSERT_EQ(at(x, y), at(x, size.height - 1 - y)) << x << "," << y;
            }
        }
    }
}

TEST(ResizeDesign, StrongReductionCountsManyColours)
{
    // 200 x 200 pixels become one: forty of a colour win against single ones.
    loom::DocumentState state = loom::DocumentState::create({400, 400}, loom::kWhite);
    for (int i = 0; i < 160000; ++i)
        state.layers[0].pixels.setPixel(i % 400, i / 400, {static_cast<std::uint8_t>(i % 251), static_cast<std::uint8_t>(i / 400 % 253), static_cast<std::uint8_t>(i % 7), 255});
    for (int y = 90; y < 110; ++y)
        state.layers[0].pixels.fillSpan(y, 90, 110, kInk);
    const loom::DocumentState small = operations().run("transform.canvasResize", state, {{"width", std::int64_t{2}}, {"height", std::int64_t{2}}, {"resampling", std::string("majority")}}).value();
    EXPECT_EQ(small.layers[0].pixels.pixel(0, 0), kInk);
}
