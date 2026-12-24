#pragma once

#include "colors/ColorQuantizer.h"
#include "core/Result.h"
#include "document/DocumentState.h"
#include "operations/Operation.h"

#include <cstddef>
#include <functional>
#include <vector>

namespace loom {

/// The active layer, or all visible layers that are not locked.
[[nodiscard]] Result<std::vector<LayerId>> layersToRecolor(const DocumentState& state, bool allLayers);

/// Replaces the selected pixels of some layers by `change(colour)`. `change` is
/// called from several threads, once for every colour that occurs, and not for
/// fully transparent pixels: those become `transparentBecomes`.
[[nodiscard]] Result<DocumentState> recolorLayers(DocumentState state, const std::vector<LayerId>& layers,
                                                  const std::function<Rgba8(Rgba8)>& change,
                                                  const OperationContext& context,
                                                  Rgba8 transparentBecomes = kTransparent);

enum class Dithering { None, FloydSteinberg, Ordered };

struct PaletteMapping {
    /// Pixels take the most similar of these colours (CIEDE2000).
    std::vector<Rgba8> palette;
    /// Written in place of the palette colour at the same position. Empty: the
    /// palette colour itself.
    std::vector<Rgba8> output;
    Dithering dithering = Dithering::None;
    bool removeStrayPixels = false; ///< only without dithering
    /// Makes partly transparent pixels opaque or fully transparent. Otherwise
    /// every pixel keeps its transparency.
    bool hardTransparency = false;
};

inline constexpr std::size_t kMaxMappingColors = 4096;

/// Afterwards the selected pixels of the layers contain only output colours.
[[nodiscard]] Result<DocumentState> mapToPalette(DocumentState state, const std::vector<LayerId>& layers,
                                                 const PaletteMapping& mapping, const OperationContext& context = {});

} // namespace loom
