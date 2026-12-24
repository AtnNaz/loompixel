#pragma once

#include "core/Geometry.h"
#include "operations/Operation.h"
#include "raster/TileGrid.h"
#include "rapport/Rapport.h"

#include <vector>

namespace loom {

/// How new pixels are made from old ones. Only Nearest and Majority never create
/// colours that were not there. The others work on premultiplied values, so that
/// transparent pixels do not tint their neighbours.
enum class Sampling {
    Nearest,
    Bilinear,
    Bicubic, ///< Catmull-Rom
    Area,    ///< mean of the covered area; only for resizing a grid
    /// The colour with the largest share, with smooth outlines; only for resizing a grid.
    Majority,
};

enum class Orientation { FlipHorizontal, FlipVertical, Rotate90, Rotate180, Rotate270 }; ///< clockwise

[[nodiscard]] constexpr bool swapsSides(Orientation o) { return o == Orientation::Rotate90 || o == Orientation::Rotate270; }

// All functions run in parallel and leave tiles blank or shared where they can.
// When the context is cancelled, the result is incomplete.

template <typename Pixel>
[[nodiscard]] BasicTileGrid<Pixel> oriented(const BasicTileGrid<Pixel>& source, Orientation orientation,
                                            const OperationContext& context = {});

/// Scales a whole grid to another size. When reducing, bilinear and bicubic
/// filters widen so that they take every source pixel into account.
template <typename Pixel>
[[nodiscard]] BasicTileGrid<Pixel> rescaled(const BasicTileGrid<Pixel>& source, Size size, Sampling sampling,
                                            const OperationContext& context = {});

/// A grid whose pixel (x, y) is the pixel (columns[x], rows[y]) of the source. All
/// numbers must lie inside it.
template <typename Pixel>
[[nodiscard]] BasicTileGrid<Pixel> remapped(const BasicTileGrid<Pixel>& source, const std::vector<int>& columns, const std::vector<int>& rows,
                                            const OperationContext& context = {});

/// Moves the content of `area`, wrapping around at its edges. `repeat` must have
/// the size of the area; its shift decides where pixels come in again. A mask
/// limits the change.
template <typename Pixel>
[[nodiscard]] BasicTileGrid<Pixel> wrapped(const BasicTileGrid<Pixel>& source, const Rect& area,
                                           const RapportLayout& repeat, Point offset, const MaskGrid* mask = nullptr,
                                           const OperationContext& context = {});

extern template TileGrid oriented(const TileGrid&, Orientation, const OperationContext&);
extern template MaskGrid oriented(const MaskGrid&, Orientation, const OperationContext&);
extern template TileGrid rescaled(const TileGrid&, Size, Sampling, const OperationContext&);
extern template MaskGrid rescaled(const MaskGrid&, Size, Sampling, const OperationContext&);
extern template TileGrid remapped(const TileGrid&, const std::vector<int>&, const std::vector<int>&, const OperationContext&);
extern template MaskGrid remapped(const MaskGrid&, const std::vector<int>&, const std::vector<int>&, const OperationContext&);
extern template TileGrid wrapped(const TileGrid&, const Rect&, const RapportLayout&, Point, const MaskGrid*,
                                 const OperationContext&);
extern template MaskGrid wrapped(const MaskGrid&, const Rect&, const RapportLayout&, Point, const MaskGrid*,
                                 const OperationContext&);

} // namespace loom
