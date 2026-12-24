#pragma once

#include "colors/ColorQuantizer.h"
#include "colors/Palette.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace loom {

/// Entries named by their value ("#A0B0C0"), without duplicates.
[[nodiscard]] Palette paletteOf(const std::vector<Rgba8>& colors, std::string name);
/// Removes later entries whose colour occurs before.
void removeDuplicates(Palette& palette);
/// Replaces every colour. Entries that were named by their value stay so.
void recolor(Palette& palette, const std::function<Rgba8(Rgba8)>& change);

enum class PaletteOrder {
    Hue, ///< greys first, by lightness, then around the colour circle from red
    Lightness,
    Chroma,
    Name,
    Usage, ///< by `usage`, which counts pixels
};
/// Ascending, and stable for equal entries.
void sortPalette(Palette& palette, PaletteOrder order, bool descending,
                 const std::function<std::uint64_t(Rgba8)>& usage = {});

/// Groups similar colours, taking them in the given order: each one joins the
/// most similar earlier group within `limit` (CIEDE2000) or starts a new one.
/// Returns, for each colour, the index of the colour that started its group.
[[nodiscard]] std::vector<std::size_t> groupSimilar(const std::vector<Rgba8>& colors, double limit,
                                                    const std::function<bool()>& cancelled = {});

enum class HarmonyScheme { Monochromatic, Analogous, Complementary, SplitComplementary, Triadic, Tetradic };
/// The hues of a scheme, in degrees on the Lab colour circle.
[[nodiscard]] std::vector<double> harmonyHues(HarmonyScheme scheme, double baseHue);
/// Turns the hue towards the nearest of `hues` by `strength`, 0..1. Lightness
/// and alpha stay; greys stay as they are.
[[nodiscard]] Rgba8 harmonized(Rgba8 color, const std::vector<double>& hues, double strength);

struct ColorAdjustment {
    double hue = 0.0;        ///< degrees
    double saturation = 0.0; ///< -1 grey .. 1 twice the chroma
    double lightness = 0.0;  ///< -1 black .. 1 white
};
[[nodiscard]] Rgba8 adjusted(Rgba8 color, const ColorAdjustment& adjustment);

/// For each colour of `first`, the most similar one of `second`.
struct PalettePair {
    std::size_t first = 0;
    std::size_t second = 0;
    double deltaE = 0.0;
};
/// Empty if either palette is.
[[nodiscard]] std::vector<PalettePair> nearestPairs(const Palette& first, const Palette& second);

/// A key that sorts names by the Turkish alphabet, without case. English names
/// come out in their usual order. Fixed, not taken from the system's language, so
/// that a macro gives the same result on every computer.
[[nodiscard]] std::string nameSortKey(const std::string& utf8);

} // namespace loom
