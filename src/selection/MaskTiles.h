#pragma once

#include "operations/Operation.h"
#include "raster/TileGrid.h"
#include "selection/Mask.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <vector>

// Building blocks for functions that make masks tile by tile, in parallel.
namespace loom::selection {

using MaskTile = MaskGrid::Tile;
using MaskTilePtr = MaskGrid::TilePtr;

/// The one tile that stands for "completely selected" in every mask.
[[nodiscard]] const MaskTilePtr& fullTile();

/// The canvas pixels of a tile; smaller than a tile at the right and bottom edge.
[[nodiscard]] Rect tileArea(Size canvas, TileCoord coord);

/// Null if nothing inside `area` is selected, fullTile() if everything is.
[[nodiscard]] MaskTilePtr sealed(std::shared_ptr<MaskTile> tile, const Rect& area);

/// Calls make(coord) for each tile that touches `area`, on several threads, and
/// collects the tiles. Null if no tile has a selected pixel.
[[nodiscard]] MaskPtr buildMask(Size canvas, const Rect& area, const std::function<MaskTilePtr(TileCoord)>& make,
                                const OperationContext& context = {});

/// The mask with every uniform tile replaced by null or fullTile(). Masks from
/// elsewhere need not have them.
[[nodiscard]] MaskPtr normalized(const MaskPtr& mask, const OperationContext& context = {});

enum class Coverage { None, Full, Mixed };
/// What a normalised mask holds in `rect`. May say Mixed for a uniform area.
[[nodiscard]] Coverage coverageOf(const MaskGrid& mask, const Rect& rect, Outside outside);
/// Reads a rectangle that touches the canvas and may go beyond it.
void readWithSurroundings(const MaskGrid& mask, const Rect& rect, Outside outside, std::uint8_t* out);

} // namespace loom::selection
