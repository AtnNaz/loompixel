#include "textile/TextileData.h"

#include "textile/WeaveTools.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdlib>
#include <utility>

namespace loom {
namespace {

Error invalid(const char* message) { return {ErrorCode::InvalidArgument, message}; }

bool within(double value, double minimum, double maximum)
{
    return std::isfinite(value) && value >= minimum && value <= maximum;
}

bool validSequence(const std::vector<ThreadGroup>& sequence)
{
    if (sequence.empty() || sequence.size() > TextileData::kMaxThreadGroups)
        return false;
    long long total = 0;
    for (const ThreadGroup& group : sequence) {
        if (group.count < 1 || group.count > kMaxCanvasDimension)
            return false;
        total += group.count;
    }
    return total <= kMaxCanvasDimension;
}

} // namespace

ThreadSystem TextileData::warpSystem(int index) const
{
    return index == 0 ? ThreadSystem{warpName, warp} : extraWarps[static_cast<std::size_t>(index) - 1];
}

ThreadSystem TextileData::weftSystem(int index) const
{
    return index == 0 ? ThreadSystem{weftName, weft} : extraWefts[static_cast<std::size_t>(index) - 1];
}

const CompoundWeave* TextileData::findCompound(const std::string& id) const
{
    const auto found
        = std::find_if(compounds.begin(), compounds.end(), [&](const CompoundWeave& item) { return item.id == id; });
    return found == compounds.end() ? nullptr : &*found;
}

std::optional<Weave> TextileData::draftOf(const std::string& id) const
{
    if (const CompoundWeave* compound = findCompound(id)) {
        Result<Weave> draft
            = composeWeave(*compound, warpOrder, weftOrder, [this](const std::string& base) { return findWeave(base); });
        return draft ? std::optional<Weave>(std::move(draft).value()) : std::nullopt;
    }
    const Weave* weave = findWeave(id);
    return weave ? std::optional<Weave>(*weave) : std::nullopt;
}

const Weave* TextileData::findWeave(const std::string& id) const
{
    const auto own = std::find_if(weaves.begin(), weaves.end(), [&](const DesignWeave& item) { return item.id == id; });
    if (own != weaves.end())
        return &own->weave;
    const WeavePreset* preset = findWeavePreset(id);
    return preset ? &preset->weave : nullptr;
}

std::string TextileData::weaveName(const std::string& id) const
{
    const auto own = std::find_if(weaves.begin(), weaves.end(), [&](const DesignWeave& item) { return item.id == id; });
    if (own != weaves.end())
        return own->name;
    if (const CompoundWeave* compound = findCompound(id))
        return compound->name;
    const WeavePreset* preset = findWeavePreset(id);
    return preset ? preset->label : id;
}

const WeaveAssignment* TextileData::findAssignment(Rgba8 color) const
{
    const auto found = std::find_if(assignments.begin(), assignments.end(),
                                    [&](const WeaveAssignment& item) { return item.color == color; });
    return found == assignments.end() ? nullptr : &*found;
}

void TextileData::assign(Rgba8 color, const std::string& weave)
{
    const auto found = std::find_if(assignments.begin(), assignments.end(),
                                    [&](const WeaveAssignment& item) { return item.color == color; });
    if (weave.empty()) {
        if (found != assignments.end())
            assignments.erase(found);
    } else if (found != assignments.end()) {
        found->weave = weave;
    } else {
        assignments.push_back({color, weave});
    }
}

TextileData defaultTextileData(const DocumentState& state)
{
    TextileData data;
    const auto density = [](double pixelsPerInch, double otherwise) {
        const double value = std::round(pixelsPerInch / 2.54 * 100.0) / 100.0;
        return within(value, 0.01, TextileData::kMaxDensity) ? value : otherwise;
    };
    data.endsPerCm = density(state.properties.pixelsPerInchX, data.endsPerCm);
    data.picksPerCm = density(state.properties.pixelsPerInchY, data.picksPerCm);
    return data;
}

Status checkMachineProfile(const MachineProfile& profile)
{
    if (profile.name.size() > TextileData::kMaxNameLength)
        return invalid("The name of the machine profile is too long.");
    for (const int value : {profile.hooks, profile.repeatsAcross, profile.maxWarpFloat, profile.maxWeftFloat,
                            profile.maxWarpFloatBack, profile.maxWeftFloatBack,
                            profile.maxWarpColors, profile.maxWeftColors}) {
        if (value < 0 || value > TextileData::kMaxHooks)
            return invalid("A number in the machine profile is out of range.");
    }
    for (const double value : {profile.minEndsPerCm, profile.maxEndsPerCm, profile.minPicksPerCm, profile.maxPicksPerCm}) {
        if (!within(value, 0.0, TextileData::kMaxDensity))
            return invalid("A density in the machine profile is out of range.");
    }
    if (!within(profile.workingWidthCm, 0.0, 10000.0))
        return invalid("The working width in the machine profile is out of range.");
    if ((profile.maxEndsPerCm > 0.0 && profile.minEndsPerCm > profile.maxEndsPerCm)
        || (profile.maxPicksPerCm > 0.0 && profile.minPicksPerCm > profile.maxPicksPerCm))
        return invalid("The lowest density of the machine profile is above the highest one.");
    return okStatus();
}

namespace {

Status checkSystems(const std::string& firstName, const std::vector<ThreadSystem>& extra, const SystemOrder& order)
{
    if (firstName.size() > TextileData::kMaxNameLength || extra.size() >= static_cast<std::size_t>(TextileData::kMaxSystems))
        return invalid("There are too many thread systems, or one has too long a name.");
    for (const ThreadSystem& system : extra) {
        if (system.name.size() > TextileData::kMaxNameLength)
            return invalid("There are too many thread systems, or one has too long a name.");
        if (!validSequence(system.colors))
            return invalid("A thread colour sequence is empty or too long.");
    }
    if (order.empty() || order.size() > TextileData::kMaxOrder)
        return invalid("The order of the thread systems is empty or too long.");
    for (int system = 0; system <= static_cast<int>(extra.size()); ++system) {
        if (threadsOfSystem(order, system) == 0)
            return invalid("The order of the thread systems leaves one of them out.");
    }
    if (std::any_of(order.begin(), order.end(), [&](int s) { return s < 0 || s > static_cast<int>(extra.size()); }))
        return invalid("The order of the thread systems names one that does not exist.");
    return okStatus();
}

Status checkCompounds(const TextileData& data)
{
    if (data.compounds.size() > TextileData::kMaxCompounds)
        return invalid("There are too many weaves.");
    for (std::size_t i = 0; i < data.compounds.size(); ++i) {
        const CompoundWeave& item = data.compounds[i];
        if (item.id.empty() || item.id.size() > TextileData::kMaxNameLength || item.name.empty()
            || item.name.size() > TextileData::kMaxNameLength || data.findWeave(item.id))
            return invalid("A weave has no valid name.");
        for (std::size_t other = 0; other < i; ++other) {
            if (data.compounds[other].id == item.id)
                return invalid("Two weaves have the same identifier.");
        }
        if (item.warps != data.warpSystems() || item.wefts != data.weftSystems()
            || item.crossings.size() != static_cast<std::size_t>(item.warps) * static_cast<std::size_t>(item.wefts))
            return invalid("The compound weave does not suit the thread systems.");
        for (const Crossing& crossing : item.crossings) {
            if (crossing.weave.size() > TextileData::kMaxNameLength || std::abs(crossing.shiftEnds) > TextileData::kMaxShift
                || std::abs(crossing.shiftPicks) > TextileData::kMaxShift
                || (crossing.kind == Crossing::Kind::Weave && crossing.weave.empty()))
                return invalid("The compound weave does not suit the thread systems.");
        }
    }
    // Their drafts are made anew for every plan.
    std::int64_t crossings = 0;
    for (const CompoundWeave& item : data.compounds) {
        if (const Result<Size> size = composedSize(item, data.warpOrder, data.weftOrder, [&](const std::string& base) { return data.findWeave(base); }))
            crossings += size.value().area();
        if (crossings > TextileData::kMaxCompoundCrossings)
            return Error{ErrorCode::LimitExceeded, "The compound weaves are too large together. Use base weaves whose repeats suit each other."};
    }
    return okStatus();
}

std::vector<Rgba8> systemColors(const TextileData& data, bool warp, int threads)
{
    const SystemOrder& order = warp ? data.warpOrder : data.weftOrder;
    const int systems = warp ? data.warpSystems() : data.weftSystems();
    if (threads <= 0 || order.empty())
        return {};
    std::vector<std::vector<Rgba8>> own;
    const int round = (threads + static_cast<int>(order.size()) - 1) / static_cast<int>(order.size());
    for (int i = 0; i < systems; ++i)
        own.push_back(threadColors((warp ? data.warpSystem(i) : data.weftSystem(i)).colors, round * threadsOfSystem(order, i)));
    std::vector<std::size_t> next(own.size(), 0);
    std::vector<Rgba8> colors;
    colors.reserve(static_cast<std::size_t>(threads));
    for (int i = 0; i < threads; ++i) {
        const auto system = static_cast<std::size_t>(order[static_cast<std::size_t>(i) % order.size()]);
        colors.push_back(own[system][next[system]++]);
    }
    return colors;
}

/// Rules of a system that is gone go, too; the numbers of later ones move up.
void removeRules(TextileData& data, bool warp, int index)
{
    std::erase_if(data.yarnRules, [&](const YarnRule& rule) { return rule.warp == warp && rule.system == index; });
    for (YarnRule& rule : data.yarnRules) {
        if (rule.warp == warp && rule.system > index)
            --rule.system;
    }
}

/// Gives every compound weave another number of systems.
void reshape(TextileData& data, int warps, int wefts, int removedWarp, int removedWeft)
{
    for (CompoundWeave& item : data.compounds) {
        CompoundWeave next{item.id, item.name, warps, wefts, {}};
        for (int warp = 0; warp < warps; ++warp) {
            for (int weft = 0; weft < wefts; ++weft) {
                const int oldWarp = removedWarp >= 0 && warp >= removedWarp ? warp + 1 : warp;
                const int oldWeft = removedWeft >= 0 && weft >= removedWeft ? weft + 1 : weft;
                Crossing crossing;
                if (oldWarp < item.warps && oldWeft < item.wefts)
                    crossing = item.at(oldWarp, oldWeft);
                else
                    crossing.kind = oldWarp >= item.warps ? Crossing::Kind::WarpBelow : Crossing::Kind::WarpAbove;
                next.crossings.push_back(crossing);
            }
        }
        item = std::move(next);
    }
}

/// The density of a system that stays keeps its value when the order changes.
void reorder(SystemOrder& order, double& density, const SystemOrder& next, int before, int after)
{
    const int oldCount = threadsOfSystem(order, before);
    const int newCount = threadsOfSystem(next, after);
    if (oldCount > 0 && newCount > 0) {
        const double own = density * oldCount / static_cast<double>(order.size());
        const double all = std::round(own * static_cast<double>(next.size()) / newCount * 1e6) / 1e6;
        density = std::clamp(all, 0.01, TextileData::kMaxDensity);
    }
    order = next;
}

SystemOrder without(const SystemOrder& order, int index)
{
    SystemOrder next;
    for (const int system : order) {
        if (system != index)
            next.push_back(system > index ? system - 1 : system);
    }
    return next;
}

SystemOrder with(const SystemOrder& order, int index)
{
    SystemOrder next = order;
    next.push_back(index);
    return next;
}

} // namespace

std::vector<Rgba8> warpThreadColors(const TextileData& data, int ends) { return systemColors(data, true, ends); }
std::vector<Rgba8> weftThreadColors(const TextileData& data, int picks) { return systemColors(data, false, picks); }

void setWarpOrder(TextileData& data, const SystemOrder& order) { reorder(data.warpOrder, data.endsPerCm, order, 0, 0); }
void setWeftOrder(TextileData& data, const SystemOrder& order) { reorder(data.weftOrder, data.picksPerCm, order, 0, 0); }

void addWarpSystem(TextileData& data, ThreadSystem system)
{
    data.extraWarps.push_back(std::move(system));
    setWarpOrder(data, with(data.warpOrder, data.warpSystems() - 1));
    reshape(data, data.warpSystems(), data.weftSystems(), -1, -1);
}

void addWeftSystem(TextileData& data, ThreadSystem system)
{
    data.extraWefts.push_back(std::move(system));
    setWeftOrder(data, with(data.weftOrder, data.weftSystems() - 1));
    reshape(data, data.warpSystems(), data.weftSystems(), -1, -1);
}

void removeWarpSystem(TextileData& data, int index)
{
    if (data.extraWarps.empty() || index < 0 || index >= data.warpSystems())
        return;
    reorder(data.warpOrder, data.endsPerCm, without(data.warpOrder, index), index == 0 ? 1 : 0, 0);
    if (index == 0) {
        data.warp = data.extraWarps.front().colors;
        data.warpName = data.extraWarps.front().name;
    }
    data.extraWarps.erase(data.extraWarps.begin() + std::max(0, index - 1));
    removeRules(data, true, index);
    reshape(data, data.warpSystems(), data.weftSystems(), index, -1);
}

void removeWeftSystem(TextileData& data, int index)
{
    if (data.extraWefts.empty() || index < 0 || index >= data.weftSystems())
        return;
    reorder(data.weftOrder, data.picksPerCm, without(data.weftOrder, index), index == 0 ? 1 : 0, 0);
    if (index == 0) {
        data.weft = data.extraWefts.front().colors;
        data.weftName = data.extraWefts.front().name;
    }
    data.extraWefts.erase(data.extraWefts.begin() + std::max(0, index - 1));
    removeRules(data, false, index);
    reshape(data, data.warpSystems(), data.weftSystems(), -1, index);
}

Status checkTextileData(const TextileData& data)
{
    if (!within(data.endsPerCm, 0.01, TextileData::kMaxDensity) || !within(data.picksPerCm, 0.01, TextileData::kMaxDensity))
        return invalid("The thread density is out of range.");
    if (data.endsPerPixel < 1 || data.endsPerPixel > TextileData::kMaxFactor || data.picksPerPixel < 1
        || data.picksPerPixel > TextileData::kMaxFactor)
        return invalid("The number of threads per pixel is out of range.");
    if (data.hooks < 0 || data.hooks > TextileData::kMaxHooks || data.repeatsAcross < 1
        || data.repeatsAcross > TextileData::kMaxRepeatsAcross)
        return invalid("The number of hooks or repeats is out of range.");
    if (!validSequence(data.warp) || !validSequence(data.weft))
        return invalid("A thread colour sequence is empty or too long.");
    if (const Status systems = checkSystems(data.warpName, data.extraWarps, data.warpOrder); !systems)
        return systems;
    if (const Status systems = checkSystems(data.weftName, data.extraWefts, data.weftOrder); !systems)
        return systems;
    if (data.weaves.size() > TextileData::kMaxWeaves || data.assignments.size() > TextileData::kMaxAssignments)
        return invalid("There are too many weaves.");
    for (std::size_t i = 0; i < data.weaves.size(); ++i) {
        const DesignWeave& item = data.weaves[i];
        if (item.id.empty() || item.id.size() > TextileData::kMaxNameLength || item.name.empty()
            || item.name.size() > TextileData::kMaxNameLength || findWeavePreset(item.id))
            return invalid("A weave has no valid name.");
        if (item.weave.ends() > TextileData::kMaxWeaveThreads || item.weave.picks() > TextileData::kMaxWeaveThreads)
            return invalid("A weave of the design is too large.");
        for (std::size_t other = 0; other < i; ++other) {
            if (data.weaves[other].id == item.id)
                return invalid("Two weaves have the same identifier.");
        }
    }
    if (const Status compounds = checkCompounds(data); !compounds)
        return compounds;
    for (std::size_t i = 0; i < data.assignments.size(); ++i) {
        const WeaveAssignment& item = data.assignments[i];
        if (item.color.a == 0 || item.weave.empty() || item.weave.size() > TextileData::kMaxNameLength)
            return invalid("The assignment of a weave to a colour is not valid.");
        for (std::size_t other = 0; other < i; ++other) {
            if (data.assignments[other].color == item.color)
                return invalid("A colour has two weaves.");
        }
    }
    if (data.yarnRules.size() > TextileData::kMaxYarnRules)
        return invalid("There are too many yarn rules.");
    for (const YarnRule& rule : data.yarnRules) {
        if (rule.design.a == 0 || rule.yarn.a == 0 || rule.system < 0
            || rule.system >= (rule.warp ? data.warpSystems() : data.weftSystems()))
            return invalid("A yarn rule names a thread system that does not exist.");
    }
    if (data.bindings.size() > TextileData::kMaxBindings || data.bindingsSize.width < 0 || data.bindingsSize.height < 0
        || std::any_of(data.bindings.begin(), data.bindings.end(), [&](const BindingPoint& point) {
               return point.end < 0 || point.pick < 0 || point.end >= data.bindingsSize.width || point.pick >= data.bindingsSize.height;
           }))
        return invalid("The added binding points are not valid.");
    if (data.harness) {
        if (const Status harness = checkHarnessValues(*data.harness); !harness)
            return harness;
    }
    if (data.groundWeave.empty() || data.groundWeave.size() > TextileData::kMaxNameLength)
        return invalid("The ground has no weave.");
    return checkMachineProfile(data.machine);
}

std::vector<Rgba8> threadColors(const std::vector<ThreadGroup>& sequence, int threads)
{
    std::vector<Rgba8> colors;
    if (threads <= 0 || sequence.empty())
        return colors;
    const std::size_t count = static_cast<std::size_t>(threads);
    colors.reserve(count);
    while (colors.size() < count) {
        const std::size_t before = colors.size();
        for (const ThreadGroup& group : sequence) {
            const std::size_t wanted = static_cast<std::size_t>(std::max(0, group.count));
            colors.insert(colors.end(), std::min(wanted, count - colors.size()), group.color);
        }
        if (colors.size() == before)
            colors.resize(count, kBlack); // only empty groups
    }
    return colors;
}

int sequenceLength(const std::vector<ThreadGroup>& sequence)
{
    int length = 0;
    for (const ThreadGroup& group : sequence)
        length += group.count;
    return length;
}

int distinctColors(const std::vector<ThreadGroup>& sequence)
{
    std::vector<Rgba8> seen;
    for (const ThreadGroup& group : sequence) {
        if (std::find(seen.begin(), seen.end(), group.color) == seen.end())
            seen.push_back(group.color);
    }
    return static_cast<int>(seen.size());
}

} // namespace loom
