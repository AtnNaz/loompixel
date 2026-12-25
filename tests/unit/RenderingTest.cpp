#include "TestImages.h"
#include "document/Document.h"
#include "rendering/Compositor.h"
#include "rendering/SmallPicture.h"
#include "rendering/SoftwareRenderer.h"
#include "rendering/TilePyramid.h"
#include "rendering/ViewTransform.h"
#include "rendering/VisibleTiles.h"

#include <gtest/gtest.h>

#include <cmath>
#include <set>
#include <vector>

using namespace loom;

namespace {

constexpr auto kNoDeadline = TilePyramid::Clock::time_point::max();

std::vector<RenderTileKey> allTiles(const TilePyramid& pyramid, int level)
{
    std::vector<RenderTileKey> keys;
    const Size size = pyramid.levelSize(level);
    for (int y = 0; y * kRenderTileSize < size.height; ++y) {
        for (int x = 0; x * kRenderTileSize < size.width; ++x)
            keys.push_back({level, x, y});
    }
    return keys;
}

std::vector<RenderTileKey> tilesFor(const ViewTransform& view, const RapportLayout& layout)
{
    return distinctTiles(visibleInstances(view, layout));
}

std::vector<Rgba8> renderFrame(const DocumentState& state, const ViewTransform& view, const ViewStyle& style)
{
    const RapportLayout layout(state.rapport, state.size);
    TilePyramid pyramid;
    pyramid.setSource(&state);
    EXPECT_TRUE(pyramid.prepare(tilesFor(view, layout), kNoDeadline));
    std::vector<Rgba8> frame(static_cast<std::size_t>(view.viewport().area()));
    renderViewport(pyramid, view, layout, style, Rect::fromSize(view.viewport()), frame.data(), view.viewport().width);
    return frame;
}

ViewTransform viewOf(Size canvas, Size viewport, double zoom, PointF origin)
{
    ViewTransform view;
    view.setViewport(viewport);
    view.setCanvas(canvas);
    view.setZoom(zoom, {0, 0});
    view.setOrigin(origin);
    return view;
}

} // namespace

TEST(Compositor, SingleOpaqueLayerIsExact)
{
    DocumentState state = DocumentState::create({200, 200}, kTransparent);
    state.layers[0].pixels.setPixel(5, 5, {10, 20, 30, 77});
    state.layers[0].pixels.setPixel(6, 5, {10, 20, 30, 1});
    std::vector<Rgba8> out(200 * 200);
    compositeStraight(state, {0, 0, 200, 200}, out.data(), 200);
    EXPECT_EQ(out[5 * 200 + 5], (Rgba8{10, 20, 30, 77}));
    EXPECT_EQ(out[5 * 200 + 6], (Rgba8{10, 20, 30, 1}));
}

TEST(Compositor, MatchesFloatingPointReference)
{
    const DocumentState state = test::noisyDesign({300, 200});
    std::vector<Rgba8> out(300 * 200);
    compositeStraight(state, {0, 0, 300, 200}, out.data(), 300);
    for (int y = 0; y < 200; ++y) {
        for (int x = 0; x < 300; ++x) {
            const Rgba8 below = state.layers[0].pixels.pixel(x, y);
            const Rgba8 above = state.layers[1].pixels.pixel(x, y);
            const double a = above.a / 255.0 * 0.6;
            const double b = below.a / 255.0 * (1 - a);
            const double alpha = a + b;
            const Rgba8 got = out[static_cast<std::size_t>(y * 300 + x)];
            ASSERT_NEAR(got.a, alpha * 255.0, 1.01);
            if (alpha > 0.05) {
                ASSERT_NEAR(got.r, (above.r * a + below.r * b) / alpha, 2.01) << x << "," << y;
                ASSERT_NEAR(got.g, (above.g * a + below.g * b) / alpha, 2.01);
            }
        }
    }
}

TEST(Compositor, HiddenLayersAndOutsideAreTransparent)
{
    DocumentState state = DocumentState::create({10, 10}, kWhite);
    std::vector<Rgba8> out(20 * 20, kBlack);
    compositeStraight(state, {-5, -5, 20, 20}, out.data(), 20);
    EXPECT_EQ(out[0], kTransparent);
    EXPECT_EQ(out[5 * 20 + 5], kWhite);
    state.layers[0].visible = false;
    compositeStraight(state, {-5, -5, 20, 20}, out.data(), 20);
    EXPECT_EQ(out[5 * 20 + 5], kTransparent);
}

TEST(TilePyramid, PartialUpdatesEqualAFreshPyramid)
{
    // Odd dimensions exercise the canvas edge at every level.
    Document document(test::noisyDesign({1111, 777}));
    TilePyramid incremental;
    incremental.setSource(&document.state());
    for (int level = 0; level <= 4; ++level)
        ASSERT_TRUE(incremental.prepare(allTiles(incremental, level), kNoDeadline));

    std::mt19937 random(7);
    for (int round = 0; round < 12; ++round) {
        const Rect dirty{static_cast<int>(random() % 1100), static_cast<int>(random() % 760),
                         1 + static_cast<int>(random() % 300), 1 + static_cast<int>(random() % 9)};
        const auto edit = document.beginPixelEdit(2, "edit");
        for (int y = dirty.top(); y < dirty.bottom(); ++y)
            edit->fillSpan(y, dirty.left(), dirty.right(), {static_cast<std::uint8_t>(random()), 9, 200, 255});
        edit->commit();
        incremental.invalidate(dirty);

        TilePyramid fresh;
        fresh.setSource(&document.state());
        // Coarse first, so that stale finer tiles must not be used.
        for (int level = 4; level >= 0; --level) {
            const auto keys = allTiles(fresh, level);
            incremental.prepare(keys, kNoDeadline);
            fresh.prepare(keys, kNoDeadline);
            const Size size = fresh.levelSize(level);
            for (const RenderTileKey& key : keys) {
                const Rect valid = Rect{0, 0, kRenderTileSize, kRenderTileSize}.intersected(
                    {0, 0, size.width - key.x * kRenderTileSize, size.height - key.y * kRenderTileSize});
                for (int y = 0; y < valid.height; ++y) {
                    for (int x = 0; x < valid.width; ++x) {
                        const auto i = static_cast<std::size_t>(y * kRenderTileSize + x);
                        ASSERT_EQ((*incremental.find(key))[i], (*fresh.find(key))[i])
                            << "level " << level << " tile " << key.x << "," << key.y << " at " << x << "," << y;
                    }
                }
            }
        }
    }
}

TEST(TilePyramid, ReducedEdgePixelsStayOpaque)
{
    const DocumentState state = DocumentState::create({257, 129}, kWhite);
    TilePyramid pyramid;
    pyramid.setSource(&state);
    for (int level = 0; level <= kMaxPyramidLevel; ++level) {
        const auto keys = allTiles(pyramid, level);
        pyramid.prepare(keys, kNoDeadline);
        const Size size = pyramid.levelSize(level);
        const int x = (size.width - 1) % kRenderTileSize;
        const int y = (size.height - 1) % kRenderTileSize;
        EXPECT_EQ((*pyramid.find(keys.back()))[static_cast<std::size_t>(y * kRenderTileSize + x)], kWhite) << level;
    }
}

TEST(TilePyramid, ReportsOnlyTheChangedRegion)
{
    DocumentState state = DocumentState::create({600, 600}, kWhite);
    TilePyramid pyramid;
    pyramid.setSource(&state);
    const RenderTileKey key{0, 1, 1};
    pyramid.prepare({key}, kNoDeadline);
    EXPECT_EQ(pyramid.takeUpdatedRegion(key), (Rect{0, 0, 256, 256}));
    EXPECT_TRUE(pyramid.takeUpdatedRegion(key).isEmpty());
    pyramid.invalidate({250, 300, 20, 5});
    pyramid.prepare({key}, kNoDeadline);
    EXPECT_EQ(pyramid.takeUpdatedRegion(key), (Rect{0, 44, 14, 5}));
}

TEST(TilePyramid, FinishesOverSeveralFramesWhenOutOfTime)
{
    const DocumentState state = test::noisyDesign({4000, 4000});
    TilePyramid pyramid;
    pyramid.setSource(&state);
    const auto keys = allTiles(pyramid, 0);
    int frames = 1;
    while (!pyramid.prepare(keys, TilePyramid::Clock::time_point::min()))
        ASSERT_LE(++frames, static_cast<int>(keys.size()));
    for (const RenderTileKey& key : keys)
        EXPECT_TRUE(pyramid.find(key));
}

TEST(TilePyramid, EvictsOldTilesButNeverVisibleOnes)
{
    const DocumentState state = DocumentState::create({4096, 4096}, kWhite);
    TilePyramid pyramid(32);
    pyramid.setSource(&state);
    const auto all = allTiles(pyramid, 0);
    pyramid.prepare(all, kNoDeadline);
    EXPECT_EQ(pyramid.cachedTileCount(), all.size());
    pyramid.prepare({{0, 0, 0}}, kNoDeadline);
    EXPECT_LE(pyramid.cachedTileCount(), 32u);
    EXPECT_TRUE(pyramid.find({0, 0, 0}));
}

TEST(ViewTransform, ZoomKeepsTheAnchorInPlace)
{
    ViewTransform view = viewOf({2000, 2000}, {800, 600}, 1.0, {-500, -400});
    const PointF anchor{321, 234};
    const PointF before = view.toCanvas(anchor);
    for (int i = 0; i < 40; ++i)
        view.setZoom(view.zoom() * (i < 20 ? 1.13 : 1 / 1.13), anchor);
    const PointF after = view.toCanvas(anchor);
    EXPECT_NEAR(after.x, before.x, 1.0);
    EXPECT_NEAR(after.y, before.y, 1.0);
}

TEST(ViewTransform, CoordinatesRoundTrip)
{
    const ViewTransform view = viewOf({2000, 2000}, {800, 600}, 3.0, {-100, 50});
    const PointF device = view.toDevice({12.5, 7.25});
    const PointF back = view.toCanvas(device);
    EXPECT_NEAR(back.x, 12.5, 1e-9);
    EXPECT_NEAR(back.y, 7.25, 1e-9);
    EXPECT_EQ(view.pixelAt(view.toDevice({-0.5, 3.0})), (Point{-1, 3}));
}

TEST(ViewTransform, CanvasCannotLeaveTheViewport)
{
    ViewTransform view = viewOf({500, 500}, {800, 600}, 1.0, {0, 0});
    view.panBy(1e6, -1e6);
    EXPECT_FALSE(view.visibleRect().isEmpty());
    view.panBy(-1e7, 1e7);
    EXPECT_FALSE(view.visibleRect().isEmpty());
}

TEST(ViewTransform, ZoomStepsAreMonotonicAndBounded)
{
    double zoom = ViewTransform::kMinZoom;
    int steps = 0;
    while (zoom < ViewTransform::kMaxZoom) {
        const double next = ViewTransform::nextZoomStep(zoom);
        ASSERT_GT(next, zoom);
        ASSERT_DOUBLE_EQ(ViewTransform::previousZoomStep(next), zoom);
        zoom = next;
        ASSERT_LT(++steps, 100);
    }
    EXPECT_EQ(ViewTransform::nextZoomStep(ViewTransform::kMaxZoom), ViewTransform::kMaxZoom);
}

TEST(ViewTransform, FitShowsTheWholeCanvas)
{
    ViewTransform view;
    view.setViewport({800, 600});
    view.setCanvas({5000, 1000});
    view.fit(20);
    EXPECT_EQ(view.visibleRect(), (Rect{0, 0, 5000, 1000}));
    view.setCanvas({10, 10});
    view.fit(20);
    EXPECT_EQ(view.zoom(), std::floor(view.zoom()));
}

TEST(ViewTransform, PyramidLevelNeverMagnifiesReducedPixels)
{
    for (double zoom = ViewTransform::kMinZoom; zoom < 4.0; zoom *= 1.07) {
        const int level = viewOf({30000, 30000}, {800, 600}, zoom, {0, 0}).pyramidLevel();
        EXPECT_LE(zoom * (1 << level), 1.0 + (level == 0 ? 4.0 : 1e-12)) << zoom;
        if (level < kMaxPyramidLevel && zoom < 1.0) {
            EXPECT_GT(zoom * (2 << level), 1.0) << zoom;
        }
    }
}

TEST(SoftwareRenderer, ActualPixelsAreExact)
{
    DocumentState state = test::noisyDesign({500, 400});
    state.layers.pop_back();
    const ViewTransform view = viewOf(state.size, {600, 500}, 1.0, {50, 40});
    const ViewStyle style;
    const auto frame = renderFrame(state, view, style);
    for (int y = 0; y < 500; ++y) {
        for (int x = 0; x < 600; ++x) {
            const Rgba8 got = frame[static_cast<std::size_t>(y * 600 + x)];
            const Point p{x - 50, y - 40};
            if (!Rect::fromSize(state.size).contains(p))
                ASSERT_EQ(got, style.workspace);
            else if (const Rgba8 design = state.layers[0].pixels.pixel(p.x, p.y); design.a == 255)
                ASSERT_EQ(got, design) << x << "," << y;
            else
                ASSERT_TRUE(got == style.checkerLight || got == style.checkerDark);
        }
    }
}

TEST(SoftwareRenderer, MagnifiedPixelsAreExactSquares)
{
    DocumentState state = DocumentState::create({20, 20}, kWhite);
    state.layers[0].pixels.setPixel(3, 4, kBlack);
    const auto frame = renderFrame(state, viewOf(state.size, {200, 200}, 8.0, {10, 10}), {});
    for (int y = 0; y < 160; ++y) {
        for (int x = 0; x < 160; ++x) {
            const bool black = x / 8 == 3 && y / 8 == 4;
            ASSERT_EQ(frame[static_cast<std::size_t>((y + 10) * 200 + x + 10)], black ? kBlack : kWhite);
        }
    }
}

TEST(SoftwareRenderer, GridLinesCoverTheFirstPixelOfEachCell)
{
    const DocumentState state = DocumentState::create({20, 20}, kWhite);
    ViewStyle style;
    style.pixelGrid.visible = true;
    style.pixelGrid.color = kBlack;
    const ViewTransform view = viewOf(state.size, {200, 200}, 8.0, {0, 0});
    const auto frame = renderFrame(state, view, style);
    for (int x = 0; x < 160; ++x)
        ASSERT_EQ(frame[static_cast<std::size_t>(5 * 200 + x)], x % 8 == 0 ? kBlack : kWhite) << x;
    EXPECT_FALSE(style.pixelGrid.isDrawnAt(2.0));
}

TEST(SoftwareRenderer, PartialRedrawEqualsFullRedraw)
{
    Document document(test::noisyDesign({900, 700}));
    for (const double zoom : {0.21, 0.7, 1.0, 3.0, 12.0}) {
        ViewTransform view = viewOf(document.size(), {400, 300}, zoom, {-20, -10});
        ViewStyle style;
        style.pixelGrid.visible = true;
        const RapportLayout layout = RapportLayout::single(document.size());
        TilePyramid pyramid;
        pyramid.setSource(&document.state());
        pyramid.prepare(tilesFor(view, layout), kNoDeadline);
        std::vector<Rgba8> frame(400 * 300);
        renderViewport(pyramid, view, layout, style, {0, 0, 400, 300}, frame.data(), 400);

        const Rect dirty{20, 15, 9, 6};
        const auto edit = document.beginPixelEdit(2, "edit");
        for (int y = dirty.top(); y < dirty.bottom(); ++y)
            edit->fillSpan(y, dirty.left(), dirty.right(), {255, 0, static_cast<std::uint8_t>(zoom * 10), 255});
        edit->commit();
        pyramid.invalidate(dirty);
        pyramid.prepare(tilesFor(view, layout), kNoDeadline);
        renderViewport(pyramid, view, layout, style, view.deviceRegion(dirty), frame.data(), 400);
        EXPECT_TRUE(frame == renderFrame(document.state(), view, style)) << "zoom " << zoom;
    }
}

TEST(SmallPicture, IsTheMeanOfEveryArea)
{
    // Columns alternate between black and white; one quarter is transparent.
    DocumentState state = DocumentState::create({8, 4}, kWhite);
    for (int y = 0; y < 4; ++y) {
        for (int x = 0; x < 8; ++x)
            state.layers[0].pixels.setPixel(x, y, x < 2 && y < 2 ? kTransparent : x % 2 == 0 ? kBlack : kWhite);
    }
    const PixelImage small = smallPicture(state, {4, 100}).value();
    ASSERT_EQ(small.size, (Size{4, 2}));
    EXPECT_EQ(small.row(0)[0].a, 0);
    EXPECT_EQ(small.row(0)[1], (Rgba8{128, 128, 128, 255}));
    EXPECT_EQ(small.row(1)[0], (Rgba8{128, 128, 128, 255}));

    // Transparent parts take away from the opacity, not from the colour.
    const PixelImage tiny = smallPicture(state, {1, 1}).value();
    EXPECT_EQ(tiny.row(0)[0], (Rgba8{128, 128, 128, 223}));

    // What fits stays as it is; sizes that do not divide lose nothing.
    EXPECT_EQ(smallPicture(state, {50, 50}).value().size, (Size{8, 4}));
    EXPECT_EQ(smallPicture(DocumentState::create({1000, 7}, kBlack), {333, 333}).value().row(1)[332], kBlack);
    EXPECT_FALSE(smallPicture(state, {0, 5}).ok());
    EXPECT_EQ(smallPicture(state, {4, 4}, {{}, [] { return true; }}).error().code, ErrorCode::Cancelled);
}
