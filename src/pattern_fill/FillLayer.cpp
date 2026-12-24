#include "pattern_fill/FillLayer.h"

#include "pattern_fill/TileJobs.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace loom {
namespace {

/// Tiles with equal keys get equal content.
using TileKey = std::tuple<std::int64_t, std::int64_t, const void*, const void*, bool, bool>;

struct TileJob {
    TileCoord at; ///< the first tile that needs this content
    TilePtr result;
};

bool isFullySelected(const MaskGrid::Tile& mask, Size used)
{
    for (int y = 0; y < used.height; ++y) {
        const std::uint8_t* row = mask.row(y);
        if (!std::all_of(row, row + used.width, [](std::uint8_t c) { return c == 255; }))
            return false;
    }
    return true;
}

} // namespace

Result<DocumentState> fillActiveLayer(DocumentState state, const FillPattern& pattern, bool keepUnderTransparent,
                                      const OperationContext& context)
{
    if (const std::optional<std::string> problem = activeLayerProblem(state))
        return Error{ErrorCode::InvalidArgument, *problem};
    const Rect area = selectionBounds(state);
    if (area.isEmpty())
        return state;

    TileGrid& grid = state.findLayer(state.activeLayer)->pixels;
    const Size size = state.size;
    const auto usedPart = [size](TileCoord at) {
        return Size{std::min(kTileSize, size.width - at.x * kTileSize), std::min(kTileSize, size.height - at.y * kTileSize)};
    };

    std::vector<TileJob> jobs;
    std::vector<std::pair<TileCoord, std::size_t>> targets;
    std::map<TileKey, std::size_t> known;
    for (int ty = area.top() / kTileSize; ty <= (area.bottom() - 1) / kTileSize; ++ty) {
        for (int tx = area.left() / kTileSize; tx <= (area.right() - 1) / kTileSize; ++tx) {
            const TileCoord at{tx, ty};
            const MaskGrid::Tile* mask = state.selection ? state.selection->tileData(at) : nullptr;
            if (state.selection && !mask)
                continue;
            const std::int64_t left = std::int64_t{tx} * kTileSize;
            const std::int64_t top = std::int64_t{ty} * kTileSize;
            const Size used = usedPart(at);
            const TileKey key{pattern.periodX > 0 ? left % pattern.periodX : -1 - left,
                              pattern.periodY > 0 ? top % pattern.periodY : -1 - top,
                              grid.tileData(at),
                              mask,
                              used.width < kTileSize,
                              used.height < kTileSize};
            const auto [it, isNew] = known.try_emplace(key, jobs.size());
            if (isNew)
                jobs.push_back({at, nullptr});
            targets.emplace_back(at, it->second);
        }
    }

    TilePool<Rgba8> pool;
    const bool completed = runJobs(jobs.size(), context, [&](std::size_t index) {
        TileJob& job = jobs[index];
        const Size used = usedPart(job.at);
        const Tile* before = grid.tileData(job.at);
        const MaskGrid::Tile* mask = state.selection ? state.selection->tileData(job.at) : nullptr;
        const bool whole = !mask || isFullySelected(*mask, used);
        auto tile = before ? std::make_shared<Tile>(*before) : std::make_shared<Tile>();
        std::array<Rgba8, kTileSize> colors;
        bool changed = false;
        for (int y = 0; y < used.height; ++y) {
            pattern.row(job.at.x * kTileSize, job.at.y * kTileSize + y, used.width, colors.data());
            Rgba8* out = tile->row(y);
            const std::uint8_t* coverage = whole ? nullptr : mask->row(y);
            for (int x = 0; x < used.width; ++x) {
                const Rgba8 color = colors[static_cast<std::size_t>(x)];
                if (keepUnderTransparent && color.a == 0)
                    continue;
                const Rgba8 next = coverage ? mixColors(out[x], color, coverage[x]) : color;
                changed = changed || next != out[x];
                out[x] = next;
            }
        }
        job.result = changed ? pool.keep(std::move(tile), used) : grid.tile(job.at);
    });
    if (!completed)
        return cancelledError();
    for (const auto& [at, job] : targets)
        grid.setTile(at, jobs[job].result);
    return state;
}

} // namespace loom
