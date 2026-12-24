#include "curves/Shapes.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <numbers>

namespace loom::drawing {
namespace {

/// A quarter of a thin ellipse as offsets from the top left corner of its box,
/// from the left side up to the top.
std::vector<Point> ellipseQuarter(Size size)
{
    const double a = (size.width - 1) / 2.0;
    const double b = (size.height - 1) / 2.0;
    const int middle = (size.width - 1) / 2;
    const int level = (size.height - 1) / 2;
    std::vector<Point> path{{0, level}};
    if (a > 0.0 && b > 0.0) {
        // Steep part: one pixel in each row. Flat part: one in each column.
        for (int row = level; row >= 0; --row) {
            const double v = b - row;
            const double u = a * std::sqrt(std::max(0.0, 1.0 - (v / b) * (v / b)));
            if (u * b * b < v * a * a)
                break;
            path.push_back({std::clamp(static_cast<int>(std::lround(a - u)), 0, middle), row});
        }
        for (int column = 0; column <= middle; ++column) {
            const double u = a - column;
            const double v = b * std::sqrt(std::max(0.0, 1.0 - (u / a) * (u / a)));
            if (v * a * a > u * b * b)
                path.push_back({column, std::clamp(static_cast<int>(std::lround(b - v)), 0, level)});
        }
    }
    path.push_back({middle, 0});
    return joinPixels(path, false);
}

/// For each row of the upper half, the first column inside the ellipse.
std::vector<int> ellipseInsets(Size size)
{
    std::vector<int> insets(static_cast<std::size_t>((size.height + 1) / 2), size.width);
    for (const Point p : ellipseQuarter(size)) {
        int& inset = insets[static_cast<std::size_t>(p.y)];
        inset = std::min(inset, p.x);
    }
    return insets;
}

std::vector<PointF> cornersInBox(const Rect& box, const std::vector<double>& radii, double rotation)
{
    const PointF center{box.x + box.width / 2.0, box.y + box.height / 2.0};
    const double a = (box.width - 1) / 2.0;
    const double b = (box.height - 1) / 2.0;
    std::vector<PointF> corners;
    for (std::size_t i = 0; i < radii.size(); ++i) {
        const double degrees = rotation - 90.0 + 360.0 * static_cast<double>(i) / static_cast<double>(radii.size());
        const Rotation turn = Rotation::ofDegrees(degrees);
        corners.push_back({center.x + a * radii[i] * turn.cosine, center.y + b * radii[i] * turn.sine});
    }
    return corners;
}

} // namespace

void fillPolygon(SpanRegion& region, const std::vector<std::vector<PointF>>& contours, FillRule rule)
{
    struct Crossing {
        double x;
        int direction;
    };
    const Rect clip = region.clip();
    /// Calls visit(from, to, direction, first row, row after the last one).
    const auto forEachEdge = [&](const auto& visit) {
        for (const std::vector<PointF>& contour : contours) {
            for (std::size_t i = 0; i < contour.size(); ++i) {
                PointF from = contour[i];
                PointF to = contour[(i + 1) % contour.size()];
                const int direction = from.y < to.y ? 1 : -1;
                if (direction < 0)
                    std::swap(from, to);
                // Rows whose centre line crosses the edge.
                const double first = std::max(std::ceil(from.y - 0.5), double(clip.top()));
                const double last = std::min(std::ceil(to.y - 0.5), double(clip.bottom()));
                if (first < last)
                    visit(from, to, direction, static_cast<int>(first), static_cast<int>(last));
            }
        }
    };
    int top = clip.bottom();
    int bottom = clip.top();
    forEachEdge([&](PointF, PointF, int, int first, int last) {
        top = std::min(top, first);
        bottom = std::max(bottom, last);
    });
    if (top >= bottom)
        return;

    // The crossings of all rows in one array; starts[r] is where row r begins.
    std::vector<std::size_t> starts(static_cast<std::size_t>(bottom - top) + 1, 0);
    forEachEdge([&](PointF, PointF, int, int first, int last) {
        for (int y = first; y < last; ++y)
            ++starts[static_cast<std::size_t>(y - top) + 1];
    });
    for (std::size_t i = 1; i < starts.size(); ++i)
        starts[i] += starts[i - 1];
    std::vector<Crossing> crossings(starts.back());
    std::vector<std::size_t> next(starts.begin(), starts.end() - 1);
    forEachEdge([&](PointF from, PointF to, int direction, int first, int last) {
        const double slope = (to.x - from.x) / (to.y - from.y);
        for (int y = first; y < last; ++y) {
            const double x = from.x + (y + 0.5 - from.y) * slope;
            crossings[next[static_cast<std::size_t>(y - top)]++] = {x, direction};
        }
    });
    const auto column = [&](double x) {
        return static_cast<int>(std::clamp(std::ceil(x - 0.5), double(clip.left()), double(clip.right())));
    };
    for (int y = top; y < bottom; ++y) {
        const auto row = static_cast<std::size_t>(y - top);
        const auto begin = crossings.begin() + static_cast<std::ptrdiff_t>(starts[row]);
        const auto end = crossings.begin() + static_cast<std::ptrdiff_t>(starts[row + 1]);
        std::sort(begin, end, [](const Crossing& p, const Crossing& q) { return p.x < q.x; });
        int winding = 0;
        for (auto it = begin; it != end && it + 1 != end; ++it) {
            winding += rule == FillRule::NonZero ? it->direction : 1;
            if (rule == FillRule::NonZero ? winding != 0 : winding % 2 != 0)
                region.add(y, column(it->x), column((it + 1)->x));
        }
    }
}

void strokePixels(SpanRegion& region, const std::vector<Point>& pixels, int width)
{
    if (width <= 1) {
        for (const Point p : pixels)
            region.add(p);
        return;
    }
    const BrushStamp stamp({width, BrushShape::Round});
    for (const Point p : pixels)
        region.add(stamp, p);
}

void addRectangle(SpanRegion& region, const Rect& box, int width)
{
    if (box.isEmpty())
        return;
    const bool solid = width <= 0 || 2 * std::int64_t{width} >= std::min(box.width, box.height);
    const int first = std::max(box.top(), region.clip().top());
    const int last = std::min(box.bottom(), region.clip().bottom());
    for (int y = first; y < last; ++y) {
        if (solid || y < box.top() + width || y >= box.bottom() - width) {
            region.add(y, box.left(), box.right());
        } else {
            region.add(y, box.left(), box.left() + width);
            region.add(y, box.right() - width, box.right());
        }
    }
}

void addEllipse(SpanRegion& region, const Rect& box, int width)
{
    if (box.isEmpty())
        return;
    if (width == 1) {
        for (const Point p : ellipseQuarter(box.size())) {
            for (const int x : {box.left() + p.x, box.right() - 1 - p.x}) {
                region.add({x, box.top() + p.y});
                region.add({x, box.bottom() - 1 - p.y});
            }
        }
        return;
    }
    const std::vector<int> outer = ellipseInsets(box.size());
    std::vector<int> inner;
    Rect hole;
    if (width > 0 && 2 * std::int64_t{width} < std::min(box.width, box.height)) {
        hole = {box.x + width, box.y + width, box.width - 2 * width, box.height - 2 * width};
        inner = ellipseInsets(hole.size());
    }
    const auto insetAt = [](const std::vector<int>& insets, int row, int height) {
        return insets[static_cast<std::size_t>(std::min(row, height - 1 - row))];
    };
    const int first = std::max(box.top(), region.clip().top());
    const int last = std::min(box.bottom(), region.clip().bottom());
    for (int y = first; y < last; ++y) {
        const int inset = insetAt(outer, y - box.y, box.height);
        if (y < hole.top() || y >= hole.bottom()) {
            region.add(y, box.left() + inset, box.right() - inset);
        } else {
            const int gap = insetAt(inner, y - hole.y, hole.height);
            region.add(y, box.left() + inset, hole.left() + gap);
            region.add(y, hole.right() - gap, box.right() - inset);
        }
    }
}

std::vector<PointF> polygonCorners(const Rect& box, int sides, double rotation)
{
    return cornersInBox(box, std::vector<double>(static_cast<std::size_t>(std::max(sides, 3)), 1.0), rotation);
}

std::vector<PointF> starCorners(const Rect& box, int points, double inner, double rotation)
{
    std::vector<double> radii;
    for (int i = 0; i < std::max(points, 2); ++i) {
        radii.push_back(1.0);
        radii.push_back(inner);
    }
    return cornersInBox(box, radii, rotation);
}

void addPolygon(SpanRegion& region, const std::vector<PointF>& corners, int width, bool filled)
{
    if (corners.empty())
        return;
    for (std::size_t i = 0; i < corners.size(); ++i)
        strokePixels(region, thinLine({corners[i], corners[(i + 1) % corners.size()]}, false), width);
    if (filled)
        fillPolygon(region, {corners}, FillRule::NonZero);
}

Point constrainedTo45(Point from, Point to)
{
    const int dx = to.x - from.x;
    const int dy = to.y - from.y;
    const int across = std::abs(dx);
    const int down = std::abs(dy);
    const double limit = std::numbers::sqrt2 - 1.0; // tangent of 22.5 degrees
    if (down <= across * limit)
        return {to.x, from.y};
    if (across <= down * limit)
        return {from.x, to.y};
    const int length = (across + down + 1) / 2;
    return {from.x + (dx < 0 ? -length : length), from.y + (dy < 0 ? -length : length)};
}

Rect dragBox(Point from, Point to, bool square, bool fromCenter)
{
    int dx = to.x - from.x;
    int dy = to.y - from.y;
    if (square) {
        const int side = std::max(std::abs(dx), std::abs(dy));
        dx = dx < 0 ? -side : side;
        dy = dy < 0 ? -side : side;
    }
    const Point first = fromCenter ? Point{from.x - dx, from.y - dy} : from;
    const Point second{from.x + dx, from.y + dy};
    return Rect::fromEdges(std::min(first.x, second.x), std::min(first.y, second.y), std::max(first.x, second.x) + 1,
                           std::max(first.y, second.y) + 1);
}

} // namespace loom::drawing
