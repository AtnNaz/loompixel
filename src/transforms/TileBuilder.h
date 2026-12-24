#pragma once

#include "operations/Operation.h"
#include "raster/TileGrid.h"

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <utility>
#include <vector>

// Shared by the parts of this module that compute new tile grids.

namespace loom::detail {

/// Reports progress from several threads, at most once per percent.
class Progress {
public:
    Progress(const OperationContext& context, std::size_t steps) : m_context(context), m_steps(std::max<std::size_t>(steps, 1)) {}
    [[nodiscard]] bool isCancelled() const { return m_context.isCancelled(); }
    void step()
    {
        const std::size_t done = m_done.fetch_add(1) + 1;
        if (done * 100 / m_steps != (done - 1) * 100 / m_steps)
            m_context.report(static_cast<double>(done) / static_cast<double>(m_steps));
    }

private:
    const OperationContext& m_context;
    std::size_t m_steps;
    std::atomic<std::size_t> m_done{0};
};

/// The colour of a tile whose first `used` columns and rows are all the same.
template <typename Pixel>
std::optional<Pixel> solidColor(const BasicTile<Pixel>& tile, Size used = {kTileSize, kTileSize})
{
    const Pixel color = tile.pixels.front();
    for (int y = 0; y < used.height; ++y) {
        const Pixel* row = tile.row(y);
        if (!std::all_of(row, row + used.width, [color](Pixel p) { return p == color; }))
            return std::nullopt;
    }
    return color;
}

/// Keeps results as compact as their sources: blank tiles become null, and tiles
/// of one colour are stored once. A filled background of 32768 x 32768 pixels
/// would otherwise grow from one tile to 4 GB when it is rotated.
template <typename Pixel>
class SolidTiles {
public:
    using Ptr = std::shared_ptr<const BasicTile<Pixel>>;

    Ptr share(std::shared_ptr<BasicTile<Pixel>> tile, Size used = {kTileSize, kTileSize})
    {
        const std::optional<Pixel> color = solidColor(*tile, used);
        return color ? solid(*color) : Ptr(std::move(tile));
    }
    Ptr solid(Pixel color)
    {
        if (color == Pixel{})
            return nullptr;
        const std::lock_guard lock(m_mutex);
        for (const auto& [known, tile] : m_tiles) {
            if (known == color)
                return tile;
        }
        auto created = std::make_shared<BasicTile<Pixel>>();
        created->pixels.fill(color);
        if (m_tiles.size() < 64) // enough for grounds; motifs rarely fill tiles
            m_tiles.emplace_back(color, created);
        return created;
    }

private:
    std::mutex m_mutex;
    std::vector<std::pair<Pixel, Ptr>> m_tiles;
};

/// The tiles that a rectangle touches.
struct TileRange {
    TileCoord first;
    int columns = 0;
    int rows = 0;

    explicit TileRange(const Rect& area)
    {
        if (area.isEmpty())
            return;
        first = {floorDiv(area.left(), kTileSize), floorDiv(area.top(), kTileSize)};
        columns = floorDiv(area.right() - 1, kTileSize) - first.x + 1;
        rows = floorDiv(area.bottom() - 1, kTileSize) - first.y + 1;
    }
    [[nodiscard]] std::size_t count() const { return static_cast<std::size_t>(columns) * static_cast<std::size_t>(rows); }
    [[nodiscard]] TileCoord at(std::size_t index) const
    {
        const auto wide = static_cast<std::size_t>(columns);
        return {first.x + static_cast<int>(index % wide), first.y + static_cast<int>(index / wide)};
    }
};

[[nodiscard]] inline Rect tileRect(TileCoord c) { return {c.x * kTileSize, c.y * kTileSize, kTileSize, kTileSize}; }

/// Fast repeated reads of neighbouring pixels. Positions must be in bounds.
template <typename Pixel>
class TileReader {
public:
    explicit TileReader(const BasicTileGrid<Pixel>& grid) : m_grid(grid) {}
    [[nodiscard]] Pixel at(int x, int y)
    {
        const int tx = static_cast<int>(static_cast<unsigned>(x) / kTileSize);
        const int ty = static_cast<int>(static_cast<unsigned>(y) / kTileSize);
        if (tx != m_coord.x || ty != m_coord.y) {
            m_coord = {tx, ty};
            m_tile = m_grid.tileData(m_coord);
        }
        return m_tile ? m_tile->row(y - ty * kTileSize)[x - tx * kTileSize] : Pixel{};
    }

private:
    const BasicTileGrid<Pixel>& m_grid;
    TileCoord m_coord{-1, -1};
    const BasicTile<Pixel>* m_tile = nullptr;
};

} // namespace loom::detail
