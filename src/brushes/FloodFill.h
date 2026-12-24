#pragma once

#include "curves/TilePaint.h"
#include "document/DocumentState.h"
#include "tools/Tool.h"

#include <optional>

namespace loom::drawing {

struct FloodFillOptions {
    int tolerance = 0;      ///< largest difference in any channel, 0..255
    bool contiguous = true; ///< only the connected area; diagonals do not connect
    bool allLayers = false; ///< compare what is visible instead of the active layer
};

/// Fills the area of the active layer that looks like the pixel at `seed`. The
/// selection bounds the area; when drawing across the repeat, the area goes on
/// from one edge of the canvas to the other. Nothing when the seed is not on
/// the canvas or not selected.
[[nodiscard]] std::optional<DocumentState> floodFill(DocumentState state, Point seed, const FloodFillOptions& options,
                                                     const TilePaint& paint);

/// The fill bucket.
[[nodiscard]] ToolDescriptor fillTool();

} // namespace loom::drawing
