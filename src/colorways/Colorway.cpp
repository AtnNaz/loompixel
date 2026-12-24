#include "colorways/Colorway.h"

#include "core/Parallel.h"

#include <algorithm>
#include <atomic>
#include <map>
#include <memory>
#include <mutex>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace loom {
namespace {

constexpr std::uint32_t packed(Rgba8 c)
{
    return std::uint32_t{c.r} | std::uint32_t{c.g} << 8U | std::uint32_t{c.b} << 16U | std::uint32_t{c.a} << 24U;
}

constexpr std::size_t slotFor(Rgba8 color, std::size_t slotCount)
{
    const std::uint32_t hash = packed(color) * 2654435769U;
    return (hash ^ hash >> 16U) & (slotCount - 1);
}

/// The part of a tile that lies on the canvas; what is beyond is unspecified.
struct TileExtent {
    int width = kTileSize;
    int height = kTileSize;
};

TileExtent extentOf(Size canvas, TileCoord tile)
{
    return {std::min(kTileSize, canvas.width - tile.x * kTileSize), std::min(kTileSize, canvas.height - tile.y * kTileSize)};
}

constexpr bool isSelected(std::uint8_t coverage) { return coverage >= 128; }

enum class TileSelection { None, Part, Full };

TileSelection selectionOf(const MaskGrid::Tile* mask, TileExtent extent)
{
    if (!mask)
        return TileSelection::None;
    bool any = false;
    bool all = true;
    for (int y = 0; y < extent.height; ++y) {
        const std::uint8_t* row = mask->row(y);
        any = any || std::any_of(row, row + extent.width, isSelected);
        all = all && std::all_of(row, row + extent.width, isSelected);
    }
    return all ? TileSelection::Full : any ? TileSelection::Part : TileSelection::None;
}

/// Null when no pixel changes.
TilePtr recoloredTile(const Tile& source, TileExtent extent, const MaskGrid::Tile* mask, const ColorMap& map)
{
    std::shared_ptr<Tile> result;
    Rgba8 lastFrom;
    Rgba8 lastTo;
    for (int y = 0; y < extent.height; ++y) {
        const Rgba8* from = source.row(y);
        const std::uint8_t* selected = mask ? mask->row(y) : nullptr;
        for (int x = 0; x < extent.width; ++x) {
            if (selected && !isSelected(selected[x]))
                continue;
            if (from[x] != lastFrom) { // designs are mostly runs of one colour
                lastFrom = from[x];
                lastTo = map(lastFrom);
            }
            if (lastTo == lastFrom)
                continue;
            if (!result)
                result = std::make_shared<Tile>(source);
            result->row(y)[x] = lastTo;
        }
    }
    return result;
}

} // namespace

// ----------------------------------------------------------------- ColorMap

ColorMap::ColorMap(const std::vector<ColorMapping>& mappings)
{
    std::size_t slots = 16;
    while (slots < mappings.size() * 4)
        slots *= 2;
    m_slots.resize(slots);
    for (const ColorMapping& mapping : mappings) {
        if (mapping.from.a == 0)
            continue;
        std::size_t at = slotFor(mapping.from, slots);
        while (m_slots[at].from.a != 0 && m_slots[at].from != mapping.from)
            at = (at + 1) & (slots - 1);
        if (m_slots[at].from.a != 0)
            continue;
        m_slots[at] = {mapping.from, mapping.to};
        m_identity = m_identity && mapping.from == mapping.to;
    }
}

const ColorMap::Slot* ColorMap::find(Rgba8 color) const
{
    if (m_slots.empty())
        return nullptr;
    for (std::size_t at = slotFor(color, m_slots.size()); m_slots[at].from.a != 0; at = (at + 1) & (m_slots.size() - 1)) {
        if (m_slots[at].from == color)
            return &m_slots[at];
    }
    return nullptr;
}

Rgba8 ColorMap::operator()(Rgba8 color) const
{
    if (color.a == 0)
        return color;
    if (const Slot* slot = find(color))
        return slot->to;
    if (color.a != 255) {
        if (const Slot* slot = find({color.r, color.g, color.b, 255}); slot && slot->to != slot->from)
            return {slot->to.r, slot->to.g, slot->to.b, mul255(color.a, slot->to.a)};
    }
    return color;
}

// ------------------------------------------------------------ whole designs

Result<DocumentState> recolored(DocumentState state, const ColorMap& map, RecolorOptions options,
                                const OperationContext& context)
{
    if (map.isIdentity())
        return state;

    // Tiles that several places share, such as a filled background, are
    // converted once and stay shared.
    struct Job {
        TilePtr source;
        TileExtent extent;
        const MaskGrid::Tile* mask = nullptr;
        std::vector<std::pair<std::size_t, TileCoord>> places; ///< layer index and tile
        TilePtr result;
    };
    const MaskGrid* selection = options.selectedOnly ? state.selection.get() : nullptr;
    std::vector<TileSelection> selected;
    if (selection) {
        const auto columns = static_cast<std::size_t>(selection->columns());
        selected.resize(columns * static_cast<std::size_t>(selection->rows()));
        parallelFor(selected.size(), [&](std::size_t i) {
            const TileCoord coord{static_cast<int>(i % columns), static_cast<int>(i / columns)};
            selected[i] = selectionOf(selection->tileData(coord), extentOf(state.size, coord));
        });
    }

    std::vector<Job> jobs;
    std::map<std::tuple<const Tile*, int, int>, std::size_t> shared;
    for (std::size_t index = 0; index < state.layers.size(); ++index) {
        const Layer& layer = state.layers[index];
        if (!options.includeLocked && state.isLocked(layer))
            continue;
        for (int y = 0; y < layer.pixels.rows(); ++y) {
            for (int x = 0; x < layer.pixels.columns(); ++x) {
                const TileCoord coord{x, y};
                TilePtr tile = layer.pixels.tile(coord);
                const TileSelection part = selection ? selected[selection->tileIndex(coord)] : TileSelection::Full;
                if (!tile || part == TileSelection::None)
                    continue;
                const TileExtent extent = extentOf(state.size, coord);
                std::size_t job = jobs.size();
                if (part == TileSelection::Full)
                    job = shared.try_emplace({tile.get(), extent.width, extent.height}, job).first->second;
                if (job == jobs.size()) {
                    jobs.push_back({std::move(tile), extent,
                                    part == TileSelection::Part ? selection->tileData(coord) : nullptr, {}, nullptr});
                }
                jobs[job].places.emplace_back(index, coord);
            }
        }
    }

    std::atomic<std::size_t> finished = 0;
    parallelFor(jobs.size(), [&](std::size_t i) {
        if (context.isCancelled())
            return;
        Job& job = jobs[i];
        job.result = recoloredTile(*job.source, job.extent, job.mask, map);
        if (const std::size_t count = ++finished; count % 64 == 0)
            context.report(static_cast<double>(count) / static_cast<double>(jobs.size()));
    });
    if (context.isCancelled())
        return cancelledError();
    for (const Job& job : jobs) {
        if (!job.result)
            continue;
        for (const auto& [layer, coord] : job.places)
            state.layers[layer].pixels.setTile(coord, job.result);
    }
    return state;
}

Result<DesignColors> designColors(const DocumentState& state, std::size_t limit, const OperationContext& context)
{
    constexpr std::size_t kMostDistinct = std::size_t{4} * 1024 * 1024;
    using Counts = std::unordered_map<std::uint32_t, std::int64_t>;

    std::map<std::tuple<const Tile*, int, int>, std::int64_t> uses;
    for (const Layer& layer : state.layers) {
        for (int y = 0; y < layer.pixels.rows(); ++y) {
            for (int x = 0; x < layer.pixels.columns(); ++x) {
                const TileExtent extent = extentOf(state.size, {x, y});
                if (const Tile* tile = layer.pixels.tileData({x, y}))
                    ++uses[{tile, extent.width, extent.height}];
            }
        }
    }
    const std::vector<std::pair<std::tuple<const Tile*, int, int>, std::int64_t>> tiles(uses.begin(), uses.end());

    Counts total;
    std::mutex mutex;
    std::atomic<bool> tooMany = false;
    constexpr std::size_t kGroup = 64;
    parallelFor((tiles.size() + kGroup - 1) / kGroup, [&](std::size_t group) {
        if (tooMany || context.isCancelled())
            return;
        Counts counts;
        for (std::size_t i = group * kGroup; i < std::min(tiles.size(), (group + 1) * kGroup); ++i) {
            const auto& [tile, width, height] = tiles[i].first;
            for (int y = 0; y < height; ++y) {
                const Rgba8* row = tile->row(y);
                for (int x = 0; x < width;) {
                    const Rgba8 color = row[x];
                    int end = x + 1;
                    while (end < width && row[end] == color)
                        ++end;
                    if (color.a != 0)
                        counts[packed({color.r, color.g, color.b, 255})] += (end - x) * tiles[i].second;
                    x = end;
                }
            }
        }
        const std::lock_guard lock(mutex);
        for (const auto& [color, count] : counts)
            total[color] += count;
        if (total.size() > kMostDistinct)
            tooMany = true;
    });
    if (context.isCancelled())
        return cancelledError();
    if (tooMany)
        return Error{ErrorCode::LimitExceeded, "The design has too many colours to list. Reduce its colours first."};

    DesignColors result;
    result.distinct = total.size();
    std::vector<std::pair<std::uint32_t, std::int64_t>> sorted(total.begin(), total.end());
    const std::size_t kept = std::min(limit, sorted.size());
    std::partial_sort(sorted.begin(), sorted.begin() + static_cast<std::ptrdiff_t>(kept), sorted.end(),
                      [](const auto& a, const auto& b) {
                          return a.second != b.second ? a.second > b.second : a.first < b.first;
                      });
    for (std::size_t i = 0; i < kept; ++i) {
        const std::uint32_t c = sorted[i].first;
        result.colors.push_back({{static_cast<std::uint8_t>(c & 255U), static_cast<std::uint8_t>(c >> 8U & 255U),
                                  static_cast<std::uint8_t>(c >> 16U & 255U), 255},
                                 sorted[i].second});
    }
    return result;
}

// -------------------------------------------------------------- colourways

Colorway unchangedColorway(const std::vector<Rgba8>& colors, std::string name)
{
    Colorway colorway;
    colorway.name = std::move(name);
    std::unordered_set<std::uint32_t> seen;
    for (const Rgba8 color : colors) {
        if (color.a != 0 && colorway.mappings.size() < kMaxColorwayColors && seen.insert(packed(color)).second)
            colorway.mappings.push_back({color, color});
    }
    return colorway;
}

std::uint64_t nextColorwayId(const DocumentState& state)
{
    // Ids come from files, so the highest one may have no successor.
    std::unordered_set<std::uint64_t> used;
    for (const Colorway& colorway : state.colorways)
        used.insert(colorway.id);
    std::uint64_t id = used.size() + 1;
    while (used.contains(id))
        ++id;
    return id;
}

const Colorway* findColorway(const DocumentState& state, std::uint64_t id)
{
    const auto it
        = std::find_if(state.colorways.begin(), state.colorways.end(), [id](const Colorway& c) { return c.id == id; });
    return it == state.colorways.end() ? nullptr : &*it;
}

std::string freeColorwayName(const DocumentState& state, const std::string& wanted)
{
    const auto taken = [&state](const std::string& name) {
        return std::any_of(state.colorways.begin(), state.colorways.end(),
                           [&](const Colorway& c) { return c.name == name; });
    };
    std::string name = wanted;
    for (int number = 2; taken(name); ++number)
        name = wanted + ' ' + std::to_string(number);
    return name;
}

ParamSet colorwayParameters(const Colorway& colorway, bool includeLocked)
{
    std::vector<Rgba8> from;
    std::vector<Rgba8> to;
    for (const ColorMapping& mapping : colorway.mappings) {
        from.push_back(mapping.from);
        to.push_back(mapping.to);
    }
    ParamSet parameters;
    parameters.setColors("from", from);
    parameters.setColors("to", to);
    parameters.set("includeLocked", ParamValue(includeLocked)); // a plain bool would be stored as a number
    return parameters;
}

void registerColorwayOperations(OperationRegistry& registry)
{
    Operation apply;
    apply.id = "colorway.apply";
    apply.label = "Apply Colourway";
    apply.parameters = {
        ParamSpec::colorList("from", "Colours in the design", {}),
        ParamSpec::colorList("to", "New colours", {}),
        ParamSpec::boolean("includeLocked", "Recolour locked layers too", false),
    };
    apply.run = [](DocumentState state, const ParamSet& parameters, const OperationContext& context) -> Result<DocumentState> {
        const std::vector<Rgba8> from = parameters.colors("from");
        const std::vector<Rgba8> to = parameters.colors("to");
        if (from.size() != to.size())
            return Error{ErrorCode::InvalidArgument, "Every colour in the design needs exactly one new colour."};
        if (from.size() > kMaxColorwayColors)
            return Error{ErrorCode::LimitExceeded, "A colourway can change up to 256 colours."};
        std::vector<ColorMapping> mappings;
        std::unordered_set<std::uint32_t> seen;
        for (std::size_t i = 0; i < from.size(); ++i) {
            if (!seen.insert(packed(from[i])).second)
                return Error{ErrorCode::InvalidArgument, "The colour " + toHex(from[i]) + " is listed twice."};
            mappings.push_back({from[i], to[i]});
        }
        const RecolorOptions options{parameters.boolean("includeLocked"), state.selection != nullptr};
        return recolored(std::move(state), ColorMap(mappings), options, context);
    };
    registry.add(std::move(apply));
}

} // namespace loom
