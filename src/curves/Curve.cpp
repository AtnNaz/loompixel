#include "curves/Curve.h"

#include "tools/Tool.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdlib>
#include <numbers>

namespace loom::drawing {
namespace {

PointF mix(PointF a, PointF b, double t) { return {a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t}; }

Point pixelOf(PointF p) { return {static_cast<int>(std::floor(p.x)), static_cast<int>(std::floor(p.y))}; }

bool isDiagonal(Point a, Point b) { return std::abs(a.x - b.x) == 1 && std::abs(a.y - b.y) == 1; }

/// Whether `corner` only thickens the diagonal step from a to b.
bool isDoubled(Point a, Point corner, Point b)
{
    return isDiagonal(a, b) && std::abs(a.x - corner.x) + std::abs(a.y - corner.y) == 1
        && std::abs(b.x - corner.x) + std::abs(b.y - corner.y) == 1;
}

/// Bézier control point next to `p`, whose neighbours are `before` and `after`,
/// on the side of `after`.
PointF tangentPoint(PointF before, PointF p, PointF after)
{
    const double d1 = std::sqrt(distance(before, p));
    const double d2 = std::sqrt(distance(p, after));
    const double divisor = 3.0 * d1 * (d1 + d2);
    const double middle = 2.0 * d1 * d1 + 3.0 * d1 * d2 + d2 * d2;
    return {(d1 * d1 * after.x - d2 * d2 * before.x + middle * p.x) / divisor,
            (d1 * d1 * after.y - d2 * d2 * before.y + middle * p.y) / divisor};
}

PointF reflected(PointF about, PointF p) { return {2.0 * about.x - p.x, 2.0 * about.y - p.y}; }

std::vector<PointF> withoutRepeats(const std::vector<PointF>& points, bool closed)
{
    std::vector<PointF> result;
    for (const PointF p : points) {
        if (result.empty() || distance(result.back(), p) > 1e-6)
            result.push_back(p);
    }
    while (closed && result.size() > 1 && distance(result.front(), result.back()) <= 1e-6)
        result.pop_back();
    return result;
}

} // namespace

Rotation Rotation::ofDegrees(double degrees)
{
    const double turn = std::fmod(degrees, 360.0);
    const double quarters = turn / 90.0;
    if (quarters == std::floor(quarters)) {
        constexpr double kCosine[] = {1.0, 0.0, -1.0, 0.0};
        const int index = (static_cast<int>(quarters) + 4) % 4;
        return {kCosine[index], kCosine[(index + 3) % 4]};
    }
    const double angle = turn * std::numbers::pi / 180.0;
    return {std::cos(angle), std::sin(angle)};
}

double distance(PointF a, PointF b) { return std::hypot(b.x - a.x, b.y - a.y); }

void flatten(const Cubic& curve, double tolerance, std::vector<PointF>& out)
{
    // Wang's bound: this many equal steps keep the error below the tolerance.
    const auto bend = [](PointF a, PointF b, PointF c) { return std::hypot(a.x - 2 * b.x + c.x, a.y - 2 * b.y + c.y); };
    const double most = std::max(bend(curve.p0, curve.p1, curve.p2), bend(curve.p1, curve.p2, curve.p3));
    const double wanted = std::ceil(std::sqrt(0.75 * most / std::max(tolerance, 1e-6)));
    const int steps = static_cast<int>(std::clamp(wanted, 1.0, 65536.0));
    for (int i = 1; i < steps; ++i) {
        const double t = static_cast<double>(i) / steps;
        const double s = 1.0 - t;
        const double a = s * s * s;
        const double b = 3.0 * s * s * t;
        const double c = 3.0 * s * t * t;
        const double d = t * t * t;
        out.push_back({a * curve.p0.x + b * curve.p1.x + c * curve.p2.x + d * curve.p3.x,
                       a * curve.p0.y + b * curve.p1.y + c * curve.p2.y + d * curve.p3.y});
    }
    out.push_back(curve.p3);
}

std::vector<Cubic> splineThrough(const std::vector<PointF>& points, bool closed)
{
    const std::vector<PointF> p = withoutRepeats(points, closed);
    std::vector<Cubic> result;
    const std::size_t count = p.size();
    if (count < 2)
        return result;
    closed = closed && count > 2;
    const std::size_t segments = closed ? count : count - 1;
    for (std::size_t i = 0; i < segments; ++i) {
        const PointF from = p[i];
        const PointF to = p[(i + 1) % count];
        const PointF before = i > 0 ? p[i - 1] : closed ? p[count - 1] : reflected(from, to);
        const PointF after = i + 2 < count ? p[i + 2] : closed ? p[(i + 2) % count] : reflected(to, from);
        result.push_back({from, tangentPoint(before, from, to), tangentPoint(after, to, from), to});
    }
    return result;
}

std::vector<PointF> smoothLine(const std::vector<PointF>& points, double sigma, bool closed)
{
    std::vector<PointF> line = withoutRepeats(points, closed);
    if (!(sigma > 0.0) || line.size() < 3)
        return line;
    if (closed)
        line.push_back(line.front());

    // Points at even distances along the line.
    double length = 0.0;
    for (std::size_t i = 1; i < line.size(); ++i)
        length += distance(line[i - 1], line[i]);
    const double wantedStep = std::max(1.0, sigma / 4.0);
    const auto steps = static_cast<std::ptrdiff_t>(std::max(2.0, std::ceil(length / wantedStep)));
    const double step = length / static_cast<double>(steps);
    std::vector<PointF> even;
    even.reserve(static_cast<std::size_t>(steps) + 1);
    std::size_t segment = 1;
    double passed = 0.0; // length up to line[segment - 1]
    for (std::ptrdiff_t i = 0; i < steps; ++i) {
        const double at = step * static_cast<double>(i);
        double part = distance(line[segment - 1], line[segment]);
        while (segment + 1 < line.size() && passed + part < at) {
            passed += part;
            ++segment;
            part = distance(line[segment - 1], line[segment]);
        }
        even.push_back(mix(line[segment - 1], line[segment], std::clamp((at - passed) / part, 0.0, 1.0)));
    }
    if (!closed)
        even.push_back(line.back());

    const auto count = static_cast<std::ptrdiff_t>(even.size());
    // Beyond an open end the line continues as its own point reflection, which
    // keeps the end in place.
    const auto at = [&](std::ptrdiff_t i) {
        if (closed)
            return even[static_cast<std::size_t>(((i % count) + count) % count)];
        if (i < 0)
            return reflected(even.front(), even[static_cast<std::size_t>(std::min(-i, count - 1))]);
        if (i >= count)
            return reflected(even.back(), even[static_cast<std::size_t>(std::max<std::ptrdiff_t>(2 * (count - 1) - i, 0))]);
        return even[static_cast<std::size_t>(i)];
    };
    const auto radius = static_cast<std::ptrdiff_t>(std::ceil(3.0 * sigma / step));
    std::vector<double> weights;
    double total = 0.0;
    for (std::ptrdiff_t k = -radius; k <= radius; ++k) {
        const double z = static_cast<double>(k) * step / sigma;
        weights.push_back(std::exp(-0.5 * z * z));
        total += weights.back();
    }
    std::vector<PointF> result;
    result.reserve(even.size());
    for (std::ptrdiff_t i = 0; i < count; ++i) {
        PointF sum;
        for (std::ptrdiff_t k = -radius; k <= radius; ++k) {
            const double weight = weights[static_cast<std::size_t>(k + radius)] / total;
            const PointF p = at(i + k);
            sum.x += p.x * weight;
            sum.y += p.y * weight;
        }
        result.push_back(sum);
    }
    if (!closed) {
        result.front() = line.front(); // free of rounding errors
        result.back() = line.back();
    }
    return result;
}

std::vector<Point> joinPixels(const std::vector<Point>& pixels, bool closed)
{
    std::vector<Point> chain;
    const auto append = [&](Point p) {
        if (chain.empty())
            chain.push_back(p);
        else
            traceLine(chain.back(), p, [&](Point step) { chain.push_back(step); });
    };
    for (const Point p : pixels)
        append(p);
    if (closed && !pixels.empty())
        append(pixels.front());
    if (closed && chain.size() > 1)
        chain.pop_back(); // the first pixel again

    std::vector<Point> result;
    for (std::size_t i = 0; i < chain.size(); ++i) {
        if (!result.empty() && i + 1 < chain.size() && isDoubled(result.back(), chain[i], chain[i + 1]))
            continue;
        result.push_back(chain[i]);
    }
    if (closed && result.size() > 3) {
        if (isDoubled(result[result.size() - 2], result.back(), result.front()))
            result.pop_back();
        if (isDoubled(result.back(), result.front(), result[1]))
            result.erase(result.begin());
    }
    return result;
}

std::vector<Point> thinLine(const std::vector<PointF>& points, bool closed)
{
    std::vector<Point> pixels;
    if (points.empty())
        return pixels;
    const auto emit = [&](Point p) {
        if (pixels.empty() || pixels.back() != p)
            pixels.push_back(p);
    };
    /// Visits the pixel centres c + 0.5 between two coordinates, in order.
    const auto centers = [](double from, double to, const auto& visit) {
        if (from <= to) {
            for (int c = static_cast<int>(std::ceil(from - 0.5)); c + 0.5 < to; ++c)
                visit(c);
        } else {
            for (int c = static_cast<int>(std::floor(from - 0.5)); c + 0.5 > to; --c)
                visit(c);
        }
    };
    emit(pixelOf(points.front()));
    const std::size_t segments = closed ? points.size() : points.size() - 1;
    for (std::size_t i = 0; i < segments; ++i) {
        const PointF p = points[i];
        const PointF q = points[(i + 1) % points.size()];
        const double dx = q.x - p.x;
        const double dy = q.y - p.y;
        if (dx == 0.0 && dy == 0.0)
            continue;
        if (std::abs(dx) >= std::abs(dy))
            centers(p.x, q.x, [&](int c) { emit({c, static_cast<int>(std::floor(p.y + (c + 0.5 - p.x) * dy / dx))}); });
        else
            centers(p.y, q.y, [&](int c) { emit({static_cast<int>(std::floor(p.x + (c + 0.5 - p.y) * dx / dy)), c}); });
    }
    if (!closed)
        emit(pixelOf(points.back()));
    return joinPixels(pixels, closed);
}

} // namespace loom::drawing
