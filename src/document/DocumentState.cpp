#include "document/DocumentState.h"

#include <algorithm>
#include <unordered_set>
#include <utility>

namespace loom {

bool fitsTileBudget(Size canvas, std::size_t layerCount)
{
    constexpr std::int64_t kMaxTileSlots = std::int64_t{16} * 1024 * 1024;
    const auto tilesAlong = [](int pixels) { return std::int64_t{(pixels + kTileSize - 1) / kTileSize}; };
    return tilesAlong(canvas.width) * tilesAlong(canvas.height) * static_cast<std::int64_t>(layerCount) <= kMaxTileSlots;
}

const Layer* DocumentState::findLayer(LayerId id) const
{
    const auto it = std::find_if(layers.begin(), layers.end(), [id](const Layer& l) { return l.id == id; });
    return it == layers.end() ? nullptr : &*it;
}

Layer* DocumentState::findLayer(LayerId id)
{
    return const_cast<Layer*>(std::as_const(*this).findLayer(id));
}

LayerId DocumentState::nextLayerId() const
{
    LayerId highest = 0;
    for (const Layer& layer : layers)
        highest = std::max(highest, layer.id);
    return highest + 1;
}

const LayerGroup* DocumentState::findGroup(GroupId id) const
{
    const auto it = std::find_if(groups.begin(), groups.end(), [id](const LayerGroup& g) { return g.id == id; });
    return it == groups.end() ? nullptr : &*it;
}

LayerGroup* DocumentState::findGroup(GroupId id) { return const_cast<LayerGroup*>(std::as_const(*this).findGroup(id)); }

GroupId DocumentState::nextGroupId() const
{
    GroupId highest = 0;
    for (const LayerGroup& group : groups)
        highest = std::max(highest, group.id);
    return highest + 1;
}

bool DocumentState::isVisible(const Layer& layer) const
{
    const LayerGroup* group = findGroup(layer.group);
    return layer.visible && (!group || group->visible);
}

bool DocumentState::isLocked(const Layer& layer) const
{
    const LayerGroup* group = findGroup(layer.group);
    return layer.locked || (group && group->locked);
}

float DocumentState::effectiveOpacity(const Layer& layer) const
{
    const LayerGroup* group = findGroup(layer.group);
    return layer.opacity * (group ? group->opacity : 1.0F);
}

namespace {

Rect differingTiles(const TileGrid& a, const TileGrid& b)
{
    Rect region;
    for (int y = 0; y < a.rows(); ++y) {
        for (int x = 0; x < a.columns(); ++x) {
            if (a.tileData({x, y}) != b.tileData({x, y}))
                region = region.united({x * kTileSize, y * kTileSize, kTileSize, kTileSize});
        }
    }
    return region.intersected(a.bounds());
}

template <typename Grid, typename Set>
void collectTiles(const Grid& grid, Set& tiles)
{
    for (int y = 0; y < grid.rows(); ++y) {
        for (int x = 0; x < grid.columns(); ++x) {
            if (const auto* tile = grid.tileData({x, y}))
                tiles.insert(tile);
        }
    }
}

struct Footprint {
    std::unordered_set<const Tile*> pixels;
    std::unordered_set<const MaskGrid::Tile*> masks;
    std::size_t tables = 0;

    explicit Footprint(const DocumentState& state)
    {
        for (const Layer& layer : state.layers) {
            collectTiles(layer.pixels, pixels);
            tables += static_cast<std::size_t>(layer.pixels.columns()) * static_cast<std::size_t>(layer.pixels.rows())
                * sizeof(TilePtr);
        }
        if (state.selection)
            collectTiles(*state.selection, masks);
    }
};

template <typename Set>
std::size_t onlyInOne(const Set& a, const Set& b)
{
    const auto missingFrom = [](const Set& other) { return [&other](const auto* t) { return !other.contains(t); }; };
    return static_cast<std::size_t>(std::count_if(a.begin(), a.end(), missingFrom(b))
                                    + std::count_if(b.begin(), b.end(), missingFrom(a)));
}

} // namespace

std::size_t memoryDifference(const DocumentState& a, const DocumentState& b)
{
    const Footprint first(a);
    const Footprint second(b);
    return first.tables + second.tables + onlyInOne(first.pixels, second.pixels) * kTileBytes
        + onlyInOne(first.masks, second.masks) * sizeof(MaskGrid::Tile);
}

DocumentChange compareStates(const DocumentState& before, const DocumentState& after)
{
    DocumentChange change;
    change.canvasSize = before.size != after.size;
    change.properties = before.properties != after.properties;
    change.palette = before.palette != after.palette;
    change.metadata = before.metadata != after.metadata;
    change.selection = before.selection != after.selection;
    change.rapport = before.rapport != after.rapport;
    change.colorways = before.colorways != after.colorways;
    change.motifs = before.motifs != after.motifs;
    change.extensions = before.extensions != after.extensions;
    change.layers = before.activeLayer != after.activeLayer || before.groups != after.groups
        || before.layers.size() != after.layers.size();

    bool sameStack = !change.canvasSize && before.layers.size() == after.layers.size();
    for (std::size_t i = 0; i < before.layers.size() && i < after.layers.size(); ++i) {
        const Layer& a = before.layers[i];
        const Layer& b = after.layers[i];
        if (a.id != b.id || before.isVisible(a) != after.isVisible(b) || a.blendMode != b.blendMode
            || before.effectiveOpacity(a) != after.effectiveOpacity(b)) {
            sameStack = false;
            change.layers = true;
        }
        if (a.name != b.name || a.visible != b.visible || a.locked != b.locked || a.opacity != b.opacity
            || a.group != b.group || a.metadata != b.metadata)
            change.layers = true;
    }
    if (!sameStack) {
        change.pixels = Rect::fromSize(after.size);
    } else {
        for (std::size_t i = 0; i < before.layers.size(); ++i)
            change.pixels = change.pixels.united(differingTiles(before.layers[i].pixels, after.layers[i].pixels));
    }
    return change;
}

DocumentState DocumentState::create(Size size, Rgba8 background)
{
    DocumentState state;
    state.size = size;
    state.palette = Palette::defaultPalette();

    Layer layer;
    layer.id = 1;
    layer.name = background == kTransparent ? "Layer 1" : "Background";
    layer.pixels = TileGrid(size);
    layer.pixels.fill(background);
    state.layers.push_back(std::move(layer));
    state.activeLayer = 1;
    return state;
}

} // namespace loom
