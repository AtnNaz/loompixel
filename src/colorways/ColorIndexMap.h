#pragma once

#include "colorways/Colorway.h"

#include <cstdint>
#include <vector>

namespace loom {

/// Samples of a design, stored as numbers of distinct colour combinations.
///
/// Reading the pixels is the expensive part of drawing a design, and it is the
/// same for all of its colourways. This does it once; a colourway then costs one
/// small colour table. A "combination" is what the visible layers have at one
/// place, so the tables come from the same recolouring and blending as the real
/// result, also where layers are semi-transparent.
class ColorIndexMap {
public:
    /// Index of samples outside the canvas.
    static constexpr std::uint32_t kOutside = 0xFFFFFFFF;

    ColorIndexMap() = default;
    /// Samples the design at every crossing of the given columns and rows.
    /// Positions outside the canvas are allowed. The colour maps shown later
    /// should be those of the colourways in `state`: pixels hidden by opaque ones
    /// are left out if none of them can become visible.
    ColorIndexMap(const DocumentState& state, const std::vector<int>& columns, const std::vector<int>& rows);

    [[nodiscard]] int width() const { return m_width; }
    [[nodiscard]] int height() const { return m_height; }
    [[nodiscard]] const std::uint32_t* row(int y) const
    {
        return m_indices.data() + static_cast<std::ptrdiff_t>(y) * m_width;
    }

    /// The flattened, straight-alpha colour of each index.
    [[nodiscard]] std::vector<Rgba8> colors(const ColorMap& map) const;

private:
    int m_width = 0;
    int m_height = 0;
    std::vector<std::uint32_t> m_indices;
    /// A small design that has each combination in one pixel.
    DocumentState m_combinations;
    std::size_t m_count = 0;
};

/// Where to sample to fill `outputSize` pixels, `perPixel` samples each, from
/// `length` design pixels: the middle of equal parts.
[[nodiscard]] std::vector<int> evenSamples(int length, int outputSize, int perPixel);

/// Averages perPixel x perPixel samples into each output pixel, premultiplied.
/// Samples outside the canvas are transparent. `dst` has room for
/// (map.width() / perPixel) x (map.height() / perPixel) pixels.
void paintIndexMap(const ColorIndexMap& map, const std::vector<Rgba8>& colors, int perPixel, Rgba8* dst,
                   std::ptrdiff_t stride);

} // namespace loom
