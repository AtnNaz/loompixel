#include "colors/PaletteTools.h"

#include "colors/ColorScience.h"

#include <algorithm>
#include <cmath>
#include <string>
#include <tuple>
#include <utility>

namespace loom {

Palette paletteOf(const std::vector<Rgba8>& colors, std::string name)
{
    Palette palette;
    palette.name = std::move(name);
    for (const Rgba8 color : colors)
        palette.entries.push_back({color, toHex(color)});
    removeDuplicates(palette);
    return palette;
}

void removeDuplicates(Palette& palette)
{
    std::vector<PaletteEntry> kept;
    for (PaletteEntry& entry : palette.entries) {
        if (std::none_of(kept.begin(), kept.end(), [&](const PaletteEntry& k) { return k.color == entry.color; }))
            kept.push_back(std::move(entry));
    }
    palette.entries = std::move(kept);
}

void recolor(Palette& palette, const std::function<Rgba8(Rgba8)>& change)
{
    for (PaletteEntry& entry : palette.entries) {
        const bool namedByValue = entry.name == toHex(entry.color);
        entry.color = change(entry.color);
        if (namedByValue)
            entry.name = toHex(entry.color);
    }
}

void sortPalette(Palette& palette, PaletteOrder order, bool descending,
                 const std::function<std::uint64_t(Rgba8)>& usage)
{
    // Text and numbers in one key, so that one comparison fits all orders.
    using Key = std::tuple<std::string, double, double>;
    const std::string none;
    std::vector<std::pair<Key, PaletteEntry>> keyed;
    for (PaletteEntry& entry : palette.entries) {
        const Lch lch = toLch(entry.color);
        Key key;
        switch (order) {
        case PaletteOrder::Hue: key = lch.c < kGreyChroma ? Key{none, -1.0, lch.l} : Key{none, lch.h, lch.l}; break;
        case PaletteOrder::Lightness: key = Key{none, lch.l, 0.0}; break;
        case PaletteOrder::Chroma: key = Key{none, lch.c, 0.0}; break;
        case PaletteOrder::Name: key = Key{entry.name, 0.0, 0.0}; break;
        case PaletteOrder::Usage: key = Key{none, usage ? double(usage(entry.color)) : 0.0, 0.0}; break;
        }
        keyed.emplace_back(std::move(key), std::move(entry));
    }
    std::stable_sort(keyed.begin(), keyed.end(), [descending](const auto& x, const auto& y) {
        return descending ? y.first < x.first : x.first < y.first;
    });
    for (std::size_t i = 0; i < keyed.size(); ++i)
        palette.entries[i] = std::move(keyed[i].second);
}

std::vector<std::size_t> groupSimilar(const std::vector<Rgba8>& colors, double limit,
                                      const std::function<bool()>& cancelled)
{
    NearestColor starters;
    std::vector<std::size_t> starterIndex;
    std::vector<std::size_t> result(colors.size());
    for (std::size_t i = 0; i < colors.size(); ++i) {
        if (i % 256 == 0 && cancelled && cancelled())
            return {};
        const Lab lab = toLab(colors[i]);
        if (const auto match = starters.find(lab, limit)) {
            result[i] = starterIndex[match->index];
            continue;
        }
        starters.add(lab);
        starterIndex.push_back(i);
        result[i] = i;
    }
    return result;
}

std::vector<double> harmonyHues(HarmonyScheme scheme, double baseHue)
{
    std::vector<double> hues;
    switch (scheme) {
    case HarmonyScheme::Monochromatic: hues = {0.0}; break;
    case HarmonyScheme::Analogous: hues = {0.0, 30.0, -30.0}; break;
    case HarmonyScheme::Complementary: hues = {0.0, 180.0}; break;
    case HarmonyScheme::SplitComplementary: hues = {0.0, 150.0, 210.0}; break;
    case HarmonyScheme::Triadic: hues = {0.0, 120.0, 240.0}; break;
    case HarmonyScheme::Tetradic: hues = {0.0, 90.0, 180.0, 270.0}; break;
    }
    for (double& hue : hues)
        hue = normalizedHue(hue + baseHue);
    return hues;
}

Rgba8 harmonized(Rgba8 color, const std::vector<double>& hues, double strength)
{
    Lch lch = toLch(color);
    if (lch.c < kGreyChroma || hues.empty() || strength <= 0.0)
        return color;
    double turn = 360.0;
    for (const double hue : hues) {
        const double difference = hueDifference(lch.h, hue);
        if (std::abs(difference) < std::abs(turn))
            turn = difference;
    }
    lch.h += turn * std::min(strength, 1.0);
    return fromLch(lch, color.a);
}

Rgba8 adjusted(Rgba8 color, const ColorAdjustment& adjustment)
{
    if (adjustment.hue == 0.0 && adjustment.saturation == 0.0 && adjustment.lightness == 0.0)
        return color;
    Lch lch = toLch(color);
    lch.h += adjustment.hue;
    lch.c *= 1.0 + adjustment.saturation;
    lch.l += (adjustment.lightness > 0.0 ? 100.0 - lch.l : lch.l) * adjustment.lightness;
    return fromLch(lch, color.a);
}

std::vector<PalettePair> nearestPairs(const Palette& first, const Palette& second)
{
    std::vector<Rgba8> colors;
    for (const PaletteEntry& entry : second.entries)
        colors.push_back(entry.color);
    const NearestColor nearest(colors);
    std::vector<PalettePair> pairs;
    for (std::size_t i = 0; i < first.entries.size(); ++i) {
        if (const auto match = nearest.find(first.entries[i].color))
            pairs.push_back({i, match->index, match->deltaE});
    }
    return pairs;
}

} // namespace loom
