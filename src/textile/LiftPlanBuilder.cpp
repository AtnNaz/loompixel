#include "textile/LiftPlanBuilder.h"

#include "color_operations/ColorTable.h"
#include "core/Parallel.h"
#include "rendering/Compositor.h"
#include "textile/FloatRepair.h"

#include <algorithm>
#include <cstddef>
#include <mutex>
#include <numeric>
#include <utility>

namespace loom {
namespace {

constexpr int kSide = LiftPlan::kBlockSide;
constexpr int kBandRows = 64;

/// A weave prepared for reading 64 ends at once.
class PackedWeave {
public:
    explicit PackedWeave(const Weave& weave)
        : m_ends(weave.ends()), m_picks(weave.picks()),
          m_stride(static_cast<std::size_t>((m_ends + kSide) / kSide + 1)),
          m_bits(m_stride * static_cast<std::size_t>(m_picks))
    {
        for (int pick = 0; pick < m_picks; ++pick) {
            std::uint64_t* row = m_bits.data() + static_cast<std::size_t>(pick) * m_stride;
            for (int end = 0; end < m_ends + kSide; ++end) {
                if (weave.isWarpUp(end, pick))
                    row[end / kSide] |= std::uint64_t{1} << (end % kSide);
            }
        }
    }
    [[nodiscard]] int ends() const { return m_ends; }
    [[nodiscard]] int picks() const { return m_picks; }
    /// Bit n is end `end` + n. The position must lie within one repeat.
    [[nodiscard]] std::uint64_t chunk(int end, int pick) const
    {
        const std::uint64_t* row = m_bits.data() + static_cast<std::size_t>(pick) * m_stride + end / kSide;
        const int shift = end % kSide;
        return shift == 0 ? row[0] : row[0] >> shift | row[1] << (kSide - shift);
    }

private:
    int m_ends;
    int m_picks;
    std::size_t m_stride; ///< one repeat and 64 ends more, so that chunk() need not wrap
    std::vector<std::uint64_t> m_bits;
};

/// Neighbouring pixels of one row with the same weave.
struct Run {
    int start = 0;
    std::uint16_t slot = 0; ///< 0: ground, otherwise the assignment's number plus 1
};

/// The part all jobs share.
class Weaver {
public:
    Weaver(const DocumentState& state, const TextileData& data, const OperationContext& context) : m_state(state), m_data(data)
    {
        const Weave ground = data.draftOf(data.groundWeave).value_or(Weave::plain());
        m_weaves.emplace_back(ground);
        m_weaveOf.push_back(0);
        m_use.assigned.resize(data.assignments.size());
        for (std::size_t i = 0; i < data.assignments.size() && !context.isCancelled(); ++i) {
            // Many colours may share one large compound weave.
            const std::string& id = data.assignments[i].weave;
            const auto same = std::find_if(data.assignments.begin(), data.assignments.begin() + static_cast<std::ptrdiff_t>(i),
                                           [&](const WeaveAssignment& item) { return item.weave == id; });
            const auto before = static_cast<std::size_t>(same - data.assignments.begin());
            if (before < i) {
                m_weaveOf.push_back(m_weaveOf[before + 1]);
            } else {
                m_weaveOf.push_back(m_weaves.size());
                m_weaves.emplace_back(data.draftOf(id).value_or(ground));
            }
            m_slots[data.assignments[i].color] = static_cast<std::uint16_t>(i + 1);
        }
    }

    [[nodiscard]] int ends() const { return m_state.size.width * m_data.threadsPerPixelX(); }
    [[nodiscard]] int picks() const { return m_state.size.height * m_data.threadsPerPixelY(); }
    [[nodiscard]] const WeaveUse& use() const { return m_use; }

    /// The runs of rows y0 to y1 of the design; `rowEnds` receives the end of
    /// each row in `runs`. Counts the pixels of rows from `countFrom` on.
    void readRows(int y0, int y1, int countFrom, std::vector<Run>& runs, std::vector<std::size_t>& rowEnds)
    {
        const int width = m_state.size.width;
        thread_local std::vector<Rgba8> pixels;
        pixels.resize(static_cast<std::size_t>(width) * static_cast<std::size_t>(y1 - y0));
        compositeStraight(m_state, Rect{0, y0, width, y1 - y0}, pixels.data(), width);

        WeaveUse local;
        local.assigned.resize(m_data.assignments.size());
        const Rgba8* pixel = pixels.data();
        for (int y = y0; y < y1; ++y) {
            const std::size_t rowStart = runs.size();
            for (int x = 0; x < width;) {
                const Rgba8 color = pixel[x];
                int end = x + 1;
                while (end < width && pixel[end] == color)
                    ++end;
                const std::uint64_t count = y < countFrom ? 0 : static_cast<std::uint64_t>(end - x);
                std::uint16_t slot = 0;
                if (color.a == 0) {
                    local.transparent += count;
                } else if (const std::uint16_t* found = m_slots.find(color)) {
                    slot = *found;
                    local.assigned[static_cast<std::size_t>(slot) - 1] += count;
                } else {
                    if (count > 0 && !local.firstUnassigned)
                        local.firstUnassigned = Point{x, y};
                    local.unassigned += count;
                }
                if (runs.size() == rowStart || runs.back().slot != slot)
                    runs.push_back({x, slot});
                x = end;
            }
            rowEnds.push_back(runs.size());
            pixel += width;
        }

        const std::lock_guard lock(m_mutex);
        m_use.transparent += local.transparent;
        m_use.unassigned += local.unassigned;
        for (std::size_t i = 0; i < local.assigned.size(); ++i)
            m_use.assigned[i] += local.assigned[i];
        if (local.firstUnassigned
            && (!m_use.firstUnassigned || local.firstUnassigned->y < m_use.firstUnassigned->y))
            m_use.firstUnassigned = local.firstUnassigned;
    }

    /// Writes one pick of one run. `origin` is the thread where the weave begins.
    void weave(std::vector<LiftPlan::Block>& blocks, int pick, int firstEnd, int lastEnd, std::uint16_t slot,
               Point origin) const
    {
        const PackedWeave& weave = m_weaves[m_weaveOf[slot]];
        const int row = (pick - origin.y) % weave.picks();
        for (int end = firstEnd; end < lastEnd;) {
            const int bit = end % kSide;
            const int count = std::min(kSide - bit, lastEnd - end);
            std::uint64_t marks = weave.chunk((end - origin.x) % weave.ends(), row);
            if (count < kSide)
                marks &= (std::uint64_t{1} << count) - 1;
            blocks[static_cast<std::size_t>(end / kSide)][static_cast<std::size_t>(pick % kSide)] |= marks << bit;
            end += count;
        }
    }

    [[nodiscard]] const DocumentState& state() const { return m_state; }
    [[nodiscard]] const TextileData& data() const { return m_data; }

private:
    const DocumentState& m_state;
    const TextileData& m_data;
    std::vector<PackedWeave> m_weaves;
    std::vector<std::size_t> m_weaveOf; ///< number of the weave, by slot
    ColorTable<std::uint16_t> m_slots;
    std::mutex m_mutex;
    WeaveUse m_use;
};

/// Connected areas of one weave slot, found by joining the runs of neighbouring
/// rows. Pixels that touch only at a corner are not connected.
class Areas {
public:
    [[nodiscard]] Status find(Weaver& weaver, const OperationContext& context)
    {
        const int height = weaver.state().size.height;
        const int bands = (height + kBandRows - 1) / kBandRows;
        struct Band {
            std::vector<Run> runs;
            std::vector<std::size_t> rowEnds;
        };
        m_rowStart.reserve(static_cast<std::size_t>(height) + 1);
        m_rowStart.push_back(0);
        constexpr int kBatch = 32;
        std::vector<Band> batch(kBatch);
        for (int first = 0; first < bands; first += kBatch) {
            const int count = std::min(kBatch, bands - first);
            parallelFor(static_cast<std::size_t>(count), [&](std::size_t job) {
                Band& band = batch[job];
                band.runs.clear();
                band.rowEnds.clear();
                const int y0 = (first + static_cast<int>(job)) * kBandRows;
                if (!context.isCancelled())
                    weaver.readRows(y0, std::min(height, y0 + kBandRows), y0, band.runs, band.rowEnds);
            });
            if (context.isCancelled())
                return cancelledError();
            for (int job = 0; job < count; ++job) {
                const Band& band = batch[static_cast<std::size_t>(job)];
                const std::size_t before = m_runs.size();
                if (before + band.runs.size() > kMaxAreaRuns)
                    return Error{ErrorCode::LimitExceeded,
                                 "The design has too many separate areas to begin the weave anew in each of them. Let the "
                                 "weave run on over the cloth, or reduce the colours first."};
                m_runs.insert(m_runs.end(), band.runs.begin(), band.runs.end());
                for (const std::size_t end : band.rowEnds)
                    m_rowStart.push_back(before + end);
            }
            context.report(0.5 * (first + count) / bands);
        }
        join(weaver.state().size.width);
        return okStatus();
    }

    [[nodiscard]] std::size_t rowBegin(int y) const { return m_rowStart[static_cast<std::size_t>(y)]; }
    [[nodiscard]] std::size_t rowEnd(int y) const { return m_rowStart[static_cast<std::size_t>(y) + 1]; }
    [[nodiscard]] const Run& run(std::size_t index) const { return m_runs[index]; }
    /// Top-left corner of the rectangle around the run's area, in pixels.
    [[nodiscard]] Point origin(std::size_t index) const { return m_origin[m_parent[index]]; }

private:
    std::uint32_t root(std::uint32_t index)
    {
        while (m_parent[index] != index) {
            m_parent[index] = m_parent[m_parent[index]];
            index = m_parent[index];
        }
        return index;
    }

    void join(int width)
    {
        m_parent.resize(m_runs.size());
        std::iota(m_parent.begin(), m_parent.end(), std::uint32_t{0});
        const int height = static_cast<int>(m_rowStart.size()) - 1;
        const auto endOf = [&](std::size_t index, std::size_t rowLast) {
            return index + 1 < rowLast ? m_runs[index + 1].start : width;
        };
        for (int y = 1; y < height; ++y) {
            std::size_t above = rowBegin(y - 1);
            std::size_t below = rowBegin(y);
            const std::size_t aboveLast = rowEnd(y - 1);
            const std::size_t belowLast = rowEnd(y);
            while (above < aboveLast && below < belowLast) {
                if (m_runs[above].slot == m_runs[below].slot) {
                    // The smaller number wins: roots then lie in the area's top row.
                    const std::uint32_t a = root(static_cast<std::uint32_t>(above));
                    const std::uint32_t b = root(static_cast<std::uint32_t>(below));
                    m_parent[std::max(a, b)] = std::min(a, b);
                }
                const int aboveEnd = endOf(above, aboveLast);
                const int belowEnd = endOf(below, belowLast);
                if (aboveEnd <= belowEnd)
                    ++above;
                if (belowEnd <= aboveEnd)
                    ++below;
            }
        }
        m_origin.resize(m_runs.size());
        for (int y = 0; y < height; ++y) {
            for (std::size_t index = rowBegin(y); index < rowEnd(y); ++index) {
                const std::uint32_t area = root(static_cast<std::uint32_t>(index));
                m_parent[index] = area;
                if (area == index)
                    m_origin[area] = {m_runs[index].start, y};
                else
                    m_origin[area].x = std::min(m_origin[area].x, m_runs[index].start);
            }
        }
    }

    std::vector<Run> m_runs;
    std::vector<std::size_t> m_rowStart;
    std::vector<std::uint32_t> m_parent;
    std::vector<Point> m_origin; ///< only valid for the first run of an area
};

} // namespace

Result<WovenPlan> buildLiftPlan(const DocumentState& state, const TextileData& data, const OperationContext& context)
{
    if (const Status valid = checkTextileData(data); !valid)
        return valid.error();
    Weaver weaver(state, data, context);
    if (context.isCancelled())
        return cancelledError();
    if (weaver.ends() > LiftPlan::kMaxThreads || weaver.picks() > LiftPlan::kMaxThreads)
        return Error{ErrorCode::LimitExceeded, "The cloth would have more than 32768 ends or picks in one repeat."};

    const int width = state.size.width;
    const int endFactor = data.threadsPerPixelX();
    const int pickFactor = data.threadsPerPixelY();
    const bool byArea = data.origin == WeaveOrigin::Area;
    Areas areas;
    if (byArea) {
        if (const Status found = areas.find(weaver, context); !found)
            return found.error();
    }
    const auto fill = [&](int blockRow, std::vector<LiftPlan::Block>& blocks) {
        const int firstPick = blockRow * kSide;
        const int lastPick = std::min(weaver.picks(), firstPick + kSide);
        const int y0 = firstPick / pickFactor;
        const int y1 = (lastPick - 1) / pickFactor + 1;
        for (int y = y0; byArea && y < y1; ++y) {
            const int from = std::max(firstPick, y * pickFactor);
            const int to = std::min(lastPick, (y + 1) * pickFactor);
            for (std::size_t i = areas.rowBegin(y); i < areas.rowEnd(y); ++i) {
                const int stop = i + 1 < areas.rowEnd(y) ? areas.run(i + 1).start : width;
                const Point corner = areas.origin(i);
                for (int pick = from; pick < to; ++pick)
                    weaver.weave(blocks, pick, areas.run(i).start * endFactor, stop * endFactor, areas.run(i).slot,
                                 {corner.x * endFactor, corner.y * pickFactor});
            }
        }
        if (byArea)
            return;
        thread_local std::vector<Run> runs;
        thread_local std::vector<std::size_t> rowEnds;
        runs.clear();
        rowEnds.clear();
        // With several picks per pixel, two jobs may need the same row. Only the
        // one with the row's first pick counts its pixels.
        weaver.readRows(y0, y1, (firstPick + pickFactor - 1) / pickFactor, runs, rowEnds);
        std::size_t i = 0;
        for (int y = y0; y < y1; ++y) {
            const int from = std::max(firstPick, y * pickFactor);
            const int to = std::min(lastPick, (y + 1) * pickFactor);
            const std::size_t rowEnd = rowEnds[static_cast<std::size_t>(y - y0)];
            for (; i < rowEnd; ++i) {
                const int stop = i + 1 < rowEnd ? runs[i + 1].start : width;
                for (int pick = from; pick < to; ++pick)
                    weaver.weave(blocks, pick, runs[i].start * endFactor, stop * endFactor, runs[i].slot, {});
            }
        }
    };
    OperationContext second = context;
    if (byArea && context.progress)
        second.progress = [&](double fraction) { context.report(0.5 + fraction / 2.0); };
    Result<LiftPlan> plan = LiftPlan::build(weaver.ends(), weaver.picks(), fill, second);
    if (!plan)
        return plan.error();
    if (!data.bindings.empty() && data.bindingsSize == Size{weaver.ends(), weaver.picks()}) {
        plan = withBindings(plan.value(), data.bindings, context);
        if (!plan)
            return plan.error();
    }
    return WovenPlan{std::move(plan).value(), weaver.use()};
}

} // namespace loom
