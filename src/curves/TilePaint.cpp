#include "curves/TilePaint.h"

#include "core/Parallel.h"

#include <algorithm>
#include <memory>
#include <vector>

namespace loom::drawing {

void TileBits::setSpan(int y, int x0, int x1)
{
    for (int word = 0; word < kWordsPerRow; ++word) {
        const int from = std::max(x0 - 64 * word, 0);
        const int to = std::min(x1 - 64 * word, 64);
        if (from < to)
            row(y)[word] |= (~std::uint64_t{0} >> (64 - (to - from))) << from;
    }
}

bool TileBits::isEmpty() const
{
    return std::all_of(words.begin(), words.end(), [](std::uint64_t word) { return word == 0; });
}

void paintTiles(DocumentState& state, LayerId layerId,
                const std::function<TileCoverage(TileCoord, TileBits&)>& cover, const TilePaint& paint)
{
    Layer* layer = state.findLayer(layerId);
    if (!layer || (paint.pattern && paint.pattern->isEmpty()))
        return;
    TileGrid& grid = layer->pixels;
    const MaskGrid* selection = state.selection.get();
    const PixelImage* pattern = paint.pattern.get();
    TilePtr solid;
    if (!pattern && paint.color != kTransparent) {
        auto tile = std::make_shared<Tile>();
        tile->pixels.fill(paint.color);
        solid = std::move(tile);
    }

    const auto columns = static_cast<std::size_t>(grid.columns());
    std::vector<TilePtr> results(columns * static_cast<std::size_t>(grid.rows()));
    std::vector<std::uint8_t> changed(results.size(), 0);
    parallelFor(static_cast<std::size_t>(grid.rows()), [&](std::size_t rowIndex) {
        for (int tx = 0; tx < grid.columns(); ++tx) {
            const TileCoord coord{tx, static_cast<int>(rowIndex)};
            const std::size_t index = grid.tileIndex(coord);
            const auto* mask = selection ? selection->tileData(coord) : nullptr;
            if (selection && !mask)
                continue;
            TileBits bits;
            const TileCoverage coverage = cover(coord, bits);
            if (coverage == TileCoverage::None)
                continue;
            const Tile* before = grid.tileData(coord);
            if (coverage == TileCoverage::All) {
                if (!pattern && !selection && paint.protectedColors.empty()) {
                    const auto same = [&](Rgba8 pixel) { return pixel == paint.color; };
                    const bool keeps = before ? std::all_of(before->pixels.begin(), before->pixels.end(), same) : !solid;
                    if (!keeps) {
                        results[index] = solid;
                        changed[index] = 1;
                    }
                    continue;
                }
                bits.words.fill(~std::uint64_t{0});
            }
            const std::shared_ptr<Tile> after = before ? std::make_shared<Tile>(*before) : std::make_shared<Tile>();
            bool differs = false;
            for (int y = 0; y < kTileSize; ++y) {
                const std::uint64_t* rowBits = bits.row(y);
                if ((rowBits[0] | rowBits[1]) == 0)
                    continue;
                const Rgba8* patternRow
                    = pattern ? pattern->row((coord.y * kTileSize + y) % pattern->size.height) : nullptr;
                const std::uint8_t* maskRow = mask ? mask->row(y) : nullptr;
                Rgba8* pixels = after->row(y);
                for (int x = 0; x < kTileSize; ++x) {
                    if (((rowBits[x / 64] >> (x % 64)) & 1u) == 0)
                        continue;
                    if (!paint.protectedColors.empty()
                        && std::find(paint.protectedColors.begin(), paint.protectedColors.end(), pixels[x]) != paint.protectedColors.end())
                        continue;
                    Rgba8 color = paint.color;
                    if (patternRow) {
                        color = patternRow[(coord.x * kTileSize + x) % pattern->size.width];
                        if (color.a == 0)
                            continue;
                    }
                    if (maskRow)
                        color = mixColors(pixels[x], color, maskRow[x]);
                    differs = differs || color != pixels[x];
                    pixels[x] = color;
                }
            }
            if (differs) {
                results[index] = after;
                changed[index] = 1;
            }
        }
    });
    for (int ty = 0; ty < grid.rows(); ++ty) {
        for (int tx = 0; tx < grid.columns(); ++tx) {
            const std::size_t index = grid.tileIndex({tx, ty});
            if (changed[index] != 0)
                grid.setTile({tx, ty}, std::move(results[index]));
        }
    }
}

void paintRegion(DocumentState& state, LayerId layer, const SpanRegion& region, const TilePaint& paint)
{
    const Rect canvas = Rect::fromSize(state.size);
    const auto cover = [&](TileCoord coord, TileBits& bits) {
        const Rect tile{coord.x * kTileSize, coord.y * kTileSize, kTileSize, kTileSize};
        const Rect visible = tile.intersected(canvas);
        bool some = false;
        bool all = true;
        for (int y = visible.top(); y < visible.bottom(); ++y) {
            const std::vector<SpanRegion::Span>& spans = region.row(y);
            auto span = std::upper_bound(spans.begin(), spans.end(), visible.left(),
                                         [](int x, const SpanRegion::Span& s) { return x < s.x1; });
            all = all && span != spans.end() && span->x0 <= visible.left() && span->x1 >= visible.right();
            for (; span != spans.end() && span->x0 < visible.right(); ++span) {
                bits.setSpan(y - tile.y, std::max(span->x0, visible.left()) - tile.x,
                             std::min(span->x1, visible.right()) - tile.x);
                some = true;
            }
        }
        return all ? TileCoverage::All : some ? TileCoverage::Some : TileCoverage::None;
    };
    paintTiles(state, layer, cover, paint);
}

} // namespace loom::drawing
