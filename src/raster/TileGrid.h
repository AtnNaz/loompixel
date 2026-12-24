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

struct Tile {
    std::array<Rgba8, static_cast<std::size_t>(kTileSize) * kTileSize> pixels{};

    [[nodiscard]] Rgba8* row(int y) { return pixels.data() + static_cast<std::ptrdiff_t>(y) * kTileSize; }
    [[nodiscard]] const Rgba8* row(int y) const
    {
        return pixels.data() + static_cast<std::ptrdiff_t>(y) * kTileSize;
    }
};
inline constexpr std::size_t kTileBytes = sizeof(Tile);

using TilePtr = std::shared_ptr<const Tile>;

/// Sparse, copy-on-write pixel storage.
///
/// - A null tile is fully transparent and costs no pixel memory.
/// - Copying a grid copies tile pointers only. A tile is duplicated the first
///   time it is written while something else still references it, so snapshots
///   for undo and background saving are cheap.
/// - fill() makes every tile point at one shared solid tile.
///
/// One grid must not be used from two threads while one of them writes, but
/// copies of a grid may be read freely on other threads.
/// Pixels of edge tiles that lie outside size() are unspecified; every read
/// function clips them away.
class TileGrid {
public:
    TileGrid() = default;
    explicit TileGrid(Size size);

    [[nodiscard]] Size size() const { return m_size; }
    [[nodiscard]] Rect bounds() const { return Rect::fromSize(m_size); }
    [[nodiscard]] int columns() const { return m_columns; }
    [[nodiscard]] int rows() const { return m_rows; }

    /// Transparent outside the bounds.
    [[nodiscard]] Rgba8 pixel(int x, int y) const;
    /// Ignored outside the bounds.
    void setPixel(int x, int y, Rgba8 color) { fillSpan(y, x, x + 1, color); }

    /// Sets pixels [x0, x1) of row y, clipped. Leaves a tile untouched (and
    /// still shared) when it already holds the requested values.
    void fillSpan(int y, int x0, int x1, Rgba8 color);
    void fill(Rgba8 color);

    /// Copies `rect` to dst, whose rows are `stride` pixels apart. The part of
    /// rect outside the bounds becomes transparent.
    void readRect(const Rect& rect, Rgba8* dst, std::ptrdiff_t stride) const;
    /// Copies src into `rect`; the part outside the bounds is ignored.
    void writeRect(const Rect& rect, const Rgba8* src, std::ptrdiff_t stride);

    [[nodiscard]] bool containsTile(TileCoord c) const
    {
        return c.x >= 0 && c.y >= 0 && c.x < m_columns && c.y < m_rows;
    }
    /// Null for transparent or out-of-range tiles.
    [[nodiscard]] TilePtr tile(TileCoord c) const;
    [[nodiscard]] const Tile* tileData(TileCoord c) const;
    void setTile(TileCoord c, TilePtr tile);
    [[nodiscard]] std::size_t tileIndex(TileCoord c) const
    {
        return static_cast<std::size_t>(c.y) * static_cast<std::size_t>(m_columns) + static_cast<std::size_t>(c.x);
    }

    /// A grid of newSize holding this image moved by `offset`. Whole tiles are
    /// shared rather than copied when the offset is tile-aligned.
    [[nodiscard]] TileGrid resized(Size newSize, Point offset) const;

    /// Memory held by this grid's distinct tiles.
    [[nodiscard]] std::size_t uniqueBytes() const;

private:
    Tile& writableTile(TileCoord c);

    Size m_size;
    int m_columns = 0;
    int m_rows = 0;
    std::vector<TilePtr> m_tiles;
};

} // namespace loom
