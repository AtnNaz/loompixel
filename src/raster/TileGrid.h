#pragma once

#include "colors/Color.h"
#include "core/Geometry.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

namespace loom {

inline constexpr int kTileSize = 128;

struct TileCoord {
    int x = 0;
    int y = 0;
    friend constexpr bool operator==(const TileCoord&, const TileCoord&) = default;
};

template <typename Pixel>
struct BasicTile {
    std::array<Pixel, static_cast<std::size_t>(kTileSize) * kTileSize> pixels{};

    [[nodiscard]] Pixel* row(int y) { return pixels.data() + static_cast<std::ptrdiff_t>(y) * kTileSize; }
    [[nodiscard]] const Pixel* row(int y) const
    {
        return pixels.data() + static_cast<std::ptrdiff_t>(y) * kTileSize;
    }
};

/// Sparse, copy-on-write pixel storage.
///
/// - A null tile holds only Pixel{} (transparent, or not selected) and costs no
///   pixel memory.
/// - Copying a grid copies tile pointers only. A tile is duplicated the first
///   time it is written while something else still references it, so snapshots
///   for undo and background saving are cheap.
/// - fill() makes every tile point at one shared solid tile.
///
/// One grid must not be used from two threads while one of them writes, but
/// copies of a grid may be read freely on other threads.
/// Pixels of edge tiles that lie outside size() are unspecified; every read
/// function clips them away.
template <typename Pixel>
class BasicTileGrid {
public:
    using Tile = BasicTile<Pixel>;
    using TilePtr = std::shared_ptr<const Tile>;

    BasicTileGrid() = default;
    explicit BasicTileGrid(Size size);

    [[nodiscard]] Size size() const { return m_size; }
    [[nodiscard]] Rect bounds() const { return Rect::fromSize(m_size); }
    [[nodiscard]] int columns() const { return m_columns; }
    [[nodiscard]] int rows() const { return m_rows; }

    /// Pixel{} outside the bounds.
    [[nodiscard]] Pixel pixel(int x, int y) const;
    /// Ignored outside the bounds.
    void setPixel(int x, int y, Pixel color) { fillSpan(y, x, x + 1, color); }

    /// Sets pixels [x0, x1) of row y, clipped. Leaves a tile untouched (and
    /// still shared) when it already holds the requested values.
    void fillSpan(int y, int x0, int x1, Pixel color);
    void fill(Pixel color);

    /// Copies `rect` to dst, whose rows are `stride` pixels apart. The part of
    /// rect outside the bounds becomes Pixel{}.
    void readRect(const Rect& rect, Pixel* dst, std::ptrdiff_t stride) const;
    /// Copies src into `rect`; the part outside the bounds is ignored.
    void writeRect(const Rect& rect, const Pixel* src, std::ptrdiff_t stride);

    [[nodiscard]] bool containsTile(TileCoord c) const
    {
        return c.x >= 0 && c.y >= 0 && c.x < m_columns && c.y < m_rows;
    }
    /// Null for empty or out-of-range tiles.
    [[nodiscard]] TilePtr tile(TileCoord c) const;
    [[nodiscard]] const Tile* tileData(TileCoord c) const;
    void setTile(TileCoord c, TilePtr tile);
    [[nodiscard]] std::size_t tileIndex(TileCoord c) const
    {
        return static_cast<std::size_t>(c.y) * static_cast<std::size_t>(m_columns) + static_cast<std::size_t>(c.x);
    }

    /// A grid of newSize holding this image moved by `offset`. Whole tiles are
    /// shared rather than copied when the offset is tile-aligned.
    [[nodiscard]] BasicTileGrid resized(Size newSize, Point offset) const;

    /// Memory held by this grid's distinct tiles.
    [[nodiscard]] std::size_t uniqueBytes() const;

private:
    Tile& writableTile(TileCoord c);

    Size m_size;
    int m_columns = 0;
    int m_rows = 0;
    std::vector<TilePtr> m_tiles;
};

using TileGrid = BasicTileGrid<Rgba8>;
using Tile = TileGrid::Tile;
using TilePtr = TileGrid::TilePtr;
inline constexpr std::size_t kTileBytes = sizeof(Tile);

/// Selection coverage: 0 not selected, 255 fully selected.
using MaskGrid = BasicTileGrid<std::uint8_t>;

extern template class BasicTileGrid<Rgba8>;
extern template class BasicTileGrid<std::uint8_t>;

} // namespace loom
