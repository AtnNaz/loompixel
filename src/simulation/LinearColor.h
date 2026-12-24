#pragma once

#include "colors/Color.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>

namespace loom::simulation {

/// Light, not encoded sRGB: these values may be averaged and multiplied.
struct LinearColor {
    float r = 0.0F;
    float g = 0.0F;
    float b = 0.0F;
};

[[nodiscard]] const std::array<float, 256>& linearTable();
[[nodiscard]] const std::array<std::uint8_t, 65536>& encodingTable();

[[nodiscard]] inline LinearColor toLinear(Rgba8 color)
{
    const auto& table = linearTable();
    return {table[color.r], table[color.g], table[color.b]};
}

[[nodiscard]] inline std::uint8_t encode(float linear)
{
    return encodingTable()[static_cast<std::size_t>(std::clamp(linear, 0.0F, 1.0F) * 65535.0F + 0.5F)];
}

/// Exact for any opaque colour that went through toLinear().
[[nodiscard]] inline Rgba8 toEncoded(LinearColor color, float coverage)
{
    return {encode(color.r), encode(color.g), encode(color.b),
            static_cast<std::uint8_t>(std::clamp(coverage, 0.0F, 1.0F) * 255.0F + 0.5F)};
}

/// `color` as seen on top of an opaque ground.
[[nodiscard]] inline LinearColor over(Rgba8 color, LinearColor ground)
{
    const LinearColor c = toLinear(color);
    if (color.a == 255)
        return c;
    const float a = static_cast<float>(color.a) / 255.0F;
    return {ground.r + (c.r - ground.r) * a, ground.g + (c.g - ground.g) * a, ground.b + (c.b - ground.b) * a};
}

} // namespace loom::simulation
