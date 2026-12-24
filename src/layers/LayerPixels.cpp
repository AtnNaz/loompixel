#include "layers/LayerPixels.h"

#include "core/Parallel.h"
#include "layers/LayerStack.h"
#include "rendering/Compositor.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <tuple>
#include <utility>
#include <vector>

namespace loom {
namespace {

constexpr int kMaxSamples = 4; ///< per thumbnail pixel and direction

/// The part of a tile that lies inside the canvas. Pixels beyond it are
/// unspecified and must not have an influence.
Size usedPart(Size canvas, TileCoord c)
{
    return {std::min(kTileSize, canvas.width - c.x * kTileSize), std::min(kTileSize, canvas.height - c.y * kTileSize)};
}

template <typename Pixel, typename Predicate>
bool allOf(const BasicTile<Pixel>& tile, Size used, const Predicate& predicate)
{
    for (int y = 0; y < used.height; ++y) {
        if (!std::all_of(tile.row(y), tile.row(y) + used.width, predicate))
            return false;
    }
    return true;
}

/// Runs a tile computation for a whole canvas. Tiles with the same inputs are
/// computed once and share the result: a filled background is one tile however
/// large the canvas is, and must not become thousands.
template <typename Output>
class TileJobs {
public:
    using Inputs = std::vector<const void*>;

    /// `inputs` are the tiles the result depends on; all null means no result.
    void add(Size canvas, TileCoord coord, Inputs inputs)
    {
        if (std::all_of(inputs.begin(), inputs.end(), [](const void* tile) { return tile == nullptr; }))
            return;
        const Size used = usedPart(canvas, coord);
        const auto [it, isNew]
            = m_known.try_emplace(std::tuple(used.width, used.height, std::move(inputs)), m_jobs.size());
        if (isNew)
            m_jobs.push_back({used, coord, {}, {}});
        m_jobs[it->second].places.push_back(coord);
    }

    /// Calls compute(coord, used, output) for each distinct tile, in parallel.
    [[nodiscard]] Status run(const std::function<void(TileCoord, Size, Output&)>& compute,
                             const OperationContext& context)
    {
        std::atomic<std::size_t> finished{0};
        parallelFor(m_jobs.size(), [&](std::size_t i) {
            if (context.isCancelled())
                return;
            compute(m_jobs[i].coord, m_jobs[i].used, m_jobs[i].output);
            const std::size_t count = ++finished;
            if (count % 256 == 0)
                context.report(static_cast<double>(count) / static_cast<double>(m_jobs.size()));
        });
        if (context.isCancelled())
            return cancelledError();
        return okStatus();
    }

    void forEach(const std::function<void(TileCoord, const Output&)>& use) const
    {
        for (const Job& job : m_jobs) {
            for (const TileCoord place : job.places)
                use(place, job.output);
        }
    }

private:
    struct Job {
        Size used;
        TileCoord coord; ///< one of the places, to read the inputs from
        std::vector<TileCoord> places;
        Output output;
    };
    std::map<std::tuple<int, int, Inputs>, std::size_t> m_known;
    std::vector<Job> m_jobs;
};

struct Source {
    const TileGrid* pixels;
    float opacity;
    BlendMode blendMode;
};

/// One tile of the blended sources.
TilePtr blendTile(const std::vector<Source>& sources, TileCoord coord, Size used)
{
    DocumentState stack;
    stack.size = used;
    std::vector<TilePtr> tiles;
    for (const Source& source : sources) {
        TilePtr tile = source.pixels->tile(coord);
        if (!tile)
            continue;
        Layer layer;
        layer.opacity = source.opacity;
        layer.blendMode = source.blendMode;
        layer.pixels = TileGrid(used);
        layer.pixels.setTile({0, 0}, tile);
        stack.layers.push_back(std::move(layer));
        tiles.push_back(std::move(tile));
    }
    auto result = std::make_shared<Tile>();
    compositeStraight(stack, Rect::fromSize(used), result->pixels.data(), kTileSize);
    if (allOf(*result, used, [](Rgba8 c) { return c == kTransparent; }))
        return nullptr;
    // Often one layer alone decides about a tile. Keep sharing it then.
    for (TilePtr& tile : tiles) {
        bool same = true;
        for (int y = 0; y < used.height && same; ++y)
            same = std::equal(tile->row(y), tile->row(y) + used.width, result->row(y));
        if (same)
            return std::move(tile);
    }
    return result;
}

/// Blends layers, given by their index from bottom to top, into the first one
/// and removes the others.
Result<DocumentState> mergeLayers(DocumentState state, const std::vector<std::size_t>& indices,
                                  const OperationContext& context)
{
    std::vector<Source> sources;
    for (const std::size_t i : indices) {
        const Layer& layer = state.layers[i];
        const float opacity = state.effectiveOpacity(layer);
        if (opacity > 0.0F)
            sources.push_back({&layer.pixels, opacity, layer.blendMode});
    }
    TileGrid merged(state.size);
    TileJobs<TilePtr> jobs;
    for (int y = 0; y < merged.rows(); ++y) {
        for (int x = 0; x < merged.columns(); ++x) {
            TileJobs<TilePtr>::Inputs inputs;
            for (const Source& source : sources)
                inputs.push_back(source.pixels->tileData({x, y}));
            jobs.add(state.size, {x, y}, std::move(inputs));
        }
    }
    const Status done = jobs.run(
        [&](TileCoord coord, Size used, TilePtr& output) { output = blendTile(sources, coord, used); }, context);
    if (!done)
        return done.error();
    jobs.forEach([&](TileCoord coord, const TilePtr& tile) { merged.setTile(coord, tile); });

    const Layer& lowest = state.layers[indices.front()];
    const LayerGroup* group = state.findGroup(lowest.group);
    if (group && group->opacity != 1.0F)
        absorbGroupOpacity(state, group->id);

    Layer& target = state.layers[indices.front()];
    target.pixels = std::move(merged);
    target.opacity = 1.0F;
    target.blendMode = BlendMode::Normal;
    std::vector<LayerId> removed;
    for (std::size_t i = 1; i < indices.size(); ++i) {
        const Layer& layer = state.layers[indices[i]];
        target.metadata.insert(layer.metadata.begin(), layer.metadata.end()); // existing entries win
        removed.push_back(layer.id);
    }
    state.activeLayer = target.id;
    std::erase_if(state.layers, [&](const Layer& layer) {
        return std::find(removed.begin(), removed.end(), layer.id) != removed.end();
    });
    removeEmptyGroups(state);
    return state;
}

std::vector<std::size_t> visibleLayers(const DocumentState& state)
{
    std::vector<std::size_t> indices;
    for (std::size_t i = 0; i < state.layers.size(); ++i) {
        if (state.isVisible(state.layers[i]))
            indices.push_back(i);
    }
    return indices;
}

std::size_t activeIndex(const DocumentState& state)
{
    return static_cast<std::size_t>(std::find_if(state.layers.begin(), state.layers.end(),
                                                 [&](const Layer& l) { return l.id == state.activeLayer; })
                                    - state.layers.begin());
}

Error invalid(std::string message) { return {ErrorCode::InvalidArgument, std::move(message)}; }

} // namespace

std::optional<std::string> mergeDownProblem(const DocumentState& state)
{
    const std::size_t index = activeIndex(state);
    if (index == state.layers.size())
        return "The design has no layer to work on.";
    if (index == 0)
        return "There is no layer below this one.";
    const Layer& upper = state.layers[index];
    const Layer& lower = state.layers[index - 1];
    if (!state.isVisible(upper) || !state.isVisible(lower))
        return "Only visible layers can be merged. Show both layers first.";
    if (state.isLocked(upper) || state.isLocked(lower))
        return "A locked layer cannot be merged. Unlock it first.";
    return std::nullopt;
}

Result<DocumentState> mergeDown(DocumentState state, const OperationContext& context)
{
    if (std::optional<std::string> problem = mergeDownProblem(state))
        return invalid(std::move(*problem));
    const std::size_t index = activeIndex(state);
    return mergeLayers(std::move(state), {index - 1, index}, context);
}

std::optional<std::string> mergeVisibleProblem(const DocumentState& state)
{
    const std::vector<std::size_t> visible = visibleLayers(state);
    if (visible.size() < 2)
        return "There are no visible layers to merge.";
    if (std::any_of(visible.begin(), visible.end(), [&](std::size_t i) { return state.isLocked(state.layers[i]); }))
        return "A locked layer cannot be merged. Unlock it first.";
    return std::nullopt;
}

Result<DocumentState> mergeVisible(DocumentState state, const OperationContext& context)
{
    if (std::optional<std::string> problem = mergeVisibleProblem(state))
        return invalid(std::move(*problem));
    const std::vector<std::size_t> visible = visibleLayers(state);
    return mergeLayers(std::move(state), visible, context);
}

std::optional<std::string> flattenProblem(const DocumentState& state)
{
    if (visibleLayers(state).empty())
        return "All layers are hidden.";
    if (state.layers.size() == 1 && state.layers.front().group == 0 && state.layers.front().opacity == 1.0F)
        return "The design has only one layer.";
    if (std::any_of(state.layers.begin(), state.layers.end(),
                    [&](const Layer& layer) { return state.isLocked(layer); }))
        return "The design has locked layers. Unlock them first.";
    return std::nullopt;
}

Result<DocumentState> flatten(DocumentState state, const OperationContext& context)
{
    if (std::optional<std::string> problem = flattenProblem(state))
        return invalid(std::move(*problem));
    const std::vector<std::size_t> visible = visibleLayers(state);
    Result<DocumentState> merged = mergeLayers(std::move(state), visible, context);
    if (!merged)
        return merged;
    DocumentState next = std::move(merged).value();
    std::erase_if(next.layers, [&](const Layer& layer) { return layer.id != next.activeLayer; });
    next.layers.front().group = 0;
    next.groups.clear();
    return next;
}

std::optional<std::string> layerFromSelectionProblem(const DocumentState& state, bool cut)
{
    if (!state.selection)
        return "Nothing is selected.";
    if (cut)
        return activeLayerProblem(state);
    if (!state.findLayer(state.activeLayer))
        return "The design has no layer to work on.";
    return std::nullopt;
}

Result<DocumentState> layerFromSelection(DocumentState state, bool cut, const OperationContext& context)
{
    if (std::optional<std::string> problem = layerFromSelectionProblem(state, cut))
        return invalid(std::move(*problem));
    if (const std::optional<Error> problem = layerLimitProblem(state))
        return *problem;

    struct Parts {
        TilePtr taken;
        TilePtr left;
    };
    const MaskGrid& mask = *state.selection;
    Layer& source = *state.findLayer(state.activeLayer);
    TileJobs<Parts> jobs;
    for (int y = 0; y < mask.rows(); ++y) {
        for (int x = 0; x < mask.columns(); ++x) {
            if (source.pixels.tileData({x, y}) && mask.tileData({x, y}))
                jobs.add(state.size, {x, y}, {source.pixels.tileData({x, y}), mask.tileData({x, y})});
        }
    }
    const auto isClear = [](Rgba8 c) { return c.a == 0; };
    const Status done = jobs.run(
        [&](TileCoord coord, Size used, Parts& parts) {
            const TilePtr pixels = source.pixels.tile(coord);
            const MaskGrid::Tile& coverage = *mask.tileData(coord);
            if (allOf(coverage, used, [](std::uint8_t c) { return c == 255; })) {
                parts.taken = allOf(*pixels, used, isClear) ? nullptr : pixels;
                return;
            }
            auto taken = std::make_shared<Tile>();
            auto left = std::make_shared<Tile>();
            for (int y = 0; y < used.height; ++y) {
                const Rgba8* in = pixels->row(y);
                const std::uint8_t* c = coverage.row(y);
                for (int x = 0; x < used.width; ++x) {
                    taken->row(y)[x] = mixColors(kTransparent, in[x], c[x]);
                    left->row(y)[x] = mixColors(in[x], kTransparent, c[x]);
                }
            }
            if (allOf(*taken, used, isClear)) {
                parts.left = pixels; // nothing here is selected
                return;
            }
            parts.taken = std::move(taken);
            if (!allOf(*left, used, isClear))
                parts.left = std::move(left);
        },
        context);
    if (!done)
        return done.error();

    Layer layer;
    layer.pixels = TileGrid(state.size);
    bool isEmpty = true;
    jobs.forEach([&](TileCoord coord, const Parts& parts) {
        if (!parts.taken)
            return;
        isEmpty = false;
        layer.pixels.setTile(coord, parts.taken);
    });
    if (isEmpty)
        return invalid("The selected area of this layer is empty.");
    if (cut)
        jobs.forEach([&](TileCoord coord, const Parts& parts) { source.pixels.setTile(coord, parts.left); });

    layer.opacity = source.opacity;
    layer.blendMode = source.blendMode;
    const GroupId group = source.group;
    const float effective = state.effectiveOpacity(source);
    const std::string name = source.name + (cut ? " cut" : " selection");
    const LayerId id = insertAboveActive(state, std::move(layer));
    Layer& added = *state.findLayer(id);
    added.name = name;
    if (added.group != group)
        added.opacity = effective; // outside of its group, but looking the same
    return state;
}

PixelImage layerThumbnail(const TileGrid& pixels, Size bounds)
{
    const Size size = pixels.size();
    if (size.isEmpty() || bounds.isEmpty())
        return {};
    const double scale = std::min(static_cast<double>(bounds.width) / size.width,
                                  static_cast<double>(bounds.height) / size.height);
    const auto scaled = [scale](int length, int limit) {
        return std::clamp(static_cast<int>(std::lround(length * scale)), 1, limit);
    };
    PixelImage image(Size{scaled(size.width, bounds.width), scaled(size.height, bounds.height)});

    // Evenly spread samples inside the area each thumbnail pixel stands for.
    const auto samplesFor
        = [](int length, int target) { return std::clamp((length + target - 1) / target, 1, kMaxSamples); };
    const int columns = samplesFor(size.width, image.size.width);
    const int rows = samplesFor(size.height, image.size.height);
    const auto position = [](int pixel, int sample, int samples, int length, int target) {
        const double at = (pixel + (sample + 0.5) / samples) * length / target;
        return std::min(static_cast<int>(at), length - 1);
    };
    for (int y = 0; y < image.size.height; ++y) {
        for (int x = 0; x < image.size.width; ++x) {
            unsigned r = 0;
            unsigned g = 0;
            unsigned b = 0;
            unsigned a = 0;
            for (int j = 0; j < rows; ++j) {
                const int sy = position(y, j, rows, size.height, image.size.height);
                for (int i = 0; i < columns; ++i) {
                    const Rgba8 c = pixels.pixel(position(x, i, columns, size.width, image.size.width), sy);
                    r += unsigned{c.r} * c.a;
                    g += unsigned{c.g} * c.a;
                    b += unsigned{c.b} * c.a;
                    a += c.a;
                }
            }
            if (a == 0)
                continue;
            const unsigned count = static_cast<unsigned>(rows * columns);
            const auto mean = [a](unsigned sum) { return static_cast<std::uint8_t>((sum + a / 2) / a); };
            image.row(y)[x] = {mean(r), mean(g), mean(b), static_cast<std::uint8_t>((a + count / 2) / count)};
        }
    }
    return image;
}

} // namespace loom
