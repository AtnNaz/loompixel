#include "textile/CompoundWeave.h"

#include "textile/WeaveTools.h"

#include <algorithm>
#include <cstdint>
#include <numeric>
#include <utility>

namespace loom {
namespace {

/// Rounds of the order after which every weave of a system begins anew.
std::int64_t rounds(std::int64_t sofar, int repeat, int perRound)
{
    if (perRound == 0)
        return sofar;
    return std::lcm(sofar, std::int64_t{repeat / std::gcd(repeat, perRound)});
}

Error tooLong()
{
    return {ErrorCode::LimitExceeded, "Together the base weaves repeat only after more than 4096 threads."};
}

bool isValidOrder(const SystemOrder& order, int systems)
{
    return !order.empty() && std::all_of(order.begin(), order.end(), [&](int s) { return s >= 0 && s < systems; });
}

} // namespace

int threadsOfSystem(const SystemOrder& order, int system)
{
    return static_cast<int>(std::count(order.begin(), order.end(), system));
}

int numberInSystem(const SystemOrder& order, int thread)
{
    const int round = thread / static_cast<int>(order.size());
    const auto place = order.begin() + thread % static_cast<int>(order.size());
    return round * threadsOfSystem(order, *place) + static_cast<int>(std::count(order.begin(), place, *place));
}

Result<Size> composedSize(const CompoundWeave& compound, const SystemOrder& warpOrder, const SystemOrder& weftOrder, const FindWeave& find)
{
    if (compound.warps < 1 || compound.wefts < 1
        || compound.crossings.size() != static_cast<std::size_t>(compound.warps) * static_cast<std::size_t>(compound.wefts)
        || !isValidOrder(warpOrder, compound.warps) || !isValidOrder(weftOrder, compound.wefts))
        return Error{ErrorCode::InvalidArgument, "The compound weave does not suit the thread systems."};

    std::int64_t warpRounds = 1;
    std::int64_t weftRounds = 1;
    for (int warp = 0; warp < compound.warps; ++warp) {
        for (int weft = 0; weft < compound.wefts; ++weft) {
            const Crossing& crossing = compound.at(warp, weft);
            const int ends = threadsOfSystem(warpOrder, warp);
            const int picks = threadsOfSystem(weftOrder, weft);
            if (crossing.kind != Crossing::Kind::Weave || ends == 0 || picks == 0)
                continue;
            const Weave* weave = find(crossing.weave);
            if (!weave)
                return Error{ErrorCode::InvalidArgument, "A base weave of the compound weave is missing."};
            warpRounds = rounds(warpRounds, weave->ends(), ends);
            weftRounds = rounds(weftRounds, weave->picks(), picks);
            if (warpRounds > Weave::kMaxThreads || weftRounds > Weave::kMaxThreads)
                return tooLong();
        }
    }
    const std::int64_t ends = warpRounds * static_cast<std::int64_t>(warpOrder.size());
    const std::int64_t picks = weftRounds * static_cast<std::int64_t>(weftOrder.size());
    // The product as well: a draft of 4096 x 4096 threads takes 16 MB.
    if (ends > Weave::kMaxThreads || picks > Weave::kMaxThreads)
        return tooLong();
    return Size{static_cast<int>(ends), static_cast<int>(picks)};
}

Result<Weave> composeWeave(const CompoundWeave& compound, const SystemOrder& warpOrder, const SystemOrder& weftOrder,
                           const FindWeave& find)
{
    const Result<Size> size = composedSize(compound, warpOrder, weftOrder, find);
    if (!size)
        return size.error();
    const int ends = size.value().width;
    const int picks = size.value().height;
    std::vector<const Weave*> base;
    for (const Crossing& crossing : compound.crossings) // null where a system has no thread
        base.push_back(crossing.kind == Crossing::Kind::Weave ? find(crossing.weave) : nullptr);

    struct Thread {
        int system = 0;
        int number = 0;
    };
    const auto threads = [](const SystemOrder& order, std::int64_t count) {
        std::vector<Thread> list;
        std::vector<int> seen(static_cast<std::size_t>(*std::max_element(order.begin(), order.end())) + 1, 0);
        for (std::int64_t i = 0; i < count; ++i) {
            const int system = order[static_cast<std::size_t>(i) % order.size()];
            list.push_back({system, seen[static_cast<std::size_t>(system)]++});
        }
        return list;
    };
    const std::vector<Thread> warp = threads(warpOrder, ends);
    const std::vector<Thread> weft = threads(weftOrder, picks);
    return makeWeave(ends, picks, [&](int end, int pick) {
        const Thread& e = warp[static_cast<std::size_t>(end)];
        const Thread& p = weft[static_cast<std::size_t>(pick)];
        const Crossing& crossing = compound.at(e.system, p.system);
        if (crossing.kind != Crossing::Kind::Weave)
            return crossing.kind == Crossing::Kind::WarpAbove;
        const Weave& weave = *base[static_cast<std::size_t>(e.system) * static_cast<std::size_t>(compound.wefts)
                                   + static_cast<std::size_t>(p.system)];
        return weave.isWarpUp(e.number - crossing.shiftEnds, p.number - crossing.shiftPicks) != crossing.inverted;
    });
}

Result<std::vector<Weave>> decomposeWeave(const Weave& draft, const SystemOrder& warpOrder, const SystemOrder& weftOrder)
{
    if (warpOrder.empty() || weftOrder.empty())
        return Error{ErrorCode::InvalidArgument, "The compound weave does not suit the thread systems."};
    const int warpRound = static_cast<int>(warpOrder.size());
    const int weftRound = static_cast<int>(weftOrder.size());
    // A draft that does not end with the order goes on until both do.
    const std::int64_t ends = std::lcm(std::int64_t{draft.ends()}, std::int64_t{warpRound});
    const std::int64_t picks = std::lcm(std::int64_t{draft.picks()}, std::int64_t{weftRound});
    if (ends > Weave::kMaxThreads || picks > Weave::kMaxThreads)
        return tooLong();
    const int warps = *std::max_element(warpOrder.begin(), warpOrder.end()) + 1;
    const int wefts = *std::max_element(weftOrder.begin(), weftOrder.end()) + 1;
    const auto members = [](const SystemOrder& order, int system, std::int64_t count) {
        std::vector<int> list;
        for (std::int64_t i = 0; i < count; ++i) {
            if (order[static_cast<std::size_t>(i) % order.size()] == system)
                list.push_back(static_cast<int>(i));
        }
        return list;
    };
    std::vector<Weave> parts;
    for (int warp = 0; warp < warps; ++warp) {
        const std::vector<int> endList = members(warpOrder, warp, ends);
        for (int weft = 0; weft < wefts; ++weft) {
            const std::vector<int> pickList = members(weftOrder, weft, picks);
            if (endList.empty() || pickList.empty()) {
                parts.push_back(makeWeave(1, 1, [](int, int) { return false; }));
                continue;
            }
            parts.push_back(makeWeave(static_cast<int>(endList.size()), static_cast<int>(pickList.size()), [&](int end, int pick) {
                                return draft.isWarpUp(endList[static_cast<std::size_t>(end)], pickList[static_cast<std::size_t>(pick)]);
                            }).reduced());
        }
    }
    return parts;
}

CompoundWeave doubleCloth(const DoubleCloth& cloth, int warps, int wefts)
{
    CompoundWeave result;
    result.warps = warps;
    result.wefts = wefts;
    result.crossings.assign(static_cast<std::size_t>(warps) * static_cast<std::size_t>(wefts), Crossing{});
    for (int warp = 0; warp < warps; ++warp) {
        for (int weft = 0; weft < wefts; ++weft) {
            const bool idleWeft = weft != cloth.faceWeft && weft != cloth.backWeft;
            const bool idleWarp = warp != cloth.faceWarp && warp != cloth.backWarp;
            result.at(warp, weft).kind = idleWeft && !idleWarp ? Crossing::Kind::WarpAbove : Crossing::Kind::WarpBelow;
        }
    }
    const auto weave = [&](int warp, int weft, const std::string& id, int ends, int picks, bool inverted) {
        result.at(warp, weft) = {Crossing::Kind::Weave, id, ends, picks, inverted};
    };
    weave(cloth.faceWarp, cloth.faceWeft, cloth.faceWeave, 0, 0, false);
    result.at(cloth.faceWarp, cloth.backWeft).kind = Crossing::Kind::WarpAbove;
    result.at(cloth.backWarp, cloth.faceWeft).kind = Crossing::Kind::WarpBelow;
    weave(cloth.backWarp, cloth.backWeft, cloth.backWeave, 0, 0, false);
    if (!cloth.backEndsUp.empty())
        weave(cloth.backWarp, cloth.faceWeft, cloth.backEndsUp, cloth.stitchShiftEnds, cloth.stitchShiftPicks, false);
    if (!cloth.faceEndsDown.empty())
        weave(cloth.faceWarp, cloth.backWeft, cloth.faceEndsDown, cloth.stitchShiftEnds, cloth.stitchShiftPicks, true);
    return result;
}

} // namespace loom
