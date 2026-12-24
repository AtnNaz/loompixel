#include "selection/MaskTiles.h"

#include "core/Parallel.h"

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <utility>

namespace loom::selection {

const MaskTilePtr& fullTile()
{
    static const MaskTilePtr tile = [] {
        auto full = std::make_shared<MaskTile>();
        full->pixels.fill(255);
        return full;
    }();
    return tile;
}

Rect tileArea(Size canvas, TileCoord coord)
{
    return Rect{coord.x * kTileSize, coord.y * kTileSize, kTileSize, kTileSize}.intersected(Rect::fromSize(canvas));
}

namespace {

/// 0 or 255 if all pixels of the area have that value, otherwise 1.
std::uint8_t uniformValue(const MaskTile& tile, const Rect& area)
{
    const std::uint8_t first = tile.pixels[0];
    if (first != 0 && first != 255)
        return 1;
    for (int y = 0; y < area.height; ++y) {
        const std::uint8_t* row = tile.row(y);
        if (std::any_of(row, row + area.width, [first](std::uint8_t c) { return c != first; }))
            return 1;
    }
    return first;
}

} // namespace

MaskTilePtr sealed(std::shared_ptr<MaskTile> tile, const Rect& area)
{
    if (!tile)
        return nullptr;
    switch (uniformValue(*tile, area)) {
    case 0: return nullptr;
    case 255: return fullTile();
    default: return tile;
    }
}

MaskPtr buildMask(Size canvas, const Rect& area, const std::function<MaskTilePtr(TileCoord)>& make,
                  const OperationContext& context)
{
    const Rect inside = area.intersected(Rect::fromSize(canvas));
    if (inside.isEmpty())
        return nullptr;
    auto mask = std::make_shared<MaskGrid>(canvas);
    const int left = inside.left() / kTileSize;
    const int top = inside.top() / kTileSize;
    const int columns = (inside.right() - 1) / kTileSize - left + 1;
    const int rows = (inside.bottom() - 1) / kTileSize - top + 1;
    const std::size_t count = static_cast<std::size_t>(columns) * static_cast<std::size_t>(rows);
    std::atomic<bool> any = false;
    std::atomic<std::size_t> finished = 0;
    parallelFor(count, [&](std::size_t i) {
        if (context.isCancelled())
            return;
        const auto index = static_cast<int>(i);
        const TileCoord coord{left + index % columns, top + index / columns};
        // Each index has its own slot, so this needs no lock.
        if (MaskTilePtr tile = make(coord)) {
            mask->setTile(coord, std::move(tile));
            any = true;
        }
        if (const std::size_t done = ++finished; done % 256 == 0)
            context.report(static_cast<double>(done) / static_cast<double>(count));
    });
    return any ? mask : nullptr;
}

MaskPtr normalized(const MaskPtr& mask, const OperationContext& context)
{
    if (!mask)
        return nullptr;
    return buildMask(mask->size(), mask->bounds(), [&](TileCoord coord) -> MaskTilePtr {
        MaskTilePtr tile = mask->tile(coord);
        if (!tile || tile == fullTile())
            return tile;
        switch (uniformValue(*tile, tileArea(mask->size(), coord))) {
        case 0: return nullptr;
        case 255: return fullTile();
        default: return tile;
        }
    }, context);
}

Coverage coverageOf(const MaskGrid& mask, const Rect& rect, Outside outside)
{
    const Rect inside = rect.intersected(mask.bounds());
    if (inside.isEmpty())
        return Coverage::None;
    bool none = outside == Outside::Unselected && inside != rect;
    bool full = false;
    for (int ty = inside.top() / kTileSize; ty <= (inside.bottom() - 1) / kTileSize; ++ty) {
        for (int tx = inside.left() / kTileSize; tx <= (inside.right() - 1) / kTileSize; ++tx) {
            const MaskTile* tile = mask.tileData({tx, ty});
            if (!tile)
                none = true;
            else if (tile == fullTile().get())
                full = true;
            else
                return Coverage::Mixed;
            if (none && full)
                return Coverage::Mixed;
        }
    }
    return full ? Coverage::Full : Coverage::None;
}

void readWithSurroundings(const MaskGrid& mask, const Rect& rect, Outside outside, std::uint8_t* out)
{
    const std::ptrdiff_t stride = rect.width;
    mask.readRect(rect, out, stride);
    const Rect inside = rect.intersected(mask.bounds());
    if (outside == Outside::Unselected || inside == rect || inside.isEmpty())
        return;
    const int left = inside.left() - rect.left();
    const int right = inside.right() - rect.left();
    const int top = inside.top() - rect.top();
    const int bottom = inside.bottom() - rect.top();
    for (int y = top; y < bottom; ++y) {
        std::uint8_t* row = out + y * stride;
        std::fill(row, row + left, row[left]);
        std::fill(row + right, row + rect.width, row[right - 1]);
    }
    for (int y = 0; y < top; ++y)
        std::copy_n(out + top * stride, rect.width, out + y * stride);
    for (int y = bottom; y < rect.height; ++y)
        std::copy_n(out + (bottom - 1) * stride, rect.width, out + y * stride);
}

} // namespace loom::selection
