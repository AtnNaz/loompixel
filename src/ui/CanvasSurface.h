#pragma once

#include "core/Geometry.h"
#include "rapport/Rapport.h"
#include "rendering/TilePyramid.h"
#include "rendering/ViewStyle.h"
#include "rendering/ViewTransform.h"

#include <QString>

#include <functional>
#include <memory>

class QWidget;

namespace loom::ui {

/// What a surface draws. Owned by the viewport, which keeps it alive for longer
/// than its surfaces.
struct CanvasScene {
    TilePyramid pyramid;
    ViewTransform view;
    RapportLayout layout;
    ViewStyle style;
};

/// A child widget that presents a CanvasScene, on the GPU or on the CPU. It
/// takes no input; mouse events go through it to the viewport below.
class CanvasSurface {
public:
    virtual ~CanvasSurface() = default;

    [[nodiscard]] virtual QWidget* widget() = 0;
    /// View, style or canvas size changed: everything must be drawn again.
    virtual void refresh() = 0;
    /// Only this part of the viewport, in device pixels, is out of date.
    virtual void refreshRegion(const Rect& deviceRegion) = 0;
    /// "Metal", "D3D11", "CPU" and so on, for the user.
    [[nodiscard]] virtual QString backendName() const = 0;
};

/// `failed` is called, at most once and from the event loop, when the GPU
/// cannot be used. Replace the surface with a CPU one in that case.
[[nodiscard]] std::unique_ptr<CanvasSurface> createGpuSurface(CanvasScene& scene, QWidget* parent,
                                                              std::function<void()> failed);
[[nodiscard]] std::unique_ptr<CanvasSurface> createCpuSurface(CanvasScene& scene, QWidget* parent);

} // namespace loom::ui
