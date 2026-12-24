#pragma once

#include "rapport/Rapport.h"
#include "rendering/TilePyramid.h"
#include "rendering/ViewStyle.h"
#include "rendering/ViewTransform.h"

#include <cstddef>

namespace loom {

/// Draws the viewport on the CPU, and defines what a correct frame looks like:
/// GpuCanvasRenderer is tested against it.
///
/// Fills `deviceRegion` of `frame`, an opaque image as large as the viewport
/// whose rows are `stride` pixels apart. Tiles that the pyramid has not
/// prepared yet show the transparency checkerboard.
void renderViewport(const TilePyramid& pyramid, const ViewTransform& view, const RapportLayout& layout,
                    const ViewStyle& style, const Rect& deviceRegion, Rgba8* frame, std::ptrdiff_t stride);

} // namespace loom
