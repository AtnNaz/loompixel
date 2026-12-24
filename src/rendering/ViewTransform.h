#pragma once

#include "core/Geometry.h"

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
    /// The design's size. Also resets the world to just the design.
    void setCanvas(Size canvasSize);
    /// The area that can be seen, in design pixels: larger than the canvas while
    /// the rapport preview shows repeats around it. Contains the canvas.
    void setWorld(const Rect& world);
    [[nodiscard]] Rect world() const { return m_world; }

    [[nodiscard]] PointF toCanvas(PointF device) const;
    [[nodiscard]] PointF toDevice(PointF canvas) const;
    /// The design pixel under a device position; may lie outside the canvas.
    [[nodiscard]] Point pixelAt(PointF device) const;

    /// Changes the zoom while keeping the canvas point under `anchor` in place.
    void setZoom(double zoom, PointF anchor);
    void panBy(double dx, double dy);
    void setOrigin(PointF origin);
    /// Shows the whole world.
    void fit(int marginDevicePixels = 0);
    void center();

    [[nodiscard]] static double nextZoomStep(double zoom);
    [[nodiscard]] static double previousZoomStep(double zoom);

    /// Device rectangle that contains the canvas region, including a margin for
    /// texture filtering. Clipped to the viewport.
    [[nodiscard]] Rect deviceRegion(const Rect& canvasRegion) const;
    /// The visible part of the world.
    [[nodiscard]] Rect visibleRect() const;

    /// The pyramid level whose pixels are at least as fine as the screen's.
    [[nodiscard]] int pyramidLevel() const;

private:
    void constrain();

    double m_zoom = 1.0;
    PointF m_origin;
    Size m_viewport;
    Size m_canvas;
    Rect m_world;
};

} // namespace loom
