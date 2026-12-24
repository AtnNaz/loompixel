// Feather, expand, contract and border. Each tile is computed on its own from the
// mask around it, and only tiles near an edge need any work at all.

#include "selection/MaskTiles.h"

#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <utility>
#include <vector>

namespace loom::selection {
namespace {

/// A tile with `margin` pixels on each side.
Rect withMargin(TileCoord coord, int margin)
{
    return {coord.x * kTileSize - margin, coord.y * kTileSize - margin, kTileSize + 2 * margin, kTileSize + 2 * margin};
}

std::vector<std::uint8_t> read(const MaskGrid& mask, const Rect& rect, Outside outside)
{
    std::vector<std::uint8_t> pixels(static_cast<std::size_t>(rect.width) * static_cast<std::size_t>(rect.height));
    readWithSurroundings(mask, rect, outside, pixels.data());
    return pixels;
}

// ------------------------------------------------------------------ feather

/// Mean over 2 * radius + 1 values. A constant row stays exactly as it is.
void boxBlur(const std::uint16_t* in, std::uint16_t* out, int count, int radius)
{
    const auto width = static_cast<std::uint32_t>(2 * radius + 1);
    const auto at = [&](int i) { return std::uint32_t{in[std::clamp(i, 0, count - 1)]}; };
    std::uint32_t sum = width / 2; // for rounding
    for (int i = -radius; i <= radius; ++i)
        sum += at(i);
    for (int i = 0; i < count; ++i) {
        out[i] = static_cast<std::uint16_t>(sum / width);
        sum += at(i + radius + 1);
        sum -= at(i - radius);
    }
}

/// Three box blurs one after another come close to a Gaussian, but end exactly
/// after `radius` pixels.
void featherTile(const std::vector<std::uint8_t>& around, int side, int radius, MaskTile& tile)
{
    const int steps[] = {(radius + 2) / 3, (radius + 1) / 3, radius / 3};
    const auto length = static_cast<std::size_t>(side);
    std::vector<std::uint16_t> line(length);
    std::vector<std::uint16_t> blurred(length);
    const auto blurLine = [&] {
        for (const int step : steps) {
            if (step == 0)
                continue;
            boxBlur(line.data(), blurred.data(), side, step);
            std::swap(line, blurred);
        }
    };
    // Rows first, keeping the columns of the tile; stored as columns, so that
    // the second pass runs along memory, too.
    std::vector<std::uint16_t> columns(length * kTileSize);
    for (std::size_t y = 0; y < length; ++y) {
        std::transform(around.begin() + static_cast<std::ptrdiff_t>(y * length),
                       around.begin() + static_cast<std::ptrdiff_t>((y + 1) * length), line.begin(),
                       [](std::uint8_t c) { return static_cast<std::uint16_t>(c * 256); });
        blurLine();
        for (std::size_t x = 0; x < kTileSize; ++x)
            columns[x * length + y] = line[x + static_cast<std::size_t>(radius)];
    }
    for (std::size_t x = 0; x < kTileSize; ++x) {
        std::copy_n(columns.begin() + static_cast<std::ptrdiff_t>(x * length), length, line.begin());
        blurLine();
        for (std::size_t y = 0; y < kTileSize; ++y)
            tile.pixels[y * kTileSize + x]
                = static_cast<std::uint8_t>((line[y + static_cast<std::size_t>(radius)] + 128) / 256);
    }
}

// ------------------------------------------------------------------- expand

/// Half the width of the structuring element in each line, from its middle.
/// Round ones hold offsets up to radius + 1/2, so that they look round and a
/// radius of 1 includes the diagonal neighbours.
std::vector<int> halfWidths(int radius, Corners corners)
{
    std::vector<int> widths(static_cast<std::size_t>(radius) + 1, radius);
    if (corners == Corners::Round) {
        int width = radius;
        for (int dy = 0; dy <= radius; ++dy) {
            while (width * width + dy * dy > radius * radius + radius)
                --width;
            widths[static_cast<std::size_t>(dy)] = width;
        }
    }
    return widths;
}

/// Each pixel becomes the highest value under the structuring element.
///
/// Level k holds the maximum of 2^k neighbouring pixels. Two overlapping entries
/// give the maximum of any width, so the cost per line of the element does not
/// depend on how wide it is.
void expandTile(const std::vector<std::uint8_t>& around, int side, int radius, const std::vector<int>& widths,
                MaskTile& tile)
{
    const auto length = static_cast<std::size_t>(side);
    const std::size_t area = length * length;
    const auto levelFor = [](int width) { return static_cast<std::size_t>(std::bit_width(static_cast<unsigned>(width)) - 1); };
    const std::size_t levels = levelFor(2 * widths.front() + 1) + 1;
    // Not initialised on purpose: up to 13 MB, and every value read is written.
    const std::unique_ptr<std::uint8_t[]> table(new std::uint8_t[levels * area]);
    std::copy(around.begin(), around.end(), table.get());
    for (std::size_t level = 1; level < levels; ++level) {
        const std::size_t half = std::size_t{1} << (level - 1);
        for (std::size_t y = 0; y < length; ++y) {
            const std::uint8_t* in = table.get() + (level - 1) * area + y * length;
            std::uint8_t* out = table.get() + level * area + y * length;
            for (std::size_t x = 0; x + 2 * half <= length; ++x)
                out[x] = std::max(in[x], in[x + half]);
        }
    }
    for (int y = 0; y < kTileSize; ++y) {
        std::uint8_t* out = tile.row(y);
        for (int dy = -radius; dy <= radius; ++dy) {
            const int width = widths[static_cast<std::size_t>(dy < 0 ? -dy : dy)];
            const std::size_t level = levelFor(2 * width + 1);
            const std::uint8_t* row
                = table.get() + level * area + static_cast<std::size_t>(y + radius + dy) * length;
            const std::uint8_t* left = row + (radius - width);
            const std::uint8_t* right = row + (radius + width + 1 - (1 << level));
            for (int x = 0; x < kTileSize; ++x)
                out[x] = std::max(out[x], std::max(left[x], right[x]));
        }
    }
}

int limited(int radius) { return std::clamp(radius, 0, kMaxEffectRadius); }

} // namespace

MaskPtr feathered(const MaskPtr& mask, int radius, Outside outside, const OperationContext& context)
{
    radius = limited(radius);
    const MaskPtr source = normalized(mask, context);
    if (!source || radius == 0 || context.isCancelled())
        return source;
    return buildMask(source->size(), source->bounds(), [&](TileCoord coord) -> MaskTilePtr {
        const Rect tile = tileArea(source->size(), coord);
        // Without the part of the tile that is not canvas: it would look like
        // an edge where there is none.
        const Rect nearby{tile.x - radius, tile.y - radius, tile.width + 2 * radius, tile.height + 2 * radius};
        switch (coverageOf(*source, nearby, outside)) {
        case Coverage::None: return nullptr;
        case Coverage::Full: return fullTile();
        case Coverage::Mixed: break;
        }
        auto result = std::make_shared<MaskTile>();
        featherTile(read(*source, withMargin(coord, radius), outside), kTileSize + 2 * radius, radius, *result);
        return sealed(std::move(result), tile);
    }, context);
}

MaskPtr expanded(const MaskPtr& mask, int radius, Corners corners, const OperationContext& context)
{
    radius = limited(radius);
    const MaskPtr source = normalized(mask, context);
    if (!source || radius == 0 || context.isCancelled())
        return source;
    const std::vector<int> widths = halfWidths(radius, corners);
    return buildMask(source->size(), source->bounds(), [&](TileCoord coord) -> MaskTilePtr {
        if (source->tile(coord) == fullTile())
            return fullTile();
        const Rect around = withMargin(coord, radius);
        if (coverageOf(*source, around, Outside::Unselected) == Coverage::None)
            return nullptr;
        auto result = std::make_shared<MaskTile>();
        expandTile(read(*source, around, Outside::Unselected), around.width, radius, widths, *result);
        return sealed(std::move(result), tileArea(source->size(), coord));
    }, context);
}

MaskPtr contracted(const MaskPtr& mask, int radius, Corners corners, Outside outside, const OperationContext& context)
{
    radius = limited(radius);
    const MaskPtr source = normalized(mask, context);
    if (!source || radius == 0 || context.isCancelled())
        return source;
    const std::vector<int> widths = halfWidths(radius, corners);
    const auto invert = [](std::uint8_t c) { return static_cast<std::uint8_t>(255 - c); };
    return buildMask(source->size(), source->bounds(), [&](TileCoord coord) -> MaskTilePtr {
        if (!source->tileData(coord))
            return nullptr;
        const Rect tile = tileArea(source->size(), coord);
        const Rect nearby{tile.x - radius, tile.y - radius, tile.width + 2 * radius, tile.height + 2 * radius};
        if (coverageOf(*source, nearby, outside) == Coverage::Full)
            return fullTile();
        // Removing from the selection is adding to what is not selected.
        std::vector<std::uint8_t> pixels = read(*source, withMargin(coord, radius), outside);
        std::transform(pixels.begin(), pixels.end(), pixels.begin(), invert);
        auto result = std::make_shared<MaskTile>();
        expandTile(pixels, kTileSize + 2 * radius, radius, widths, *result);
        std::transform(result->pixels.begin(), result->pixels.end(), result->pixels.begin(), invert);
        return sealed(std::move(result), tile);
    }, context);
}

MaskPtr border(const MaskPtr& mask, int outer, int inner, Corners corners, Outside outside,
               const OperationContext& context)
{
    const MaskPtr grown = expanded(mask, outer, corners, context);
    if (context.isCancelled())
        return nullptr;
    return combine(grown, contracted(mask, inner, corners, outside, context), MaskMode::Subtract);
}

} // namespace loom::selection
