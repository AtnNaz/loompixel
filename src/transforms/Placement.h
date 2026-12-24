#pragma once

#include "document/DocumentState.h"
#include "operations/Operation.h"
#include "transforms/GridTransforms.h"
#include "transforms/Matrix.h"

#include <array>
#include <memory>
#include <optional>

namespace loom {

/// A bicubic Bézier surface over the unit square: 4 x 4 control points, rows
/// from top to bottom.
struct BezierSurface {
    std::array<PointF, 16> points{};

    /// The surface that leaves every point of the box where it is.
    [[nodiscard]] static BezierSurface flat(const Rect& box);
    [[nodiscard]] PointF at(double u, double v) const;
    friend bool operator==(const BezierSurface&, const BezierSurface&) = default;
};

/// Where pixels go: the surface bends their box, then the matrix moves it. Both
/// work in design coordinates.
struct Placement {
    Matrix3 matrix;
    std::optional<BezierSurface> warp;

    [[nodiscard]] bool isIdentity() const { return !warp && matrix == Matrix3{}; }
    friend bool operator==(const Placement&, const Placement&) = default;
};

/// The selected pixels of the active layer, taken out of the design. Costs
/// little memory, because the pixels stay where they are in shared tiles.
struct LiftedPixels {
    DocumentState rest;                   ///< the design without them, and without a selection
    LayerId layer = 0;
    TileGrid pixels;                      ///< the layer as it was
    std::shared_ptr<const MaskGrid> mask; ///< null: all of the layer
    Rect box;                             ///< around the selection, or around all drawn pixels
};

/// Nothing when there are only transparent pixels, or no active layer. With
/// `copy`, the pixels stay in `rest` as well.
[[nodiscard]] std::optional<LiftedPixels> liftPixels(const DocumentState& state, bool copy = false);

struct PlaceOptions {
    Sampling sampling = Sampling::Nearest; ///< Area is treated as Bilinear
    /// For previews: compute only tiles that touch this part of the canvas ...
    std::optional<Rect> area;
    /// ... and only every n-th pixel in both directions (1, 2, 4, ... 128).
    int step = 1;
};

/// Part of the canvas that place() may write to.
[[nodiscard]] Rect placedBounds(const LiftedPixels& lifted, const Placement& placement);

/// Puts lifted pixels back, transformed, on top of what is in the layer. The
/// selection follows them. What falls outside the canvas is cut. When the
/// context is cancelled, the result is incomplete.
[[nodiscard]] DocumentState place(const LiftedPixels& lifted, const Placement& placement,
                                  const PlaceOptions& options = {}, const OperationContext& context = {});

} // namespace loom
