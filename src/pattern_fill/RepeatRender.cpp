#include "pattern_fill/RepeatRender.h"

#include "pattern_fill/TileJobs.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <unordered_map>
#include <utility>
#include <vector>

namespace loom {
namespace {

int wrapped(std::int64_t value, int period)
{
    const std::int64_t rest = value % period;
    return static_cast<int>(rest < 0 ? rest + period : rest);
}

/// Reads an area of the endless repeat.
template <typename Pixel>
void readRepeat(const RapportLayout& layout, const BasicTileGrid<Pixel>& source, const Rect& area, Pixel* out,
                std::ptrdiff_t stride)
{
    const int width = layout.design().width;
    for (int y = area.top(); y < area.bottom(); ++y) {
        Pixel* row = out + (y - area.y) * stride;
        for (int x = area.left(); x < area.right();) {
            const RapportLayout::Hit hit = layout.locate({x, y});
            const int count = std::min(area.right(), hit.instance.origin.x + width) - x;
            const int first = hit.instance.mirrorX ? hit.pixel.x - count + 1 : hit.pixel.x;
            source.readRect({first, hit.pixel.y, count, 1}, row, count);
            if (hit.instance.mirrorX)
                std::reverse(row, row + count);
            row += count;
            x += count;
        }
    }
}

/// Where the tiles of the result lie in the repeat. Tiles that show the same
/// part of the design are rendered once and shared.
struct TilePlan {
    std::vector<std::size_t> kindOf;  ///< per tile, in reading order
    std::vector<TileCoord> examples;  ///< one tile of every kind
};

TilePlan planTiles(const RapportSettings& settings, const RapportLayout& layout, const Rect& window)
{
    const bool columnsAlternate = settings.mirrorX || settings.shiftMode == RapportShift::HalfDrop;
    const bool rowsAlternate = settings.mirrorY || settings.shiftMode == RapportShift::Brick;
    TilePlan plan;
    std::unordered_map<std::uint64_t, std::size_t> kinds;
    const TileGrid table(Size{window.width, window.height});
    for (int ty = 0; ty < table.rows(); ++ty) {
        for (int tx = 0; tx < table.columns(); ++tx) {
            const RapportLayout::Hit hit
                = layout.locate({window.x + tx * kTileSize, window.y + ty * kTileSize});
            // The repeat looks the same from two positions if they show the same
            // design pixel, and mirroring and half steps are in the same phase.
            std::uint64_t key = static_cast<std::uint64_t>(hit.pixel.x) << 32 | static_cast<std::uint64_t>(hit.pixel.y) << 8
                | static_cast<std::uint64_t>(columnsAlternate ? wrapped(hit.instance.column, 2) : 0) << 1
                | static_cast<std::uint64_t>(rowsAlternate ? wrapped(hit.instance.row, 2) : 0);
            // What lies beyond the canvas is left out, so edge tiles are special.
            const bool cutX = (tx + 1) * kTileSize > window.width;
            const bool cutY = (ty + 1) * kTileSize > window.height;
            key |= static_cast<std::uint64_t>(cutX ? 1 : 0) << 63 | static_cast<std::uint64_t>(cutY ? 1 : 0) << 62;
            const auto [it, isNew] = kinds.try_emplace(key, plan.examples.size());
            if (isNew)
                plan.examples.push_back({tx, ty});
            plan.kindOf.push_back(it->second);
        }
    }
    return plan;
}

template <typename Pixel>
bool renderGrid(const RapportLayout& layout, const Rect& window, const TilePlan& plan, BasicTileGrid<Pixel>& grid,
                const OperationContext& context, double from, double to)
{
    const BasicTileGrid<Pixel> source = grid;
    std::vector<typename BasicTileGrid<Pixel>::TilePtr> tiles(plan.examples.size());
    TilePool<Pixel> pool;
    const bool completed = runJobs(
        tiles.size(), context,
        [&](std::size_t kind) {
            const TileCoord at = plan.examples[kind];
            const Size used{std::min(kTileSize, window.width - at.x * kTileSize),
                            std::min(kTileSize, window.height - at.y * kTileSize)};
            auto tile = std::make_shared<BasicTile<Pixel>>();
            readRepeat(layout, source,
                       {window.x + at.x * kTileSize, window.y + at.y * kTileSize, used.width, used.height},
                       tile->pixels.data(), kTileSize);
            tiles[kind] = pool.keep(std::move(tile), used);
        },
        from, to);
    if (!completed)
        return false;
    grid = BasicTileGrid<Pixel>(Size{window.width, window.height});
    for (int ty = 0; ty < grid.rows(); ++ty) {
        for (int tx = 0; tx < grid.columns(); ++tx)
            grid.setTile({tx, ty}, tiles[plan.kindOf[grid.tileIndex({tx, ty})]]);
    }
    return true;
}

/// The arrangement with the same step from every column (or row) to the next.
RapportSettings withEvenSteps(RapportSettings settings, Size design)
{
    const RepeatShift shift = repeatShift(settings, design);
    if (settings.shiftMode == RapportShift::HalfDrop) {
        settings.shiftMode = RapportShift::Columns;
        settings.shift = shift.perColumn;
    } else if (settings.shiftMode == RapportShift::Brick) {
        settings.shiftMode = RapportShift::Rows;
        settings.shift = shift.perRow;
    }
    return settings;
}

} // namespace

RepeatShift repeatShift(const RapportSettings& settings, Size design)
{
    if (design.isEmpty())
        return {};
    switch (settings.shiftMode) {
    case RapportShift::Columns:
        return {wrapped(settings.shift, settings.mirrorY ? 2 * design.height : design.height), 0};
    case RapportShift::Rows:
        return {0, wrapped(settings.shift, settings.mirrorX ? 2 * design.width : design.width)};
    case RapportShift::HalfDrop: return {design.height / 2, 0};
    case RapportShift::Brick: return {0, design.width / 2};
    case RapportShift::None: break;
    }
    return {};
}

Result<DocumentState> renderRepeat(const DocumentState& state, const RapportSettings& settings, const Rect& window,
                                   const OperationContext& context)
{
    const RapportLayout layout(settings, state.size);
    const TilePlan plan = planTiles(settings, layout, window);
    DocumentState next = state;
    next.size = window.size();
    const double steps = static_cast<double>(state.layers.size()) + (state.selection ? 1.0 : 0.0);
    double done = 0.0;
    for (Layer& layer : next.layers) {
        if (!renderGrid(layout, window, plan, layer.pixels, context, done / steps, (done + 1.0) / steps))
            return cancelledError();
        done += 1.0;
    }
    if (state.selection) {
        MaskGrid mask = *state.selection;
        if (!renderGrid(layout, window, plan, mask, context, done / steps, 1.0))
            return cancelledError();
        next.selection = std::make_shared<const MaskGrid>(std::move(mask));
    }
    return next;
}

MovableAxes movableAxes(const RapportSettings& settings, Size design)
{
    const RepeatShift shift = repeatShift(settings, design);
    return {!settings.mirrorX && !(settings.mirrorY && shift.perColumn != 0),
            !settings.mirrorY && !(settings.mirrorX && shift.perRow != 0)};
}

Result<DocumentState> offsetInRepeat(const DocumentState& state, Point offset, const OperationContext& context)
{
    const MovableAxes axes = movableAxes(state.rapport, state.size);
    if ((offset.x != 0 && !axes.x) || (offset.y != 0 && !axes.y))
        return Error{ErrorCode::InvalidArgument,
                     "The design cannot be moved across a mirrored seam without losing a part of it."};
    return renderRepeat(state, withEvenSteps(state.rapport, state.size),
                        {offset.x, offset.y, state.size.width, state.size.height}, context);
}

std::optional<RapportSettings> tiledArrangement(const RapportSettings& settings, Size design, int columns, int rows)
{
    const RepeatShift shift = repeatShift(settings, design);
    const bool shiftsColumns = shift.perColumn != 0;
    const bool shiftsRows = shift.perRow != 0;
    RapportSettings result = settings;
    // An even number of mirrored copies repeats without mirroring.
    result.mirrorX = settings.mirrorX && columns % 2 != 0;
    result.mirrorY = settings.mirrorY && rows % 2 != 0;
    result.shiftMode = RapportShift::None;
    result.shift = 0;
    if (!shiftsColumns && !shiftsRows)
        return result;
    // Mirroring the block would reverse its steps, too, unless it has only one.
    const int across = shiftsColumns ? columns : rows;
    if ((result.mirrorX || result.mirrorY) && across > 1)
        return std::nullopt;

    const bool alternates = settings.shiftMode == RapportShift::HalfDrop || settings.shiftMode == RapportShift::Brick;
    const int along = shiftsColumns ? rows : columns;
    const int length = shiftsColumns ? design.height : design.width;
    const bool mirrorsAlong = shiftsColumns ? settings.mirrorY : settings.mirrorX;
    const int step = shiftsColumns ? shift.perColumn : shift.perRow;
    if (alternates) {
        if (across % 2 == 0)
            return result; // back at the start
        // Two half steps have to lead back to the start, not just near it.
        const bool halves = length % 2 == 0 && !mirrorsAlong;
        if (across > 1 && !halves)
            return std::nullopt;
        // Half of an odd number of repeats is whole repeats and a half. Mirrored
        // ones look the same only after two.
        if (along % 2 != 0 && (!mirrorsAlong || along % 4 == 1)) {
            result.shiftMode = settings.shiftMode;
            return result;
        }
        if (!halves)
            return std::nullopt;
    }
    const int total = wrapped(std::int64_t{across} * step, (result.mirrorX || result.mirrorY ? 2 : 1) * along * length);
    if (total != 0) {
        result.shiftMode = shiftsColumns ? RapportShift::Columns : RapportShift::Rows;
        result.shift = total;
    }
    return result;
}

Result<DocumentState> tileDesign(const DocumentState& state, int columns, int rows, const OperationContext& context)
{
    if (columns < 1 || rows < 1)
        return Error{ErrorCode::InvalidArgument, "At least one repeat is needed in each direction."};
    const std::int64_t width = std::int64_t{state.size.width} * columns;
    const std::int64_t height = std::int64_t{state.size.height} * rows;
    if (width > kMaxCanvasDimension || height > kMaxCanvasDimension)
        return Error{ErrorCode::LimitExceeded, "The tiled design would be larger than 32768 x 32768 pixels."};
    const Rect window{0, 0, static_cast<int>(width), static_cast<int>(height)};
    if (!fitsTileBudget(window.size(), state.layers.size()))
        return Error{ErrorCode::LimitExceeded, "The tiled design would have too many layers for its size."};

    DocumentState source = state;
    source.selection = nullptr; // it marked places in one repeat
    Result<DocumentState> result = renderRepeat(source, state.rapport, window, context);
    if (result) {
        RapportSettings arrangement = state.rapport;
        arrangement.shiftMode = RapportShift::None;
        arrangement.shift = 0;
        arrangement.mirrorX = false;
        arrangement.mirrorY = false;
        result.value().rapport = tiledArrangement(state.rapport, state.size, columns, rows).value_or(arrangement);
    }
    return result;
}

} // namespace loom
