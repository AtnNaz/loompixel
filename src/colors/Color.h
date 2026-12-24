#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace loom {

/// 8-bit sRGB colour with straight (non-premultiplied) alpha, in memory order
/// R, G, B, A on every platform.
struct Rgba8 {
    std::uint8_t r = 0;
    std::uint8_t g = 0;
    std::uint8_t b = 0;
    std::uint8_t a = 0;
    friend constexpr bool operator==(const Rgba8&, const Rgba8&) = default;
};
static_assert(sizeof(Rgba8) == 4 && alignof(Rgba8) == 1);

inline constexpr Rgba8 kTransparent{0, 0, 0, 0};
inline constexpr Rgba8 kWhite{255, 255, 255, 255};
inline constexpr Rgba8 kBlack{0, 0, 0, 255};

/// "#RRGGBB", or "#RRGGBBAA" when the colour is not fully opaque.
[[nodiscard]] std::string toHex(Rgba8 color);
/// Accepts RRGGBB and RRGGBBAA with an optional leading '#', in any case.
[[nodiscard]] std::optional<Rgba8> colorFromHex(std::string_view text);

/// Exactly rounded a * b / 255.
[[nodiscard]] constexpr std::uint8_t mul255(unsigned a, unsigned b)
{
    const unsigned t = a * b + 128u;
    return static_cast<std::uint8_t>((t + (t >> 8)) >> 8);
}

[[nodiscard]] constexpr Rgba8 premultiplied(Rgba8 c)
{
    if (c.a == 255)
        return c;
    return {mul255(c.r, c.a), mul255(c.g, c.a), mul255(c.b, c.a), c.a};
}

/// Moves `from` towards `to` by coverage/255. Interpolates premultiplied values,
/// so a transparent colour does not bleed in. Exact at coverage 0 and 255.
[[nodiscard]] constexpr Rgba8 mixColors(Rgba8 from, Rgba8 to, std::uint8_t coverage)
{
    if (coverage == 0 || from == to)
        return from;
    if (coverage == 255)
        return to;
    const unsigned toWeight = unsigned{to.a} * coverage;
    const unsigned fromWeight = unsigned{from.a} * (255u - coverage);
    const unsigned total = toWeight + fromWeight; // alpha scaled by 255
    if (total == 0)
        return {};
    const auto mix = [&](unsigned a, unsigned b) {
        return static_cast<std::uint8_t>((a * fromWeight + b * toWeight + total / 2) / total);
    };
    return {mix(from.r, to.r), mix(from.g, to.g), mix(from.b, to.b), static_cast<std::uint8_t>((total + 127) / 255)};
}

} // namespace loom
