#include "textile/TextileData.h"

#include "textile/WeaveTools.h"

#include <algorithm>
#include <cmath>
#include <cstddef>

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
    for (std::size_t i = 0; i < data.assignments.size(); ++i) {
        const WeaveAssignment& item = data.assignments[i];
        if (item.color.a == 0 || item.weave.empty() || item.weave.size() > TextileData::kMaxNameLength)
            return invalid("The assignment of a weave to a colour is not valid.");
        for (std::size_t other = 0; other < i; ++other) {
            if (data.assignments[other].color == item.color)
                return invalid("A colour has two weaves.");
        }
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
