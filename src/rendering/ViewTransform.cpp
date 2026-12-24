#include "rendering/ViewTransform.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace loom {
namespace {

constexpr std::array kZoomSteps{1.0 / 128, 1.0 / 64, 1.0 / 32, 1.0 / 16, 1.0 / 12, 1.0 / 8, 1.0 / 6, 1.0 / 4, 1.0 / 3,
                                1.0 / 2,   2.0 / 3,  1.0,      2.0,      3.0,      4.0,     6.0,     8.0,     12.0,
                                16.0,      24.0,     32.0,     48.0,     64.0,     96.0,    128.0};

/// Keeps at least a strip of the canvas inside the viewport.
double constrainAxis(double origin, double extent, double viewport)
{
    const double keep = std::min({64.0, extent, viewport});
    return std::clamp(origin, keep - extent, viewport - keep);
}

} // namespace

Point ViewTransform::origin() const
{
    return {static_cast<int>(std::lround(m_origin.x)), static_cast<int>(std::lround(m_origin.y))};
}

void ViewTransform::setViewport(Size deviceSize)
{
    if (deviceSize == m_viewport)
        return;
    // Keep the centre of the view where it is.
    m_origin.x += (deviceSize.width - m_viewport.width) / 2.0;
    m_origin.y += (deviceSize.height - m_viewport.height) / 2.0;
    m_viewport = deviceSize;
    constrain();
}

void ViewTransform::setCanvas(Size canvasSize)
{
    m_canvas = canvasSize;
    constrain();
}

PointF ViewTransform::toCanvas(PointF device) const
{
    const Point o = origin();
    return {(device.x - o.x) / m_zoom, (device.y - o.y) / m_zoom};
}

PointF ViewTransform::toDevice(PointF canvas) const
{
    const Point o = origin();
    return {canvas.x * m_zoom + o.x, canvas.y * m_zoom + o.y};
}

Point ViewTransform::pixelAt(PointF device) const
{
    const PointF canvas = toCanvas(device);
    return {static_cast<int>(std::floor(canvas.x)), static_cast<int>(std::floor(canvas.y))};
}

void ViewTransform::setZoom(double zoom, PointF anchor)
{
    if (!std::isfinite(zoom))
        return;
    zoom = std::clamp(zoom, kMinZoom, kMaxZoom);
    const double ratio = zoom / m_zoom;
    m_origin = {anchor.x - (anchor.x - m_origin.x) * ratio, anchor.y - (anchor.y - m_origin.y) * ratio};
    m_zoom = zoom;
    constrain();
}

void ViewTransform::panBy(double dx, double dy) { setOrigin({m_origin.x + dx, m_origin.y + dy}); }

void ViewTransform::setOrigin(PointF origin)
{
    m_origin = origin;
    constrain();
}

void ViewTransform::fit(int margin)
{
    if (m_canvas.isEmpty() || m_viewport.isEmpty())
        return;
    const double availableWidth = std::max(1, m_viewport.width - 2 * margin);
    const double availableHeight = std::max(1, m_viewport.height - 2 * margin);
    double zoom = std::min(availableWidth / m_canvas.width, availableHeight / m_canvas.height);
    if (zoom > 1.0)
        zoom = std::floor(zoom); // whole multiples keep every design pixel the same size
    m_zoom = std::clamp(zoom, kMinZoom, kMaxZoom);
    center();
}

void ViewTransform::center()
{
    m_origin = {(m_viewport.width - m_canvas.width * m_zoom) / 2.0,
                (m_viewport.height - m_canvas.height * m_zoom) / 2.0};
    constrain();
}

double ViewTransform::nextZoomStep(double zoom)
{
    for (const double step : kZoomSteps) {
        if (step > zoom * 1.001)
            return step;
    }
    return kMaxZoom;
}

double ViewTransform::previousZoomStep(double zoom)
{
    for (auto step = kZoomSteps.rbegin(); step != kZoomSteps.rend(); ++step) {
        if (*step < zoom * 0.999)
            return *step;
    }
    return kMinZoom;
}

Rect ViewTransform::deviceRegion(const Rect& canvasRegion) const
{
    if (canvasRegion.isEmpty())
        return {};
    // When reduced, one stale pyramid pixel spans 2^level design pixels and
    // bilinear filtering spreads it by one more on each side.
    const double spread = m_zoom < 1.0 ? 2.0 * (1 << pyramidLevel()) : 0.0;
    const PointF topLeft = toDevice({canvasRegion.left() - spread, canvasRegion.top() - spread});
    const PointF bottomRight = toDevice({canvasRegion.right() + spread, canvasRegion.bottom() + spread});
    const auto clampTo = [](double v, int limit) { return static_cast<int>(std::clamp(v, 0.0, double(limit))); };
    const Rect r = Rect::fromEdges(clampTo(std::floor(topLeft.x) - 1, m_viewport.width),
                                   clampTo(std::floor(topLeft.y) - 1, m_viewport.height),
                                   clampTo(std::ceil(bottomRight.x) + 1, m_viewport.width),
                                   clampTo(std::ceil(bottomRight.y) + 1, m_viewport.height));
    return r.isEmpty() ? Rect{} : r;
}

Rect ViewTransform::visibleCanvasRect() const
{
    if (m_viewport.isEmpty())
        return {};
    const PointF topLeft = toCanvas({0.0, 0.0});
    const PointF bottomRight = toCanvas({double(m_viewport.width), double(m_viewport.height)});
    return Rect::fromEdges(static_cast<int>(std::floor(topLeft.x)), static_cast<int>(std::floor(topLeft.y)),
                           static_cast<int>(std::ceil(bottomRight.x)), static_cast<int>(std::ceil(bottomRight.y)))
        .intersected(Rect::fromSize(m_canvas));
}

int ViewTransform::pyramidLevel() const
{
    int level = 0;
    while (level < kMaxPyramidLevel && m_zoom * (2 << level) <= 1.0)
        ++level;
    return level;
}

std::vector<RenderTileKey> ViewTransform::visibleTiles() const
{
    std::vector<RenderTileKey> keys;
    const Rect visible = visibleCanvasRect();
    if (visible.isEmpty())
        return keys;
    const int level = pyramidLevel();
    const int span = kRenderTileSize << level;
    for (int y = visible.top() / span; y <= (visible.bottom() - 1) / span; ++y) {
        for (int x = visible.left() / span; x <= (visible.right() - 1) / span; ++x)
            keys.push_back({level, x, y});
    }
    return keys;
}

void ViewTransform::constrain()
{
    m_origin = {constrainAxis(m_origin.x, m_canvas.width * m_zoom, m_viewport.width),
                constrainAxis(m_origin.y, m_canvas.height * m_zoom, m_viewport.height)};
}

} // namespace loom
