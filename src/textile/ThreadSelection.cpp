#include "textile/ThreadSelection.h"

#include "textile/ClothView.h"
#include "textile/LiftPlan.h"

#include "color_operations/ColorTable.h"
#include "core/Parallel.h"
#include "rendering/Compositor.h"

#include <cstdint>
#include <numeric>
#include <array>
#include <algorithm>
#include <cstddef>
#include <mutex>
#include <utility>

namespace loom {
namespace {

constexpr int kBandRows = 64;
constexpr std::size_t kMaxListed = 100;

/// One yarn of one system, and how many pixels ask for it in every line.
struct Need {
    bool warp = false;
    int system = 0;
    Rgba8 yarn;
    std::vector<std::uint32_t> pixels; ///< per line
    std::vector<int> first;            ///< per line: the first pixel; -1: none
};

struct Needs {
    std::vector<Need> list;
    int width = 0;
    int height = 0;
    [[nodiscard]] int lines(bool warp) const { return warp ? width : height; }
};

Result<Needs> countNeeds(const DocumentState& state, const TextileData& data, const std::vector<YarnRule>& rules,
                         const OperationContext& context)
{
    Needs needs;
    needs.width = state.size.width;
    needs.height = state.size.height;
    // A design colour can stand for a warp and a weft at the same time.
    ColorTable<std::vector<std::size_t>> table;
    for (const YarnRule& rule : rules) {
        if (rule.system < 0 || rule.system >= (rule.warp ? data.warpSystems() : data.weftSystems()) || rule.design.a == 0)
            continue;
        // One colour can have one yarn in a system; a second rule would count it twice.
        const std::vector<std::size_t>* known = table.find(rule.design);
        if (known && std::any_of(known->begin(), known->end(), [&](std::size_t need) {
                return needs.list[need].warp == rule.warp && needs.list[need].system == rule.system;
            }))
            continue;
        const auto same = std::find_if(needs.list.begin(), needs.list.end(), [&](const Need& item) {
            return item.warp == rule.warp && item.system == rule.system && item.yarn == rule.yarn;
        });
        if (same == needs.list.end()) {
            table[rule.design].push_back(needs.list.size());
            const auto lines = static_cast<std::size_t>(needs.lines(rule.warp));
            needs.list.push_back({rule.warp, rule.system, rule.yarn, std::vector<std::uint32_t>(lines, 0), std::vector<int>(lines, -1)});
        } else {
            table[rule.design].push_back(static_cast<std::size_t>(same - needs.list.begin()));
        }
    }
    if (needs.list.empty())
        return needs;
    std::mutex mutex;
    const int width = needs.width;
    const int bands = (needs.height + kBandRows - 1) / kBandRows;
    parallelFor(static_cast<std::size_t>(bands), [&](std::size_t band) {
        if (context.isCancelled())
            return;
        const int y0 = static_cast<int>(band) * kBandRows;
        const int y1 = std::min(needs.height, y0 + kBandRows);
        std::vector<Rgba8> pixels(static_cast<std::size_t>(width) * static_cast<std::size_t>(y1 - y0));
        compositeStraight(state, Rect{0, y0, width, y1 - y0}, pixels.data(), width);
        struct Run {
            std::size_t need;
            int x;
            int length;
            int y;
        };
        std::vector<Run> runs;
        for (int y = y0; y < y1; ++y) {
            const Rgba8* row = pixels.data() + static_cast<std::ptrdiff_t>(y - y0) * width;
            for (int x = 0; x < width;) {
                const Rgba8 color = row[x];
                int end = x + 1;
                while (end < width && row[end] == color)
                    ++end;
                if (color.a != 0) {
                    if (const std::vector<std::size_t>* found = table.find(color)) {
                        for (const std::size_t need : *found)
                            runs.push_back({need, x, end - x, y});
                    }
                }
                x = end;
            }
        }
        const std::lock_guard lock(mutex);
        for (const Run& run : runs) {
            Need& need = needs.list[run.need];
            if (!need.warp) {
                need.pixels[static_cast<std::size_t>(run.y)] += static_cast<std::uint32_t>(run.length);
                int& first = need.first[static_cast<std::size_t>(run.y)];
                first = first < 0 ? run.x : std::min(first, run.x);
                continue;
            }
            for (int x = run.x; x < run.x + run.length; ++x) {
                ++need.pixels[static_cast<std::size_t>(x)];
                int& first = need.first[static_cast<std::size_t>(x)];
                first = first < 0 ? run.y : std::min(first, run.y);
            }
        }
    });
    if (context.isCancelled())
        return cancelledError();
    return needs;
}

int threadsPerLine(const TextileData& data, bool warp, int system)
{
    return (warp ? data.endsPerPixel : data.picksPerPixel) * threadsOfSystem(warp ? data.warpOrder : data.weftOrder, system);
}

/// Joins neighbouring lines that lack the same yarn.
class MissingList {
public:
    void add(const MissingYarn& item)
    {
        ++count;
        for (auto entry = list.rbegin(); entry != list.rend(); ++entry) {
            if (entry->warp == item.warp && entry->system == item.system && entry->yarn == item.yarn
                && entry->line + entry->lines == item.line) {
                ++entry->lines;
                return;
            }
        }
        if (list.size() < kMaxListed)
            list.push_back(item);
    }
    std::vector<MissingYarn> list;
    std::uint64_t count = 0;
};

} // namespace

std::vector<ThreadGroup> threadGroups(const std::vector<Rgba8>& threads)
{
    // The shortest period that divides the length, by the failure function.
    const std::size_t count = threads.size();
    std::vector<std::size_t> border(count + 1, 0);
    for (std::size_t i = 1, k = 0; i < count; ++i) {
        while (k > 0 && !(threads[i] == threads[k]))
            k = border[k];
        if (threads[i] == threads[k])
            ++k;
        border[i + 1] = k;
    }
    std::size_t period = count == 0 ? 0 : count - border[count];
    if (period == 0 || count % period != 0)
        period = count;
    std::vector<ThreadGroup> groups;
    for (std::size_t i = 0; i < period; ++i) {
        if (!groups.empty() && groups.back().color == threads[i])
            ++groups.back().count;
        else
            groups.push_back({threads[i], 1});
    }
    return groups;
}

Result<ThreadSelection> selectThreads(const DocumentState& state, const TextileData& data, const std::vector<YarnRule>& rules,
                                      const OperationContext& context)
{
    Result<Needs> counted = countNeeds(state, data, rules, context);
    if (!counted)
        return counted.error();
    const Needs& needs = counted.value();
    ThreadSelection result;
    MissingList missing;
    for (const bool warp : {true, false}) {
        for (int system = 0; system < (warp ? data.warpSystems() : data.weftSystems()); ++system) {
            std::vector<const Need*> own; // in the order of the rules
            for (const Need& need : needs.list) {
                if (need.warp == warp && need.system == system)
                    own.push_back(&need);
            }
            if (own.empty())
                continue;
            const auto threads = static_cast<std::size_t>(threadsPerLine(data, warp, system));
            const int lines = needs.lines(warp);
            std::vector<Rgba8> colors;
            colors.reserve(threads * static_cast<std::size_t>(lines));
            std::vector<const Need*> wanted;
            int leading = 0; // lines before the first one that needs a yarn
            for (int line = 0; line < lines; ++line) {
                const auto at = static_cast<std::size_t>(line);
                wanted.clear();
                for (const Need* need : own) {
                    if (need->pixels[at] > 0)
                        wanted.push_back(need);
                }
                if (wanted.empty()) {
                    if (colors.empty())
                        ++leading;
                    else
                        colors.insert(colors.end(), threads, colors.back());
                    continue;
                }
                std::stable_sort(wanted.begin(), wanted.end(),
                                 [at](const Need* a, const Need* b) { return a->pixels[at] > b->pixels[at]; });
                for (std::size_t i = threads; i < wanted.size(); ++i)
                    missing.add({warp, system, line, 1, wanted[i]->yarn, wanted[i]->first[at]});
                if (wanted.size() > threads)
                    wanted.resize(threads);
                // One after another, in the order of the rules, so that the same
                // yarns come in the same places from line to line.
                std::sort(wanted.begin(), wanted.end());
                for (std::size_t i = 0; i < threads; ++i)
                    colors.push_back(wanted[i % wanted.size()]->yarn);
            }
            if (colors.empty())
                continue; // nothing in the design has a rule for this system
            const Rgba8 first = colors.front();
            colors.insert(colors.begin(), static_cast<std::size_t>(leading) * threads, first);
            result.systems.push_back({warp, system, threadGroups(colors)});
        }
    }
    result.missing = std::move(missing.list);
    result.missingCount = missing.count;
    return result;
}

Result<std::vector<MissingYarn>> findMissingYarns(const DocumentState& state, const TextileData& data, const OperationContext& context)
{
    if (data.yarnRules.empty())
        return std::vector<MissingYarn>{};
    Result<Needs> counted = countNeeds(state, data, data.yarnRules, context);
    if (!counted)
        return counted.error();
    MissingList missing;
    for (const Need& need : counted.value().list) {
        const int perLine = threadsPerLine(data, need.warp, need.system);
        const int lines = counted.value().lines(need.warp);
        const std::vector<Rgba8> colors
            = threadColors((need.warp ? data.warpSystem(need.system) : data.weftSystem(need.system)).colors, perLine * lines);
        for (int line = 0; line < lines; ++line) {
            const auto at = static_cast<std::size_t>(line);
            if (need.pixels[at] == 0)
                continue;
            const auto begin = colors.begin() + static_cast<std::ptrdiff_t>(line) * perLine;
            if (std::find(begin, begin + perLine, need.yarn) == begin + perLine)
                missing.add({need.warp, need.system, line, 1, need.yarn, need.first[at]});
        }
    }
    return std::move(missing.list);
}

void setThreadColor(TextileData& data, bool warp, int system, int firstLine, int lastLine, Rgba8 color, Size design)
{
    const int lines = warp ? design.width : design.height;
    if (system < 0 || system >= (warp ? data.warpSystems() : data.weftSystems()))
        return;
    firstLine = std::max(0, firstLine);
    lastLine = std::min(lines - 1, lastLine);
    if (firstLine > lastLine)
        return;
    const int perLine = threadsPerLine(data, warp, system);
    std::vector<ThreadGroup>& target = system == 0 ? (warp ? data.warp : data.weft)
                                                   : (warp ? data.extraWarps : data.extraWefts)[static_cast<std::size_t>(system) - 1].colors;
    std::vector<Rgba8> colors = threadColors(target, perLine * lines);
    std::fill(colors.begin() + static_cast<std::ptrdiff_t>(firstLine) * perLine,
              colors.begin() + static_cast<std::ptrdiff_t>(lastLine + 1) * perLine, color);
    target = threadGroups(colors);
}

std::optional<FaceSystem> systemOnFace(const TextileData& data, const std::string& weave)
{
    const std::optional<Weave> draft = data.draftOf(weave);
    if (!draft)
        return std::nullopt;
    // Whole rounds of both orders, and enough of a base weave to see all of it.
    const std::int64_t ends = std::lcm(std::int64_t{draft->ends()}, static_cast<std::int64_t>(data.warpOrder.size()));
    const std::int64_t picks = std::lcm(std::int64_t{draft->picks()}, static_cast<std::int64_t>(data.weftOrder.size()));
    if (ends > Weave::kMaxThreads || picks > Weave::kMaxThreads)
        return std::nullopt;
    const Result<LiftPlan> plan
        = LiftPlan::build(static_cast<int>(ends), static_cast<int>(picks), [&](int row, std::vector<LiftPlan::Block>& blocks) {
              for (std::size_t column = 0; column < blocks.size(); ++column) {
                  for (int pick = 0; pick < LiftPlan::kBlockSide; ++pick) {
                      std::uint64_t marks = 0;
                      for (int end = 0; end < LiftPlan::kBlockSide; ++end) {
                          const int x = static_cast<int>(column) * LiftPlan::kBlockSide + end;
                          const int y = row * LiftPlan::kBlockSide + pick;
                          if (x < ends && y < picks && draft->isWarpUp(x, y))
                              marks |= std::uint64_t{1} << end;
                      }
                      blocks[column][static_cast<std::size_t>(pick)] = marks;
                  }
              }
          });
    if (!plan)
        return std::nullopt;
    const ClothView view(plan.value(), data);
    std::array<std::array<double, TextileData::kMaxSystems>, 2> shares{}; // wefts, warps
    for (int y = 0; y < view.cells().height; ++y) {
        for (int x = 0; x < view.cells().width; ++x) {
            const VisibleThreads seen = view.visible(ClothSide::Face, {x, y});
            for (int i = 0; i < seen.count; ++i) {
                const VisibleThreads::Thread thread = seen.list[static_cast<std::size_t>(i)];
                const SystemOrder& order = thread.warp ? data.warpOrder : data.weftOrder;
                const auto system = static_cast<std::size_t>(order[static_cast<std::size_t>(thread.number) % order.size()]);
                shares[thread.warp ? 1 : 0][system] += 1.0 / seen.count;
            }
        }
    }
    FaceSystem best;
    double most = -1.0;
    for (const bool warp : {false, true}) {
        for (std::size_t system = 0; system < shares[0].size(); ++system) {
            if (const double share = shares[warp ? 1 : 0][system]; share > most + 1e-9) {
                most = share;
                best = {warp, static_cast<int>(system)};
            }
        }
    }
    return best;
}

} // namespace loom
