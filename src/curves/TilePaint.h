#pragma once

#include "curves/SpanRegion.h"
#include "document/DocumentState.h"
#include "raster/PixelImage.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <vector>

namespace loom::drawing {

/// One bit per pixel of a tile, two words a row, lowest bit leftmost.
struct TileBits {
    static constexpr int kWordsPerRow = 2;
    static_assert(kTileSize == 64 * kWordsPerRow);
    std::array<std::uint64_t, static_cast<std::size_t>(kTileSize) * kWordsPerRow> words{};

    [[nodiscard]] std::uint64_t* row(int y) { return words.data() + static_cast<std::ptrdiff_t>(y) * kWordsPerRow; }
    [[nodiscard]] const std::uint64_t* row(int y) const
    {
        return words.data() + static_cast<std::ptrdiff_t>(y) * kWordsPerRow;
    }
    [[nodiscard]] bool test(int x, int y) const { return ((row(y)[x / 64] >> (x % 64)) & 1u) != 0; }
    void set(int x, int y) { row(y)[x / 64] |= std::uint64_t{1} << (x % 64); }
    void setSpan(int y, int x0, int x1);
    [[nodiscard]] bool isEmpty() const;
};

enum class TileCoverage {
    None,
    Some, ///< the pixels set in the TileBits
    All,  ///< every pixel of the tile that lies on the canvas
};

/// What paintTiles() writes: a colour or, if set, a pattern that repeats from
/// the canvas origin. Fully transparent pattern pixels leave the design as it is.
struct TilePaint {
    Rgba8 color;
    PixelImagePtr pattern{};
    std::vector<Rgba8> protectedColors{}; ///< pixels that have one of these stay as they are
};

/// Paints the covered pixels of one layer inside the selection. For areas too
/// large for a PixelEdit: works on many tiles at once, and tiles that become
/// one colour share their memory. `cover` runs on several threads; the bits it
/// gets are empty.
void paintTiles(DocumentState& state, LayerId layer,
                const std::function<TileCoverage(TileCoord, TileBits&)>& cover, const TilePaint& paint);

/// Paints a normalised region of canvas pixels.
void paintRegion(DocumentState& state, LayerId layer, const SpanRegion& region, const TilePaint& paint);

} // namespace loom::drawing
