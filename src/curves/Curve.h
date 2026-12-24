#pragma once

#include "core/Geometry.h"

#include <vector>

namespace loom::drawing {

/// A cubic Bézier curve from p0 to p3 with the control points p1 and p2.
struct Cubic {
    PointF p0;
    PointF p1;
    PointF p2;
    PointF p3;
};

/// Cosine and sine, exact for multiples of 90 degrees.
struct Rotation {
    double cosine = 1.0;
    double sine = 0.0;

    [[nodiscard]] static Rotation ofDegrees(double degrees);
    [[nodiscard]] PointF apply(PointF v) const
    {
        return {v.x * cosine - v.y * sine, v.x * sine + v.y * cosine};
    }
    [[nodiscard]] PointF applyInverse(PointF v) const
    {
        return {v.x * cosine + v.y * sine, v.y * cosine - v.x * sine};
    }
};

[[nodiscard]] double distance(PointF a, PointF b);

/// Largest distance between a curve and its polyline, in pixels.
inline constexpr double kFlatness = 0.05;

/// Appends points so that the polyline from curve.p0 stays within `tolerance`
/// of the curve. p0 itself is not appended.
void flatten(const Cubic& curve, double tolerance, std::vector<PointF>& out);

/// A smooth curve through all points (centripetal Catmull-Rom, which neither
/// loops nor overshoots between unevenly spaced points). Repeated points are
/// skipped; fewer than two different ones give nothing.
[[nodiscard]] std::vector<Cubic> splineThrough(const std::vector<PointF>& points, bool closed);

/// Evens out a hand-drawn line with a Gaussian of `sigma` pixels along its
/// length. The ends of an open line stay where they are.
[[nodiscard]] std::vector<PointF> smoothLine(const std::vector<PointF>& points, double sigma, bool closed);

/// The pixels of a line one pixel wide, in drawing order. For each column (in
/// steep parts: row) it takes the pixel the line passes through at the pixel
/// centres. Neighbours touch at least diagonally, and there are no doubled
/// corners as in an "L".
[[nodiscard]] std::vector<Point> thinLine(const std::vector<PointF>& points, bool closed);

/// Joins pixels with straight lines and removes doubled corners.
[[nodiscard]] std::vector<Point> joinPixels(const std::vector<Point>& pixels, bool closed);

} // namespace loom::drawing
