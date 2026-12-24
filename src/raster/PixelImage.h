#pragma once

#include "colors/Color.h"
#include "core/Geometry.h"

#include <cstddef>
#include <memory>
#include <vector>

namespace loom {

/// A small, dense, straight-alpha image: motifs, pattern tiles, clipboard
/// content, buffers of the transform engine. Designs live in a TileGrid.
struct PixelImage {
    Size size;
    std::vector<Rgba8> pixels; ///< rows from top to bottom, without padding

    PixelImage() = default;
    explicit PixelImage(Size s, Rgba8 fill = kTransparent)
        : size(s.isEmpty() ? Size{} : s), pixels(static_cast<std::size_t>(size.area()), fill)
    {
    }

    [[nodiscard]] bool isEmpty() const { return size.isEmpty(); }
    [[nodiscard]] Rgba8* row(int y) { return pixels.data() + static_cast<std::ptrdiff_t>(y) * size.width; }
    [[nodiscard]] const Rgba8* row(int y) const
    {
        return pixels.data() + static_cast<std::ptrdiff_t>(y) * size.width;
    }
    /// Transparent outside the image.
    [[nodiscard]] Rgba8 at(int x, int y) const
    {
        return x < 0 || y < 0 || x >= size.width || y >= size.height ? kTransparent : row(y)[x];
    }
    friend bool operator==(const PixelImage&, const PixelImage&) = default;
};

using PixelImagePtr = std::shared_ptr<const PixelImage>;

} // namespace loom
