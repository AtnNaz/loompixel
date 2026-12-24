#include "transforms/Matrix.h"

#include <cmath>
#include <cstddef>
#include <numbers>

namespace loom {

Matrix3 Matrix3::translation(double dx, double dy)
{
    Matrix3 m;
    m.c = dx;
    m.f = dy;
    return m;
}

Matrix3 Matrix3::scaling(double sx, double sy, PointF center)
{
    Matrix3 m;
    m.a = sx;
    m.e = sy;
    m.c = center.x - sx * center.x;
    m.f = center.y - sy * center.y;
    return m;
}

Matrix3 Matrix3::rotation(double degrees, PointF center)
{
    double cosine = 0.0;
    double sine = 0.0;
    if (const double quarters = degrees / 90.0; quarters == std::floor(quarters)) {
        // cos(pi / 2) is not zero in floating point, which would blur the edges.
        const int turn = static_cast<int>(quarters - 4.0 * std::floor(quarters / 4.0));
        constexpr double kCosines[] = {1.0, 0.0, -1.0, 0.0};
        cosine = kCosines[turn];
        sine = kCosines[(turn + 3) % 4];
    } else {
        const double radians = degrees * std::numbers::pi / 180.0;
        cosine = std::cos(radians);
        sine = std::sin(radians);
    }
    Matrix3 m;
    m.a = cosine;
    m.b = -sine;
    m.d = sine;
    m.e = cosine;
    m.c = center.x - m.a * center.x - m.b * center.y;
    m.f = center.y - m.d * center.x - m.e * center.y;
    return m;
}

Matrix3 Matrix3::fromCorners(const Rect& box, const std::array<PointF, 4>& p)
{
    // From the unit square (Heckbert, "Fundamentals of Texture Mapping").
    const double sumX = p[0].x - p[1].x + p[2].x - p[3].x;
    const double sumY = p[0].y - p[1].y + p[2].y - p[3].y;
    Matrix3 unit;
    if (std::abs(sumX) > 1e-9 || std::abs(sumY) > 1e-9) {
        const double x1 = p[1].x - p[2].x;
        const double y1 = p[1].y - p[2].y;
        const double x2 = p[3].x - p[2].x;
        const double y2 = p[3].y - p[2].y;
        const double det = x1 * y2 - x2 * y1;
        unit.g = (sumX * y2 - x2 * sumY) / det;
        unit.h = (x1 * sumY - sumX * y1) / det;
    }
    unit.a = p[1].x - p[0].x + unit.g * p[1].x;
    unit.b = p[3].x - p[0].x + unit.h * p[3].x;
    unit.c = p[0].x;
    unit.d = p[1].y - p[0].y + unit.g * p[1].y;
    unit.e = p[3].y - p[0].y + unit.h * p[3].y;
    unit.f = p[0].y;

    // Dividing here rather than multiplying by 1 / width keeps whole factors exact.
    Matrix3 m;
    m.a = unit.a / box.width;
    m.b = unit.b / box.height;
    m.c = unit.c - m.a * box.x - m.b * box.y;
    m.d = unit.d / box.width;
    m.e = unit.e / box.height;
    m.f = unit.f - m.d * box.x - m.e * box.y;
    m.g = unit.g / box.width;
    m.h = unit.h / box.height;
    m.i = 1.0 - m.g * box.x - m.h * box.y;
    return m;
}

PointF Matrix3::map(PointF p) const
{
    const double w = divisor(p);
    return {(a * p.x + b * p.y + c) / w, (d * p.x + e * p.y + f) / w};
}

double Matrix3::determinant() const { return a * (e * i - f * h) - b * (d * i - f * g) + c * (d * h - e * g); }

Matrix3 Matrix3::inverted() const
{
    Matrix3 m;
    if (isAffine() && i == 1.0) {
        const double det = a * e - b * d;
        m.a = e / det;
        m.b = -b / det;
        m.d = -d / det;
        m.e = a / det;
        m.c = -(m.a * c + m.b * f);
        m.f = -(m.d * c + m.e * f);
        return m;
    }
    const double det = determinant();
    m.a = (e * i - f * h) / det;
    m.b = (c * h - b * i) / det;
    m.c = (b * f - c * e) / det;
    m.d = (f * g - d * i) / det;
    m.e = (a * i - c * g) / det;
    m.f = (c * d - a * f) / det;
    m.g = (d * h - e * g) / det;
    m.h = (b * g - a * h) / det;
    m.i = (a * e - b * d) / det;
    return m;
}

Matrix3 operator*(const Matrix3& l, const Matrix3& r)
{
    Matrix3 m;
    m.a = l.a * r.a + l.b * r.d + l.c * r.g;
    m.b = l.a * r.b + l.b * r.e + l.c * r.h;
    m.c = l.a * r.c + l.b * r.f + l.c * r.i;
    m.d = l.d * r.a + l.e * r.d + l.f * r.g;
    m.e = l.d * r.b + l.e * r.e + l.f * r.h;
    m.f = l.d * r.c + l.e * r.f + l.f * r.i;
    m.g = l.g * r.a + l.h * r.d + l.i * r.g;
    m.h = l.g * r.b + l.h * r.e + l.i * r.h;
    m.i = l.g * r.c + l.h * r.f + l.i * r.i;
    return m;
}

std::array<PointF, 4> cornersOf(const Rect& box)
{
    const double left = box.left();
    const double top = box.top();
    const double right = box.right();
    const double bottom = box.bottom();
    return {PointF{left, top}, PointF{right, top}, PointF{right, bottom}, PointF{left, bottom}};
}

bool isUsableQuad(const std::array<PointF, 4>& p)
{
    int turns = 0;
    for (std::size_t k = 0; k < 4; ++k) {
        const PointF& before = p[k];
        const PointF& at = p[(k + 1) % 4];
        const PointF& after = p[(k + 2) % 4];
        const double cross = (at.x - before.x) * (after.y - at.y) - (at.y - before.y) * (after.x - at.x);
        if (!(std::abs(cross) > 0.1)) // also refuses NaN
            return false;
        turns += cross > 0 ? 1 : -1;
    }
    return turns == 4 || turns == -4;
}

} // namespace loom
