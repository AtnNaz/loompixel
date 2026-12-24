#include "curves/CanvasMap.h"

#include <cmath>

namespace loom::drawing {
namespace {

constexpr int kReach = 4 * kMaxCanvasDimension;

} // namespace

CanvasMap::CanvasMap(const DocumentState& state)
    : m_layout(state.rapport, state.size), m_wraps(state.rapport.drawAcross && !state.size.isEmpty())
{
}

Rect CanvasMap::clip() const
{
    return m_wraps ? Rect::fromEdges(-2 * kReach, -2 * kReach, 2 * kReach, 2 * kReach)
                   : Rect::fromSize(m_layout.design());
}

std::optional<Point> CanvasMap::locate(Point world) const
{
    if (m_wraps)
        return m_layout.locate(world).pixel;
    if (Rect::fromSize(m_layout.design()).contains(world))
        return world;
    return std::nullopt;
}

SpanRegion CanvasMap::toCanvas(const SpanRegion& world) const
{
    SpanRegion result(Rect::fromSize(m_layout.design()));
    world.forEach([&](int y, int x0, int x1) {
        forSpan(y, x0, x1, [&](const Piece& piece) { result.add(piece.y, piece.x, piece.x + piece.count); });
    });
    result.normalize();
    return result;
}

PointF limitedPosition(PointF position)
{
    const auto limit = [](double v) { return std::isfinite(v) ? std::clamp(v, double{-kReach}, double{kReach}) : 0.0; };
    return {limit(position.x), limit(position.y)};
}

Point limitedPixel(PointF position)
{
    const PointF p = limitedPosition(position);
    return {static_cast<int>(std::floor(p.x)), static_cast<int>(std::floor(p.y))};
}

} // namespace loom::drawing
