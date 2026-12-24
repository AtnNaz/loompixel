#include "raster/TileGrid.h"

#include <algorithm>
#include <atomic>
#include <unordered_map>
#include <unordered_set>

namespace loom {
namespace {

int tilesFor(int pixels) { return (pixels + kTileSize - 1) / kTileSize; }

template <typename Pixel>
bool isBlank(const BasicTile<Pixel>& tile)
{
    return std::all_of(tile.pixels.begin(), tile.pixels.end(), [](Pixel p) { return p == Pixel{}; });
}

} // namespace

template <typename Pixel>
BasicTileGrid<Pixel>::BasicTileGrid(Size size)
    : m_size(size.isEmpty() ? Size{} : size)
    , m_columns(tilesFor(m_size.width))
    , m_rows(tilesFor(m_size.height))
    , m_tiles(static_cast<std::size_t>(m_columns) * static_cast<std::size_t>(m_rows))
{
}

template <typename Pixel>
typename BasicTileGrid<Pixel>::TilePtr BasicTileGrid<Pixel>::tile(TileCoord c) const { return containsTile(c) ? m_tiles[tileIndex(c)] : nullptr; }

template <typename Pixel>
const typename BasicTileGrid<Pixel>::Tile* BasicTileGrid<Pixel>::tileData(TileCoord c) const
{
    return containsTile(c) ? m_tiles[tileIndex(c)].get() : nullptr;
}

template <typename Pixel>
void BasicTileGrid<Pixel>::setTile(TileCoord c, TilePtr tile)
{
    if (containsTile(c))
        m_tiles[tileIndex(c)] = std::move(tile);
}

template <typename Pixel>
typename BasicTileGrid<Pixel>::Tile& BasicTileGrid<Pixel>::writableTile(TileCoord c)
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

template <typename Pixel>
Pixel BasicTileGrid<Pixel>::pixel(int x, int y) const
{
    if (!bounds().contains(Point{x, y}))
        return Pixel{};
    const Tile* data = tileData({x / kTileSize, y / kTileSize});
    return data ? data->row(y % kTileSize)[x % kTileSize] : Pixel{};
}

template <typename Pixel>
void BasicTileGrid<Pixel>::fillSpan(int y, int x0, int x1, Pixel color)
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
            const Pixel* row = current->row(localY);
            changes = std::any_of(row + (x - tileLeft), row + (end - tileLeft),
                                  [color](Pixel c) { return c != color; });
        } else {
            changes = color != Pixel{};
        }
        if (changes) {
            Pixel* row = writableTile(coord).row(localY);
            std::fill(row + (x - tileLeft), row + (end - tileLeft), color);
        }
        x = end;
    }
}

template <typename Pixel>
void BasicTileGrid<Pixel>::fill(Pixel color)
{
    TilePtr shared;
    if (color != Pixel{}) {
        auto solid = std::make_shared<Tile>();
        solid->pixels.fill(color);
        shared = std::move(solid);
    }
    std::fill(m_tiles.begin(), m_tiles.end(), shared);
}

template <typename Pixel>
void BasicTileGrid<Pixel>::readRect(const Rect& rect, Pixel* dst, std::ptrdiff_t stride) const
{
    const Rect inside = rect.intersected(bounds());
    if (inside != rect) {
        for (int y = 0; y < rect.height; ++y)
            std::fill_n(dst + y * stride, std::max(rect.width, 0), Pixel{});
    }
    for (int y = inside.top(); y < inside.bottom(); ++y) {
        Pixel* out = dst + (y - rect.y) * stride;
        for (int x = inside.left(); x < inside.right();) {
            const int tx = x / kTileSize;
            const int tileLeft = tx * kTileSize;
            const int end = std::min(inside.right(), tileLeft + kTileSize);
            if (const Tile* data = tileData({tx, y / kTileSize}))
                std::copy_n(data->row(y % kTileSize) + (x - tileLeft), end - x, out + (x - rect.x));
            else
                std::fill_n(out + (x - rect.x), end - x, Pixel{});
            x = end;
        }
    }
}

template <typename Pixel>
void BasicTileGrid<Pixel>::writeRect(const Rect& rect, const Pixel* src, std::ptrdiff_t stride)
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
                    const Pixel* row = sourceRow(y);
                    blank = std::all_of(row, row + part.width, [](Pixel c) { return c == Pixel{}; });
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

template <typename Pixel>
BasicTileGrid<Pixel> BasicTileGrid<Pixel>::resized(Size newSize, Point offset) const
{
    BasicTileGrid result(newSize);
    const Rect moved = bounds().translated(offset.x, offset.y);
    const bool aligned = offset.x % kTileSize == 0 && offset.y % kTileSize == 0;

    // Plain areas stay one shared tile when they move by part of a tile.
    std::unordered_map<const Tile*, bool> plainness;
    const auto isPlain = [&plainness](const Tile& candidate) {
        const auto [entry, isNew] = plainness.try_emplace(&candidate, false);
        if (isNew) {
            const Pixel first = candidate.pixels.front();
            entry->second = std::all_of(candidate.pixels.begin(), candidate.pixels.end(), [first](Pixel p) { return p == first; });
        }
        return entry->second;
    };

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
            const Rect sourceRect = tileRect.translated(-offset.x, -offset.y);
            if (moved.contains(tileRect)) {
                // All of it comes from up to four tiles of the old image.
                const int left = sourceRect.left() / kTileSize;
                const int top = sourceRect.top() / kTileSize;
                const TilePtr first = tile({left, top});
                bool same = true;
                for (int y = top; y <= (sourceRect.bottom() - 1) / kTileSize; ++y) {
                    for (int x = left; x <= (sourceRect.right() - 1) / kTileSize; ++x)
                        same = same && tileData({x, y}) == first.get();
                }
                if (same && (!first || isPlain(*first))) {
                    slot = first;
                    continue;
                }
            }
            auto copy = std::make_shared<Tile>();
            readRect(sourceRect, copy->pixels.data(), kTileSize);
            if (!isBlank(*copy))
                slot = std::move(copy);
        }
    }
    return result;
}

template <typename Pixel>
std::size_t BasicTileGrid<Pixel>::uniqueBytes() const
{
    std::unordered_set<const Tile*> distinct;
    for (const TilePtr& tile : m_tiles) {
        if (tile)
            distinct.insert(tile.get());
    }
    return distinct.size() * kTileBytes;
}

template class BasicTileGrid<Rgba8>;
template class BasicTileGrid<std::uint8_t>;

} // namespace loom
