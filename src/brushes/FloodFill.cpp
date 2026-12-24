#include "brushes/FloodFill.h"

#include "core/Parallel.h"
#include "curves/CanvasMap.h"
#include "rendering/Compositor.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <memory>
#include <utility>
#include <vector>

namespace loom::drawing {
namespace {

constexpr int kLast = kTileSize - 1;

/// Which pixels look like the one the fill starts from.
class Matcher {
public:
    Matcher(const DocumentState& state, Point seed, const FloodFillOptions& options)
        : m_state(state)
        , m_layer(*state.findLayer(state.activeLayer))
        , m_tolerance(options.tolerance)
        , m_allLayers(options.allLayers)
    {
        if (m_allLayers)
            compositeStraight(state, {seed.x, seed.y, 1, 1}, &m_reference, 1);
        else
            m_reference = m_layer.pixels.pixel(seed.x, seed.y);
        m_premultiplied = premultiplied(m_reference);
        // A plain background is one tile shared by the whole canvas.
        const Tile* tile = m_layer.pixels.tileData({seed.x / kTileSize, seed.y / kTileSize});
        const auto plain = [this](Rgba8 pixel) { return pixel == m_reference; };
        if (!m_allLayers && tile && std::all_of(tile->pixels.begin(), tile->pixels.end(), plain))
            m_plainTile = tile;
    }

    /// The matching, selected pixels of a tile. Bits beyond the canvas stay 0.
    [[nodiscard]] TileBits tile(TileCoord coord) const
    {
        TileBits bits;
        const auto* mask = m_state.selection ? m_state.selection->tileData(coord) : nullptr;
        if (m_state.selection && !mask)
            return bits;
        const Rect area{coord.x * kTileSize, coord.y * kTileSize, kTileSize, kTileSize};
        const Rect visible = area.intersected(Rect::fromSize(m_state.size));
        std::vector<Rgba8> flattened;
        const Rgba8* pixels = nullptr;
        if (m_allLayers) {
            flattened.resize(static_cast<std::size_t>(kTileSize) * kTileSize);
            compositeStraight(m_state, area, flattened.data(), kTileSize);
            pixels = flattened.data();
        } else if (const Tile* data = m_layer.pixels.tileData(coord)) {
            if (data == m_plainTile && !mask && visible == area) {
                bits.words.fill(~std::uint64_t{0});
                return bits;
            }
            pixels = data->pixels.data();
        } else if (!matches(kTransparent)) {
            return bits;
        }
        for (int y = 0; y < visible.height; ++y) {
            const Rgba8* row = pixels ? pixels + static_cast<std::ptrdiff_t>(y) * kTileSize : nullptr;
            const std::uint8_t* maskRow = mask ? mask->row(y) : nullptr;
            for (int word = 0; word < TileBits::kWordsPerRow; ++word) {
                std::uint64_t value = 0;
                for (int x = 64 * word; x < std::min(64 * (word + 1), visible.width); ++x) {
                    const bool match = (!row || matches(row[x])) && (!maskRow || maskRow[x] != 0);
                    value |= std::uint64_t{match} << (x % 64);
                }
                bits.row(y)[word] = value;
            }
        }
        return bits;
    }

private:
    [[nodiscard]] bool matches(Rgba8 color) const
    {
        if (color == m_reference || (color.a == 0 && m_reference.a == 0))
            return true;
        if (m_tolerance == 0)
            return false;
        // Premultiplied, because the colour of a faint pixel hardly shows.
        const Rgba8 c = premultiplied(color);
        const auto isClose = [this](int a, int b) { return std::abs(a - b) <= m_tolerance; };
        return isClose(c.r, m_premultiplied.r) && isClose(c.g, m_premultiplied.g) && isClose(c.b, m_premultiplied.b)
            && isClose(c.a, m_premultiplied.a);
    }

    const DocumentState& m_state;
    const Layer& m_layer;
    int m_tolerance;
    bool m_allLayers;
    Rgba8 m_reference;
    Rgba8 m_premultiplied;
    const Tile* m_plainTile = nullptr; ///< a tile known to match everywhere
};

/// Spreads set bits sideways through the bits of `open` (which contains them).
std::uint64_t spreadWord(std::uint64_t set, std::uint64_t open)
{
    std::uint64_t left = set;
    std::uint64_t right = set;
    std::uint64_t leftOpen = open;
    std::uint64_t rightOpen = open;
    for (int step = 1; step < 64; step *= 2) {
        left |= leftOpen & (left << step);
        leftOpen &= leftOpen << step;
        right |= rightOpen & (right >> step);
        rightOpen &= rightOpen >> step;
    }
    return left | right;
}

using RowBits = std::array<std::uint64_t, TileBits::kWordsPerRow>;

RowBits spreadRow(RowBits set, const std::uint64_t* open)
{
    constexpr std::uint64_t kTop = std::uint64_t{1} << 63;
    set[0] = spreadWord(set[0], open[0]);
    if ((set[0] & kTop) != 0)
        set[1] |= open[1] & 1u;
    set[1] = spreadWord(set[1], open[1]);
    if ((set[1] & 1u) != 0 && (open[0] & kTop) != 0)
        set[0] = spreadWord(set[0] | kTop, open[0]);
    return set;
}

/// Grows `filled` to everything connected to it within `open`.
void floodTile(TileBits& filled, const TileBits& open)
{
    const auto update = [&](int y, int from) {
        const std::uint64_t* rowOpen = open.row(y);
        std::uint64_t* row = filled.row(y);
        RowBits set{row[0], row[1]};
        if (from >= 0 && from < kTileSize) {
            set[0] |= filled.row(from)[0] & rowOpen[0];
            set[1] |= filled.row(from)[1] & rowOpen[1];
        }
        if ((set[0] | set[1]) == 0)
            return false;
        set = spreadRow(set, rowOpen);
        const bool grown = set[0] != row[0] || set[1] != row[1];
        row[0] = set[0];
        row[1] = set[1];
        return grown;
    };
    bool grown = true;
    while (grown) {
        grown = false;
        for (int y = 0; y < kTileSize; ++y)
            grown = update(y, y - 1) || grown;
        for (int y = kLast; y >= 0; --y)
            grown = update(y, y + 1) || grown;
    }
}

struct FillTile {
    std::unique_ptr<TileBits> open;   ///< matching pixels, once the fill has got here
    std::unique_ptr<TileBits> filled;
    std::unique_ptr<TileBits> seeds; ///< pixels to continue from
};

/// The connected area, tile by tile. All tiles that have new seeds are worked
/// on at the same time; what reaches their borders seeds their neighbours in
/// the next round. Tiles the area does not touch are never looked at.
class ConnectedArea {
public:
    ConnectedArea(const DocumentState& state, const Matcher& matcher)
        : m_matcher(matcher)
        , m_map(state)
        , m_size(state.size)
        , m_columns((state.size.width + kLast) / kTileSize)
        , m_rows((state.size.height + kLast) / kTileSize)
        , m_tiles(static_cast<std::size_t>(m_columns) * static_cast<std::size_t>(m_rows))
    {
    }

    void grow(Point seed)
    {
        addSeed(seed);
        while (!m_active.empty()) {
            const std::vector<TileCoord> active = std::exchange(m_active, {});
            std::vector<Reached> reached(active.size());
            parallelFor(active.size(), [&](std::size_t i) { reached[i] = growTile(active[i]); });
            for (std::size_t i = 0; i < active.size(); ++i)
                seedNeighbours(active[i], reached[i]);
        }
    }

    [[nodiscard]] const TileBits* filled(TileCoord coord) const { return m_tiles[indexOf(coord)].filled.get(); }

private:
    /// Newly filled pixels along the borders of a tile.
    struct Reached {
        RowBits top{};
        RowBits bottom{};
        RowBits left{};
        RowBits right{};
    };

    [[nodiscard]] std::size_t indexOf(TileCoord c) const
    {
        return static_cast<std::size_t>(c.y) * static_cast<std::size_t>(m_columns) + static_cast<std::size_t>(c.x);
    }
    [[nodiscard]] Rect visiblePart(TileCoord c) const
    {
        return Rect{c.x * kTileSize, c.y * kTileSize, kTileSize, kTileSize}.intersected(Rect::fromSize(m_size));
    }

    TileBits& seedsOf(TileCoord coord)
    {
        FillTile& tile = m_tiles[indexOf(coord)];
        if (!tile.seeds) {
            tile.seeds = std::make_unique<TileBits>();
            m_active.push_back(coord);
        }
        return *tile.seeds;
    }
    void addSeed(Point pixel)
    {
        const TileCoord coord{pixel.x / kTileSize, pixel.y / kTileSize};
        const FillTile& tile = m_tiles[indexOf(coord)];
        const int x = pixel.x % kTileSize;
        const int y = pixel.y % kTileSize;
        if (!tile.filled || !tile.filled->test(x, y))
            seedsOf(coord).set(x, y);
    }

    /// Runs on several threads, each with a tile of its own.
    Reached growTile(TileCoord coord)
    {
        FillTile& tile = m_tiles[indexOf(coord)];
        const std::unique_ptr<TileBits> seeds = std::move(tile.seeds);
        if (!tile.open) {
            tile.open = std::make_unique<TileBits>(m_matcher.tile(coord));
            tile.filled = std::make_unique<TileBits>();
        }
        Reached reached;
        const TileBits before = *tile.filled;
        bool any = false;
        for (std::size_t i = 0; i < before.words.size(); ++i) {
            const std::uint64_t fresh = seeds->words[i] & tile.open->words[i] & ~before.words[i];
            tile.filled->words[i] |= fresh;
            any = any || fresh != 0;
        }
        if (!any)
            return reached;
        floodTile(*tile.filled, *tile.open);

        const Rect visible = visiblePart(coord);
        const auto isNew = [&](int x, int y) { return tile.filled->test(x, y) && !before.test(x, y); };
        for (std::size_t word = 0; word < reached.top.size(); ++word) {
            const int lastRow = visible.height - 1;
            reached.top[word] = tile.filled->row(0)[word] & ~before.row(0)[word];
            reached.bottom[word] = tile.filled->row(lastRow)[word] & ~before.row(lastRow)[word];
        }
        for (int y = 0; y < visible.height; ++y) {
            const auto word = static_cast<std::size_t>(y / 64);
            reached.left[word] |= std::uint64_t{isNew(0, y)} << (y % 64);
            reached.right[word] |= std::uint64_t{isNew(visible.width - 1, y)} << (y % 64);
        }
        return reached;
    }

    void seedNeighbours(TileCoord coord, const Reached& reached)
    {
        const Rect visible = visiblePart(coord);
        const auto isSet = [](const RowBits& bits, int i) {
            return ((bits[static_cast<std::size_t>(i / 64)] >> (i % 64)) & 1u) != 0;
        };
        /// `outside(i)` is the pixel next to border pixel i.
        const auto seedBeyond = [&](const RowBits& border, bool canvasEdge, const auto& outside) {
            if ((border[0] | border[1]) == 0 || (canvasEdge && !m_map.wraps()))
                return;
            for (int i = 0; i < kTileSize; ++i) {
                if (!isSet(border, i))
                    continue;
                if (const std::optional<Point> pixel = m_map.locate(outside(i)))
                    addSeed(*pixel);
            }
        };
        seedBeyond(reached.top, visible.top() == 0, [&](int i) { return Point{visible.x + i, visible.top() - 1}; });
        seedBeyond(reached.bottom, visible.bottom() == m_size.height,
                   [&](int i) { return Point{visible.x + i, visible.bottom()}; });
        seedBeyond(reached.left, visible.left() == 0, [&](int i) { return Point{visible.left() - 1, visible.y + i}; });
        seedBeyond(reached.right, visible.right() == m_size.width,
                   [&](int i) { return Point{visible.right(), visible.y + i}; });
    }

    const Matcher& m_matcher;
    CanvasMap m_map;
    Size m_size;
    int m_columns;
    int m_rows;
    std::vector<FillTile> m_tiles;
    std::vector<TileCoord> m_active;
};

TileCoverage coverageOf(const TileBits& bits)
{
    const auto full = [](std::uint64_t word) { return word == ~std::uint64_t{0}; };
    if (std::all_of(bits.words.begin(), bits.words.end(), full))
        return TileCoverage::All;
    return bits.isEmpty() ? TileCoverage::None : TileCoverage::Some;
}

class FillInteraction final : public ToolInteraction {
public:
    FillInteraction(const ToolContext& context, Point seed) : m_context(context), m_seed(seed) {}

    void dragged(const PointerSample&) override {}
    void finish() override
    {
        const ParamSet& options = m_context.options;
        Document& document = m_context.document;
        const TilePaint paint{m_context.color, options.text("source") == "pattern" ? m_context.pattern : PixelImagePtr{},
                              document.protectedColors()};
        std::optional<DocumentState> filled
            = floodFill(document.snapshot(), m_seed,
                        {options.integer("tolerance"), options.boolean("contiguous"), options.boolean("allLayers")}, paint);
        if (filled)
            document.apply(std::move(*filled), "Fill");
        else if (m_context.refused)
            m_context.refused(ToolRefusal::NothingSelected);
    }
    void cancel() override {}

private:
    ToolContext m_context;
    Point m_seed;
};

} // namespace

std::optional<DocumentState> floodFill(DocumentState state, Point seed, const FloodFillOptions& options,
                                       const TilePaint& paint)
{
    if (!state.findLayer(state.activeLayer))
        return std::nullopt;
    const std::optional<Point> start = CanvasMap(state).locate(seed);
    if (!start || (state.selection && state.selection->pixel(start->x, start->y) == 0))
        return std::nullopt;
    const LayerId layer = state.activeLayer;
    DocumentState result = state; // shares every tile until it is painted
    const Matcher matcher(state, *start, options);
    if (options.contiguous) {
        ConnectedArea area(state, matcher);
        area.grow(*start);
        paintTiles(result, layer,
                   [&](TileCoord coord, TileBits& bits) {
                       const TileBits* filled = area.filled(coord);
                       if (!filled)
                           return TileCoverage::None;
                       bits = *filled;
                       return coverageOf(bits);
                   },
                   paint);
    } else {
        paintTiles(result, layer,
                   [&](TileCoord coord, TileBits& bits) {
                       bits = matcher.tile(coord);
                       return coverageOf(bits);
                   },
                   paint);
    }
    return result;
}

ToolDescriptor fillTool()
{
    ToolDescriptor tool;
    tool.id = "fill";
    tool.label = "Fill";
    tool.icon = "draw-fill";
    tool.shortcut = "G";
    tool.hint = "Click an area to fill it with the drawing colour or the current pattern.";
    tool.group = 20;
    tool.options = {ParamSpec::choice("source", "Fill with", "color", {{"color", "Drawing colour"}, {"pattern", "Current pattern"}}),
                    ParamSpec::integer("tolerance", "Tolerance", 0, 0, 255)
                        .withHelp("How much a colour may differ from the clicked one."),
                    ParamSpec::boolean("contiguous", "Connected area only", true),
                    ParamSpec::boolean("allLayers", "Look at all layers", false)
                        .withHelp("Finds the area in the visible design. Only the current layer changes.")};
    tool.begin = [](const ToolContext& context, const PointerSample& start) -> std::unique_ptr<ToolInteraction> {
        if (context.options.text("source") == "pattern" && (!context.pattern || context.pattern->isEmpty())) {
            if (context.refused)
                context.refused(ToolRefusal::NoPattern);
            return nullptr;
        }
        if (!beginLayerEdit(context, {})) // checks the layer; the edit ends at once
            return nullptr;
        return std::make_unique<FillInteraction>(context, limitedPixel(start.position));
    };
    return tool;
}

} // namespace loom::drawing
