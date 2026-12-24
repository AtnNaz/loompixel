#pragma once

#include "operations/Operation.h"

namespace loom {

/// Adds the image processing commands: colour adjustments, threshold, noise
/// reduction, clean-up of scanned designs, smoothing, sharpening, edges,
/// outlines, background removal, straightening and cropping ("image.*").
///
/// They change the selected part of the active layer. Filters work on blocks
/// with overlap, so their memory does not grow with the canvas, and the result
/// does not depend on how the canvas is divided. The few that need the whole
/// area at once refuse areas beyond a memory limit.
void registerImageOperations(OperationRegistry& registry);

} // namespace loom
