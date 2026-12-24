#pragma once

#include "motifs/MotifTransform.h"
#include "tools/Tool.h"

#include <functional>
#include <optional>

namespace loom {

enum class MotifBlend {
    Over,    ///< transparent parts leave the design as it is
    Replace, ///< transparent parts of the motif erase the design
};

/// Parameter "blend", and reading it.
[[nodiscard]] ParamSpec motifBlendParameter();
[[nodiscard]] MotifBlend motifBlendFrom(const ParamSet& values);

/// Tells the library motif behind the pixels in ToolContext::motif, so that a
/// design can remember what was used. Nothing if they are not from the library.
using MotifReferenceLookup = std::function<std::optional<MotifReference>(const PixelImagePtr&)>;

/// Top-left corner of a motif centred at `pointer`. With a grid spacing above 0,
/// the corner moves to the nearest grid line in each direction.
[[nodiscard]] Point motifOrigin(Size motif, Point pointer, int gridSpacing);

/// Places the context's motif once, using the options of the Motif tool, on the
/// active layer. The selection and drawing across the repeat apply. Pixels and
/// the motif reference are one undo step. Returns false if nothing changed.
bool placeMotif(const ToolContext& context, Point pointer, const MotifReferenceLookup& reference);

/// The tool "motif".
void registerMotifTools(ToolRegistry& registry, MotifReferenceLookup reference);

} // namespace loom
