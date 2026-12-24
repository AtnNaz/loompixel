// Curves, polygons, shape and path tools, fill bucket.

#include "DrawingToolbox.h"

#include "brushes/FloodFill.h"
#include "curves/Curve.h"
#include "curves/Shapes.h"
#include "curves/TilePaint.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <limits>
#include <memory>
#include <string>
#include <utility>
#include <vector>

using namespace loom;
using namespace loom::drawing;
using loom::test::at;
using loom::test::kInk;
using loom::test::maskOf;
using loom::test::Picture;
using loom::test::Toolbox;

namespace {

PointerSample shifted(PointerSample sample)
{
    sample.shift = true;
    return sample;
}
PointerSample alted(PointerSample sample)
{
    sample.alt = true;
    return sample;
}

Picture draw(const SpanRegion& region)
{
    Picture rows;
    for (int y = region.clip().top(); y < region.clip().bottom(); ++y) {
        std::string row;
        for (int x = region.clip().left(); x < region.clip().right(); ++x)
            row += region.contains({x, y}) ? '#' : '.';
        rows.push_back(row);
    }
    return rows;
}

/// Distance of a point from a polyline.
double distanceTo(PointF p, const std::vector<PointF>& line)
{
    double best = std::numeric_limits<double>::max();
    for (std::size_t i = 1; i < line.size(); ++i) {
        const PointF a = line[i - 1];
        const PointF d{line[i].x - a.x, line[i].y - a.y};
        const double length = d.x * d.x + d.y * d.y;
        const double t = length > 0 ? std::clamp(((p.x - a.x) * d.x + (p.y - a.y) * d.y) / length, 0.0, 1.0) : 0.0;
        best = std::min(best, distance(p, {a.x + t * d.x, a.y + t * d.y}));
    }
    return best;
}

void expectThin(const std::vector<Point>& pixels)
{
    for (std::size_t i = 1; i < pixels.size(); ++i) {
        ASSERT_LE(std::abs(pixels[i].x - pixels[i - 1].x), 1);
        ASSERT_LE(std::abs(pixels[i].y - pixels[i - 1].y), 1);
        ASSERT_NE(pixels[i], pixels[i - 1]);
        if (i > 1) {
            ASSERT_FALSE(std::abs(pixels[i].x - pixels[i - 2].x) == 1 && std::abs(pixels[i].y - pixels[i - 2].y) == 1)
                << "doubled corner at " << pixels[i - 1].x << ", " << pixels[i - 1].y;
        }
    }
}

} // namespace

// ----------------------------------------------------------------- geometry

TEST(SpanRegion, MergesClipsAndCounts)
{
    SpanRegion region({0, 0, 20, 10});
    region.add(5, 3, 6);
    region.add(5, 10, 12);
    region.add(5, 6, 10); // closes the gap
    region.add(2, -5, 2);
    region.add(9, 18, 40);
    region.add(10, 0, 5);
    region.add(-1, 0, 5);
    region.add(4, 7, 7);
    region.normalize();
    EXPECT_EQ(region.row(5), (std::vector<SpanRegion::Span>{{3, 12}}));
    EXPECT_EQ(region.row(2), (std::vector<SpanRegion::Span>{{0, 2}}));
    EXPECT_TRUE(region.row(4).empty());
    EXPECT_TRUE(region.row(100).empty());
    EXPECT_EQ(region.area(), 9 + 2 + 2);
    EXPECT_EQ(region.bounds(), (Rect{0, 2, 20, 8}));
    region.clear();
    region.normalize();
    EXPECT_TRUE(region.isEmpty());
    EXPECT_EQ(region.bounds(), Rect{});
}

TEST(Curve, FlatteningKeepsTheError)
{
    const Cubic curve{{0, 0}, {900, 100}, {-600, 300}, {250, 400}};
    for (const double tolerance : {1.0, 0.05}) {
        std::vector<PointF> line{curve.p0};
        flatten(curve, tolerance, line);
        EXPECT_EQ(line.back(), curve.p3);
        for (int i = 0; i <= 5000; ++i) {
            const double t = i / 5000.0;
            const double s = 1 - t;
            const auto blend = [&](double a, double b, double c, double d) {
                return s * s * s * a + 3 * s * s * t * b + 3 * s * t * t * c + t * t * t * d;
            };
            ASSERT_LE(distanceTo({blend(curve.p0.x, curve.p1.x, curve.p2.x, curve.p3.x),
                                  blend(curve.p0.y, curve.p1.y, curve.p2.y, curve.p3.y)}, line),
                      tolerance * 1.001);
        }
    }
    std::vector<PointF> straight;
    flatten({{0, 0}, {1, 1}, {2, 2}, {3, 3}}, 0.05, straight);
    EXPECT_EQ(straight.size(), 1U);
}

TEST(Curve, SplinePassesThroughItsPointsSmoothly)
{
    const std::vector<PointF> points{{0, 0}, {10, 0}, {10, 0}, {11, 40}, {80, 5}};
    const std::vector<Cubic> spline = splineThrough(points, false);
    ASSERT_EQ(spline.size(), 3U) << "the repeated point is skipped";
    EXPECT_EQ(spline[0].p0, points[0]);
    EXPECT_EQ(spline[0].p3, points[1]);
    EXPECT_EQ(spline[1].p3, points[3]);
    EXPECT_EQ(spline[2].p3, points[4]);
    for (std::size_t i = 1; i < spline.size(); ++i) { // the same direction on both sides
        const PointF in{spline[i].p0.x - spline[i - 1].p2.x, spline[i].p0.y - spline[i - 1].p2.y};
        const PointF out{spline[i].p1.x - spline[i].p0.x, spline[i].p1.y - spline[i].p0.y};
        EXPECT_NEAR(in.x * out.y - in.y * out.x, 0.0, 1e-9);
        EXPECT_GT(in.x * out.x + in.y * out.y, 0.0);
    }
    EXPECT_EQ(splineThrough(points, true).size(), 4U);
    EXPECT_TRUE(splineThrough({{1, 1}, {1, 1}}, true).empty());
    EXPECT_EQ(splineThrough({{1, 1}, {5, 1}}, false).size(), 1U);
}

TEST(Curve, SmoothingKeepsTheEndsAndRemovesTheTremble)
{
    std::vector<PointF> trembling;
    for (int i = 0; i <= 200; ++i)
        trembling.push_back({double(i), i % 2 == 0 ? 10.0 : 14.0});
    EXPECT_EQ(smoothLine(trembling, 0.0, false), trembling);
    const std::vector<PointF> smooth = smoothLine(trembling, 6.0, false);
    EXPECT_EQ(smooth.front(), trembling.front());
    EXPECT_EQ(smooth.back(), trembling.back());
    for (const PointF p : smooth) {
        if (p.x > 30 && p.x < 170)
            EXPECT_NEAR(p.y, 12.0, 0.3);
    }
    const std::vector<PointF> square{{0, 0}, {40, 0}, {40, 40}, {0, 40}};
    for (const PointF p : smoothLine(square, 5.0, true)) {
        EXPECT_GE(p.x, -1e-9);
        EXPECT_LE(p.x, 40 + 1e-9);
        EXPECT_GT(distance(p, {0, 0}), 2.0) << "corners of a closed line are rounded";
    }
}

TEST(Curve, ThinLinesHaveNoGapsAndNoDoubledCorners)
{
    std::vector<PointF> circle;
    for (int i = 0; i < 400; ++i)
        circle.push_back({50.3 + 31.7 * std::cos(i * 0.0157079632), 49.8 + 31.7 * std::sin(i * 0.0157079632)});
    const std::vector<Point> pixels = thinLine(circle, true);
    expectThin(pixels);
    circle.push_back(circle.front());
    for (const Point p : pixels)
        EXPECT_LE(distanceTo({p.x + 0.5, p.y + 0.5}, circle), 0.75);

    EXPECT_EQ(thinLine({{0.5, 0.5}, {4.5, 0.5}}, false), (std::vector<Point>{{0, 0}, {1, 0}, {2, 0}, {3, 0}, {4, 0}}));
    EXPECT_EQ(thinLine({{2.5, 2.5}, {0.5, 0.5}}, false), (std::vector<Point>{{2, 2}, {1, 1}, {0, 0}}));
    EXPECT_EQ(thinLine({{2.2, 2.9}}, false), (std::vector<Point>{{2, 2}}));
    EXPECT_TRUE(thinLine({}, true).empty());
}

TEST(Polygon, FillsPixelsWhoseCentresAreInside)
{
    SpanRegion region({0, 0, 8, 6});
    fillPolygon(region, {{{1, 1}, {6, 1}, {6, 5}, {1, 5}}}, FillRule::NonZero);
    region.normalize();
    EXPECT_EQ(draw(region), (Picture{"........", ".#####..", ".#####..", ".#####..", ".#####..", "........"}));
}

TEST(Polygon, NeighboursNeitherOverlapNorLeaveGaps)
{
    // Two triangles that share a diagonal through pixel centres.
    SpanRegion upper({0, 0, 9, 9});
    SpanRegion lower({0, 0, 9, 9});
    fillPolygon(upper, {{{0, 0}, {9, 0}, {9, 9}}}, FillRule::NonZero);
    fillPolygon(lower, {{{0, 0}, {9, 9}, {0, 9}}}, FillRule::NonZero);
    upper.normalize();
    lower.normalize();
    EXPECT_EQ(upper.area() + lower.area(), 81);
    for (int i = 0; i < 81; ++i)
        EXPECT_NE(upper.contains({i % 9, i / 9}), lower.contains({i % 9, i / 9}));
}

TEST(Polygon, RulesDifferWhereTheOutlineOverlapsItself)
{
    const std::vector<std::vector<PointF>> nested{{{0, 0}, {7, 0}, {7, 7}, {0, 7}}, {{2, 2}, {5, 2}, {5, 5}, {2, 5}}};
    SpanRegion nonZero({0, 0, 7, 7});
    SpanRegion evenOdd({0, 0, 7, 7});
    fillPolygon(nonZero, nested, FillRule::NonZero);
    fillPolygon(evenOdd, nested, FillRule::EvenOdd);
    nonZero.normalize();
    evenOdd.normalize();
    EXPECT_EQ(nonZero.area(), 49);
    EXPECT_EQ(evenOdd.area(), 40);
    EXPECT_FALSE(evenOdd.contains({3, 3}));

    std::vector<std::vector<PointF>> hole = nested;
    std::reverse(hole[1].begin(), hole[1].end());
    SpanRegion opposite({0, 0, 7, 7});
    fillPolygon(opposite, hole, FillRule::NonZero);
    opposite.normalize();
    EXPECT_EQ(opposite.area(), 40) << "a contour in the opposite direction is a hole";
}

TEST(Ellipse, SmallOnesLookRight)
{
    const auto shape = [](Size size, int width) {
        SpanRegion region(Rect::fromSize(size));
        addEllipse(region, Rect::fromSize(size), width);
        region.normalize();
        return draw(region);
    };
    EXPECT_EQ(shape({1, 1}, 1), (Picture{"#"}));
    EXPECT_EQ(shape({2, 2}, 1), (Picture{"##", "##"}));
    EXPECT_EQ(shape({3, 3}, 1), (Picture{".#.", "#.#", ".#."}));
    EXPECT_EQ(shape({5, 5}, 1), (Picture{".###.", "#...#", "#...#", "#...#", ".###."}));
    EXPECT_EQ(shape({5, 5}, 0), (Picture{".###.", "#####", "#####", "#####", ".###."}));
    EXPECT_EQ(shape({6, 1}, 1), (Picture{"######"}));
    EXPECT_EQ(shape({7, 7}, 2), (Picture{"..###..", ".#####.", "###.###", "##...##", "###.###", ".#####.", "..###.."}));
}

TEST(Ellipse, IsMirrorSymmetricThinAndFillsItsBox)
{
    for (const Size size : {Size{2, 9}, Size{9, 2}, Size{40, 7}, Size{7, 40}, Size{61, 60}, Size{200, 33}, Size{128, 128}}) {
        const Rect box{3, 5, size.width, size.height};
        for (const int width : {1, 3, 0}) {
            SpanRegion region({0, 0, 210, 140});
            addEllipse(region, box, width);
            region.normalize();
            EXPECT_EQ(region.bounds(), box);
            for (int y = box.top(); y < box.bottom(); ++y) {
                for (int x = box.left(); x < box.right(); ++x) {
                    const bool inside = region.contains({x, y});
                    ASSERT_EQ(inside, region.contains({box.left() + box.right() - 1 - x, y}));
                    ASSERT_EQ(inside, region.contains({x, box.top() + box.bottom() - 1 - y}));
                }
            }
        }
        // The outline encloses exactly what the filled ellipse covers.
        SpanRegion outline({0, 0, 210, 140});
        SpanRegion filled({0, 0, 210, 140});
        addEllipse(outline, box, 1);
        addEllipse(filled, box, 0);
        outline.normalize();
        filled.normalize();
        for (int y = box.top(); y < box.bottom(); ++y) {
            ASSERT_EQ(filled.row(y).size(), 1U);
            EXPECT_EQ(filled.row(y).front().x0, outline.row(y).front().x0);
            EXPECT_EQ(filled.row(y).front().x1, outline.row(y).back().x1);
        }
    }
    SpanRegion circle({0, 0, 128, 128});
    addEllipse(circle, {0, 0, 128, 128}, 0);
    circle.normalize();
    EXPECT_NEAR(static_cast<double>(circle.area()), 3.14159265 * 64 * 64, 130.0);
}

TEST(Shapes, ConstraintsAndBoxes)
{
    EXPECT_EQ(constrainedTo45({10, 10}, {30, 13}), (Point{30, 10}));
    EXPECT_EQ(constrainedTo45({10, 10}, {12, -20}), (Point{10, -20}));
    EXPECT_EQ(constrainedTo45({10, 10}, {0, 18}), (Point{1, 19}));
    EXPECT_EQ(constrainedTo45({10, 10}, {10, 10}), (Point{10, 10}));
    EXPECT_EQ(dragBox({5, 5}, {2, 9}, false, false), (Rect{2, 5, 4, 5}));
    EXPECT_EQ(dragBox({5, 5}, {2, 9}, true, false), (Rect{1, 5, 5, 5}));
    EXPECT_EQ(dragBox({5, 5}, {7, 6}, false, true), (Rect{3, 4, 5, 3}));
}

// -------------------------------------------------------------- shape tools

TEST(ShapeTools, DrawExactPixels)
{
    Toolbox line(6, 4);
    line.drag("line", {at(0, 0), at(5, 0), at(3, 3)});
    EXPECT_EQ(line.picture(), (Picture{"#.....", ".#....", "..#...", "...#.."})) << "only the last position counts";

    Toolbox frame(7, 5);
    frame.drag("rectangle", {at(5, 4), at(1, 1)});
    EXPECT_EQ(frame.picture(), (Picture{".......", ".#####.", ".#...#.", ".#...#.", ".#####."}));

    Toolbox thick(7, 6);
    thick.drag("rectangle", {at(0, 0), at(6, 5)}, {{"width", std::int64_t{2}}});
    EXPECT_EQ(thick.picture(), (Picture{"#######", "#######", "##...##", "##...##", "#######", "#######"}));

    Toolbox solid(5, 4);
    solid.drag("filled-rectangle", {at(1, 1), at(2, 2)});
    EXPECT_EQ(solid.picture(), (Picture{".....", ".##..", ".##..", "....."}));

    Toolbox dot(3, 3);
    dot.drag("filled-ellipse", {at(1, 1)});
    EXPECT_EQ(dot.picture(), (Picture{"...", ".#.", "..."})) << "a click draws one pixel";
}

TEST(ShapeTools, ShiftAndAltConstrain)
{
    Toolbox line(9, 9);
    line.drag("line", {at(4, 4), shifted(alted(at(8, 5)))});
    EXPECT_EQ(line.picture()[4], "#########");
    EXPECT_EQ(line.inked(), 9);

    Toolbox square(9, 9);
    square.drag("filled-rectangle", {at(4, 4), shifted(alted(at(6, 3)))});
    EXPECT_EQ(square.inked(), 25);
    EXPECT_EQ(square.pixel(2, 2), kInk);
    EXPECT_EQ(square.pixel(6, 6), kInk);

    Toolbox circle(30, 30);
    circle.drag("ellipse", {at(2, 2), shifted(at(20, 9))});
    EXPECT_EQ(circle.pixel(2, 11), kInk);
    EXPECT_EQ(circle.pixel(20, 11), kInk);
    EXPECT_EQ(circle.pixel(11, 20), kInk);
}

TEST(ShapeTools, PolygonAndStar)
{
    Toolbox diamond(9, 9);
    diamond.drag("polygon", {at(0, 0), at(8, 8)}, {{"sides", std::int64_t{4}}});
    EXPECT_EQ(diamond.picture(), (Picture{"....#....", "...#.#...", "..#...#..", ".#.....#.", "#.......#", ".#.....#.",
                                          "..#...#..", "...#.#...", "....#...."}));
    Toolbox filled(9, 9);
    filled.drag("polygon", {at(0, 0), at(8, 8)}, {{"sides", std::int64_t{4}}, {"filled", true}});
    EXPECT_EQ(filled.inked(), 41);
    Toolbox turned(9, 9);
    turned.drag("polygon", {at(0, 0), at(8, 8)}, {{"sides", std::int64_t{4}}, {"rotation", 90.0}});
    EXPECT_EQ(turned.picture(), diamond.picture());

    Toolbox star(101, 101);
    star.drag("star", {at(0, 0), at(100, 100)}, {{"filled", true}, {"inner", std::int64_t{40}}});
    EXPECT_EQ(star.pixel(50, 0), kInk);
    EXPECT_EQ(star.pixel(50, 50), kInk);
    EXPECT_EQ(star.pixel(50, 99), kWhite) << "between two points";
    EXPECT_EQ(star.pixel(20, 10), kWhite);
    // Area of a five-pointed star: 5 r R sin 36 degrees, plus the outline.
    EXPECT_NEAR(star.inked(), 5 * 50 * 20 * 0.5878, 260);
}

TEST(ShapeTools, OneUndoStepAndCancel)
{
    Toolbox box(50, 50);
    const auto shape = box.begin("ellipse", at(5, 5));
    for (int i = 6; i < 45; ++i)
        shape->dragged(at(i, 50 - i));
    EXPECT_GT(box.inked(), 20);
    shape->cancel();
    EXPECT_EQ(box.inked(), 0);
    EXPECT_FALSE(box.document.canUndo());
    box.drag("ellipse", {at(5, 5), at(20, 20), at(40, 40)});
    ASSERT_TRUE(box.document.undo());
    EXPECT_EQ(box.inked(), 0);
    EXPECT_FALSE(box.document.canUndo());
}

TEST(ShapeTools, AbandonedShapesAreKept)
{
    // Changing the tool calls finish() without a release.
    Toolbox box(20, 20);
    const auto shape = box.begin("filled-rectangle", at(2, 2));
    shape->dragged(at(5, 5));
    shape->finish();
    EXPECT_EQ(box.inked(), 16);
}

TEST(ShapeTools, RespectSelectionAndLocks)
{
    DocumentState state = DocumentState::create({20, 20}, kWhite);
    state.selection = maskOf(state.size, {5, 5, 4, 4});
    Toolbox box(state);
    box.drag("filled-rectangle", {at(0, 0), at(19, 19)});
    EXPECT_EQ(box.inked(), 16);
    state.layers[0].locked = true;
    for (const char* id : {"brush", "symmetry-pencil", "fill", "line", "star", "path", "spline", "freehand"}) {
        Toolbox locked(state);
        EXPECT_FALSE(locked.begin(id, at(6, 6))) << id;
        EXPECT_EQ(locked.refusal, ToolRefusal::LayerLocked) << id;
        EXPECT_FALSE(locked.document.canUndo());
    }
}

TEST(ShapeTools, ContinueAcrossTheRepeat)
{
    DocumentState state = DocumentState::create({10, 8}, kWhite);
    state.rapport.drawAcross = true;
    Toolbox plain(state);
    plain.drag("line", {at(7, 2), at(12, 2)});
    EXPECT_EQ(plain.picture()[2], "###....###");
    state.rapport.shiftMode = RapportShift::HalfDrop;
    Toolbox dropped(state);
    dropped.drag("line", {at(7, 2), at(12, 2)});
    EXPECT_EQ(dropped.picture()[2], ".......###");
    EXPECT_EQ(dropped.picture()[6], "###.......") << "the next column lies half a height lower";
}

TEST(ShapeTools, LargeShapesShareTilesAndRespectTheSelection)
{
    // Too large to redraw while dragging: a guide stands in, and finish() draws.
    const Size size{6000, 5000};
    Toolbox box(size.width, size.height);
    const auto shape = box.begin("filled-rectangle", at(0, 0));
    shape->dragged(at(5899, 4999));
    EXPECT_FALSE(shape->overlay().isEmpty());
    EXPECT_EQ(box.pixel(100, 100), kWhite);
    shape->finish();
    EXPECT_TRUE(shape->overlay().paths.size() == 1);
    EXPECT_EQ(box.pixel(0, 0), kInk);
    EXPECT_EQ(box.pixel(5899, 4999), kInk);
    EXPECT_EQ(box.pixel(5900, 4999), kWhite);
    EXPECT_LT(box.document.activeLayer()->pixels.uniqueBytes(), 50 * kTileBytes);
    ASSERT_TRUE(box.document.undo());
    EXPECT_EQ(box.pixel(5899, 4999), kWhite);
    EXPECT_FALSE(box.document.canUndo());

    DocumentState state = DocumentState::create(size, kWhite);
    state.selection = maskOf(size, {1000, 1000, 10, 10});
    state.rapport.drawAcross = true;
    Toolbox selected(state);
    selected.drag("filled-ellipse", {at(3000, 100), at(9000, 5099)}); // wraps
    EXPECT_EQ(selected.pixel(1000, 1000), kInk);
    EXPECT_EQ(selected.pixel(1009, 1009), kInk);
    EXPECT_EQ(selected.pixel(1010, 1000), kWhite);
}

// --------------------------------------------------------------- path tools

TEST(PathTools, ClicksGiveStraightEdgesAndEnterEnds)
{
    Toolbox box(10, 6);
    const auto path = box.begin("path", at(1, 1));
    EXPECT_FALSE(path->released(at(1, 1)));
    path->hovered(at(8, 1));
    path->pressed(at(8, 1));
    EXPECT_FALSE(path->released(at(8, 1)));
    path->pressed(at(8, 4));
    EXPECT_FALSE(path->released(at(8, 4)));
    EXPECT_FALSE(box.document.isEditing()) << "undo and saving stay possible between clicks";
    EXPECT_EQ(path->overlay().handles.size(), 3U);
    path->finish();
    EXPECT_EQ(box.picture(), (Picture{"..........", ".########.", "........#.", "........#.", "........#.", ".........."}));
    ASSERT_TRUE(box.document.undo());
    EXPECT_FALSE(box.document.canUndo());
}

TEST(PathTools, DoubleClickEndsWithoutAnotherPoint)
{
    Toolbox box(10, 3);
    const auto path = box.begin("path", at(1, 1));
    EXPECT_FALSE(path->released(at(1, 1)));
    path->pressed(at(6, 1));
    EXPECT_FALSE(path->released(at(6, 1)));
    PointerSample second = at(6, 1);
    second.clicks = 2;
    path->pressed(second);
    EXPECT_EQ(path->overlay().handles.size(), 2U);
    EXPECT_TRUE(path->released(second));
    path->finish();
    EXPECT_EQ(box.picture()[1], ".######...");
}

TEST(PathTools, BackspaceTakesPointsBack)
{
    Toolbox box(10, 6);
    const auto path = box.begin("path", at(1, 1));
    path->released(at(1, 1));
    path->pressed(at(8, 1));
    path->released(at(8, 1));
    path->pressed(at(8, 5));
    path->released(at(8, 5));
    EXPECT_TRUE(path->removeLast());
    EXPECT_TRUE(path->removeLast());
    EXPECT_FALSE(path->removeLast());
    path->finish(); // a single point draws nothing
    EXPECT_EQ(box.inked(), 0);
    EXPECT_FALSE(box.document.canUndo());
}

TEST(PathTools, DraggingBendsThePath)
{
    Toolbox box(40, 40);
    const auto path = box.begin("path", at(5, 30));
    path->dragged(at(5, 10));
    EXPECT_FALSE(path->released(at(5, 10)));
    path->pressed(at(35, 30));
    path->dragged(at(35, 50)); // the handle on the near side points up
    EXPECT_FALSE(path->released(at(35, 50)));
    path->finish();
    // At its middle the curve is 3/4 of the handle length above the ends.
    EXPECT_EQ(box.pixel(20, 15), kInk);
    EXPECT_EQ(box.pixel(20, 30), kWhite);
    EXPECT_EQ(box.pixel(5, 30), kInk);
    EXPECT_EQ(box.pixel(35, 30), kInk);
    EXPECT_EQ(box.colorCount(), 2U);
}

TEST(PathTools, ClickOnTheFirstPointClosesAndFills)
{
    Toolbox box(12, 12);
    const auto path = box.begin("path", at(0, 0), {{"fill", std::string("nonzero")}});
    path->released(at(0, 0));
    for (const Point p : {Point{10, 0}, Point{10, 10}, Point{0, 10}}) {
        path->pressed(at(p.x, p.y));
        EXPECT_FALSE(path->released(at(p.x, p.y)));
    }
    path->pressed(at(0, 0));
    EXPECT_TRUE(path->released(at(0, 0)));
    path->finish();
    EXPECT_EQ(box.inked(), 121);
}

TEST(PathTools, EvenOddLeavesTheMiddleOfAPentagramEmpty)
{
    const auto pentagram = [](const char* rule) {
        Toolbox box(100, 100);
        std::unique_ptr<ToolInteraction> path;
        for (const Point p : {Point{50, 2}, Point{78, 90}, Point{4, 35}, Point{96, 35}, Point{22, 90}}) {
            if (path)
                path->pressed(at(p.x, p.y));
            else
                path = box.begin("path", at(p.x, p.y), {{"fill", std::string(rule)}});
            path->released(at(p.x, p.y));
        }
        path->finish();
        EXPECT_EQ(box.pixel(50, 20), kInk);
        return box.pixel(50, 50);
    };
    EXPECT_EQ(pentagram("nonzero"), kInk);
    EXPECT_EQ(pentagram("evenodd"), kWhite);
    EXPECT_EQ(pentagram("nonzero"), kInk);
}

TEST(PathTools, SplineGoesThroughTheClickedPoints)
{
    const std::vector<Point> points{{5, 40}, {20, 8}, {33, 41}, {60, 20}};
    for (const bool closed : {false, true}) {
        Toolbox box(70, 50);
        const auto curve = box.begin("spline", at(points[0].x, points[0].y), {{"closed", closed}});
        curve->released(at(points[0].x, points[0].y));
        for (std::size_t i = 1; i < points.size(); ++i) {
            curve->pressed(at(points[i].x, points[i].y));
            EXPECT_FALSE(curve->released(at(points[i].x, points[i].y)));
        }
        curve->finish();
        // A clicked pixel may be left out where it would double a corner.
        for (const Point p : points) {
            EXPECT_TRUE(box.pixel(p.x, p.y) == kInk
                        || (box.pixel(p.x - 1, p.y) == kInk || box.pixel(p.x + 1, p.y) == kInk))
                << p.x << ' ' << p.y;
        }
        EXPECT_EQ(box.colorCount(), 2U);
    }
}

TEST(PathTools, FreehandFollowsThePointerAndSmooths)
{
    std::vector<PointerSample> samples;
    for (int i = 0; i <= 90; ++i)
        samples.push_back(at(5 + i, i % 2 == 0 ? 20 : 26));
    Toolbox raw(100, 50);
    raw.drag("freehand", samples, {{"smoothing", std::int64_t{0}}});
    EXPECT_EQ(raw.pixel(50, 26), kInk);
    EXPECT_EQ(raw.pixel(50, 20), kWhite);
    EXPECT_EQ(raw.pixel(51, 20), kInk);

    Toolbox smooth(100, 50);
    smooth.drag("freehand", samples, {{"smoothing", std::int64_t{40}}});
    EXPECT_EQ(smooth.pixel(5, 20), kInk) << "the ends stay in place";
    EXPECT_EQ(smooth.pixel(95, 20), kInk);
    for (int x = 40; x < 60; ++x)
        EXPECT_TRUE(smooth.pixel(x, 22) == kInk || smooth.pixel(x, 23) == kInk) << x;
    ASSERT_TRUE(smooth.document.undo());
    EXPECT_FALSE(smooth.document.canUndo());

    Toolbox dot(100, 50);
    dot.drag("freehand", {at(7, 7)});
    EXPECT_EQ(dot.inked(), 1);
}

// --------------------------------------------------------------------- fill

TEST(Fill, StopsAtOtherColoursAndDiagonals)
{
    DocumentState state = DocumentState::create({7, 5}, kWhite);
    for (int i = 0; i < 5; ++i)
        state.layers[0].pixels.setPixel(i + 1, i, kBlack);
    Toolbox box(state);
    box.drag("fill", {at(0, 4)});
    EXPECT_EQ(box.picture(), (Picture{"#?.....", "##?....", "###?...", "####?..", "#####?."}));
    ASSERT_TRUE(box.document.undo());
    EXPECT_EQ(box.inked(), 0);
}

TEST(Fill, FollowsNarrowWindingPathsAcrossTiles)
{
    // A corridor one pixel wide that sweeps to and fro over several tiles.
    const Size size{401, 301};
    DocumentState state = DocumentState::create(size, kWhite);
    TileGrid& pixels = state.layers[0].pixels;
    for (int y = 1; y < size.height; y += 2) {
        pixels.fillSpan(y, 0, size.width, kBlack);
        pixels.setPixel(y % 4 == 1 ? size.width - 1 : 0, y, kWhite);
    }
    pixels.setPixel(200, 150, kBlack); // blocks the corridor half way
    const auto filled = floodFill(state, {0, 0}, {}, {kInk, nullptr});
    ASSERT_TRUE(filled);
    const TileGrid& result = filled->layers[0].pixels;
    // Row 150 is the 76th of the corridor and runs from right to left.
    for (int y = 0; y < size.height; y += 2) {
        for (int x = 0; x < size.width; ++x) {
            const bool reached = y < 150 || (y == 150 && x > 200);
            ASSERT_EQ(result.pixel(x, y), x == 200 && y == 150 ? kBlack : reached ? kInk : kWhite) << x << ' ' << y;
        }
    }
}

TEST(Fill, AgreesWithASimpleFloodFillOnNoise)
{
    const Size size{300, 270};
    DocumentState state = DocumentState::create(size, kWhite);
    unsigned random = 7;
    for (int y = 0; y < size.height; ++y) {
        for (int x = 0; x < size.width; ++x) {
            random = random * 1103515245u + 12345u;
            if ((random >> 16) % 100 < 38)
                state.layers[0].pixels.setPixel(x, y, kBlack);
        }
    }
    const Point seed{150, 130};
    state.layers[0].pixels.setPixel(seed.x, seed.y, kWhite);
    TileGrid expected = state.layers[0].pixels;
    std::vector<Point> stack{seed};
    while (!stack.empty()) {
        const Point p = stack.back();
        stack.pop_back();
        if (expected.bounds().contains(p) && expected.pixel(p.x, p.y) == kWhite) {
            expected.setPixel(p.x, p.y, kInk);
            for (const Point next : {Point{p.x + 1, p.y}, Point{p.x - 1, p.y}, Point{p.x, p.y + 1}, Point{p.x, p.y - 1}})
                stack.push_back(next);
        }
    }
    const auto filled = floodFill(state, seed, {}, {kInk, nullptr});
    ASSERT_TRUE(filled);
    for (int y = 0; y < size.height; ++y) {
        for (int x = 0; x < size.width; ++x)
            ASSERT_EQ(filled->layers[0].pixels.pixel(x, y), expected.pixel(x, y)) << x << ' ' << y;
    }
}

TEST(Fill, ToleranceAndContiguity)
{
    DocumentState state = DocumentState::create({6, 1}, {100, 100, 100, 255});
    TileGrid& pixels = state.layers[0].pixels;
    pixels.setPixel(1, 0, {110, 100, 95, 255});
    pixels.setPixel(2, 0, {111, 100, 100, 255});
    pixels.setPixel(4, 0, kTransparent);
    const auto row = [&](const FloodFillOptions& options) {
        const auto filled = floodFill(state, {0, 0}, options, {kInk, nullptr});
        std::string text;
        for (int x = 0; x < 6; ++x)
            text += filled->layers[0].pixels.pixel(x, 0) == kInk ? '#' : '.';
        return text;
    };
    EXPECT_EQ(row({0, true, false}), "#.....");
    EXPECT_EQ(row({10, true, false}), "##....");
    EXPECT_EQ(row({11, true, false}), "####..");
    EXPECT_EQ(row({0, false, false}), "#..#.#");
    EXPECT_EQ(row({255, true, false}), "######");
}

TEST(Fill, SelectionBoundsTheAreaAndSoftEdgesMix)
{
    DocumentState state = DocumentState::create({200, 20}, kWhite);
    auto mask = std::make_shared<MaskGrid>(state.size);
    for (int y = 5; y < 10; ++y) {
        mask->fillSpan(y, 100, 150, 255);
        mask->fillSpan(y, 150, 151, 128);
        mask->fillSpan(y, 160, 170, 255);
    }
    state.selection = mask;
    Toolbox box(state);
    box.drag("fill", {at(110, 7)});
    EXPECT_EQ(box.inked(), 50 * 5) << "the other selected area is not connected";
    EXPECT_EQ(box.pixel(150, 7), mixColors(kWhite, kInk, 128));
    EXPECT_EQ(box.pixel(151, 7), kWhite);
    box.drag("fill", {at(20, 7)});
    EXPECT_EQ(box.refusal, ToolRefusal::NothingSelected);
    EXPECT_EQ(box.inked(), 250);
}

TEST(Fill, PatternRepeatsFromTheCanvasOrigin)
{
    auto pattern = std::make_shared<PixelImage>(Size{3, 2}, kInk);
    pattern->row(0)[1] = kBlack;
    pattern->row(1)[2] = kTransparent;
    Toolbox box(200, 140);
    box.pattern = pattern;
    box.drag("fill", {at(130, 129)}, {{"source", std::string("pattern")}});
    for (int y = 0; y < 140; ++y) {
        for (int x = 0; x < 200; ++x) {
            const Rgba8 expected = pattern->at(x % 3, y % 2);
            ASSERT_EQ(box.pixel(x, y), expected.a == 0 ? kWhite : expected);
        }
    }
    Toolbox none(20, 20);
    EXPECT_FALSE(none.begin("fill", at(1, 1), {{"source", std::string("pattern")}}));
    EXPECT_EQ(none.refusal, ToolRefusal::NoPattern);
}

TEST(Fill, CanLookAtAllLayers)
{
    DocumentState state = DocumentState::create({10, 1}, kWhite);
    state.layers[0].pixels.setPixel(6, 0, kBlack);
    Layer upper = state.layers[0];
    upper.id = 2;
    upper.pixels = TileGrid(state.size);
    state.layers.push_back(upper);
    state.activeLayer = 2;
    Toolbox own(state);
    own.drag("fill", {at(0, 0)});
    EXPECT_EQ(own.picture(kTransparent)[0], "##########");
    Toolbox all(state);
    all.drag("fill", {at(0, 0)}, {{"allLayers", true}});
    EXPECT_EQ(all.picture(kTransparent)[0], "######....");
    EXPECT_EQ(all.document.state().layers[0].pixels.pixel(0, 0), kWhite);
}

TEST(Fill, GoesOnAcrossTheRepeat)
{
    DocumentState state = DocumentState::create({150, 140}, kWhite);
    state.layers[0].pixels.fillSpan(0, 0, 150, kBlack);
    for (int y = 0; y < 140; ++y)
        state.layers[0].pixels.fillSpan(y, 40, 42, kBlack);
    for (int y = 0; y < 140; ++y)
        state.layers[0].pixels.setPixel(100, y, kBlack);
    Toolbox plain(state);
    plain.drag("fill", {at(10, 70)});
    EXPECT_EQ(plain.pixel(120, 70), kWhite);
    state.rapport.drawAcross = true;
    Toolbox across(state);
    across.drag("fill", {at(10, 70)});
    EXPECT_EQ(across.pixel(39, 139), kInk);
    EXPECT_EQ(across.pixel(149, 1), kInk);
    EXPECT_EQ(across.pixel(101, 70), kInk);
    EXPECT_EQ(across.pixel(70, 70), kWhite);
    across.drag("fill", {at(70 - 150, 70)}); // a click on the repeat to the left
    EXPECT_EQ(across.pixel(70, 70), kInk);
}

TEST(Fill, LargeCanvasSharesItsTiles)
{
    DocumentState state = DocumentState::create({8192, 8192}, kWhite);
    for (int i = 0; i < 8192; ++i)
        state.layers[0].pixels.setPixel(i, i, kBlack);
    Toolbox box(state);
    box.drag("fill", {at(5, 8000)});
    EXPECT_EQ(box.pixel(0, 1), kInk);
    EXPECT_EQ(box.pixel(8190, 8191), kInk);
    EXPECT_EQ(box.pixel(8191, 8190), kWhite);
    EXPECT_EQ(box.pixel(8191, 0), kWhite);
    EXPECT_LE(box.document.activeLayer()->pixels.uniqueBytes(), 70 * kTileBytes);
}

TEST(Fill, NothingHappensOutsideTheCanvas)
{
    Toolbox box(20, 20);
    box.drag("fill", {at(-3, 5)});
    EXPECT_FALSE(box.document.canUndo());
    box.color = kWhite;
    box.drag("fill", {at(3, 5)});
    EXPECT_FALSE(box.document.canUndo()) << "the area already has the colour";
}
