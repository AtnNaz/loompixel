#pragma once

#include "core/Geometry.h"
#include "rendering/TilePyramid.h"

#include <vector>

namespace loom {

/// Maps canvas pixels to device pixels (physical screen pixels, not Qt's
/// logical ones). At zoom 1.0 one design pixel covers exactly one screen pixel.
class ViewTransform {
public:
    static constexpr double kMinZoom = 1.0 / 128.0;
    static constexpr double kMaxZoom = 128.0;

    [[nodiscard]] double zoom() const { return m_zoom; }
    /// Device position of the canvas' top-left corner, rounded to a whole pixel
    /// so that design pixels stay aligned with the screen.
    [[nodiscard]] Point origin() const;

    [[nodiscard]] Size viewport() const { return m_viewport; }
    [[nodiscard]] Size canvas() const { return m_canvas; }
    void setViewport(Size deviceSize);
    void setCanvas(Size canvasSize);

    [[nodiscard]] PointF toCanvas(PointF device) const;
    [[nodiscard]] PointF toDevice(PointF canvas) const;
    /// The design pixel under a device position; may lie outside the canvas.
    [[nodiscard]] Point pixelAt(PointF device) const;

    /// Changes the zoom while keeping the canvas point under `anchor` in place.
    void setZoom(double zoom, PointF anchor);
    void panBy(double dx, double dy);
    void setOrigin(PointF origin);
    void fit(int marginDevicePixels = 0);
    void center();

    [[nodiscard]] static double nextZoomStep(double zoom);
    [[nodiscard]] static double previousZoomStep(double zoom);

    /// Device rectangle that contains the canvas region, including a margin for
    /// texture filtering. Clipped to the viewport.
    [[nodiscard]] Rect deviceRegion(const Rect& canvasRegion) const;
    [[nodiscard]] Rect visibleCanvasRect() const;

    /// The pyramid level whose pixels are at least as fine as the screen's.
    [[nodiscard]] int pyramidLevel() const;
    [[nodiscard]] std::vector<RenderTileKey> visibleTiles() const;

private:
    void constrain();

    double m_zoom = 1.0;
    PointF m_origin;
    Size m_viewport;
    Size m_canvas;
};

} // namespace loom
