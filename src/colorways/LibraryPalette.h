#pragma once

#include "colors/Palette.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace loom {

inline constexpr std::size_t kMaxLibraryColors = 10000;

/// A colour with what a yarn or dye supplier's list says about it.
struct LibraryColor {
    Rgba8 color;
    std::string name;
    std::string code;
    std::string supplier;
    std::string notes;
    friend bool operator==(const LibraryColor&, const LibraryColor&) = default;
};

/// A palette of the library. A colour book is one that shows codes, suppliers
/// and notes; plain palettes keep these fields, too, if they have any.
struct LibraryPalette {
    std::int64_t id = 0; ///< 0: not stored yet
    std::string name;
    std::string notes;
    bool isBook = false;
    std::vector<LibraryColor> colors;
    friend bool operator==(const LibraryPalette&, const LibraryPalette&) = default;
};

/// The code and the name, or the colour value if both are missing.
[[nodiscard]] std::string displayName(const LibraryColor& color);
[[nodiscard]] Palette toDesignPalette(const LibraryPalette& palette);
[[nodiscard]] LibraryPalette toLibraryPalette(const Palette& palette);
/// `palette` followed by the colours of `added` that it does not have yet.
[[nodiscard]] Palette appended(Palette palette, const Palette& added);

struct ColorMatch {
    std::size_t index = 0;
    double difference = 0.0; ///< CIEDE2000
};
/// The colours closest to `color`, best first; equally close ones in list order.
/// Ignores opacity.
[[nodiscard]] std::vector<ColorMatch> closestColors(const std::vector<LibraryColor>& colors, Rgba8 color,
                                                    std::size_t count);

} // namespace loom
