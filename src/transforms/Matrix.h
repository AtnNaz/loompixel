#pragma once

#include "core/Geometry.h"

#include <array>

namespace loom {

/// A projective transformation of the plane, for column vectors (x, y, 1).
/// Coordinates are pixel corners: the middle of pixel (0, 0) is (0.5, 0.5).
struct Matrix3 {
    double a = 1.0, b = 0.0, c = 0.0; ///< x' = a x + b y + c
    double d = 0.0, e = 1.0, f = 0.0; ///< y' = d x + e y + f
    double g = 0.0, h = 0.0, i = 1.0; ///< divisor

    [[nodiscard]] static Matrix3 translation(double dx, double dy);
    /// Multiplies distances from `center`; negative factors mirror.
    [[nodiscard]] static Matrix3 scaling(double sx, double sy, PointF center);
    /// Clockwise as seen on screen. Exact for multiples of 90 degrees.
    [[nodiscard]] static Matrix3 rotation(double degrees, PointF center);
    /// Takes the corners of `box` to `corners`: top left, top right, bottom
    /// right, bottom left. The corners must form a convex quadrilateral.
    [[nodiscard]] static Matrix3 fromCorners(const Rect& box, const std::array<PointF, 4>& corners);

    /// Not positive: the point has no image (it lies on or behind the horizon).
    [[nodiscard]] double divisor(PointF p) const { return g * p.x + h * p.y + i; }
    [[nodiscard]] PointF map(PointF p) const;
    [[nodiscard]] bool isAffine() const { return g == 0.0 && h == 0.0; }
    [[nodiscard]] double determinant() const;
    /// The matrix must have a determinant other than zero.
    [[nodiscard]] Matrix3 inverted() const;

    friend bool operator==(const Matrix3&, const Matrix3&) = default;
};

/// First `right`, then `left`.
[[nodiscard]] Matrix3 operator*(const Matrix3& left, const Matrix3& right);

[[nodiscard]] std::array<PointF, 4> cornersOf(const Rect& box);

/// Whether the quadrilateral is convex and nowhere thinner than a fraction of a
/// pixel. It may be mirrored.
[[nodiscard]] bool isUsableQuad(const std::array<PointF, 4>& corners);

} // namespace loom
