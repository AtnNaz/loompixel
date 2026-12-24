#pragma once

#include "core/Parallel.h"
#include "operations/Operation.h"
#include "raster/TileGrid.h"

#include <algorithm>
#include <atomic>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <utility>

namespace loom {

/// Gives finished tiles their cheapest form: none for a blank tile, and one
/// shared tile per colour for solid ones. Without it a flat 32768 x 32768 layer
/// would grow from one tile to 4 GB. May be used from several threads.
template <typename Pixel>
class TilePool {
public:
    using Tile = BasicTile<Pixel>;
    using TilePtr = std::shared_ptr<const Tile>;

    /// Only the top-left `used` pixels count; the rest lies beyond the canvas.
    [[nodiscard]] TilePtr keep(std::shared_ptr<Tile> tile, Size used)
    {
        const Pixel color = tile->pixels.front();
        for (int y = 0; y < used.height; ++y) {
            const Pixel* row = tile->row(y);
            if (!std::all_of(row, row + used.width, [color](Pixel p) { return p == color; }))
                return tile;
        }
        if (color == Pixel{})
            return nullptr;
        const std::lock_guard lock(m_mutex);
        TilePtr& solid = m_solid[keyOf(color)];
        if (!solid) {
            tile->pixels.fill(color);
            solid = std::move(tile);
        }
        return solid;
    }

private:
    static std::uint32_t keyOf(Pixel color)
    {
        if constexpr (sizeof(Pixel) == sizeof(std::uint32_t))
            return std::bit_cast<std::uint32_t>(color);
        else
            return color;
    }
    std::mutex m_mutex;
    std::map<std::uint32_t, TilePtr> m_solid;
};

/// parallelFor with cancelling and progress, the latter from `from` to `to`.
/// Returns false when cancelled.
inline bool runJobs(std::size_t count, const OperationContext& context, const std::function<void(std::size_t)>& body,
                    double from = 0.0, double to = 1.0)
{
    std::atomic<std::size_t> finished{0};
    parallelFor(count, [&](std::size_t job) {
        if (context.isCancelled())
            return;
        body(job);
        if (const std::size_t done = ++finished; done % 64 == 0)
            context.report(from + (to - from) * static_cast<double>(done) / static_cast<double>(count));
    });
    return !context.isCancelled();
}

} // namespace loom
