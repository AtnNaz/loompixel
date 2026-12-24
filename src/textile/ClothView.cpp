#include "textile/ClothView.h"

#include "core/Parallel.h"

#include <algorithm>
#include <bit>
#include <cstdint>
#include <cstdlib>
#include <optional>
#include <tuple>
#include <utility>

namespace loom {
namespace {

constexpr int kSide = LiftPlan::kBlockSide;
constexpr int kOverviewCells = 16; ///< along each side of one pixel of the overview
constexpr int kShadingFrom = 4;    ///< pixels per cell from which threads look round

Rgba8 darker(Rgba8 c)
{
    const auto scaled = [](std::uint8_t value) { return static_cast<std::uint8_t>(value * 7 / 10); };
    return {scaled(c.r), scaled(c.g), scaled(c.b), c.a};
}

struct ColorSum {
    std::array<std::uint64_t, 4> sum{};
    std::uint64_t weight = 0;
    void add(Rgba8 c, std::uint64_t w)
    {
        sum[0] += c.r * w;
        sum[1] += c.g * w;
        sum[2] += c.b * w;
        sum[3] += c.a * w;
        weight += w;
    }
    [[nodiscard]] Rgba8 mean() const
    {
        if (weight == 0)
            return kTransparent;
        const auto part = [this](std::size_t i) { return static_cast<std::uint8_t>((sum[i] + weight / 2) / weight); };
        return {part(0), part(1), part(2), part(3)};
    }
};

/// The plan with ends and picks exchanged.
Result<LiftPlan> turned(const LiftPlan& plan, const OperationContext& context)
{
    return LiftPlan::build(plan.picks(), plan.ends(), [&](int row, std::vector<LiftPlan::Block>& blocks) {
        for (std::size_t column = 0; column < blocks.size(); ++column)
            blocks[column] = transposed(plan.block(row, static_cast<int>(column)));
    }, context);
}

/// Where the ends of `plan` lie on one side of all picks of a cell: ends x cells.
Result<LiftPlan> sidePlan(const LiftPlan& plan, const ThreadCells& cells, bool above, const OperationContext& context)
{
    const int rows = cells.cellsOf(plan.picks());
    return LiftPlan::build(plan.ends(), rows, [&](int blockRow, std::vector<LiftPlan::Block>& blocks) {
        const int first = blockRow * kSide;
        for (int cell = first; cell < std::min(rows, first + kSide); ++cell) {
            for (std::size_t column = 0; column < blocks.size(); ++column) {
                std::uint64_t marks = ~std::uint64_t{0};
                for (int system = 0; system < cells.systems(); ++system) {
                    const std::uint64_t word = plan.word(static_cast<int>(column), cells.threadAt(cell, system));
                    marks &= above ? word : ~word;
                }
                blocks[column][static_cast<std::size_t>(cell - first)] = marks;
            }
        }
    }, context);
}

/// Ends whose marks are the same at all picks of every system.
std::vector<int> neverBound(const LiftPlan& plan, const SystemOrder& order, int systems)
{
    std::vector<int> list;
    for (int column = 0; column < plan.blockColumns(); ++column) {
        std::uint64_t loose = ~std::uint64_t{0};
        for (int system = 0; system < systems && loose != 0; ++system) {
            std::uint64_t all = ~std::uint64_t{0};
            std::uint64_t any = 0;
            for (int pick = 0; pick < plan.picks(); ++pick) {
                if (order[static_cast<std::size_t>(pick) % order.size()] != system)
                    continue;
                const std::uint64_t word = plan.word(column, pick);
                all &= word;
                any |= word;
            }
            loose &= all | ~any;
        }
        const int count = std::min(kSide, plan.ends() - column * kSide);
        for (int bit = 0; bit < count; ++bit) {
            if ((loose >> bit & 1U) != 0)
                list.push_back(column * kSide + bit);
        }
    }
    return list;
}

} // namespace

ThreadCells::ThreadCells(const SystemOrder& order, int systems)
    : m_round(std::max(1, static_cast<int>(order.size()))), m_systems(std::max(1, systems))
{
    std::vector<std::vector<int>> members(static_cast<std::size_t>(m_systems));
    for (std::size_t i = 0; i < order.size(); ++i)
        members[static_cast<std::size_t>(order[i])].push_back(static_cast<int>(i));
    m_cells = 1;
    for (std::size_t system = 0; system < members.size(); ++system) {
        if (static_cast<int>(members[system].size()) > m_cells) {
            m_cells = static_cast<int>(members[system].size());
            m_finest = static_cast<int>(system);
        }
    }
    m_offsets.assign(static_cast<std::size_t>(m_cells) * members.size(), 0);
    m_first.assign(static_cast<std::size_t>(m_round), 0);
    for (std::size_t system = 0; system < members.size(); ++system) {
        const int count = static_cast<int>(members[system].size());
        for (int cell = m_cells - 1; cell >= 0 && count > 0; --cell) {
            const int thread = members[system][static_cast<std::size_t>(cell * count / m_cells)];
            m_offsets[static_cast<std::size_t>(cell) * members.size() + system] = thread;
            m_first[static_cast<std::size_t>(thread)] = cell;
        }
    }
}

ClothView::ClothView(const LiftPlan& plan, const TextileData& data, std::shared_ptr<const ClothOverviews> overviews)
    : m_plan(plan), m_warpCells(data.warpOrder, data.warpSystems()), m_weftCells(data.weftOrder, data.weftSystems()),
      m_warp(warpThreadColors(data, plan.ends())), m_weft(weftThreadColors(data, plan.picks())),
      m_overviews(std::move(overviews))
{
}

VisibleThreads ClothView::visible(ClothSide side, Point cell) const
{
    if (side == ClothSide::Back)
        cell.x = cells().width - 1 - cell.x;
    const int warps = m_warpCells.systems();
    const int wefts = m_weftCells.systems();
    // Bit w of row e: end e lies nearer to the eye than pick w.
    std::array<std::uint32_t, TextileData::kMaxSystems> over{};
    std::array<int, TextileData::kMaxSystems> ends{};
    std::array<int, TextileData::kMaxSystems> picks{};
    for (int w = 0; w < wefts; ++w)
        picks[static_cast<std::size_t>(w)] = m_weftCells.threadAt(cell.y, w);
    const std::uint32_t allWefts = (std::uint32_t{1} << wefts) - 1;
    VisibleThreads result;
    for (int e = 0; e < warps; ++e) {
        const auto i = static_cast<std::size_t>(e);
        ends[i] = m_warpCells.threadAt(cell.x, e);
        for (int w = 0; w < wefts; ++w) {
            if (m_plan.isWarpUp(ends[i], picks[static_cast<std::size_t>(w)]) == (side == ClothSide::Face))
                over[i] |= std::uint32_t{1} << w;
        }
        if (over[i] == allWefts)
            result.list[static_cast<std::size_t>(result.count++)] = {true, ends[i]};
    }
    if (result.count > 0)
        return result;
    // Per pick: how many ends it covers.
    std::array<int, TextileData::kMaxSystems> covered{};
    int best = 0;
    for (int w = 0; w < wefts; ++w) {
        int& count = covered[static_cast<std::size_t>(w)];
        for (int e = 0; e < warps; ++e)
            count += (over[static_cast<std::size_t>(e)] >> w & 1U) == 0 ? 1 : 0;
        best = std::max(best, count * wefts); // compared as parts of all threads crossed
    }
    int bestEnd = 0;
    for (int e = 0; e < warps; ++e)
        bestEnd = std::max(bestEnd, std::popcount(over[static_cast<std::size_t>(e)]) * warps);
    for (int w = 0; w < wefts && best >= bestEnd; ++w) {
        if (covered[static_cast<std::size_t>(w)] * wefts == best)
            result.list[static_cast<std::size_t>(result.count++)] = {false, picks[static_cast<std::size_t>(w)]};
    }
    for (int e = 0; e < warps && bestEnd > best; ++e) {
        if (std::popcount(over[static_cast<std::size_t>(e)]) * warps == bestEnd)
            result.list[static_cast<std::size_t>(result.count++)] = {true, ends[static_cast<std::size_t>(e)]};
    }
    return result;
}

Rect ClothView::threadsAt(ClothSide side, Point cell) const
{
    if (side == ClothSide::Back)
        cell.x = cells().width - 1 - cell.x;
    const auto range = [](const ThreadCells& axis, int at) {
        int low = axis.threadAt(at, 0);
        int high = low;
        for (int system = 1; system < axis.systems(); ++system) {
            low = std::min(low, axis.threadAt(at, system));
            high = std::max(high, axis.threadAt(at, system));
        }
        return std::pair{low, high - low + 1};
    };
    const auto [end, ends] = range(m_warpCells, cell.x);
    const auto [pick, picks] = range(m_weftCells, cell.y);
    return {end, pick, ends, picks};
}

Rgba8 ClothView::average(ClothSide side, const Rect& area) const
{
    // 840 can be divided by every possible number of threads side by side.
    ColorSum sum;
    for (int y = area.top(); y < area.bottom(); ++y) {
        for (int x = area.left(); x < area.right(); ++x) {
            const VisibleThreads seen = visible(side, {x, y});
            for (int i = 0; i < seen.count; ++i)
                sum.add(colorOf(seen.list[static_cast<std::size_t>(i)]), 840U / static_cast<unsigned>(seen.count));
        }
    }
    return sum.mean();
}

Rect ClothView::cellsOf(ClothSide side, const Rect& threads) const
{
    const int left = m_warpCells.cellOf(threads.left());
    const int right = m_warpCells.cellOf(threads.right() - 1);
    const int top = m_weftCells.cellOf(threads.top());
    const int bottom = m_weftCells.cellOf(threads.bottom() - 1);
    const int x = side == ClothSide::Back ? cells().width - 1 - std::max(left, right) : std::min(left, right);
    return {x, std::min(top, bottom), std::abs(right - left) + 1, std::abs(bottom - top) + 1};
}

Result<std::shared_ptr<const ClothOverviews>> ClothView::overviews(const OperationContext& context) const
{
    const auto result = std::make_shared<ClothOverviews>();
    const Size all = cells();
    for (const ClothSide side : {ClothSide::Face, ClothSide::Back}) {
        ClothOverviews::Picture& overview = result->sides[static_cast<std::size_t>(side)];
        overview.size = {(all.width + kOverviewCells - 1) / kOverviewCells, (all.height + kOverviewCells - 1) / kOverviewCells};
        overview.pixels.resize(static_cast<std::size_t>(overview.size.area()));
        parallelFor(static_cast<std::size_t>(overview.size.height), [&](std::size_t row) {
            if (context.isCancelled())
                return;
            const int y = static_cast<int>(row) * kOverviewCells;
            for (int x = 0; x < overview.size.width; ++x) {
                const Rect area = Rect{x * kOverviewCells, y, kOverviewCells, kOverviewCells}.intersected(Rect::fromSize(all));
                overview.pixels[row * static_cast<std::size_t>(overview.size.width) + static_cast<std::size_t>(x)]
                    = average(side, area);
            }
        });
        if (context.isCancelled())
            return cancelledError();
        context.report(side == ClothSide::Face ? 0.5 : 1.0);
    }
    return std::shared_ptr<const ClothOverviews>(result);
}

void ClothView::render(ClothSide side, PlanScale scale, const Rect& area, Rgba8* dst, std::ptrdiff_t stride) const
{
    if (area.isEmpty())
        return;
    const Size all = cells();
    const Rect visibleArea = area.intersected(Rect::fromSize(scale.imageSize(all.width, all.height)));
    static const ClothOverviews::Picture kNone;
    const ClothOverviews::Picture& overview = m_overviews ? m_overviews->sides[static_cast<std::size_t>(side)] : kNone;
    parallelFor(static_cast<std::size_t>(area.height), [&](std::size_t job) {
        Rgba8* row = dst + static_cast<std::ptrdiff_t>(job) * stride;
        std::fill(row, row + area.width, kTransparent);
        const int y = area.y + static_cast<int>(job);
        if (visibleArea.isEmpty() || y < visibleArea.top() || y >= visibleArea.bottom())
            return;
        row += visibleArea.x - area.x;
        if (scale.threadsPerPixel >= kOverviewCells && !overview.pixels.empty()) {
            const int step = scale.threadsPerPixel / kOverviewCells;
            for (int x = visibleArea.left(); x < visibleArea.right(); ++x) {
                ColorSum sum;
                const Rect part = Rect{x * step, y * step, step, step}.intersected(Rect::fromSize(overview.size));
                for (int oy = part.top(); oy < part.bottom(); ++oy) {
                    for (int ox = part.left(); ox < part.right(); ++ox)
                        sum.add(overview.pixels[static_cast<std::size_t>(oy) * static_cast<std::size_t>(overview.size.width)
                                                + static_cast<std::size_t>(ox)],
                                1);
                }
                *row++ = sum.mean();
            }
            return;
        }
        if (scale.threadsPerPixel > 1) {
            const int step = scale.threadsPerPixel;
            for (int x = visibleArea.left(); x < visibleArea.right(); ++x)
                *row++ = average(side, Rect{x * step, y * step, step, step}.intersected(Rect::fromSize(all)));
            return;
        }
        const int pixels = scale.pixelsPerThread;
        const int offsetY = y % pixels;
        for (int x = visibleArea.left(); x < visibleArea.right();) {
            const int cellX = x / pixels;
            const VisibleThreads seen = visible(side, {cellX, y / pixels});
            for (; x < visibleArea.right() && x / pixels == cellX; ++x) {
                // Threads side by side: ends share the width, picks the height.
                const int offsetX = x % pixels;
                const bool warp = seen.list[0].warp;
                const int along = warp ? offsetX : offsetY;
                const int part = along * seen.count / pixels;
                const int first = (part * pixels + seen.count - 1) / seen.count;
                const int last = ((part + 1) * pixels + seen.count - 1) / seen.count - 1;
                const Rgba8 color = colorOf(seen.list[static_cast<std::size_t>(part)]);
                const bool edge = pixels / seen.count >= kShadingFrom && (along == first || along == last);
                *row++ = edge ? darker(color) : color;
            }
        }
    });
}

Result<std::vector<Float>> allLongFloats(const LiftPlan& plan, const TextileData& data, const FloatLimits& limits, bool warp,
                                         const OperationContext& context, const std::function<bool(const Float&)>& wanted)
{
    std::vector<Float> list;
    const auto add = [&](const Float& item) {
        if (!wanted || wanted(item))
            list.push_back(item);
    };
    std::optional<LiftPlan> across;
    if (!warp) {
        Result<LiftPlan> built = turned(plan, context);
        if (!built)
            return built.error();
        across = std::move(built).value();
    }
    const LiftPlan& threads = warp ? plan : *across;
    const ThreadCells cells = warp ? ThreadCells(data.weftOrder, data.weftSystems()) : ThreadCells(data.warpOrder, data.warpSystems());
    for (const int thread : neverBound(threads, warp ? data.weftOrder : data.warpOrder, cells.systems()))
        add({warp, threads.isWarpUp(thread, 0) == warp, warp ? thread : 0, warp ? 0 : thread, threads.picks()});
    for (const bool face : {true, false}) {
        const int limit = warp ? (face ? limits.warpFace : limits.warpBack) : (face ? limits.weftFace : limits.weftBack);
        if (limit == 0)
            continue;
        const Result<LiftPlan> side = sidePlan(threads, cells, face == warp, context);
        if (!side)
            return side.error();
        const auto floatOf = [&](const FloatRuns::Run& run) {
            const int start = cells.threadAt(run.start, cells.finest());
            return Float{warp, face, warp ? run.thread : start, warp ? start : run.thread, run.length};
        };
        // Sorted out while they are found: huge designs have hundreds of millions.
        const Result<FloatRuns> runs = longRuns(side.value(), limit, context, true,
                                                wanted ? [&](const FloatRuns::Run& run) { return wanted(floatOf(run)); }
                                                       : std::function<bool(const FloatRuns::Run&)>());
        if (!runs)
            return runs.error();
        for (const FloatRuns::Run& run : runs.value().worst)
            list.push_back(floatOf(run));
    }
    return list;
}

Result<PlanFloats> analyseLayeredFloats(const LiftPlan& plan, const TextileData& data, const FloatLimits& limits,
                                        const OperationContext& context)
{
    PlanFloats result;
    if (plan.isEmpty())
        return result;
    Result<LiftPlan> across = turned(plan, context);
    if (!across)
        return across.error();
    const ThreadCells warpCells(data.warpOrder, data.warpSystems());
    const ThreadCells weftCells(data.weftOrder, data.weftSystems());
    // The same for ends over picks and, on the turned plan, for picks over ends.
    // There a mark still means "warp up", so the sides change places.
    for (const bool warp : {true, false}) {
        const LiftPlan& threads = warp ? plan : across.value();
        const ThreadCells& cells = warp ? weftCells : warpCells;
        std::vector<Float>& list = warp ? result.warp : result.weft;
        std::uint64_t& count = warp ? result.warpCount : result.weftCount;
        const std::vector<int> loose
            = neverBound(threads, warp ? data.weftOrder : data.warpOrder, warp ? data.weftSystems() : data.warpSystems());
        (warp ? result.summary.looseEnds : result.summary.loosePicks) = static_cast<int>(loose.size());
        for (const int thread : loose) {
            if (list.size() < PlanFloats::kMaxListed)
                list.push_back({warp, threads.isWarpUp(thread, 0) == warp, warp ? thread : 0, warp ? 0 : thread, threads.picks()});
            ++count;
        }
        for (const bool face : {true, false}) {
            Result<LiftPlan> side = sidePlan(threads, cells, face == warp, context);
            if (!side)
                return side.error();
            const int limit = warp ? (face ? limits.warpFace : limits.warpBack) : (face ? limits.weftFace : limits.weftBack);
            Result<FloatRuns> runs = longRuns(side.value(), limit, context);
            if (!runs)
                return runs.error();
            int& longest = warp ? (face ? result.summary.warpFace : result.summary.warpBack)
                                : (face ? result.summary.weftFace : result.summary.weftBack);
            longest = runs.value().longest;
            count += runs.value().count;
            for (const FloatRuns::Run& run : runs.value().worst) {
                const int start = cells.threadAt(run.start, cells.finest());
                list.push_back({warp, face, warp ? run.thread : start, warp ? start : run.thread, run.length});
            }
        }
        std::sort(list.begin(), list.end(), [](const Float& a, const Float& b) {
            return std::tuple(-a.length, a.pick, a.end, a.face) < std::tuple(-b.length, b.pick, b.end, b.face);
        });
        if (list.size() > PlanFloats::kMaxListed)
            list.resize(PlanFloats::kMaxListed);
    }
    result.warpRound = {weftCells.round(), weftCells.cells()};
    result.weftRound = {warpCells.round(), warpCells.cells()};
    std::uint64_t marks = 0;
    for (int row = 0; row < plan.blockRows(); ++row) {
        for (int column = 0; column < plan.blockColumns(); ++column) {
            for (const std::uint64_t word : plan.block(column, row))
                marks += static_cast<std::uint64_t>(std::popcount(word));
        }
    }
    result.summary.warpShare = static_cast<double>(marks) / (static_cast<double>(plan.ends()) * plan.picks());
    return result;
}

} // namespace loom
