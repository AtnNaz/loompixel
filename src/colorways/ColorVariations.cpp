#include "colorways/ColorVariations.h"

#include "colorways/ColorDifferenceLocal.h"
#include "colorways/Colorway.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <numbers>
#include <utility>

namespace loom {
namespace {

using localcolor::Lab;
using localcolor::toLab;

/// SplitMix64. The standard library's distributions and shuffle give different
/// results on different compilers.
class Random {
public:
    explicit Random(std::uint64_t seed) : m_state(seed) {}

    std::uint64_t next()
    {
        m_state += 0x9E3779B97F4A7C15ULL;
        std::uint64_t z = m_state;
        z = (z ^ (z >> 30U)) * 0xBF58476D1CE4E5B9ULL;
        z = (z ^ (z >> 27U)) * 0x94D049BB133111EBULL;
        return z ^ (z >> 31U);
    }
    std::size_t below(std::size_t limit) { return static_cast<std::size_t>(next() % limit); }
    double unit() { return static_cast<double>(next() >> 11U) / 9007199254740992.0; } ///< [0, 1)

private:
    std::uint64_t m_state;
};

bool isColored(Rgba8 color) { return color.r != color.g || color.g != color.b; }

/// Distinct colours from dark to light.
std::vector<Rgba8> byLightness(std::vector<Rgba8> colors)
{
    std::vector<std::pair<double, Rgba8>> keyed;
    for (const Rgba8 color : colors) {
        if (color.a != 0 && std::none_of(keyed.begin(), keyed.end(), [&](const auto& k) { return k.second == color; }))
            keyed.emplace_back(toLab(color).l, color);
    }
    std::sort(keyed.begin(), keyed.end(), [](const auto& a, const auto& b) {
        const auto value = [](Rgba8 c) { return std::uint32_t{c.r} << 24U | std::uint32_t{c.g} << 16U | std::uint32_t{c.b} << 8U | c.a; };
        return a.first != b.first ? a.first < b.first : value(a.second) < value(b.second);
    });
    colors.clear();
    for (const auto& entry : keyed)
        colors.push_back(entry.second);
    return colors;
}

std::vector<Rgba8> targetsOf(const std::vector<ColorMapping>& mappings)
{
    std::vector<Rgba8> colors;
    for (const ColorMapping& mapping : mappings)
        colors.push_back(mapping.to);
    return colors;
}

/// Replaces each target by the colour at the same place in `after`.
std::vector<ColorMapping> replaced(std::vector<ColorMapping> mappings, const std::vector<Rgba8>& before,
                                   const std::vector<Rgba8>& after)
{
    for (ColorMapping& mapping : mappings) {
        const auto it = std::find(before.begin(), before.end(), mapping.to);
        if (it != before.end())
            mapping.to = after[static_cast<std::size_t>(it - before.begin())];
    }
    return mappings;
}

std::vector<ColorMapping> rotated(std::vector<ColorMapping> mappings, double degrees)
{
    const double cosine = std::cos(degrees * std::numbers::pi / 180.0);
    const double sine = std::sin(degrees * std::numbers::pi / 180.0);
    for (ColorMapping& mapping : mappings) {
        if (!isColored(mapping.to))
            continue;
        const Lab lab = toLab(mapping.to);
        const std::uint8_t alpha = mapping.to.a;
        mapping.to = localcolor::reducedToSrgb({lab.l, lab.a * cosine - lab.b * sine, lab.a * sine + lab.b * cosine});
        mapping.to.a = alpha;
    }
    return mappings;
}

/// `lighter` in -1..1, `saturation` as a factor.
std::vector<ColorMapping> toned(std::vector<ColorMapping> mappings, double lighter, double saturation)
{
    // A power curve keeps black, white and the order of the colours.
    const double exponent = std::pow(2.5, -lighter);
    for (ColorMapping& mapping : mappings) {
        const Lab lab = toLab(mapping.to);
        const double chroma = isColored(mapping.to) ? saturation : 0.0;
        const std::uint8_t alpha = mapping.to.a;
        mapping.to = localcolor::reducedToSrgb(
            {100.0 * std::pow(std::clamp(lab.l / 100.0, 0.0, 1.0), exponent), lab.a * chroma, lab.b * chroma});
        mapping.to.a = alpha;
    }
    return mappings;
}

/// `count` colours of an ordered list, still in order: evenly spread, or a
/// random choice. Repeats colours if the list is too short.
std::vector<Rgba8> picked(const std::vector<Rgba8>& source, std::size_t count, Random* random)
{
    std::vector<Rgba8> result;
    if (random && source.size() > count) {
        std::size_t missing = count;
        for (std::size_t i = 0; i < source.size() && missing > 0; ++i) {
            if (random->below(source.size() - i) < missing) {
                result.push_back(source[i]);
                --missing;
            }
        }
        return result;
    }
    for (std::size_t i = 0; i < count; ++i) {
        const std::size_t steps = count > 1 ? count - 1 : 2;
        const std::size_t position = count > 1 ? i : 1; // a single colour takes the middle
        result.push_back(source[(position * (source.size() - 1) * 2 + steps) / (steps * 2)]);
    }
    return result;
}

} // namespace

Result<std::vector<std::vector<ColorMapping>>> generateVariations(const std::vector<ColorMapping>& base,
                                                                  const VariationSettings& settings)
{
    if (settings.count < 1 || settings.count > 64)
        return Error{ErrorCode::InvalidArgument, "The number of colourways must be between 1 and 64."};
    if (!(settings.strength >= 0.0 && settings.strength <= 1.0))
        return Error{ErrorCode::InvalidArgument, "The strength must be between 0 and 1."};
    const std::vector<Rgba8> colors = byLightness(targetsOf(base));
    if (colors.empty())
        return Error{ErrorCode::InvalidArgument, "There are no colours to vary."};
    if (settings.method == VariationMethod::RotateHue && std::none_of(colors.begin(), colors.end(), isColored))
        return Error{ErrorCode::InvalidArgument, "The colours are all grey, so they have no hue to turn."};
    if (settings.method == VariationMethod::Permute && colors.size() < 2)
        return Error{ErrorCode::InvalidArgument, "Exchanging colours needs at least two different ones."};
    const std::vector<Rgba8> source = byLightness(settings.source);
    if (settings.method == VariationMethod::MatchLightness && source.empty())
        return Error{ErrorCode::InvalidArgument, "The chosen palette has no colours."};

    Random random(settings.seed);
    std::vector<std::vector<ColorMapping>> results;
    const auto isNew = [&](const std::vector<ColorMapping>& candidate) {
        return candidate != base && std::find(results.begin(), results.end(), candidate) == results.end();
    };
    const auto wanted = static_cast<std::size_t>(settings.count);
    // Random choices can repeat an earlier one, so there are spare attempts.
    for (std::size_t attempt = 0; results.size() < wanted && attempt < wanted + 200; ++attempt) {
        std::vector<ColorMapping> candidate;
        switch (settings.method) {
        case VariationMethod::RotateHue: {
            if (attempt >= wanted)
                return results;
            const double step = 360.0 / static_cast<double>(wanted + 1);
            candidate = rotated(base, step * (static_cast<double>(attempt) + 1.0 + (random.unit() - 0.5) * 0.5));
            break;
        }
        case VariationMethod::ChangeTone: {
            // Lightness in even steps, so the results spread over the range.
            const double at = (static_cast<double>(attempt % wanted) + random.unit()) / static_cast<double>(wanted);
            const double lighter = (2.0 * at - 1.0) * settings.strength;
            candidate = toned(base, lighter, 1.0 + (2.0 * random.unit() - 1.0) * settings.strength);
            break;
        }
        case VariationMethod::Permute: {
            std::vector<Rgba8> shuffled = colors;
            for (std::size_t i = shuffled.size() - 1; i > 0; --i)
                std::swap(shuffled[i], shuffled[random.below(i + 1)]);
            candidate = replaced(base, colors, shuffled);
            break;
        }
        case VariationMethod::MatchLightness:
            candidate = replaced(base, colors, picked(source, colors.size(), attempt == 0 ? nullptr : &random));
            break;
        }
        if (isNew(candidate))
            results.push_back(std::move(candidate));
    }
    if (results.empty())
        return Error{ErrorCode::InvalidArgument, "These settings change none of the colours."};
    return results;
}

} // namespace loom
