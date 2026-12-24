#pragma once

#include "document/DocumentState.h"
#include "operations/Operation.h"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <utility>
#include <vector>

namespace loom {

/// Colour operations take a pixel as selected when at least half of it is.
/// Mixing at soft edges would create colours that nobody asked for.
inline constexpr std::uint8_t kSelectedCoverage = 128;

/// Reports the progress of parallel work, at most once per percent.
class ProgressCounter {
public:
    ProgressCounter(const OperationContext& context, std::size_t steps, double from = 0.0, double to = 1.0)
        : m_context(context), m_steps(steps), m_from(from), m_to(to)
    {
    }
    void step();

private:
    const OperationContext& m_context;
    std::size_t m_steps;
    double m_from;
    double m_to;
    std::atomic<std::size_t> m_done{0};
};

/// Changes a row of pixels that starts at (x, y), counted inside a tile, because
/// equal tiles are computed only once.
using RowChange = std::function<void(Rgba8* pixels, int count, int x, int y)>;

/// Applies `change` to the selected pixels. Tiles that stay the same remain
/// shared with the input, and tiles that were equal stay one tile. Returns
/// false if it was cancelled; the grid is unchanged then.
[[nodiscard]] bool remapPixels(TileGrid& grid, const MaskGrid* selection, const RowChange& change,
                               const OperationContext& context, double progressFrom, double progressTo);

/// Gives a selected pixel that has no neighbour of its own colour the most
/// frequent colour around it. Transparent pixels neither change nor count.
[[nodiscard]] bool removeStrayPixels(TileGrid& grid, const MaskGrid* selection, const OperationContext& context);

/// Replaces `target`'s tiles by those of a strip of rows (kTileSize high, as
/// wide as the grid) where they differ. One solid tile serves for all of its
/// colour.
class StripWriter {
public:
    explicit StripWriter(TileGrid& target) : m_target(target) {}
    void write(int tileRow, const std::vector<Rgba8>& strip);

private:
    TileGrid& m_target;
    std::vector<std::pair<Rgba8, TilePtr>> m_solid;
};

} // namespace loom
