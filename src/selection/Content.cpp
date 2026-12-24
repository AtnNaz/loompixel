#include "selection/Content.h"

#include "document/Document.h"
#include "core/Parallel.h"
#include "rendering/Compositor.h"
#include "selection/MaskTiles.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <utility>

namespace loom::selection {
namespace {

bool isPlain(const Tile& tile, Rgba8 color)
{
    return std::all_of(tile.pixels.begin(), tile.pixels.end(), [color](Rgba8 c) { return c == color; });
}

/// Keeps one tile per colour for tiles of a single colour, so that a plain
/// ground does not cost memory for every tile.
class PlainTiles {
public:
    [[nodiscard]] TilePtr shared(std::shared_ptr<Tile> tile)
    {
        const Rgba8 color = tile->pixels.front();
        if (!isPlain(*tile, color))
            return tile;
        if (color == kTransparent)
            return nullptr;
        const std::uint32_t key = std::uint32_t{color.r} << 24 | std::uint32_t{color.g} << 16
            | std::uint32_t{color.b} << 8 | std::uint32_t{color.a};
        const std::lock_guard lock(m_mutex);
        return m_tiles.try_emplace(key, std::move(tile)).first->second;
    }

private:
    std::mutex m_mutex;
    std::unordered_map<std::uint32_t, TilePtr> m_tiles;
};

void forEachTile(const TileGrid& grid, const std::function<void(TileCoord)>& body)
{
    const auto columns = static_cast<std::size_t>(grid.columns());
    parallelFor(columns * static_cast<std::size_t>(grid.rows()), [&](std::size_t i) {
        body({static_cast<int>(i % columns), static_cast<int>(i / columns)});
    });
}

/// Bounding box of all pixels that are not fully transparent.
Rect contentBounds(const TileGrid& grid)
{
    Rect bounds;
    for (int ty = 0; ty < grid.rows(); ++ty) {
        for (int tx = 0; tx < grid.columns(); ++tx) {
            const Tile* tile = grid.tileData({tx, ty});
            const Rect area = tileArea(grid.size(), {tx, ty});
            if (!tile || bounds.contains(area))
                continue;
            for (int y = 0; y < area.height; ++y) {
                const Rgba8* row = tile->row(y);
                const auto visible = [](Rgba8 c) { return c.a != 0; };
                const Rgba8* first = std::find_if(row, row + area.width, visible);
                if (first == row + area.width)
                    continue;
                const Rgba8* last = row + area.width - 1;
                while (last->a == 0)
                    --last;
                bounds = bounds.united(Rect::fromEdges(area.x + static_cast<int>(first - row), area.y + y,
                                                       area.x + static_cast<int>(last - row) + 1, area.y + y + 1));
            }
        }
    }
    return bounds;
}

/// Adds a layer above the active one and makes it active. It joins the group of
/// that layer only if it can be seen and edited there.
void insertLayer(DocumentState& state, Layer layer)
{
    const auto active = std::find_if(state.layers.begin(), state.layers.end(),
                                     [&](const Layer& l) { return l.id == state.activeLayer; });
    layer.id = state.nextLayerId();
    auto place = active == state.layers.end() ? active : active + 1;
    if (active != state.layers.end() && active->group != 0) {
        const LayerGroup* group = state.findGroup(active->group);
        if (group && group->visible && !group->locked) {
            layer.group = group->id;
        } else {
            while (place != state.layers.end() && place->group == active->group)
                ++place;
        }
    }
    state.activeLayer = layer.id;
    state.layers.insert(place, std::move(layer));
}

} // namespace

TileGrid movedPixels(const TileGrid& grid, Size canvas, Point offset)
{
    if (canvas == grid.size() && offset == Point{})
        return grid;
    TileGrid result(canvas);
    PlainTiles plain;
    const Rect moved = grid.bounds().translated(offset.x, offset.y);
    const bool aligned = offset.x % kTileSize == 0 && offset.y % kTileSize == 0;
    forEachTile(result, [&](TileCoord coord) {
        const Rect whole{coord.x * kTileSize, coord.y * kTileSize, kTileSize, kTileSize};
        const Rect source = whole.translated(-offset.x, -offset.y);
        const Rect used = source.intersected(grid.bounds());
        if (used.isEmpty())
            return;
        // Pixels beyond the old canvas are unspecified and must not appear.
        if (aligned && moved.contains(whole)) {
            result.setTile(coord, grid.tile({source.x / kTileSize, source.y / kTileSize}));
            return;
        }
        bool blank = true;
        for (int ty = used.top() / kTileSize; ty <= (used.bottom() - 1) / kTileSize; ++ty) {
            for (int tx = used.left() / kTileSize; tx <= (used.right() - 1) / kTileSize; ++tx)
                blank = blank && !grid.tileData({tx, ty});
        }
        if (blank)
            return;
        auto tile = std::make_shared<Tile>();
        grid.readRect(source, tile->pixels.data(), kTileSize);
        result.setTile(coord, plain.shared(std::move(tile)));
    });
    return result;
}

Result<Clip> copySelected(const DocumentState& state, bool merged)
{
    const Layer* layer = state.findLayer(state.activeLayer);
    if (!layer && !merged)
        return Error{ErrorCode::InvalidArgument, "The design has no layer to work on."};
    // An empty mask means that nothing is selected; without the check it would be
    // taken for no selection at all, which means everything.
    if (state.selection && !selectsAnything(*state.selection))
        return Error{ErrorCode::InvalidArgument, "Nothing is selected."};
    const MaskPtr mask = normalized(state.selection);
    Clip clip;
    clip.pixels = TileGrid(state.size);
    PlainTiles plain;
    forEachTile(clip.pixels, [&](TileCoord coord) {
        const MaskTilePtr selected = mask ? mask->tile(coord) : fullTile();
        if (!selected)
            return;
        std::shared_ptr<Tile> tile;
        if (merged) {
            tile = std::make_shared<Tile>();
            compositeStraight(state, tileArea(state.size, coord), tile->pixels.data(), kTileSize);
        } else {
            const TilePtr source = layer->pixels.tile(coord);
            if (!source || selected == fullTile()) {
                clip.pixels.setTile(coord, source);
                return;
            }
            tile = std::make_shared<Tile>(*source);
        }
        if (selected != fullTile()) {
            for (std::size_t i = 0; i < tile->pixels.size(); ++i) {
                Rgba8& pixel = tile->pixels[i];
                pixel.a = mul255(pixel.a, selected->pixels[i]);
                if (pixel.a == 0)
                    pixel = kTransparent;
            }
        }
        clip.pixels.setTile(coord, plain.shared(std::move(tile)));
    });
    const Rect content = contentBounds(clip.pixels);
    if (content.isEmpty())
        return Error{ErrorCode::InvalidArgument, "There are only transparent pixels here."};
    clip.area = state.selection ? selectionBounds(state) : content;
    clip.origin = Point{clip.area.x, clip.area.y};
    return clip;
}

Result<DocumentState> pasteAsLayer(DocumentState state, const Clip& clip, const std::string& name)
{
    if (clip.area.isEmpty() || !clip.pixels.bounds().contains(clip.area))
        return Error{ErrorCode::InvalidArgument, "There is nothing to paste."};
    if (!fitsTileBudget(state.size, state.layers.size() + 1))
        return Error{ErrorCode::LimitExceeded, "The design cannot have more layers at this size."};
    Point target{floorDiv(state.size.width - clip.area.width, 2), floorDiv(state.size.height - clip.area.height, 2)};
    if (clip.origin
        && Rect::fromSize(state.size).contains(Rect{clip.origin->x, clip.origin->y, clip.area.width, clip.area.height}))
        target = *clip.origin;
    Layer layer;
    layer.name = name;
    layer.pixels = movedPixels(clip.pixels, state.size, {target.x - clip.area.x, target.y - clip.area.y});
    insertLayer(state, std::move(layer));
    state.selection = nullptr;
    return state;
}

Result<DocumentState> fillSelected(DocumentState state, Rgba8 color, const OperationContext& context)
{
    if (const std::optional<std::string> problem = activeLayerProblem(state))
        return Error{ErrorCode::InvalidArgument, *problem};
    // An empty mask means that nothing is selected; without the check it would be
    // taken for no selection at all, which means everything.
    if (state.selection && !selectsAnything(*state.selection))
        return Error{ErrorCode::InvalidArgument, "Nothing is selected."};
    const MaskPtr mask = normalized(state.selection, context);
    TileGrid& pixels = state.findLayer(state.activeLayer)->pixels;
    if (color.a == 0)
        color = kTransparent;
    TilePtr plain;
    if (color != kTransparent) {
        auto tile = std::make_shared<Tile>();
        tile->pixels.fill(color);
        plain = std::move(tile);
    }
    forEachTile(pixels, [&](TileCoord coord) {
        const MaskTilePtr selected = mask ? mask->tile(coord) : fullTile();
        if (!selected || context.isCancelled())
            return;
        const TilePtr before = pixels.tile(coord);
        if (selected == fullTile()) {
            // A tile that already looks like that stays, and costs no undo memory.
            if (!before || !isPlain(*before, color))
                pixels.setTile(coord, plain);
            return;
        }
        if (!before && !plain)
            return;
        auto tile = before ? std::make_shared<Tile>(*before) : std::make_shared<Tile>();
        bool blank = true;
        for (std::size_t i = 0; i < tile->pixels.size(); ++i) {
            tile->pixels[i] = mixColors(tile->pixels[i], color, selected->pixels[i]);
            blank = blank && tile->pixels[i] == kTransparent;
        }
        if (blank)
            pixels.setTile(coord, nullptr);
        else if (!before || tile->pixels != before->pixels)
            pixels.setTile(coord, std::move(tile));
    });
    if (context.isCancelled())
        return cancelledError();
    return state;
}

Result<DocumentState> duplicateSelected(DocumentState state)
{
    Result<Clip> clip = copySelected(state, false);
    if (!clip)
        return clip.error();
    const std::string name = state.findLayer(state.activeLayer)->name + " copy";
    return pasteAsLayer(std::move(state), clip.value(), name);
}

Result<DocumentState> cropToSelection(DocumentState state, const OperationContext& context)
{
    const Rect area = selectionBounds(state);
    if (!state.selection || area.isEmpty())
        return Error{ErrorCode::InvalidArgument, "Nothing is selected."};
    const Point offset{-area.x, -area.y};
    double done = 0.0;
    for (Layer& layer : state.layers) {
        if (context.isCancelled())
            return cancelledError();
        layer.pixels = movedPixels(layer.pixels, area.size(), offset);
        done += 1.0;
        context.report(done / static_cast<double>(state.layers.size()));
    }
    state.selection = moved(state.selection, area.size(), offset);
    state.size = area.size();
    if (sameMask(state.selection, everything(state.size)))
        state.selection = nullptr;
    return state;
}

} // namespace loom::selection
