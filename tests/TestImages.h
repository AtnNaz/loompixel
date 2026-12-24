#pragma once

#include "document/DocumentState.h"

#include <random>

namespace loom::test {

/// Two layers with noise, flat areas, holes and partial transparency: every
/// path through the compositor. Deterministic for a given size.
inline DocumentState noisyDesign(Size size)
{
    DocumentState state = DocumentState::create(size, {240, 235, 220, 255});
    std::mt19937 random(42);
    const auto byte = [&] { return static_cast<std::uint8_t>(random() & 0xFF); };

    TileGrid& base = state.layers[0].pixels;
    for (int y = 0; y < size.height; y += 3) {
        for (int x = static_cast<int>(random() % 40); x < size.width; x += 40)
            base.fillSpan(y, x, x + 17, {byte(), byte(), byte(), 255});
    }
    for (int y = size.height / 4; y < size.height / 2; ++y)
        base.fillSpan(y, size.width / 3, size.width / 2, kTransparent);

    Layer upper;
    upper.id = 2;
    upper.name = "Upper \xC4\xB1\xC5\x9F\xC4\xB1k"; // Turkish letters, UTF-8
    upper.opacity = 0.6F;
    upper.pixels = TileGrid(size);
    for (int y = 10; y < size.height; y += 2)
        upper.pixels.fillSpan(y, y % 50, size.width - y % 30, {byte(), byte(), byte(), byte()});
    state.layers.push_back(std::move(upper));
    state.activeLayer = 2;
    return state;
}

} // namespace loom::test
