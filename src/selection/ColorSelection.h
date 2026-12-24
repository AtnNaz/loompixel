#pragma once

#include "colors/Color.h"
#include "document/DocumentState.h"
#include "operations/Operation.h"
#include "selection/Mask.h"

namespace loom::selection {

/// Largest difference in one channel. The colour of a fully transparent pixel
/// is invisible, so only its alpha counts.
[[nodiscard]] int colorDifference(Rgba8 a, Rgba8 b);

/// Which pixels count as having the wanted colour.
struct ColorMatch {
    Rgba8 color;
    int tolerance = 0;      ///< for colorDifference()
    bool allLayers = false; ///< look at the visible design instead of the active layer
};
[[nodiscard]] ParamSpec sampledLayersParameter(); ///< "active" or "all"

/// Every matching pixel.
[[nodiscard]] MaskPtr byColor(const DocumentState& state, const ColorMatch& match, const OperationContext& context = {});

/// The matching pixels connected to `seed`: side by side, or with `diagonal`
/// also where only their corners touch. Null if the seed does not match.
[[nodiscard]] MaskPtr connectedByColor(const DocumentState& state, const ColorMatch& match, Point seed, bool diagonal,
                                       const OperationContext& context = {});

/// Adds all pixels of the active layer that are not fully transparent and are
/// connected to the selection, also diagonally. Without a selection, all such
/// pixels.
[[nodiscard]] MaskPtr grownToContent(const DocumentState& state, const OperationContext& context = {});

/// The colour the magic wand looks for at a pixel inside the canvas.
[[nodiscard]] Rgba8 sampledColor(const DocumentState& state, Point pixel, bool allLayers);

} // namespace loom::selection
