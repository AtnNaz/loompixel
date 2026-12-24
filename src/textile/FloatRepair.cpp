#include "textile/FloatRepair.h"

#include "core/Parallel.h"
#include "rendering/Compositor.h"
#include "textile/ClothView.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <limits>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace loom {
namespace {

constexpr int kSide = LiftPlan::kBlockSide;

std::uint64_t keyOf(int end, int pick) { return static_cast<std::uint64_t>(pick) << 32 | static_cast<std::uint32_t>(end); }

int wrapped(int value, int count)
{
    const int rest = value % count;
    return rest < 0 ? rest + count : rest;
}

/// Design pixels on which points may be placed: one bit each.
class Allowed {
public:
    [[nodiscard]] static Result<Allowed> create(const DocumentState& state, const RepairOptions& options, const OperationContext& context)
    {
        Allowed allowed;
        const bool bySelection = options.selectionOnly && state.selection;
        if (options.keepColors.empty() && !bySelection)
            return allowed; // everywhere
        const Size size = state.size;
        allowed.m_stride = (static_cast<std::size_t>(size.width) + 63) / 64;
        allowed.m_bits.assign(allowed.m_stride * static_cast<std::size_t>(size.height), 0);
        parallelFor(static_cast<std::size_t>(size.height), [&](std::size_t line) {
            if (context.isCancelled())
                return;
            const int y = static_cast<int>(line);
            thread_local std::vector<Rgba8> pixels;
            pixels.resize(static_cast<std::size_t>(size.width));
            compositeStraight(state, Rect{0, y, size.width, 1}, pixels.data(), size.width);
            std::uint64_t* row = allowed.m_bits.data() + line * allowed.m_stride;
            for (int x = 0; x < size.width; ++x) {
                const Rgba8 color = pixels[static_cast<std::size_t>(x)];
                const bool kept = std::find(options.keepColors.begin(), options.keepColors.end(), color) != options.keepColors.end();
                if (!kept && (!bySelection || state.selection->pixel(x, y) >= 128))
                    row[x / 64] |= std::uint64_t{1} << (x % 64);
            }
        });
        if (context.isCancelled())
            return cancelledError();
        return allowed;
    }
    [[nodiscard]] bool contains(int x, int y) const
    {
        return m_bits.empty() || (m_bits[static_cast<std::size_t>(y) * m_stride + static_cast<std::size_t>(x) / 64] >> (x % 64) & 1U) != 0;
    }

private:
    std::size_t m_stride = 0;
    std::vector<std::uint64_t> m_bits;
};

/// The cloth while points are added to it. Everything is asked for "threads" that may
/// be ends or picks, so that both directions share the code.
class Cloth {
public:
    Cloth(const LiftPlan& plan, const TextileData& data)
        : m_plan(plan), m_warpCells(data.warpOrder, data.warpSystems()), m_weftCells(data.weftOrder, data.weftSystems()),
          m_warpOrder(data.warpOrder), m_weftOrder(data.weftOrder), m_warpColors(warpThreadColors(data, plan.ends())),
          m_weftColors(weftThreadColors(data, plan.picks()))
    {
    }

    [[nodiscard]] bool isUp(int end, int pick) const
    {
        const bool up = m_plan.isWarpUp(end, pick);
        return m_flipped.empty() ? up : up != m_flipped.contains(keyOf(end, pick));
    }
    void flip(int end, int pick) { m_flipped.insert(keyOf(end, pick)); }
    void flipBack(int end, int pick) { m_flipped.erase(keyOf(end, pick)); }

    /// Systems crossed by ends (warp = true) or by picks.
    [[nodiscard]] const ThreadCells& crossed(bool warp) const { return warp ? m_weftCells : m_warpCells; }
    [[nodiscard]] int cellsAlong(bool warp) const { return crossed(warp).cellsOf(warp ? m_plan.picks() : m_plan.ends()); }
    [[nodiscard]] int threads(bool warp) const { return warp ? m_plan.ends() : m_plan.picks(); }
    [[nodiscard]] Rgba8 color(bool warp, int thread) const { return (warp ? m_warpColors : m_weftColors)[static_cast<std::size_t>(thread)]; }

    /// Whether a thread lies nearer to the face than one that it crosses.
    [[nodiscard]] bool isOver(bool warp, int thread, int other) const { return warp ? isUp(thread, other) : !isUp(other, thread); }
    /// Whether a thread is the outermost one on a side, in a cell along it.
    [[nodiscard]] bool isOutermost(bool warp, int thread, int cell, bool face) const
    {
        const ThreadCells& cells = crossed(warp);
        for (int system = 0; system < cells.systems(); ++system) {
            if (isOver(warp, thread, cells.threadAt(cell, system)) != face)
                return false;
        }
        return true;
    }
    /// Length of the float around a cell, but not more than `most`.
    [[nodiscard]] int floatAround(bool warp, int thread, int cell, bool face, int most) const
    {
        if (!isOutermost(warp, thread, cell, face))
            return 0;
        const int count = cellsAlong(warp);
        int length = 1;
        for (int at = cell + 1; length < most && length < count && isOutermost(warp, thread, wrapped(at, count), face); ++at)
            ++length;
        for (int at = cell - 1; length < most && length < count && isOutermost(warp, thread, wrapped(at, count), face); --at)
            ++length;
        return length;
    }
    /// How regularly the neighbourhood of a crossing changes sides, 0 to 0.5. High
    /// between systems that weave with each other, low between layers.
    [[nodiscard]] double change(bool warp, int thread, int cell, int system) const
    {
        const ThreadCells& cells = crossed(warp);
        const int count = cellsAlong(warp);
        const int round = static_cast<int>((warp ? m_warpOrder : m_weftOrder).size());
        int over = 0;
        int total = 0;
        for (int neighbour = -6; neighbour <= 6; ++neighbour) {
            const int other = wrapped(thread + neighbour * round, threads(warp));
            for (int along = -8; along <= 8; ++along) {
                over += isOver(warp, other, cells.threadAt(wrapped(cell + along, count), system)) ? 1 : 0;
                ++total;
            }
        }
        const double share = static_cast<double>(over) / total;
        return std::min(share, 1.0 - share);
    }

private:
    const LiftPlan& m_plan;
    ThreadCells m_warpCells;
    ThreadCells m_weftCells;
    const SystemOrder& m_warpOrder;
    const SystemOrder& m_weftOrder;
    std::vector<Rgba8> m_warpColors;
    std::vector<Rgba8> m_weftColors;
    std::unordered_set<std::uint64_t> m_flipped;
};

double distance(Rgba8 a, Rgba8 b) { return std::hypot(a.r - b.r, a.g - b.g, a.b - b.b); }

/// Repairs the floats of one direction on one side.
class Repairer {
public:
    Repairer(Cloth& cloth, const Allowed& allowed, const TextileData& data, const FloatLimits& limits, std::vector<BindingPoint>& points)
        : m_cloth(cloth), m_allowed(allowed), m_perPixelX(data.threadsPerPixelX()), m_perPixelY(data.threadsPerPixelY()), m_limits(limits),
          m_points(points)
    {
    }

    /// `start` and `length` in cells; `isLoose` if the float has no end.
    void repair(bool warp, bool face, int thread, int start, int length, bool isLoose)
    {
        const int limit = limitOf(warp, face);
        const int count = m_cloth.cellsAlong(warp);
        if (limit == 0) {
            if (isLoose)
                bind(warp, face, thread, start, 0, count - 1); // once in the repeat will do
            return;
        }
        // A loose thread is a float that begins behind its first point.
        int from = 0;
        int last = length;
        if (isLoose) {
            const std::optional<int> first = bind(warp, face, thread, start, 0, std::min(limit, count - 1));
            if (!first)
                return;
            from = *first + 1;
            last = *first + count;
        }
        while (last - from > limit) {
            // With this many points to come, the parts can be equal.
            const int points = (last - from) / (limit + 1);
            const int ideal = from + (last - from) / (points + 1);
            const std::optional<int> placed = bind(warp, face, thread, start, from, std::min(from + limit, last - 1), ideal);
            if (!placed)
                return; // reported by the final analysis
            from = *placed + 1;
        }
    }

private:
    [[nodiscard]] int limitOf(bool warp, bool face) const
    {
        return warp ? (face ? m_limits.warpFace : m_limits.warpBack) : (face ? m_limits.weftFace : m_limits.weftBack);
    }

    /// Places a point in one of the cells start + low to start + high. Returns the
    /// cell, counted from `start`, or nothing if none is allowed.
    std::optional<int> bind(bool warp, bool face, int thread, int start, int low, int high, int ideal = -1)
    {
        const ThreadCells& cells = m_cloth.crossed(warp);
        const int count = m_cloth.cellsAlong(warp);
        double best = std::numeric_limits<double>::max();
        std::optional<int> bestCell;
        int bestOther = 0;
        // The system the thread weaves with, found once for the whole stretch.
        const int middle = wrapped(start + (low + high) / 2, count);
        std::array<double, TextileData::kMaxSystems> change{};
        for (int system = 0; system < cells.systems() && cells.systems() > 1; ++system)
            change[static_cast<std::size_t>(system)] = m_cloth.change(warp, thread, middle, system);
        for (int at = low; at <= high; ++at) {
            const int cell = wrapped(start + at, count);
            for (int system = 0; system < cells.systems(); ++system) {
                const int other = cells.threadAt(cell, system);
                const int end = warp ? thread : other;
                const int pick = warp ? other : thread;
                if (!m_allowed.contains(end / m_perPixelX, pick / m_perPixelY) || m_taken.contains(keyOf(end, pick)))
                    continue;
                double cost = -1000.0 * change[static_cast<std::size_t>(system)];
                cost += 0.2 * distance(m_cloth.color(warp, thread), m_cloth.color(!warp, other));
                cost += ideal >= 0 ? 6.0 * std::abs(at - ideal) : 0.0;
                cost += crowding(end, pick);
                if (cost >= best || !crossingAllowed(warp, face, thread, other))
                    continue;
                best = cost;
                bestCell = at;
                bestOther = other;
            }
        }
        if (!bestCell)
            return std::nullopt;
        const int end = warp ? thread : bestOther;
        const int pick = warp ? bestOther : thread;
        const bool up = !m_cloth.isUp(end, pick);
        m_cloth.flip(end, pick);
        m_taken.insert(keyOf(end, pick));
        m_points.push_back({end, pick, up});
        return bestCell;
    }

    /// Whether the crossing thread keeps to its limit if it comes to lie on this side.
    bool crossingAllowed(bool warp, bool face, int thread, int other)
    {
        const int limit = limitOf(!warp, face);
        if (limit == 0)
            return true;
        const int end = warp ? thread : other;
        const int pick = warp ? other : thread;
        m_cloth.flip(end, pick);
        const int cell = m_cloth.crossed(!warp).cellOf(thread);
        // A thread that is alone in its layer covers several cells.
        const int length = m_cloth.floatAround(!warp, other, cell, face, limit + 1);
        m_cloth.flipBack(end, pick);
        return length <= limit;
    }

    /// Neighbouring crossings that look as the new one will.
    [[nodiscard]] double crowding(int end, int pick) const
    {
        const bool now = m_cloth.isUp(end, pick);
        const int ends = m_cloth.threads(true);
        const int picks = m_cloth.threads(false);
        double cost = 0.0;
        for (int dy = -2; dy <= 2; ++dy) {
            for (int dx = -2; dx <= 2; ++dx) {
                if ((dx == 0 && dy == 0) || m_cloth.isUp(wrapped(end + dx, ends), wrapped(pick + dy, picks)) == now)
                    continue;
                const int steps = std::abs(dx) + std::abs(dy);
                cost += steps == 1 ? 60.0 : steps == 2 ? 14.0 : 5.0;
            }
        }
        return cost;
    }

    Cloth& m_cloth;
    const Allowed& m_allowed;
    int m_perPixelX;
    int m_perPixelY;
    FloatLimits m_limits;
    std::vector<BindingPoint>& m_points;
    std::unordered_set<std::uint64_t> m_taken;
};

Result<PlanFloats> analyse(const LiftPlan& plan, const TextileData& data, const FloatLimits& limits, const OperationContext& context)
{
    return data.isLayered() ? analyseLayeredFloats(plan, data, limits, context) : analyseFloats(plan, limits, context);
}

} // namespace

Result<LiftPlan> withBindings(const LiftPlan& plan, const std::vector<BindingPoint>& points, const OperationContext& context)
{
    std::unordered_map<std::uint64_t, std::vector<BindingPoint>> byRow;
    for (const BindingPoint& point : points) {
        if (point.end >= 0 && point.pick >= 0 && point.end < plan.ends() && point.pick < plan.picks())
            byRow[static_cast<std::uint64_t>(point.pick / kSide)].push_back(point);
    }
    return LiftPlan::build(plan.ends(), plan.picks(), [&](int row, std::vector<LiftPlan::Block>& blocks) {
        for (std::size_t column = 0; column < blocks.size(); ++column)
            blocks[column] = plan.block(static_cast<int>(column), row);
        const auto found = byRow.find(static_cast<std::uint64_t>(row));
        if (found == byRow.end())
            return;
        for (const BindingPoint& point : found->second) {
            std::uint64_t& word = blocks[static_cast<std::size_t>(point.end / kSide)][static_cast<std::size_t>(point.pick % kSide)];
            const std::uint64_t bit = std::uint64_t{1} << (point.end % kSide);
            word = point.warpUp ? word | bit : word & ~bit;
        }
    }, context);
}

Result<Repair> repairFloats(const DocumentState& state, const TextileData& data, const LiftPlan& plan, const RepairOptions& options,
                            const OperationContext& context)
{
    Repair result;
    const Result<Allowed> allowed = Allowed::create(state, options, context);
    if (!allowed)
        return allowed.error();
    // The lists of huge designs have millions of floats, so each is looked up quickly.
    const auto placeOf = [](const Float& item) {
        return keyOf(item.end, item.pick) << 2 | std::uint64_t{item.warp} << 1 | std::uint64_t{item.face};
    };
    std::unordered_set<std::uint64_t> chosen;
    for (const Float& item : options.only.value_or(std::vector<Float>{}))
        chosen.insert(placeOf(item));
    const auto wanted = [&](const Float& item) { return !options.only || chosen.contains(placeOf(item)); };
    const auto tooMany = [] {
        return Error{ErrorCode::LimitExceeded,
                     "More than 200000 binding points would be needed. Choose a weave with shorter floats for these colours."};
    };
    if (!options.only) {
        // A point shortens at most one float of each direction.
        const Result<PlanFloats> found = analyse(plan, data, options.limits, context);
        if (!found)
            return found.error();
        if (std::max(found.value().warpCount, found.value().weftCount) > kMaxRepairPoints)
            return tooMany();
    }
    // Points for one direction can make room, or take it, in the other: a second
    // round tries again where the first one found no place.
    LiftPlan current = plan;
    constexpr int kRounds = 2;
    for (int round = 0; round < kRounds; ++round) {
        const std::size_t before = result.points.size();
        for (const bool warp : {true, false}) {
            const Result<std::vector<Float>> floats = allLongFloats(current, data, options.limits, warp, context, wanted);
            if (!floats)
                return floats.error();
            Cloth cloth(current, data);
            std::vector<BindingPoint> points;
            Repairer repairer(cloth, allowed.value(), data, options.limits, points);
            const ThreadCells& cells = cloth.crossed(warp);
            const int whole = cloth.threads(!warp);
            std::size_t done = 0;
            for (const Float& item : floats.value()) {
                if (++done % 256 == 0) {
                    if (context.isCancelled())
                        return cancelledError();
                    context.report((round + (warp ? 0.0 : 0.5) + 0.5 * static_cast<double>(done) / static_cast<double>(floats.value().size())) / kRounds);
                }
                const bool isLoose = item.length == whole;
                repairer.repair(warp, item.face, warp ? item.end : item.pick, cells.cellOf(warp ? item.pick : item.end), item.length, isLoose);
                if (result.points.size() + points.size() > kMaxRepairPoints)
                    return tooMany();
            }
            if (points.empty())
                continue;
            Result<LiftPlan> next = withBindings(current, points, context);
            if (!next)
                return next.error();
            current = std::move(next).value();
            result.points.insert(result.points.end(), points.begin(), points.end());
        }
        if (result.points.size() == before)
            break;
    }
    Result<PlanFloats> remaining = analyse(current, data, options.limits, context);
    if (!remaining)
        return remaining.error();
    result.remaining = std::move(remaining).value();
    return result;
}

void addBindings(TextileData& data, const std::vector<BindingPoint>& points, Size plan)
{
    if (!(data.bindingsSize == plan))
        data.bindings.clear(); // they belonged to another cloth
    data.bindingsSize = plan;
    std::unordered_map<std::uint64_t, std::size_t> places;
    for (std::size_t i = 0; i < data.bindings.size(); ++i)
        places[keyOf(data.bindings[i].end, data.bindings[i].pick)] = i;
    for (const BindingPoint& point : points) {
        const auto [place, isNew] = places.try_emplace(keyOf(point.end, point.pick), data.bindings.size());
        if (isNew)
            data.bindings.push_back(point);
        else
            data.bindings[place->second] = point;
    }
}

} // namespace loom
