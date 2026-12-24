#pragma once

#include "colors/ColorQuantizer.h"
#include "core/Result.h"
#include "document/DocumentState.h"
#include "operations/Operation.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace loom {

/// Every colour with its exact number of pixels, most frequent first. Fully
/// transparent pixels are not a colour and are counted apart.
struct ColorCounts {
    std::vector<ColorCount> colors;
    std::uint64_t colored = 0;     ///< pixels with a colour
    std::uint64_t transparent = 0;

    [[nodiscard]] std::uint64_t total() const { return colored + transparent; }
};

enum class CountedPixels {
    Design,    ///< all visible layers, flattened
    Layer,     ///< the active layer, even if it is hidden
    Selection, ///< the flattened design inside the selection
};

/// Counting stops with ErrorCode::LimitExceeded beyond this many colours, more
/// than opaque ones can be.
inline constexpr std::size_t kMaxCountedColors = std::size_t{1} << 24;

[[nodiscard]] Result<ColorCounts> countColors(const DocumentState& state, CountedPixels source,
                                              const OperationContext& context = {});

/// Counts the selected pixels of some layers together. With `ignoreAlpha`,
/// partly transparent pixels count as their opaque colour.
[[nodiscard]] Result<ColorCounts> countLayerColors(const DocumentState& state, const std::vector<LayerId>& layers,
                                                   bool ignoreAlpha, const OperationContext& context = {});

/// What the statistics panel shows.
struct ColorStatistics {
    ColorCounts counts;
    std::array<std::uint64_t, 256> red{};
    std::array<std::uint64_t, 256> green{};
    std::array<std::uint64_t, 256> blue{};
    std::array<std::uint64_t, 101> lightness{}; ///< by rounded L of Lab
    /// Up to eight groups of similar colours, each shown by its representative.
    std::vector<ColorCount> dominant;
};

inline constexpr std::size_t kDominantColors = 8;

[[nodiscard]] Result<ColorStatistics> analyzeColors(const DocumentState& state, CountedPixels source,
                                                    const OperationContext& context = {});

} // namespace loom
