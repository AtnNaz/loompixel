#pragma once

#include "core/Result.h"
#include "document/DocumentState.h"

#include <cstdint>
#include <vector>

namespace loom {

enum class VariationMethod {
    RotateHue,     ///< turns all hues by the same angle, in equal steps around the circle
    ChangeTone,    ///< lighter or darker, and more or less saturated
    Permute,       ///< exchanges the colours with each other
    MatchLightness ///< takes colours from a list, keeping the order from dark to light
};

struct VariationSettings {
    VariationMethod method = VariationMethod::RotateHue;
    int count = 4;             ///< 1..64
    std::uint32_t seed = 1;    ///< the same seed gives the same colourways
    double strength = 0.5;     ///< 0..1, for ChangeTone
    std::vector<Rgba8> source; ///< for MatchLightness
};

/// Alternatives to `base`: the same `from` colours with other `to` colours, no
/// two alike and none like `base`. There may be fewer than asked for when there
/// are not enough different possibilities. Opacity stays with its colour.
[[nodiscard]] Result<std::vector<std::vector<ColorMapping>>> generateVariations(const std::vector<ColorMapping>& base,
                                                                                const VariationSettings& settings);

} // namespace loom
