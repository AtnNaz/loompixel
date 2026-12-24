#include "colorways/LibraryPalette.h"

#include "colorways/ColorDifferenceLocal.h"

#include <algorithm>
#include <utility>

namespace loom {

std::string displayName(const LibraryColor& color)
{
    if (color.name.empty() && color.code.empty())
        return toHex(color.color);
    if (color.code.empty() || color.name.empty())
        return color.name + color.code;
    return color.code + ' ' + color.name;
}

Palette toDesignPalette(const LibraryPalette& palette)
{
    Palette result;
    result.name = palette.name;
    for (const LibraryColor& entry : palette.colors)
        result.entries.push_back({entry.color, displayName(entry)});
    return result;
}

LibraryPalette toLibraryPalette(const Palette& palette)
{
    LibraryPalette result;
    result.name = palette.name;
    for (const PaletteEntry& entry : palette.entries)
        result.colors.push_back({entry.color, entry.name, {}, {}, {}});
    return result;
}

Palette appended(Palette palette, const Palette& added)
{
    for (const PaletteEntry& entry : added.entries) {
        if (!palette.indexOf(entry.color))
            palette.entries.push_back(entry);
    }
    return palette;
}

std::vector<ColorMatch> closestColors(const std::vector<LibraryColor>& colors, Rgba8 color, std::size_t count)
{
    const localcolor::Lab wanted = localcolor::toLab(color);
    std::vector<ColorMatch> matches(colors.size());
    for (std::size_t i = 0; i < colors.size(); ++i)
        matches[i] = {i, localcolor::ciede2000(wanted, localcolor::toLab(colors[i].color))};
    count = std::min(count, matches.size());
    std::partial_sort(matches.begin(), matches.begin() + static_cast<std::ptrdiff_t>(count), matches.end(),
                      [](const ColorMatch& a, const ColorMatch& b) {
                          return a.difference != b.difference ? a.difference < b.difference : a.index < b.index;
                      });
    matches.resize(count);
    return matches;
}

} // namespace loom
