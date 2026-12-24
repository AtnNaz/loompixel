#pragma once

#include "colors/Color.h"
#include "core/Geometry.h"
#include "core/Result.h"
#include "document/DocumentState.h"
#include "operations/Operation.h"
#include "raster/TileGrid.h"

#include <optional>
#include <string>

namespace loom::selection {

/// Copied pixels. Shares its tiles with the design they come from.
struct Clip {
    TileGrid pixels; ///< transparent outside `area`
    Rect area;       ///< the copied rectangle inside `pixels`
    /// Where the top-left corner of the area was in the design, if it is known.
    std::optional<Point> origin;
};

/// The selected pixels of the active layer, or of all visible layers merged.
/// Soft selection edges become transparency. Without a selection, everything
/// down to the last pixel that is not transparent. Fails if that is nothing.
[[nodiscard]] Result<Clip> copySelected(const DocumentState& state, bool merged);

/// Puts the clip on a new, active layer above the current one: at its origin if
/// it fits there, otherwise in the middle. Nothing is selected afterwards.
[[nodiscard]] Result<DocumentState> pasteAsLayer(DocumentState state, const Clip& clip, const std::string& name);

/// Colours the selected pixels of the active layer, or all without a selection.
/// kTransparent erases them.
[[nodiscard]] Result<DocumentState> fillSelected(DocumentState state, Rgba8 color, const OperationContext& context = {});

/// Copies the selected pixels to a new layer in the same place.
[[nodiscard]] Result<DocumentState> duplicateSelected(DocumentState state);

/// Reduces the canvas to the bounding box of the selection. The selection stays
/// unless it was that rectangle.
[[nodiscard]] Result<DocumentState> cropToSelection(DocumentState state, const OperationContext& context = {});

/// The grid moved by `offset` on a canvas of another size. Tiles of one colour
/// stay shared whatever the offset is.
[[nodiscard]] TileGrid movedPixels(const TileGrid& grid, Size canvas, Point offset);

} // namespace loom::selection
