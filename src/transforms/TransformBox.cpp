#include "transforms/TransformBox.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <numbers>
#include <utility>

namespace loom {
namespace {

PointF operator+(PointF a, PointF b) { return {a.x + b.x, a.y + b.y}; }
PointF operator-(PointF a, PointF b) { return {a.x - b.x, a.y - b.y}; }
PointF operator*(double s, PointF p) { return {s * p.x, s * p.y}; }
double dot(PointF a, PointF b) { return a.x * b.x + a.y * b.y; }
double cross(PointF a, PointF b) { return a.x * b.y - a.y * b.x; }
PointF middle(PointF a, PointF b) { return 0.5 * (a + b); }
PointF rounded(PointF p) { return {std::round(p.x), std::round(p.y)}; }
double distance(PointF a, PointF b) { return std::hypot(a.x - b.x, a.y - b.y); }

bool isInside(const std::vector<PointF>& polygon, PointF p)
{
    bool inside = false;
    for (std::size_t i = 0, j = polygon.size() - 1; i < polygon.size(); j = i++) {
        const PointF a = polygon[i];
        const PointF b = polygon[j];
        if ((a.y > p.y) != (b.y > p.y) && p.x < (b.x - a.x) * (p.y - a.y) / (b.y - a.y) + a.x)
            inside = !inside;
    }
    return inside;
}

} // namespace

TransformBox::TransformBox(const Rect& box) : m_box(box), m_corners(cornersOf(box)) {}

Placement TransformBox::placement() const
{
    Placement result;
    if (m_corners != cornersOf(m_box))
        result.matrix = Matrix3::fromCorners(m_box, m_corners);
    result.warp = m_warp;
    return result;
}

PointF TransformBox::center() const
{
    // Of the picture, not of the corners: the two differ in perspective.
    return Matrix3::fromCorners(m_box, m_corners).map({m_box.x + m_box.width / 2.0, m_box.y + m_box.height / 2.0});
}

PointF TransformBox::handle(int index) const
{
    const auto k = static_cast<std::size_t>(index);
    return k < 4 ? m_corners[k] : middle(m_corners[k - 4], m_corners[(k - 3) % 4]);
}

std::vector<PointF> TransformBox::handles(Mode mode) const
{
    std::vector<PointF> result;
    if (mode != Mode::Warp) {
        for (int k = 0; k < 8; ++k)
            result.push_back(handle(k));
        return result;
    }
    const Matrix3 matrix = Matrix3::fromCorners(m_box, m_corners);
    for (const PointF& p : m_warp.value_or(BezierSurface::flat(m_box)).points)
        result.push_back(matrix.map(p));
    return result;
}

std::vector<PointF> TransformBox::outline() const
{
    if (!m_warp)
        return {m_corners.begin(), m_corners.end()};
    constexpr int kSteps = 24;
    const Matrix3 matrix = Matrix3::fromCorners(m_box, m_corners);
    std::vector<PointF> points;
    for (int side = 0; side < 4; ++side) {
        for (int i = 0; i < kSteps; ++i) {
            const double t = static_cast<double>(i) / kSteps;
            const std::array<PointF, 4> at{PointF{t, 0.0}, PointF{1.0, t}, PointF{1.0 - t, 1.0}, PointF{0.0, 1.0 - t}};
            const PointF uv = at[static_cast<std::size_t>(side)];
            points.push_back(matrix.map(m_warp->at(uv.x, uv.y)));
        }
    }
    return points;
}

std::vector<std::vector<PointF>> TransformBox::meshLines() const
{
    constexpr int kSteps = 24;
    const Matrix3 matrix = Matrix3::fromCorners(m_box, m_corners);
    const BezierSurface surface = m_warp.value_or(BezierSurface::flat(m_box));
    std::vector<std::vector<PointF>> lines(4);
    for (int i = 0; i <= kSteps; ++i) {
        const double t = static_cast<double>(i) / kSteps;
        lines[0].push_back(matrix.map(surface.at(t, 1.0 / 3.0)));
        lines[1].push_back(matrix.map(surface.at(t, 2.0 / 3.0)));
        lines[2].push_back(matrix.map(surface.at(1.0 / 3.0, t)));
        lines[3].push_back(matrix.map(surface.at(2.0 / 3.0, t)));
    }
    return lines;
}

TransformBox::Hit TransformBox::hitTest(PointF position, double reach, Mode mode) const
{
    const std::vector<PointF> edge = outline();
    const bool inside = isInside(edge, position);
    if (inside && mode != Mode::Warp) {
        // Handles of a small box must leave room to grab the box itself.
        const double shortest = std::min({distance(m_corners[0], m_corners[1]), distance(m_corners[1], m_corners[2]),
                                          distance(m_corners[2], m_corners[3]), distance(m_corners[3], m_corners[0])});
        reach = std::min(reach, shortest / 4.0);
    }
    const std::vector<PointF> points = handles(mode);
    Hit hit{inside ? Grip::Inside : Grip::Outside, 0};
    double nearest = reach;
    for (std::size_t k = 0; k < points.size(); ++k) {
        // Corners win over edges when both are equally near.
        if (const double away = distance(points[k], position); away < nearest || (away == nearest && hit.grip != Grip::Handle)) {
            nearest = away;
            hit = {Grip::Handle, static_cast<int>(k)};
        }
    }
    return hit;
}

TransformBox TransformBox::moved(const Matrix3& matrix) const
{
    TransformBox result = *this;
    for (PointF& corner : result.m_corners)
        corner = matrix.map(corner);
    return result;
}

TransformBox TransformBox::scaled(int index, PointF target, Modifiers modifiers) const
{
    // The two directions of the box. For a box in perspective, their mean.
    const PointF across = 0.5 * ((m_corners[1] - m_corners[0]) + (m_corners[2] - m_corners[3]));
    const PointF down = 0.5 * ((m_corners[3] - m_corners[0]) + (m_corners[2] - m_corners[1]));
    const double area = cross(across, down);
    const auto isZero = [](double v) { return std::abs(v) < 1e-9; };
    // An upright box keeps to whole pixels.
    if (!modifiers.shift && ((isZero(across.y) && isZero(down.x)) || (isZero(across.x) && isZero(down.y))))
        target = rounded(target);

    const PointF anchor = modifiers.alt ? center() : handle(index < 4 ? (index + 2) % 4 : 4 + (index - 2) % 4);
    const auto local = [&](PointF p) {
        const PointF d = p - anchor;
        return PointF{cross(d, down) / area, cross(across, d) / area};
    };
    const PointF before = local(handle(index));
    const PointF after = local(target);
    double sx = isZero(before.x) ? 1.0 : after.x / before.x;
    double sy = isZero(before.y) ? 1.0 : after.y / before.y;
    if (index == 4 || index == 6)
        sx = modifiers.shift ? sy : 1.0;
    else if (index == 5 || index == 7)
        sy = modifiers.shift ? sx : 1.0;
    else if (modifiers.shift) // the point of the diagonal nearest to the pointer
        sx = sy = dot(target - anchor, handle(index) - anchor) / dot(handle(index) - anchor, handle(index) - anchor);

    TransformBox result = *this;
    for (PointF& corner : result.m_corners) {
        const PointF at = local(corner);
        corner = anchor + (sx * at.x) * across + (sy * at.y) * down;
    }
    return result;
}

TransformBox TransformBox::skewed(int index, PointF delta) const
{
    // An edge slides along its own direction. A corner takes along the edge
    // that lies in the direction of the drag.
    const auto direction = [&](std::size_t edge) { return m_corners[(edge + 1) % 4] - m_corners[edge]; };
    const auto along = [&](std::size_t edge) {
        const PointF d = direction(edge);
        return dot(delta, d) / std::hypot(d.x, d.y);
    };
    auto edge = static_cast<std::size_t>(index - 4);
    if (index < 4) {
        const auto following = static_cast<std::size_t>(index); // the edges that meet in this corner
        const std::size_t preceding = (following + 3) % 4;
        edge = std::abs(along(following)) >= std::abs(along(preceding)) ? following : preceding;
    }
    const PointF d = direction(edge);
    const PointF shift = (std::round(along(edge)) / std::hypot(d.x, d.y)) * d;
    TransformBox result = *this;
    result.m_corners[edge] = result.m_corners[edge] + shift;
    result.m_corners[(edge + 1) % 4] = result.m_corners[(edge + 1) % 4] + shift;
    return result;
}

std::optional<TransformBox> TransformBox::dragged(const Hit& hit, PointF from, PointF to, Mode mode,
                                                  Modifiers modifiers) const
{
    const PointF delta = to - from;
    TransformBox result = *this;
    switch (hit.grip) {
    case Grip::None: break;
    case Grip::Inside: {
        PointF whole = rounded(delta); // moving never resamples
        if (modifiers.shift)
            (std::abs(whole.x) >= std::abs(whole.y) ? whole.y : whole.x) = 0.0;
        result = moved(Matrix3::translation(whole.x, whole.y));
        break;
    }
    case Grip::Outside: {
        const PointF middleOfBox = center();
        const auto angle = [](PointF p) { return std::atan2(p.y, p.x) * 180.0 / std::numbers::pi; };
        double degrees = angle(to - middleOfBox) - angle(from - middleOfBox);
        if (modifiers.shift) {
            const double now = angle(m_corners[1] - m_corners[0]);
            degrees = std::round((now + degrees) / 15.0) * 15.0 - now;
            if (std::abs(degrees - std::round(degrees)) < 1e-9)
                degrees = std::round(degrees); // exact quarter turns
        }
        result = moved(Matrix3::rotation(degrees, middleOfBox));
        break;
    }
    case Grip::Handle: {
        if (mode == Mode::Warp) {
            const Matrix3 back = Matrix3::fromCorners(m_box, m_corners).inverted();
            const PointF target = handles(Mode::Warp)[static_cast<std::size_t>(hit.handle)] + delta;
            if (back.divisor(target) <= 1e-9)
                return std::nullopt;
            if (!result.m_warp)
                result.m_warp = BezierSurface::flat(m_box);
            result.m_warp->points[static_cast<std::size_t>(hit.handle)] = back.map(target);
            if (*result.m_warp == BezierSurface::flat(m_box))
                result.m_warp.reset();
            break;
        }
        const bool isCorner = hit.handle < 4;
        if (mode == Mode::Skew || (mode == Mode::Free && modifiers.control && !isCorner)) {
            result = skewed(hit.handle, delta);
        } else if (mode == Mode::Perspective || modifiers.control) {
            const auto k = static_cast<std::size_t>(isCorner ? hit.handle : hit.handle - 4);
            const PointF target = rounded(m_corners[k] + delta);
            const PointF shift = target - m_corners[k];
            result.m_corners[k] = target;
            if (!isCorner) // an edge takes both its corners along
                result.m_corners[(k + 1) % 4] = m_corners[(k + 1) % 4] + shift;
        } else {
            result = scaled(hit.handle, handle(hit.handle) + delta, modifiers);
        }
        break;
    }
    }
    if (!isUsableQuad(result.m_corners))
        return std::nullopt;
    return result;
}

} // namespace loom
