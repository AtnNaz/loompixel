#pragma once

#include "colors/Color.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <vector>

namespace loom {

struct ColorCount {
    Rgba8 color;
    std::uint64_t pixels = 0;
    friend bool operator==(const ColorCount&, const ColorCount&) = default;
};

enum class QuantizeMethod {
    MedianCut, ///< splits the RGB cube; keeps rare but distinct colours well
    KMeans,    ///< clusters in Lab; smallest visible error
    /// Clusters in Lab that differ clearly. A large area with noise or uneven light
    /// stays one colour, and a small area of another colour keeps its own.
    Distinct,
};

struct QuantizeRequest {
    QuantizeMethod method = QuantizeMethod::KMeans;
    std::size_t count = 16;
    /// These colours are part of the result, unchanged and in front.
    std::vector<Rgba8> locked;
    /// Represent each group by a colour that occurs in it instead of its mean.
    bool existingColorsOnly = true;
    std::function<bool()> cancelled;
};

/// Chooses at most `count` colours that represent `colors` well. Each colour
/// must be listed once, but may occur with several alpha values. Ignores alpha;
/// the result is opaque and has no duplicates. If there are no more than
/// `count` different colours, they are the result. The locked colours come
/// first, the others follow by the number of pixels they stand for.
/// The same input always gives the same result. Empty after cancelling.
[[nodiscard]] std::vector<Rgba8> quantize(const std::vector<ColorCount>& colors, const QuantizeRequest& request);

} // namespace loom
