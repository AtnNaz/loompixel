#include "color_operations/PixelRemap.h"

#include "core/Parallel.h"

#include <algorithm>
#include <array>
#include <compare>
#include <cstdint>
#include <iterator>
#include <map>
#include <memory>
#include <utility>

namespace loom {
namespace {

bool isBlank(const Tile& tile)
{
    return std::all_of(tile.pixels.begin(), tile.pixels.end(), [](Rgba8 p) { return p == kTransparent; });
}

} // namespace

void ProgressCounter::step()
{
    const std::size_t done = m_done.fetch_add(1, std::memory_order_relaxed) + 1;
    if (m_steps == 0 || done * 100 / m_steps == (done - 1) * 100 / m_steps)
        return;
    m_context.report(m_from + (m_to - m_from) * static_cast<double>(done) / static_cast<double>(m_steps));
}

bool remapPixels(TileGrid& grid, const MaskGrid* selection, const RowChange& change, const OperationContext& context,
                 double progressFrom, double progressTo)
{
    // Large grounds point at one shared tile many times: compute that one once,
    // which also keeps it shared.
    struct Source {
        const Tile* tile = nullptr;
        const MaskGrid::Tile* mask = nullptr;
        int width = kTileSize; ///< the part inside the canvas
        int height = kTileSize;
        auto operator<=>(const Source&) const = default;
    };
    std::map<Source, std::size_t> known;
    std::vector<Source> sources;
    std::vector<std::vector<TileCoord>> places;
    for (int y = 0; y < grid.rows(); ++y) {
        for (int x = 0; x < grid.columns(); ++x) {
            const MaskGrid::Tile* mask = selection ? selection->tileData({x, y}) : nullptr;
            if (selection && !mask)
                continue;
            const Source source{grid.tileData({x, y}), mask, std::min(kTileSize, grid.size().width - x * kTileSize),
                                std::min(kTileSize, grid.size().height - y * kTileSize)};
            const auto [entry, isNew] = known.try_emplace(source, sources.size());
            if (isNew) {
                sources.push_back(source);
                places.emplace_back();
            }
            places[entry->second].push_back({x, y});
        }
    }

    struct Outcome {
        bool changed = false;
        TilePtr tile;
    };
    std::vector<Outcome> outcomes(sources.size());
    ProgressCounter progress(context, sources.size(), progressFrom, progressTo);
    parallelFor(sources.size(), [&](std::size_t i) {
        if (context.isCancelled())
            return;
        const Source& source = sources[i];
        auto after = source.tile ? std::make_shared<Tile>(*source.tile) : std::make_shared<Tile>();
        bool changed = false;
        std::array<Rgba8, kTileSize> original;
        for (int y = 0; y < kTileSize; ++y) {
            Rgba8* row = after->row(y);
            std::copy_n(row, kTileSize, original.data());
            change(row, kTileSize, 0, y);
            for (int x = 0; source.mask && x < kTileSize; ++x) {
                if (source.mask->row(y)[x] < kSelectedCoverage)
                    row[x] = original[static_cast<std::size_t>(x)];
            }
            changed = changed || (y < source.height && !std::equal(row, row + source.width, original.data()));
        }
        if (changed)
            outcomes[i] = {true, isBlank(*after) ? nullptr : TilePtr(std::move(after))};
        progress.step();
    });
    if (context.isCancelled())
        return false;
    for (std::size_t i = 0; i < sources.size(); ++i) {
        for (const TileCoord place : places[i]) {
            if (outcomes[i].changed)
                grid.setTile(place, outcomes[i].tile);
        }
    }
    return true;
}

bool removeStrayPixels(TileGrid& grid, const MaskGrid* selection, const OperationContext& context)
{
    constexpr int side = kTileSize + 2;
    const auto sameColor = [](Rgba8 x, Rgba8 y) { return x.r == y.r && x.g == y.g && x.b == y.b; };
    const auto columns = static_cast<std::size_t>(grid.columns());
    std::vector<TilePtr> cleaned(columns * static_cast<std::size_t>(grid.rows()));
    parallelFor(cleaned.size(), [&](std::size_t index) {
        const TileCoord at{static_cast<int>(index % columns), static_cast<int>(index / columns)};
        const Tile* tile = grid.tileData(at);
        const MaskGrid::Tile* mask = selection ? selection->tileData(at) : nullptr;
        if (!tile || (selection && !mask) || context.isCancelled())
            return;
        // The tile with one more pixel on each side.
        std::vector<Rgba8> around(static_cast<std::size_t>(side) * side);
        const Rect area{at.x * kTileSize - 1, at.y * kTileSize - 1, side, side};
        grid.readRect(area, around.data(), side);
        if (selection) {
            // Pixels outside the selection keep colours that are not in the
            // palette. They must not spread, so they do not count as neighbours.
            std::vector<std::uint8_t> coverage(around.size());
            selection->readRect(area, coverage.data(), side);
            for (std::size_t i = 0; i < around.size(); ++i) {
                if (coverage[i] < kSelectedCoverage)
                    around[i] = kTransparent;
            }
        }
        std::shared_ptr<Tile> result;
        for (int y = 0; y < kTileSize; ++y) {
            for (int x = 0; x < kTileSize; ++x) {
                const Rgba8* pixel = around.data() + static_cast<std::ptrdiff_t>(y + 1) * side + (x + 1);
                // Neighbours on the sides come first: they win a tie.
                const Rgba8 neighbors[8] = {pixel[-1], pixel[1], pixel[-side], pixel[side],
                                            pixel[-side - 1], pixel[-side + 1], pixel[side - 1], pixel[side + 1]};
                if (pixel->a == 0
                    || std::any_of(std::begin(neighbors), std::end(neighbors),
                                   [&](Rgba8 n) { return n.a != 0 && sameColor(n, *pixel); }))
                    continue;
                std::ptrdiff_t most = 0;
                Rgba8 winner;
                for (const Rgba8 candidate : neighbors) {
                    if (candidate.a == 0)
                        continue;
                    const std::ptrdiff_t count = std::count_if(std::begin(neighbors), std::end(neighbors), [&](Rgba8 n) {
                        return n.a != 0 && sameColor(n, candidate);
                    });
                    if (count > most) {
                        most = count;
                        winner = candidate;
                    }
                }
                if (most == 0)
                    continue;
                if (!result)
                    result = std::make_shared<Tile>(*tile);
                result->row(y)[x] = {winner.r, winner.g, winner.b, pixel->a};
            }
        }
        cleaned[index] = std::move(result);
    });
    if (context.isCancelled())
        return false;
    for (std::size_t i = 0; i < cleaned.size(); ++i) {
        if (cleaned[i])
            grid.setTile({static_cast<int>(i % columns), static_cast<int>(i / columns)}, std::move(cleaned[i]));
    }
    return true;
}

void StripWriter::write(int tileRow, const std::vector<Rgba8>& strip)
{
    const int width = m_target.size().width;
    const int height = std::min(kTileSize, m_target.size().height - tileRow * kTileSize);
    std::vector<std::shared_ptr<Tile>> tiles(static_cast<std::size_t>(m_target.columns()));
    parallelFor(tiles.size(), [&](std::size_t column) {
        const int left = static_cast<int>(column) * kTileSize;
        const int count = std::min(kTileSize, width - left);
        const Tile* before = m_target.tileData({static_cast<int>(column), tileRow});
        const auto source = [&](int y) { return strip.data() + static_cast<std::ptrdiff_t>(y) * width + left; };
        bool same = true;
        for (int y = 0; y < height && same; ++y) {
            same = before ? std::equal(source(y), source(y) + count, before->row(y))
                          : std::all_of(source(y), source(y) + count, [](Rgba8 p) { return p == kTransparent; });
        }
        if (same)
            return;
        auto tile = std::make_shared<Tile>();
        tile->pixels.fill(*source(0)); // beyond the canvas, so that edge tiles can be solid, too
        for (int y = 0; y < height; ++y)
            std::copy_n(source(y), count, tile->row(y));
        tiles[column] = std::move(tile);
    });
    for (std::size_t column = 0; column < tiles.size(); ++column) {
        if (!tiles[column])
            continue;
        const auto& pixels = tiles[column]->pixels;
        const Rgba8 first = pixels[0];
        TilePtr tile = std::move(tiles[column]);
        if (std::all_of(pixels.begin(), pixels.end(), [first](Rgba8 p) { return p == first; })) {
            const auto known
                = std::find_if(m_solid.begin(), m_solid.end(), [first](const auto& s) { return s.first == first; });
            if (first == kTransparent)
                tile = nullptr;
            else if (known != m_solid.end())
                tile = known->second;
            else
                m_solid.emplace_back(first, tile);
        }
        m_target.setTile({static_cast<int>(column), tileRow}, std::move(tile));
    }
}

} // namespace loom
