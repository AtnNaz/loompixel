#include "selection/ColorSelection.h"

#include "core/Parallel.h"
#include "rendering/Compositor.h"
#include "selection/MaskTiles.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <functional>
#include <memory>
#include <utility>
#include <vector>

namespace loom::selection {
namespace {

using TileMatcher = std::function<MaskTilePtr(TileCoord)>;

template <typename Matches>
MaskTilePtr matchPixels(const Tile& pixels, const Rect& area, const Matches& matches)
{
    auto tile = std::make_shared<MaskTile>();
    for (int y = 0; y < area.height; ++y) {
        std::transform(pixels.row(y), pixels.row(y) + area.width, tile->row(y),
                       [&](Rgba8 c) { return static_cast<std::uint8_t>(matches(c) ? 255 : 0); });
    }
    return sealed(std::move(tile), area);
}

TileMatcher colorMatcher(const DocumentState& state, const ColorMatch& match)
{
    const auto matches = [match](Rgba8 c) {
        return c == match.color || colorDifference(c, match.color) <= match.tolerance;
    };
    if (match.allLayers) {
        return [&state, matches](TileCoord coord) {
            const Rect area = tileArea(state.size, coord);
            const auto pixels = std::make_unique<Tile>();
            compositeStraight(state, area, pixels->pixels.data(), kTileSize);
            return matchPixels(*pixels, area, matches);
        };
    }
    const Layer* layer = state.findLayer(state.activeLayer);
    if (!layer)
        return [](TileCoord) { return MaskTilePtr(); };
    return [&state, layer, matches](TileCoord coord) -> MaskTilePtr {
        const Tile* pixels = layer->pixels.tileData(coord);
        if (!pixels)
            return matches(kTransparent) ? fullTile() : nullptr;
        return matchPixels(*pixels, tileArea(state.size, coord), matches);
    };
}

/// Pixels [x0, x1) of row y, in canvas coordinates.
struct Seed {
    int y = 0;
    int x0 = 0;
    int x1 = 0;
};

/// Flood fill over tiles. In each round, all tiles that new seeds have reached
/// are filled in parallel, and what crosses their edges seeds the next round.
/// Only tiles that the fill reaches are looked at.
class Flood {
public:
    Flood(Size canvas, TileMatcher matcher, bool diagonal)
        : m_canvas(canvas)
        , m_matcher(std::move(matcher))
        , m_reach(diagonal ? 1 : 0)
        , m_columns((canvas.width + kTileSize - 1) / kTileSize)
        , m_slots(static_cast<std::size_t>(m_columns) * static_cast<std::size_t>((canvas.height + kTileSize - 1) / kTileSize))
    {
    }

    void addSeed(Seed seed)
    {
        if (seed.y < 0 || seed.y >= m_canvas.height)
            return;
        const int end = std::min(seed.x1, m_canvas.width);
        for (int x = std::max(seed.x0, 0); x < end;) {
            const TileCoord coord{x / kTileSize, seed.y / kTileSize};
            const int next = std::min(end, (coord.x + 1) * kTileSize);
            Slot& slot = slotAt(coord);
            if (!slot.complete) {
                if (slot.seeds.empty())
                    m_active.push_back(coord);
                slot.seeds.push_back({seed.y, x, next});
            }
            x = next;
        }
    }

    MaskPtr run(const OperationContext& context)
    {
        while (!m_active.empty()) {
            if (context.isCancelled())
                return nullptr;
            const std::vector<TileCoord> active = std::exchange(m_active, {});
            std::vector<std::vector<Seed>> leaving(active.size());
            parallelFor(active.size(), [&](std::size_t i) { fillTile(active[i], leaving[i]); });
            for (const std::vector<Seed>& seeds : leaving) {
                for (const Seed& seed : seeds)
                    addSeed(seed);
            }
        }
        return buildMask(m_canvas, Rect::fromSize(m_canvas), [this](TileCoord coord) -> MaskTilePtr {
            Slot& slot = slotAt(coord);
            if (slot.complete)
                return slot.matching;
            return sealed(std::move(slot.filled), tileArea(m_canvas, coord));
        });
    }

private:
    struct Slot {
        std::vector<Seed> seeds;
        MaskTilePtr matching;
        std::shared_ptr<MaskTile> filled;
        bool visited = false;
        bool complete = false; ///< uniform: nothing more can happen here
    };

    Slot& slotAt(TileCoord coord)
    {
        return m_slots[static_cast<std::size_t>(coord.y) * static_cast<std::size_t>(m_columns)
                       + static_cast<std::size_t>(coord.x)];
    }

    void fillTile(TileCoord coord, std::vector<Seed>& leaving)
    {
        Slot& slot = slotAt(coord);
        std::vector<Seed> open = std::exchange(slot.seeds, {});
        const Rect area = tileArea(m_canvas, coord);
        if (!slot.visited) {
            slot.visited = true;
            slot.matching = m_matcher(coord);
        }
        if (!slot.matching || slot.matching == fullTile()) {
            slot.complete = true;
            if (slot.matching) {
                leaving.push_back({area.top() - 1, area.left() - m_reach, area.right() + m_reach});
                leaving.push_back({area.bottom(), area.left() - m_reach, area.right() + m_reach});
                for (int y = area.top(); y < area.bottom(); ++y) {
                    leaving.push_back({y, area.left() - 1, area.left()});
                    leaving.push_back({y, area.right(), area.right() + 1});
                }
            }
            return;
        }
        if (!slot.filled)
            slot.filled = std::make_shared<MaskTile>();

        const auto spread = [&](Seed seed) {
            if (seed.y < area.top() || seed.y >= area.bottom()) {
                leaving.push_back(seed);
                return;
            }
            if (seed.x0 < area.left())
                leaving.push_back({seed.y, seed.x0, area.left()});
            if (seed.x1 > area.right())
                leaving.push_back({seed.y, area.right(), seed.x1});
            open.push_back({seed.y, std::max(seed.x0, area.left()), std::min(seed.x1, area.right())});
        };
        while (!open.empty()) {
            const Seed seed = open.back();
            open.pop_back();
            const std::uint8_t* matching = slot.matching->row(seed.y - area.top());
            std::uint8_t* filled = slot.filled->row(seed.y - area.top());
            const auto isOpen = [&](int x) { return matching[x - area.left()] != 0 && filled[x - area.left()] == 0; };
            for (int x = seed.x0; x < seed.x1; ++x) {
                if (!isOpen(x))
                    continue;
                int first = x;
                while (first > area.left() && isOpen(first - 1))
                    --first;
                int end = x + 1;
                while (end < area.right() && isOpen(end))
                    ++end;
                std::fill(filled + (first - area.left()), filled + (end - area.left()), std::uint8_t{255});
                spread({seed.y - 1, first - m_reach, end + m_reach});
                spread({seed.y + 1, first - m_reach, end + m_reach});
                if (first == area.left())
                    leaving.push_back({seed.y, first - 1, first});
                if (end == area.right())
                    leaving.push_back({seed.y, end, end + 1});
                x = end;
            }
        }
    }

    Size m_canvas;
    TileMatcher m_matcher;
    int m_reach; ///< how far a run touches the lines above and below it sideways
    int m_columns;
    std::vector<Slot> m_slots;
    std::vector<TileCoord> m_active;
};

} // namespace

int colorDifference(Rgba8 a, Rgba8 b)
{
    const int alpha = std::abs(int{a.a} - int{b.a});
    if (a.a == 0 || b.a == 0)
        return alpha;
    return std::max({alpha, std::abs(int{a.r} - int{b.r}), std::abs(int{a.g} - int{b.g}), std::abs(int{a.b} - int{b.b})});
}

ParamSpec sampledLayersParameter()
{
    return ParamSpec::choice("layers", "Look at", "active", {{"active", "Current layer"}, {"all", "All visible layers"}});
}

Rgba8 sampledColor(const DocumentState& state, Point pixel, bool allLayers)
{
    Rgba8 color;
    if (allLayers)
        compositeStraight(state, {pixel.x, pixel.y, 1, 1}, &color, 1);
    else if (const Layer* layer = state.findLayer(state.activeLayer))
        color = layer->pixels.pixel(pixel.x, pixel.y);
    return color;
}

MaskPtr byColor(const DocumentState& state, const ColorMatch& match, const OperationContext& context)
{
    return buildMask(state.size, Rect::fromSize(state.size), colorMatcher(state, match), context);
}

MaskPtr connectedByColor(const DocumentState& state, const ColorMatch& match, Point seed, bool diagonal,
                         const OperationContext& context)
{
    Flood flood(state.size, colorMatcher(state, match), diagonal);
    flood.addSeed({seed.y, seed.x, seed.x + 1});
    return flood.run(context);
}

MaskPtr grownToContent(const DocumentState& state, const OperationContext& context)
{
    const Layer* layer = state.findLayer(state.activeLayer);
    if (!layer)
        return state.selection;
    const TileMatcher content = [&state, layer](TileCoord coord) -> MaskTilePtr {
        const Tile* pixels = layer->pixels.tileData(coord);
        return pixels ? matchPixels(*pixels, tileArea(state.size, coord), [](Rgba8 c) { return c.a != 0; }) : nullptr;
    };
    const MaskPtr selected = normalized(state.selection, context);
    if (!selected)
        return buildMask(state.size, Rect::fromSize(state.size), content, context);

    Flood flood(state.size, content, true);
    for (int ty = 0; ty < selected->rows(); ++ty) {
        for (int tx = 0; tx < selected->columns(); ++tx) {
            const MaskTile* tile = selected->tileData({tx, ty});
            if (!tile || !layer->pixels.tileData({tx, ty}))
                continue;
            const Rect area = tileArea(state.size, {tx, ty});
            for (int y = 0; y < area.height; ++y) {
                const std::uint8_t* row = tile->row(y);
                for (int x = 0; x < area.width; ++x) {
                    const int first = x;
                    while (x < area.width && row[x] != 0)
                        ++x;
                    if (x > first)
                        flood.addSeed({area.y + y, area.x + first, area.x + x});
                }
            }
        }
    }
    return combine(selected, flood.run(context), MaskMode::Add);
}

} // namespace loom::selection
