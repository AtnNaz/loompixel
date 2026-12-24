#include "textile/HarnessLift.h"

#include <algorithm>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <utility>

namespace loom {
namespace {

constexpr int kSide = LiftPlan::kBlockSide;

std::string number(int value) { return std::to_string(value); }

/// Builds a plan column by column from the columns of another one or from a rule.
struct Column {
    int source = -1;                          ///< end of the other plan
    const Weave* weave = nullptr;             ///< otherwise
    int weaveEnd = 0;
    const std::vector<bool>* picks = nullptr; ///< otherwise
    bool up = false;                          ///< otherwise
    bool inverted = false;
};

Result<LiftPlan> fromColumns(const LiftPlan& source, const std::vector<Column>& columns, const OperationContext& context)
{
    return LiftPlan::build(static_cast<int>(columns.size()), source.picks(), [&](int blockRow, std::vector<LiftPlan::Block>& blocks) {
        const int first = blockRow * kSide;
        const int count = std::min(kSide, source.picks() - first);
        // Neighbouring columns usually come from neighbouring ones.
        int loaded = -1;
        LiftPlan::Block turned{};
        for (std::size_t column = 0; column < columns.size(); column += kSide) {
            LiftPlan::Block lines{}; // turned: one word per end
            for (std::size_t i = 0; i < kSide && column + i < columns.size(); ++i) {
                const Column& entry = columns[column + i];
                std::uint64_t line = 0;
                if (entry.source >= 0) {
                    if (entry.source / kSide != loaded) {
                        loaded = entry.source / kSide;
                        turned = transposed(source.block(loaded, blockRow));
                    }
                    line = turned[static_cast<std::size_t>(entry.source % kSide)];
                } else if (entry.weave || entry.picks) {
                    for (int pick = 0; pick < count; ++pick) {
                        if (entry.weave ? entry.weave->isWarpUp(entry.weaveEnd, first + pick)
                                        : (*entry.picks)[static_cast<std::size_t>(first + pick)])
                            line |= std::uint64_t{1} << pick;
                    }
                } else if (entry.up) {
                    line = ~std::uint64_t{0};
                }
                lines[i] = entry.inverted ? ~line : line;
            }
            blocks[column / kSide] = transposed(lines);
        }
    }, context);
}

} // namespace

std::vector<Finding> checkHarness(const HarnessPlan& harness, const TextileData& data, int designEnds)
{
    std::vector<Finding> list;
    const auto add = [&](Severity severity, std::string text, std::vector<std::string> values = {}) {
        list.push_back({severity, std::move(text), std::move(values), std::nullopt});
    };
    if (const Status valid = checkHarnessValues(harness); !valid) {
        add(Severity::Error, valid.error().message);
        return list;
    }
    const HarnessMap map(harness);
    const int design = static_cast<int>(map.designHooks().size());
    if (map.ends() == 0) {
        add(Severity::Error, "The harness plan has no ends yet.");
        return list;
    }
    const int machine = harness.hooks > 0 ? harness.hooks : data.machine.hooks;
    if (machine > 0 && map.hooks() > machine)
        add(Severity::Error, "The harness uses hook %1, but the machine has only %2.", {number(map.hooks()), number(machine)});
    if (design < designEnds)
        add(Severity::Error, "The design has %1 ends, but only %2 hooks of the harness follow it.", {number(designEnds), number(design)});
    else if (design > designEnds)
        add(Severity::Warning, "%1 hooks of the harness follow the design, which has only %2 ends. The others stay down.",
            {number(design), number(designEnds)});

    // Hooks that two things claim, joined to ranges.
    constexpr int kMaxListed = 50;
    int listed = 0;
    int idle = 0;
    int firstIdle = -1;
    for (int hook = 0; hook < map.hooks(); ++hook) {
        const HarnessMap::Use& use = map.useOf(hook);
        if (use.claims == 0) {
            firstIdle = firstIdle < 0 ? hook : firstIdle;
            ++idle;
            continue;
        }
        if (use.claims < 2)
            continue;
        int last = hook;
        const auto same = [&](const HarnessMap::Use& other) {
            return other.claims >= 2 && other.design == use.design && other.selvedge == use.selvedge && other.reserved == use.reserved;
        };
        while (last + 1 < map.hooks() && same(map.useOf(last + 1)))
            ++last;
        if (listed++ < kMaxListed) {
            const char* text = use.design && use.selvedge >= 0 ? "Hooks %1 to %2 follow the design and also a selvedge."
                : use.design                                   ? "Hooks %1 to %2 follow the design, but are also reserved."
                : use.selvedge >= 0 && use.reserved >= 0       ? "Hooks %1 to %2 lift a selvedge, but are also reserved."
                : use.selvedge >= 0                            ? "Hooks %1 to %2 lift two selvedges with different weaves."
                                                               : "Hooks %1 to %2 are reserved twice.";
            add(Severity::Error, text, {number(hook + 1), number(last + 1)});
        }
        hook = last;
    }
    if (idle > 0)
        add(Severity::Info, "%1 hooks have neither ends nor a purpose; the first is hook %2.", {number(idle), number(firstIdle + 1)});
    int without = 0;
    int firstWithout = -1;
    for (int end = 0; end < map.ends(); ++end) {
        if (map.hookOf(end) == HarnessMap::kNoHook) {
            firstWithout = firstWithout < 0 ? end : firstWithout;
            ++without;
        }
    }
    if (without > 0)
        add(Severity::Warning, "%1 ends have no hook and are never lifted; the first is end %2 of the cloth.",
            {number(without), number(firstWithout + 1)});
    for (const HarnessSection& section : harness.sections) {
        if (section.kind == HarnessSection::Kind::Selvedge && !data.hasWeave(section.weave))
            add(Severity::Error, "The weave \"%1\" of a selvedge is missing.", {section.weave});
    }
    for (const ReservedHooks& entry : harness.reserved) {
        if (entry.content == ReservedHooks::Content::Weave && !data.hasWeave(entry.weave))
            add(Severity::Error, "The weave \"%1\" of reserved hooks is missing.", {entry.weave});
    }
    const double width = map.ends() / data.endsPerCm;
    if (data.machine.workingWidthCm > 0.0 && width > data.machine.workingWidthCm)
        add(Severity::Error, "The harness makes %1 cm of cloth, but the machine weaves only %2 cm.",
            {shortNumber(width), shortNumber(data.machine.workingWidthCm)});
    std::stable_sort(list.begin(), list.end(), [](const Finding& a, const Finding& b) { return a.severity < b.severity; });
    return list;
}

Result<LiftPlan> hookPlan(const LiftPlan& design, const HarnessPlan& harness, const TextileData& data, bool faceDown,
                          const OperationContext& context)
{
    if (const Status valid = checkHarnessValues(harness); !valid)
        return valid.error();
    const HarnessMap map(harness);
    std::map<std::string, Weave> weaves; // kept for the columns, each once
    const auto draftOf = [&](const std::string& id) -> const Weave* {
        const auto known = weaves.find(id);
        return known != weaves.end() ? &known->second : &weaves.emplace(id, data.draftOf(id).value_or(Weave::plain())).first->second;
    };
    std::vector<std::vector<bool>> colors;
    colors.reserve(harness.reserved.size());
    std::vector<Column> columns(static_cast<std::size_t>(map.hooks()));
    for (std::size_t i = 0; i < map.designHooks().size(); ++i) {
        if (static_cast<int>(i) < design.ends()) {
            Column& column = columns[static_cast<std::size_t>(map.designHooks()[i])];
            column.source = static_cast<int>(i);
            column.inverted = faceDown;
        }
    }
    for (const HarnessSection& section : harness.sections) {
        if (section.kind != HarnessSection::Kind::Selvedge)
            continue;
        const Weave* weave = draftOf(section.weave);
        for (int i = 0; i < section.hooks; ++i)
            columns[static_cast<std::size_t>(section.firstHook + i)] = {-1, weave, i, nullptr, false, faceDown};
    }
    const std::vector<Rgba8> wefts = weftThreadColors(data, design.picks());
    for (const ReservedHooks& entry : harness.reserved) {
        Column column;
        switch (entry.content) {
        case ReservedHooks::Content::Empty:
        case ReservedHooks::Content::Down: break;
        case ReservedHooks::Content::Up: column.up = true; break;
        case ReservedHooks::Content::Weave:
            column.weave = draftOf(entry.weave);
            break;
        case ReservedHooks::Content::WeftColor: {
            std::vector<bool>& picks = colors.emplace_back();
            for (const Rgba8 color : wefts)
                picks.push_back(color == entry.color);
            column.picks = &picks;
            break;
        }
        }
        for (int i = 0; i < entry.hooks; ++i) {
            column.weaveEnd = i;
            columns[static_cast<std::size_t>(entry.firstHook + i)] = column;
        }
    }
    return fromColumns(design, columns, context);
}

std::vector<Rgba8> harnessColors(const HarnessMap& map, const TextileData& data, int designEnds, bool ends)
{
    const std::vector<Rgba8> design = warpThreadColors(data, std::max(1, designEnds));
    std::vector<Rgba8> colors(static_cast<std::size_t>(ends ? map.ends() : map.hooks()), design.front());
    for (std::size_t i = 0; i < colors.size(); ++i) {
        const int hook = ends ? map.hookOf(static_cast<int>(i)) : static_cast<int>(i);
        const int end = hook < 0 ? -1 : map.designEndOf(hook);
        if (end >= 0 && end < designEnds)
            colors[i] = design[static_cast<std::size_t>(end)];
    }
    return colors;
}

Result<LiftPlan> clothPlan(const LiftPlan& hooks, const HarnessMap& map, const OperationContext& context)
{
    std::vector<Column> columns(static_cast<std::size_t>(map.ends()));
    for (int end = 0; end < map.ends(); ++end)
        columns[static_cast<std::size_t>(end)].source = map.hookOf(end);
    return fromColumns(hooks, columns, context);
}

} // namespace loom
