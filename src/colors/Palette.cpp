#include "colors/Palette.h"

namespace loom {

std::optional<std::size_t> Palette::indexOf(Rgba8 color) const
{
    for (std::size_t i = 0; i < entries.size(); ++i) {
        if (entries[i].color == color)
            return i;
    }
    return std::nullopt;
}

Palette Palette::defaultPalette()
{
    return {"Default",
            {
                {{0x1A, 0x1A, 0x1A, 255}, "Black"},      {{0xFF, 0xFF, 0xFF, 255}, "White"},
                {{0xF3, 0xEA, 0xD7, 255}, "Ivory"},      {{0xD9, 0xC3, 0x9A, 255}, "Beige"},
                {{0xB0, 0x8D, 0x57, 255}, "Camel"},      {{0x6B, 0x46, 0x2A, 255}, "Walnut"},
                {{0x7A, 0x1F, 0x24, 255}, "Madder"},     {{0xB8, 0x3A, 0x2E, 255}, "Rust Red"},
                {{0xD9, 0x7B, 0x34, 255}, "Terracotta"}, {{0xE0, 0xB0, 0x3C, 255}, "Saffron"},
                {{0x6F, 0x7F, 0x3F, 255}, "Olive"},      {{0x2F, 0x5D, 0x46, 255}, "Forest"},
                {{0x3E, 0x8A, 0x8C, 255}, "Turquoise"},  {{0x22, 0x3A, 0x66, 255}, "Indigo"},
                {{0x7D, 0x9C, 0xBF, 255}, "Sky"},        {{0x8C, 0x8C, 0x8C, 255}, "Grey"},
            }};
}

} // namespace loom
