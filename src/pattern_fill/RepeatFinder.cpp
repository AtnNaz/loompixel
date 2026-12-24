#include "pattern_fill/RepeatFinder.h"

#include "pattern_fill/RepeatRender.h"
#include "pattern_fill/TileJobs.h"

#include <algorithm>
#include <atomic>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <vector>

namespace loom {
namespace {

std::uint64_t scrambled(std::uint64_t value)
{
    value += 0x9E3779B97F4A7C15ULL;
    value = (value ^ (value >> 30)) * 0xBF58476D1CE4E5B9ULL;
    value = (value ^ (value >> 27)) * 0x94D049BB133111EBULL;
    return value ^ (value >> 31);
}

struct LineHashes {
    std::vector<std::uint64_t> columns;
    std::vector<std::uint64_t> rows;
};

/// One number for every column and every row, equal for equal lines.
bool hashLines(const DocumentState& state, const OperationContext& context, LineHashes& hashes)
{
    const Size size = state.size;
    hashes.columns.assign(static_cast<std::size_t>(size.width), 0);
    hashes.rows.assign(static_cast<std::size_t>(size.height), 0);
    std::mutex mutex;
    const auto bands = static_cast<std::size_t>(state.layers.front().pixels.rows());
    return runJobs(
        bands, context,
        [&](std::size_t band) {
            const int top = static_cast<int>(band) * kTileSize;
            const int bottom = std::min(size.height, top + kTileSize);
            std::vector<std::uint64_t> columns(hashes.columns.size());
            std::vector<Rgba8> line(hashes.columns.size());
            std::uint64_t layerSeed = 0;
            for (const Layer& layer : state.layers) {
                layerSeed = scrambled(layerSeed);
                for (int y = top; y < bottom; ++y) {
                    layer.pixels.readRect({0, y, size.width, 1}, line.data(), size.width);
                    const std::uint64_t rowSeed = scrambled(layerSeed ^ static_cast<std::uint64_t>(y));
                    std::uint64_t row = 0;
                    for (std::size_t x = 0; x < line.size(); ++x) {
                        const std::uint64_t pixel = std::bit_cast<std::uint32_t>(line[x]);
                        // Sums, so that bands can be added up in any order.
                        columns[x] += scrambled(rowSeed ^ pixel);
                        row += scrambled((layerSeed + x) ^ (pixel << 32));
                    }
                    hashes.rows[static_cast<std::size_t>(y)] += row; // only this band writes here
                }
            }
            const std::lock_guard lock(mutex);
            for (std::size_t x = 0; x < columns.size(); ++x)
                hashes.columns[x] += columns[x];
        },
        0.0, 0.8);
}

/// Smallest p with values[i] == values[i + p] wherever both exist, provided the
/// period occurs at least twice; otherwise the full length.
int smallestPeriod(const std::vector<std::uint64_t>& values)
{
    // The border table of the Knuth-Morris-Pratt search.
    std::vector<std::size_t> border(values.size());
    std::size_t matched = 0;
    for (std::size_t i = 1; i < values.size(); ++i) {
        while (matched > 0 && values[i] != values[matched])
            matched = border[matched - 1];
        if (values[i] == values[matched])
            ++matched;
        border[i] = matched;
    }
    const std::size_t period = values.size() - border.back();
    return static_cast<int>(period * 2 <= values.size() ? period : values.size());
}

/// Whether pixels (x, y) and (x + dx, y + dy) agree wherever both exist.
bool matches(const DocumentState& state, int dx, int dy)
{
    std::atomic<bool> equal{true};
    const int width = state.size.width - dx;
    const int height = state.size.height - dy;
    parallelFor(static_cast<std::size_t>(height), [&](std::size_t index) {
        if (!equal)
            return;
        const int y = static_cast<int>(index);
        std::vector<Rgba8> a(static_cast<std::size_t>(width));
        std::vector<Rgba8> b(a.size());
        for (const Layer& layer : state.layers) {
            layer.pixels.readRect({0, y, width, 1}, a.data(), width);
            layer.pixels.readRect({dx, y + dy, width, 1}, b.data(), width);
            if (a != b)
                equal = false;
        }
    });
    return equal;
}

/// Whether the right half of the repeat is its left half moved by half the
/// height, wrapping around.
bool isHalfDrop(const DocumentState& state, Size repeat)
{
    if (repeat.width % 2 != 0 || repeat.height % 2 != 0)
        return false;
    const int half = repeat.width / 2;
    std::atomic<bool> equal{true};
    parallelFor(static_cast<std::size_t>(repeat.height), [&](std::size_t index) {
        if (!equal)
            return;
        const int y = static_cast<int>(index);
        std::vector<Rgba8> a(static_cast<std::size_t>(half));
        std::vector<Rgba8> b(a.size());
        for (const Layer& layer : state.layers) {
            layer.pixels.readRect({0, y, half, 1}, a.data(), half);
            layer.pixels.readRect({half, (y + repeat.height / 2) % repeat.height, half, 1}, b.data(), half);
            if (a != b)
                equal = false;
        }
    });
    return equal;
}

} // namespace

Result<SmallestRepeat> findSmallestRepeat(const DocumentState& state, const OperationContext& context)
{
    SmallestRepeat result;
    result.size = state.size;
    if (state.size.isEmpty() || state.layers.empty())
        return result;
    LineHashes hashes;
    if (!hashLines(state, context, hashes))
        return cancelledError();
    result.size = {smallestPeriod(hashes.columns), smallestPeriod(hashes.rows)};
    // Hashes only suggest a period; the pixels decide.
    if (result.size.width < state.size.width && !matches(state, result.size.width, 0))
        result.size.width = state.size.width;
    if (context.isCancelled())
        return cancelledError();
    if (result.size.height < state.size.height && !matches(state, 0, result.size.height))
        result.size.height = state.size.height;
    if (context.isCancelled())
        return cancelledError();

    const RapportSettings& rapport = state.rapport;
    const RepeatShift shift = repeatShift(rapport, state.size);
    const bool plain = !rapport.mirrorX && !rapport.mirrorY;
    result.keepsLook = plain && state.size.width % result.size.width == 0
        && state.size.height % result.size.height == 0 && shift.perColumn % result.size.height == 0
        && shift.perRow % result.size.width == 0;
    // Mirrored or offset designs keep the arrangement they were drawn for.
    if (result.keepsLook && isHalfDrop(state, result.size)) {
        result.size.width /= 2;
        result.arrangement = RapportShift::HalfDrop;
    }
    return result;
}

Result<DocumentState> cropToSmallestRepeat(DocumentState state, const OperationContext& context)
{
    const Result<SmallestRepeat> found = findSmallestRepeat(state, context);
    if (!found)
        return found.error();
    const SmallestRepeat& repeat = found.value();
    if (repeat.size == state.size)
        return Error{ErrorCode::InvalidArgument, "The design contains no smaller repeat."};
    state.size = repeat.size;
    for (Layer& layer : state.layers)
        layer.pixels = layer.pixels.resized(repeat.size, {});
    state.selection = nullptr;
    state.rapport.shiftMode = repeat.arrangement;
    state.rapport.shift = 0;
    state.rapport.mirrorX = false;
    state.rapport.mirrorY = false;
    return state;
}

} // namespace loom
