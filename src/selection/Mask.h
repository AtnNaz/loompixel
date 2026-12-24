#pragma once

#include "core/Geometry.h"
#include "operations/Operation.h"
#include "raster/TileGrid.h"

#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace loom::selection {

/// Null means that nothing is selected, as in DocumentState::selection. The
/// functions below never return a mask without a selected pixel; they return
/// null instead. Fully selected tiles all point at one shared tile, so a mask
/// costs memory only along its edges.
///
/// Those that take a context stop early when it is cancelled; the result is
/// then meaningless.
using MaskPtr = std::shared_ptr<const MaskGrid>;

enum class MaskMode { Replace, Add, Subtract, Intersect };
[[nodiscard]] ParamSpec maskModeParameter();
[[nodiscard]] MaskMode maskModeFromId(const std::string& id); ///< Replace if unknown

[[nodiscard]] MaskPtr everything(Size canvas);
[[nodiscard]] MaskPtr rectangle(Size canvas, const Rect& rect);
/// The ellipse that touches the sides of `box`. Without `antialias`, exactly the
/// pixels whose centre is inside or on it are selected.
[[nodiscard]] MaskPtr ellipse(Size canvas, const Rect& box, bool antialias);
/// The inside of a closed polygon; parts it surrounds twice count as inside.
/// Without `antialias`, exactly the pixels whose centre is inside are selected,
/// so polygons that share an edge neither overlap nor leave a gap.
[[nodiscard]] MaskPtr polygon(Size canvas, const std::vector<PointF>& points, bool antialias);

[[nodiscard]] MaskPtr combine(const MaskPtr& base, const MaskPtr& shape, MaskMode mode);
[[nodiscard]] MaskPtr inverted(Size canvas, const MaskPtr& mask);
/// What leaves the canvas is dropped.
[[nodiscard]] MaskPtr moved(const MaskPtr& mask, Point offset);
/// The same mask for a canvas of another size.
[[nodiscard]] MaskPtr moved(const MaskPtr& mask, Size canvas, Point offset);
[[nodiscard]] bool sameMask(const MaskPtr& a, const MaskPtr& b);

/// How effects see the area outside the canvas: as a continuation of the pixels
/// at the edge, or as not selected.
enum class Outside { ContinuesEdge, Unselected };
enum class Corners { Round, Square };
inline constexpr int kMaxEffectRadius = 500;

/// Softens the edge. Nothing changes further than `radius` pixels away from it.
[[nodiscard]] MaskPtr feathered(const MaskPtr& mask, int radius, Outside outside, const OperationContext& context = {});
/// Adds everything within `radius` pixels. Soft edges stay soft.
[[nodiscard]] MaskPtr expanded(const MaskPtr& mask, int radius, Corners corners, const OperationContext& context = {});
/// Removes everything within `radius` pixels of what is not selected.
[[nodiscard]] MaskPtr contracted(const MaskPtr& mask, int radius, Corners corners, Outside outside,
                                 const OperationContext& context = {});
/// A band along the edge, `outer` pixels outside and `inner` pixels inside it.
[[nodiscard]] MaskPtr border(const MaskPtr& mask, int outer, int inner, Corners corners, Outside outside,
                             const OperationContext& context = {});

} // namespace loom::selection
