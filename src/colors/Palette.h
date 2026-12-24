#pragma once

#include "colors/Color.h"

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

namespace loom {

struct PaletteEntry {
    Rgba8 color;
    std::string name;
    friend bool operator==(const PaletteEntry&, const PaletteEntry&) = default;
};

/// Ordered colour list. A plain value: documents store one and swap it as a whole.
struct Palette {
    std::string name;
    std::vector<PaletteEntry> entries;

    [[nodiscard]] std::optional<std::size_t> indexOf(Rgba8 color) const;
    friend bool operator==(const Palette&, const Palette&) = default;

    [[nodiscard]] static Palette defaultPalette();
};

} // namespace loom
