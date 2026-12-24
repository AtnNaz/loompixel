#pragma once

#include "raster/TileGrid.h"
#include "rendering/ViewTransform.h"

#include <cstddef>

namespace loom {

/// Draws a dashed black and white line around the selected area (coverage of at
/// least one half) into a transparent image as large as the viewport.
void renderSelectionOutline(const MaskGrid& selection, const ViewTransform& view, Rgba8* frame, std::ptrdiff_t stride);

} // namespace loom
