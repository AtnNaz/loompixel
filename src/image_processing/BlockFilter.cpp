#include "image_processing/BlockFilter.h"

#include "core/Parallel.h"

#include <algorithm>
#include <map>
#include <memory>
#include <mutex>
#include <tuple>
#include <utility>
#include <vector>

namespace loom::image {
namespace {

using MaskTile = MaskGrid::Tile;

Rect tileRect(TileCoord c) { return {c.x * kTileSize, c.y * kTileSize, kTileSize, kTileSize}; }

/// Lets tiles that hold a single colour share one tile per colour.
class SolidTiles {
public:
    [[nodiscard]] TilePtr share(std::shared_ptr<Tile> tile)
    {
        const Rgba8 first = tile->pixels.front();
        if (!std::all_of(tile->pixels.begin(), tile->pixels.end(), [first](Rgba8 c) { return c == first; }))
            return tile;
        if (first.a == 0)
            return nullptr;
        const std::lock_guard lock(m_mutex);
        TilePtr& known = m_tiles[packed(first)];
        if (!known)
            known = std::move(tile);
        return known;
    }

private:
    std::mutex m_mutex;
    std::map<std::uint32_t, TilePtr> m_tiles;
};

/// Reads `rect` and repeats the canvas edge outside of it.
void readExtended(const TileGrid& grid, const Rect& rect, const Rect& inside, PixelImage& image)
{
    const std::ptrdiff_t stride = rect.width;
    grid.readRect(inside.translated(rect.x, rect.y), image.row(inside.y) + inside.x, stride);
    for (int y = inside.top(); y < inside.bottom(); ++y) {
        Rgba8* row = image.row(y);
        std::fill(row, row + inside.left(), row[inside.left()]);
        std::fill(row + inside.right(), row + rect.width, row[inside.right() - 1]);
    }
    for (int y = 0; y < inside.top(); ++y)
        std::copy_n(image.row(inside.top()), rect.width, image.row(y));
    for (int y = inside.bottom(); y < rect.height; ++y)
        std::copy_n(image.row(inside.bottom() - 1), rect.width, image.row(y));
}

/// Tiles of a layer that need separate work: equal pairs of pixels and
/// selection occur once, however often the layer refers to them.
struct DistinctTiles {
    struct Job {
        const Tile* tile = nullptr;
        const MaskTile* mask = nullptr; ///< null: everything is selected
        Size size;                      ///< smaller than a tile at the canvas edge
        std::uint64_t count = 0;
    };
    std::vector<Job> jobs;
    std::vector<int> jobOfTile; ///< -1: nothing to do

    DistinctTiles(const TileGrid& grid, const MaskGrid* selection)
        : jobOfTile(static_cast<std::size_t>(grid.columns()) * static_cast<std::size_t>(grid.rows()), -1)
    {
        std::map<std::tuple<const Tile*, const MaskTile*, int, int>, int> known;
        for (int y = 0; y < grid.rows(); ++y) {
            for (int x = 0; x < grid.columns(); ++x) {
                Job job{grid.tileData({x, y}), selection ? selection->tileData({x, y}) : nullptr,
                        tileRect({x, y}).intersected(grid.bounds()).size(), 0};
                if (!job.tile || (selection && !job.mask))
                    continue;
                const auto [entry, isNew] = known.try_emplace({job.tile, job.mask, job.size.width, job.size.height},
                                                              static_cast<int>(jobs.size()));
                if (isNew)
                    jobs.push_back(job);
                ++jobs[static_cast<std::size_t>(entry->second)].count;
                jobOfTile[grid.tileIndex({x, y})] = entry->second;
            }
        }
    }
};

} // namespace

Result<TileGrid> filterGrid(const TileGrid& base, const TileGrid& input, const MaskGrid* selection, const Rect& target,
                            int margin, const BlockFilter& filter, const OperationContext& context, Coverage coverage,
                            double progressFrom, double progressTo)
{
    const Rect area = target.intersected(base.bounds());
    if (area.isEmpty())
        return base;

    // Large enough that the margin does not dominate, small enough to keep all
    // cores busy with slow filters and to react to cancelling.
    const int blockTiles = std::clamp((8 * margin + kTileSize - 1) / kTileSize, 2, 8);
    const int blockSize = blockTiles * kTileSize;
    std::vector<Rect> blocks;
    for (int y = area.top() / blockSize; y * blockSize < area.bottom(); ++y) {
        for (int x = area.left() / blockSize; x * blockSize < area.right(); ++x) {
            const Rect block = area.intersected({x * blockSize, y * blockSize, blockSize, blockSize});
            bool selected = !selection;
            for (int ty = block.top() / kTileSize; ty <= (block.bottom() - 1) / kTileSize && !selected; ++ty) {
                for (int tx = block.left() / kTileSize; tx <= (block.right() - 1) / kTileSize && !selected; ++tx)
                    selected = selection->tileData({tx, ty}) != nullptr;
            }
            if (selected)
                blocks.push_back(block);
        }
    }

    // Workers write different elements; the grid itself is not shared.
    std::vector<TilePtr> results(static_cast<std::size_t>(base.columns()) * static_cast<std::size_t>(base.rows()));
    for (int y = 0; y < base.rows(); ++y) {
        for (int x = 0; x < base.columns(); ++x)
            results[base.tileIndex({x, y})] = base.tile({x, y});
    }
    SolidTiles solids;
    Progress progress(context, blocks.size(), progressFrom, progressTo);

    const auto store = [&](TileCoord coord, const Rect& block, const PixelImage& image, const Rect& source) {
        const MaskTile* mask = selection ? selection->tileData(coord) : nullptr;
        if (selection && !mask)
            return;
        const Tile* before = base.tileData(coord);
        auto tile = before ? std::make_shared<Tile>(*before) : std::make_shared<Tile>();
        const Rect part = tileRect(coord).intersected(block);
        bool changed = false;
        for (int y = part.top(); y < part.bottom(); ++y) {
            const Rgba8* from = image.row(y - source.y) + (part.x - source.x);
            Rgba8* to = tile->row(y % kTileSize) + part.x % kTileSize;
            const std::uint8_t* cover = mask ? mask->row(y % kTileSize) + part.x % kTileSize : nullptr;
            for (int x = 0; x < part.width; ++x) {
                Rgba8 color = from[x];
                if (cover && cover[x] != 255) {
                    if (cover[x] == 0)
                        continue;
                    if (coverage == Coverage::Mix)
                        color = mixColors(to[x], color, cover[x]);
                }
                if (color == to[x] || (color.a == 0 && to[x].a == 0))
                    continue;
                to[x] = color;
                changed = true;
            }
        }
        if (changed)
            results[base.tileIndex(coord)] = solids.share(std::move(tile));
    };

    parallelFor(blocks.size(), [&](std::size_t index) {
        if (!progress.goOn())
            return;
        const Rect& block = blocks[index];
        Block info;
        info.source = {block.x - margin, block.y - margin, block.width + 2 * margin, block.height + 2 * margin};
        info.inside = info.source.intersected(base.bounds()).translated(-info.source.x, -info.source.y);
        PixelImage image(info.source.size());
        readExtended(input, info.source, info.inside, image);
        filter(image, info);
        for (int ty = block.top() / kTileSize; ty <= (block.bottom() - 1) / kTileSize; ++ty) {
            for (int tx = block.left() / kTileSize; tx <= (block.right() - 1) / kTileSize; ++tx)
                store({tx, ty}, block, image, info.source);
        }
        progress.step();
    });
    if (context.isCancelled())
        return cancelledError();

    TileGrid result = base;
    for (int y = 0; y < base.rows(); ++y) {
        for (int x = 0; x < base.columns(); ++x)
            result.setTile({x, y}, std::move(results[base.tileIndex({x, y})]));
    }
    return result;
}

Result<DocumentState> filterLayer(DocumentState state, int margin, const BlockFilter& filter,
                                  const OperationContext& context)
{
    if (const std::optional<std::string> problem = activeLayerProblem(state))
        return Error{ErrorCode::InvalidArgument, *problem};
    TileGrid& pixels = state.findLayer(state.activeLayer)->pixels;
    Result<TileGrid> result
        = filterGrid(pixels, pixels, state.selection.get(), selectionBounds(state), margin, filter, context);
    if (!result)
        return result.error();
    pixels = std::move(result).value();
    return state;
}

Result<DocumentState> repeatLayerFilter(DocumentState state, int margin, const BlockFilter& filter, int maximumPasses,
                                        const std::function<bool()>& finished, const OperationContext& context)
{
    if (const std::optional<std::string> problem = activeLayerProblem(state))
        return Error{ErrorCode::InvalidArgument, *problem};
    TileGrid& pixels = state.findLayer(state.activeLayer)->pixels;
    const Rect target = selectionBounds(state);
    TileGrid current = pixels;
    const auto same = [](const TileGrid& a, const TileGrid& b) {
        for (int y = 0; y < a.rows(); ++y) {
            for (int x = 0; x < a.columns(); ++x) {
                if (a.tileData({x, y}) != b.tileData({x, y}))
                    return false;
            }
        }
        return true;
    };
    for (int pass = 0; pass < maximumPasses; ++pass) {
        Result<TileGrid> next
            = filterGrid(current, current, state.selection.get(), target, margin, filter, context, Coverage::Binary,
                         static_cast<double>(pass) / maximumPasses, static_cast<double>(pass + 1) / maximumPasses);
        if (!next)
            return next.error();
        const bool unchanged = same(current, next.value());
        current = std::move(next).value();
        if (unchanged || (finished && finished()))
            break;
    }
    if (!state.selection) {
        pixels = std::move(current);
        return state;
    }
    Result<TileGrid> mixed = filterGrid(
        pixels, current, state.selection.get(), target, 0, [](PixelImage&, const Block&) {}, context, Coverage::Mix,
        1.0, 1.0);
    if (!mixed)
        return mixed.error();
    pixels = std::move(mixed).value();
    return state;
}

Result<DocumentState> mapLayerColors(DocumentState state, const ColorMap& map, const OperationContext& context)
{
    if (const std::optional<std::string> problem = activeLayerProblem(state))
        return Error{ErrorCode::InvalidArgument, *problem};
    TileGrid& grid = state.findLayer(state.activeLayer)->pixels;
    const DistinctTiles distinct(grid, state.selection.get());
    std::vector<TilePtr> results(distinct.jobs.size());
    std::vector<char> changed(distinct.jobs.size(), 0);
    SolidTiles solids;
    Progress progress(context, distinct.jobs.size());

    parallelFor(distinct.jobs.size(), [&](std::size_t index) {
        if (!progress.goOn())
            return;
        const DistinctTiles::Job& job = distinct.jobs[index];
        auto tile = std::make_shared<Tile>(*job.tile);
        // Designs have long runs of one colour.
        Rgba8 lastIn = kTransparent;
        Rgba8 lastOut = kTransparent;
        for (int y = 0; y < job.size.height; ++y) {
            Rgba8* row = tile->row(y);
            const std::uint8_t* cover = job.mask ? job.mask->row(y) : nullptr;
            for (int x = 0; x < job.size.width; ++x) {
                if (row[x].a == 0 || (cover && cover[x] == 0))
                    continue;
                if (row[x] != lastIn) {
                    lastIn = row[x];
                    lastOut = map(lastIn);
                }
                const Rgba8 color = cover ? mixColors(row[x], lastOut, cover[x]) : lastOut;
                if (color != row[x]) {
                    row[x] = color;
                    changed[index] = 1;
                }
            }
        }
        if (changed[index])
            results[index] = solids.share(std::move(tile));
        progress.step();
    });
    if (context.isCancelled())
        return cancelledError();

    for (int y = 0; y < grid.rows(); ++y) {
        for (int x = 0; x < grid.columns(); ++x) {
            const int job = distinct.jobOfTile[grid.tileIndex({x, y})];
            if (job >= 0 && changed[static_cast<std::size_t>(job)])
                grid.setTile({x, y}, results[static_cast<std::size_t>(job)]);
        }
    }
    return state;
}

Result<Histograms> layerHistograms(const DocumentState& state, const OperationContext& context, double progressTo)
{
    const Layer* layer = state.findLayer(state.activeLayer);
    if (!layer)
        return Error{ErrorCode::InvalidArgument, "The design has no layer to work on."};
    const DistinctTiles distinct(layer->pixels, state.selection.get());
    Histograms total;
    std::mutex mutex;
    Progress progress(context, distinct.jobs.size(), 0.0, progressTo);
    parallelFor(distinct.jobs.size(), [&](std::size_t index) {
        if (!progress.goOn())
            return;
        const DistinctTiles::Job& job = distinct.jobs[index];
        Histograms part;
        for (int y = 0; y < job.size.height; ++y) {
            const Rgba8* row = job.tile->row(y);
            const std::uint8_t* cover = job.mask ? job.mask->row(y) : nullptr;
            for (int x = 0; x < job.size.width; ++x) {
                const Rgba8 c = row[x];
                if (c.a == 0 || (cover && cover[x] == 0))
                    continue;
                ++part.red[c.r];
                ++part.green[c.g];
                ++part.blue[c.b];
                ++part.grey[static_cast<std::size_t>(greyOf(c))];
                ++part.pixels;
            }
        }
        const std::lock_guard lock(mutex);
        for (std::size_t i = 0; i < 256; ++i) {
            total.red[i] += part.red[i] * job.count;
            total.green[i] += part.green[i] * job.count;
            total.blue[i] += part.blue[i] * job.count;
            total.grey[i] += part.grey[i] * job.count;
        }
        total.pixels += part.pixels * job.count;
        progress.step();
    });
    if (context.isCancelled())
        return cancelledError();
    return total;
}

std::optional<std::string> newLayerProblem(const DocumentState& state)
{
    const Layer* active = state.findLayer(state.activeLayer);
    if (!active)
        return "The design has no layer to work on.";
    if (const LayerGroup* group = state.findGroup(active->group); group && group->locked)
        return "The group of the current layer is locked.";
    if (!fitsTileBudget(state.size, state.layers.size() + 1))
        return "The design has too many layers for its size to add another one.";
    return std::nullopt;
}

Result<DocumentState> withNewLayer(DocumentState state, std::string name, TileGrid pixels)
{
    if (const std::optional<std::string> problem = newLayerProblem(state))
        return Error{ErrorCode::InvalidArgument, *problem};
    const auto active = std::find_if(state.layers.begin(), state.layers.end(),
                                     [&](const Layer& l) { return l.id == state.activeLayer; });
    Layer layer;
    layer.id = state.nextLayerId();
    layer.name = std::move(name);
    layer.group = active->group;
    layer.pixels = std::move(pixels);
    state.activeLayer = layer.id;
    state.layers.insert(active + 1, std::move(layer));
    return state;
}

} // namespace loom::image
