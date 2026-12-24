#include "raster/TileGrid.h"

#include <algorithm>
#include <atomic>
#include <unordered_set>

namespace loom {
namespace {

int tilesFor(int pixels) { return (pixels + kTileSize - 1) / kTileSize; }

bool isTransparent(const Tile& tile)
{
    return std::all_of(tile.pixels.begin(), tile.pixels.end(), [](Rgba8 c) { return c == kTransparent; });
}

} // namespace

TileGrid::TileGrid(Size size)
    : m_size(size.isEmpty() ? Size{} : size)
    , m_columns(tilesFor(m_size.width))
    , m_rows(tilesFor(m_size.height))
    , m_tiles(static_cast<std::size_t>(m_columns) * static_cast<std::size_t>(m_rows))
{
}

TilePtr TileGrid::tile(TileCoord c) const { return containsTile(c) ? m_tiles[tileIndex(c)] : nullptr; }

const Tile* TileGrid::tileData(TileCoord c) const
{
    return containsTile(c) ? m_tiles[tileIndex(c)].get() : nullptr;
}

void TileGrid::setTile(TileCoord c, TilePtr tile)
{
    if (containsTile(c))
        m_tiles[tileIndex(c)] = std::move(tile);
}

Tile& TileGrid::writableTile(TileCoord c)
{
    TilePtr& slot = m_tiles[tileIndex(c)];
    if (!slot) {
        slot = std::make_shared<Tile>();
    } else if (slot.use_count() != 1) {
        slot = std::make_shared<Tile>(*slot);
    } else {
        // Another thread may have just dropped the last other reference.
        // Order our writes after its reads.
        std::atomic_thread_fence(std::memory_order_acquire);
    }
    // Every Tile is created non-const (make_shared<Tile>), and this grid now
    // holds the only reference, so writing through it is well defined.
    return const_cast<Tile&>(*slot);
}

Rgba8 TileGrid::pixel(int x, int y) const
{
    if (!bounds().contains(Point{x, y}))
        return kTransparent;
    const Tile* data = tileData({x / kTileSize, y / kTileSize});
    return data ? data->row(y % kTileSize)[x % kTileSize] : kTransparent;
}

void TileGrid::fillSpan(int y, int x0, int x1, Rgba8 color)
{
    x0 = std::max(x0, 0);
    x1 = std::min(x1, m_size.width);
    if (y < 0 || y >= m_size.height || x0 >= x1)
        return;

    const int ty = y / kTileSize;
    const int localY = y % kTileSize;
    for (int x = x0; x < x1;) {
        const int tx = x / kTileSize;
        const int tileLeft = tx * kTileSize;
        const int end = std::min(x1, tileLeft + kTileSize);
        const TileCoord coord{tx, ty};
        const Tile* current = m_tiles[tileIndex(coord)].get();

        bool changes = false;
        if (current) {
            const Rgba8* row = current->row(localY);
            changes = std::any_of(row + (x - tileLeft), row + (end - tileLeft),
                                  [color](Rgba8 c) { return c != color; });
        } else {
            changes = color != kTransparent;
        }
        if (changes) {
            Rgba8* row = writableTile(coord).row(localY);
            std::fill(row + (x - tileLeft), row + (end - tileLeft), color);
        }
        x = end;
    }
}

void TileGrid::fill(Rgba8 color)
{
    TilePtr shared;
    if (color != kTransparent) {
        auto solid = std::make_shared<Tile>();
        solid->pixels.fill(color);
        shared = std::move(solid);
    }
    std::fill(m_tiles.begin(), m_tiles.end(), shared);
}

void TileGrid::readRect(const Rect& rect, Rgba8* dst, std::ptrdiff_t stride) const
{
    const Rect inside = rect.intersected(bounds());
    if (inside != rect) {
        for (int y = 0; y < rect.height; ++y)
            std::fill_n(dst + y * stride, std::max(rect.width, 0), kTransparent);
    }
    for (int y = inside.top(); y < inside.bottom(); ++y) {
        Rgba8* out = dst + (y - rect.y) * stride;
        for (int x = inside.left(); x < inside.right();) {
            const int tx = x / kTileSize;
            const int tileLeft = tx * kTileSize;
            const int end = std::min(inside.right(), tileLeft + kTileSize);
            if (const Tile* data = tileData({tx, y / kTileSize}))
                std::copy_n(data->row(y % kTileSize) + (x - tileLeft), end - x, out + (x - rect.x));
            else
                std::fill_n(out + (x - rect.x), end - x, kTransparent);
            x = end;
        }
    }
}

void TileGrid::writeRect(const Rect& rect, const Rgba8* src, std::ptrdiff_t stride)
{
    const Rect inside = rect.intersected(bounds());
    if (inside.isEmpty())
        return;
    for (int ty = inside.top() / kTileSize; ty <= (inside.bottom() - 1) / kTileSize; ++ty) {
        for (int tx = inside.left() / kTileSize; tx <= (inside.right() - 1) / kTileSize; ++tx) {
            const Rect part
                = inside.intersected({tx * kTileSize, ty * kTileSize, kTileSize, kTileSize});
            const auto sourceRow = [&](int y) { return src + (y - rect.y) * stride + (part.x - rect.x); };

            if (!m_tiles[tileIndex({tx, ty})]) {
                bool blank = true;
                for (int y = part.top(); y < part.bottom() && blank; ++y) {
                    const Rgba8* row = sourceRow(y);
                    blank = std::all_of(row, row + part.width, [](Rgba8 c) { return c == kTransparent; });
                }
                if (blank)
                    continue; // keep the grid sparse
            }
            Tile& target = writableTile({tx, ty});
            for (int y = part.top(); y < part.bottom(); ++y)
                std::copy_n(sourceRow(y), part.width, target.row(y % kTileSize) + part.x % kTileSize);
        }
    }
}

TileGrid TileGrid::resized(Size newSize, Point offset) const
{
    TileGrid result(newSize);
    const Rect moved = bounds().translated(offset.x, offset.y);
    const bool aligned = offset.x % kTileSize == 0 && offset.y % kTileSize == 0;

    for (int ty = 0; ty < result.m_rows; ++ty) {
        for (int tx = 0; tx < result.m_columns; ++tx) {
            const Rect tileRect{tx * kTileSize, ty * kTileSize, kTileSize, kTileSize};
            if (tileRect.intersected(moved).isEmpty())
                continue;
            TilePtr& slot = result.m_tiles[result.tileIndex({tx, ty})];
            if (aligned) {
                const TileCoord source{tx - offset.x / kTileSize, ty - offset.y / kTileSize};
                // Share a tile only if all of its pixels were inside the old
                // image: the unspecified ones must not become visible.
                if (moved.contains(tileRect)) {
                    slot = tile(source);
                    continue;
                }
                if (!tileData(source))
                    continue;
            }
            auto copy = std::make_shared<Tile>();
            readRect(tileRect.translated(-offset.x, -offset.y), copy->pixels.data(), kTileSize);
            if (!isTransparent(*copy))
                slot = std::move(copy);
        }
    }
    return result;
}

std::size_t TileGrid::uniqueBytes() const
{
    std::unordered_set<const Tile*> distinct;
    for (const TilePtr& tile : m_tiles) {
        if (tile)
            distinct.insert(tile.get());
    }
    return distinct.size() * kTileBytes;
}

} // namespace loom
