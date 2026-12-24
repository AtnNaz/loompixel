#include "textile/CrossSection.h"

#include <algorithm>
#include <cstddef>

namespace loom {
namespace {

constexpr double kClearance = 1.0; ///< between the centres of threads that cross
constexpr double kLayer = 3.0;     ///< between the middle of two layers
constexpr int kSampledRounds = 64;

int wrapped(int value, int count)
{
    const int rest = value % count;
    return rest < 0 ? rest + count : rest;
}

} // namespace

CrossSection crossSection(const LiftPlan& plan, const TextileData& data, bool alongWeft, int first, int count, int along)
{
    CrossSection section;
    section.alongWeft = alongWeft;
    if (plan.isEmpty() || count < 1)
        return section;
    const SystemOrder& cutOrder = alongWeft ? data.warpOrder : data.weftOrder;
    const SystemOrder& runOrder = alongWeft ? data.weftOrder : data.warpOrder;
    const int cutThreads = alongWeft ? plan.ends() : plan.picks();
    const int runThreads = alongWeft ? plan.picks() : plan.ends();
    const auto cutSystems = static_cast<std::size_t>(alongWeft ? data.warpSystems() : data.weftSystems());
    const auto runSystems = static_cast<std::size_t>(alongWeft ? data.weftSystems() : data.warpSystems());
    count = std::min(count, cutThreads);
    first = wrapped(first, cutThreads);
    const int round = static_cast<int>(runOrder.size());
    const int firstRun = wrapped(along, runThreads) / round * round;
    // Whether the thread that is cut lies above the one that runs along.
    const auto cutAbove = [&](int cut, int run) {
        const int c = wrapped(cut, cutThreads);
        const int r = wrapped(run, runThreads);
        return alongWeft ? plan.isWarpUp(c, r) : !plan.isWarpUp(r, c);
    };
    const auto systemOf = [](const SystemOrder& order, int thread) {
        return static_cast<std::size_t>(order[static_cast<std::size_t>(thread) % order.size()]);
    };

    // How often each pair of systems lies on which side around the cut.
    std::vector<double> above(cutSystems * runSystems, 0.0);
    std::vector<double> total(cutSystems * runSystems, 0.0);
    const int rounds = std::min(kSampledRounds, runThreads / round);
    for (int cut = first; cut < first + count; ++cut) {
        const std::size_t c = systemOf(cutOrder, wrapped(cut, cutThreads));
        for (int run = firstRun; run < firstRun + rounds * round; ++run) {
            const std::size_t r = systemOf(runOrder, wrapped(run, runThreads));
            above[c * runSystems + r] += cutAbove(cut, run) ? 1.0 : 0.0;
            total[c * runSystems + r] += 1.0;
        }
    }
    const auto share = [&](std::size_t c, std::size_t r) {
        const std::size_t i = c * runSystems + r;
        return total[i] > 0.0 ? above[i] / total[i] : 0.5;
    };
    // Two systems weave with each other if one of them changes sides with no other
    // system more often. The rest are layers that at most are bound to each other.
    const auto change = [&](std::size_t c, std::size_t r) { return std::min(share(c, r), 1.0 - share(c, r)); };
    std::vector<bool> weaveTogether(cutSystems * runSystems, false);
    for (std::size_t c = 0; c < cutSystems; ++c) {
        for (std::size_t r = 0; r < runSystems; ++r) {
            double mostOfCut = 0.0;
            double mostOfRun = 0.0;
            for (std::size_t other = 0; other < runSystems; ++other)
                mostOfCut = std::max(mostOfCut, change(c, other));
            for (std::size_t other = 0; other < cutSystems; ++other)
                mostOfRun = std::max(mostOfRun, change(other, r));
            weaveTogether[c * runSystems + r] = change(c, r) >= std::min(mostOfCut, mostOfRun) - 1e-9;
        }
    }
    // The height of a system: how much of the others it lies above.
    std::vector<double> cutLevel(cutSystems, 0.0);
    std::vector<double> runLevel(runSystems, 0.0);
    for (std::size_t c = 0; c < cutSystems; ++c) {
        for (std::size_t r = 0; r < runSystems; ++r) {
            cutLevel[c] += share(c, r) - 0.5;
            runLevel[r] += 0.5 - share(c, r);
        }
    }
    for (double& level : cutLevel)
        level *= kLayer;
    for (double& level : runLevel)
        level *= kLayer;

    const std::vector<Rgba8> cutColors = alongWeft ? warpThreadColors(data, plan.ends()) : weftThreadColors(data, plan.picks());
    const std::vector<Rgba8> runColors = alongWeft ? weftThreadColors(data, plan.picks()) : warpThreadColors(data, plan.ends());
    for (int i = 0; i < round; ++i) {
        const int thread = wrapped(firstRun + i, runThreads);
        section.runs.push_back({thread, static_cast<int>(systemOf(runOrder, thread)), runColors[static_cast<std::size_t>(thread)], {}});
    }
    for (int i = 0; i < count; ++i) {
        const int thread = wrapped(first + i, cutThreads);
        const std::size_t c = systemOf(cutOrder, thread);
        double y = cutLevel[c];
        // At a binding between two layers the thread that is cut leaves its layer.
        for (const CrossSection::Run& run : section.runs) {
            const auto r = static_cast<std::size_t>(run.system);
            const bool isAbove = cutAbove(thread, run.thread);
            if (weaveTogether[c * runSystems + r])
                continue;
            if (isAbove && share(c, r) < 0.5)
                y = std::max(y, runLevel[r] + kClearance);
            else if (!isAbove && share(c, r) > 0.5)
                y = std::min(y, runLevel[r] - kClearance);
        }
        section.cuts.push_back({thread, static_cast<int>(c), cutColors[static_cast<std::size_t>(thread)], {i + 0.5, y}});
        for (CrossSection::Run& run : section.runs) {
            const double own = runLevel[static_cast<std::size_t>(run.system)];
            run.heights.push_back(cutAbove(thread, run.thread) ? std::min(own, y - kClearance) : std::max(own, y + kClearance));
        }
    }
    section.lowest = section.highest = section.cuts.front().center.y;
    for (const CrossSection::Cut& cut : section.cuts) {
        section.lowest = std::min(section.lowest, cut.center.y);
        section.highest = std::max(section.highest, cut.center.y);
    }
    for (const CrossSection::Run& run : section.runs) {
        for (const double height : run.heights) {
            section.lowest = std::min(section.lowest, height);
            section.highest = std::max(section.highest, height);
        }
    }
    return section;
}

} // namespace loom
