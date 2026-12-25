#pragma once

#include "document/DocumentState.h"
#include "operations/Operation.h"
#include "raster/PixelImage.h"

namespace loom {

/// The visible design reduced to fit into `bounds`, with straight alpha. Every pixel is
/// the mean of the area it stands for, so nothing falls between them. A design that fits
/// already keeps its size. Uses all processors; call it in the background.
[[nodiscard]] Result<PixelImage> smallPicture(const DocumentState& state, Size bounds, const OperationContext& context = {});

} // namespace loom
