#include "textile/Harness.h"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdlib>

namespace loom {
namespace {

Error invalid(std::string message) { return {ErrorCode::InvalidArgument, std::move(message)}; }

Error tooWide() { return {ErrorCode::LimitExceeded, "The harness has more than 200000 ends."}; }

/// Ends of a section and, per end, its hook.
std::int64_t endsOfSection(const HarnessSection& section)
{
    std::int64_t once = section.hooks;
    if (section.kind == HarnessSection::Kind::Pointed)
        once = section.doublePoints ? 2 * std::int64_t{section.hooks} : std::max<std::int64_t>(1, 2 * std::int64_t{section.hooks} - 2);
    return once * section.repeats;
}

int hookOfThread(const HarnessSection& section, int thread)
{
    const int hooks = section.hooks;
    int at = 0;
    if (section.kind == HarnessSection::Kind::Pointed) {
        const int period = section.doublePoints ? 2 * hooks : std::max(1, 2 * hooks - 2);
        const int place = thread % period;
        at = place < hooks ? place : period - place - (section.doublePoints ? 1 : 0);
    } else {
        at = thread % hooks;
    }
    return section.firstHook + (section.reversed ? hooks - 1 - at : at);
}

} // namespace

Result<std::vector<int>> parseHookOrder(const std::string& text)
{
    std::vector<int> hooks;
    std::size_t at = 0;
    const auto number = [&]() -> int {
        int value = 0;
        bool any = false;
        while (at < text.size() && std::isdigit(static_cast<unsigned char>(text[at])) != 0) {
            value = std::min(value * 10 + (text[at] - '0'), HarnessPlan::kMaxHooks + 1);
            any = true;
            ++at;
        }
        return any ? value : -1;
    };
    while (at < text.size()) {
        const char c = text[at];
        if (std::isspace(static_cast<unsigned char>(c)) != 0 || c == ',' || c == ';') {
            ++at;
            continue;
        }
        const int first = number();
        int last = first;
        int times = 1;
        if (at < text.size() && text[at] == '-') {
            ++at;
            last = number();
        }
        if (at < text.size() && (text[at] == 'x' || text[at] == 'X')) {
            ++at;
            times = number();
        }
        const bool ended = at >= text.size() || std::isspace(static_cast<unsigned char>(text[at])) != 0 || text[at] == ','
            || text[at] == ';';
        // A range cannot begin or end with "no hook".
        if (first < 0 || last < 0 || times < 1 || !ended || (first != last && (first == 0 || last == 0)))
            return invalid("The order of the hooks cannot be read. It consists of numbers and ranges such as 1-400.");
        if (first > HarnessPlan::kMaxHooks || last > HarnessPlan::kMaxHooks)
            return invalid("A hook number is above 32768.");
        const std::int64_t count = (std::int64_t{std::abs(last - first)} + 1) * times;
        if (static_cast<std::int64_t>(hooks.size()) + count > HarnessPlan::kMaxEnds)
            return tooWide();
        for (int i = 0; i < times; ++i) {
            for (int hook = first;; hook += last > first ? 1 : -1) {
                hooks.push_back(hook - 1); // "no hook" becomes -1
                if (hook == last)
                    break;
            }
        }
    }
    return hooks;
}

Status checkHarnessValues(const HarnessPlan& plan)
{
    constexpr std::size_t kMaxName = 100;
    if (plan.name.size() > kMaxName || plan.hooks < 0 || plan.hooks > HarnessPlan::kMaxHooks
        || plan.sections.size() > HarnessPlan::kMaxSections || plan.reserved.size() > HarnessPlan::kMaxSections)
        return invalid("A value of the harness plan is out of range.");
    std::int64_t ends = 0;
    const auto validHooks = [](int first, int count) {
        return first >= 0 && count >= 1 && first < HarnessPlan::kMaxHooks && count <= HarnessPlan::kMaxHooks - first;
    };
    for (const HarnessSection& section : plan.sections) {
        if (section.order.size() > HarnessPlan::kMaxOrderLength || section.weave.size() > kMaxName)
            return invalid("A value of the harness plan is out of range.");
        if (section.kind == HarnessSection::Kind::Manual) {
            const Result<std::vector<int>> order = parseHookOrder(section.order);
            if (!order)
                return order.error();
            ends += static_cast<std::int64_t>(order.value().size());
        } else {
            if (!validHooks(section.firstHook, section.hooks) || section.repeats < 1 || section.repeats > HarnessPlan::kMaxEnds
                || (section.kind == HarnessSection::Kind::Selvedge && section.weave.empty()))
                return invalid("A value of the harness plan is out of range.");
            ends += endsOfSection(section);
        }
        if (ends > HarnessPlan::kMaxEnds)
            return tooWide();
    }
    for (const ReservedHooks& entry : plan.reserved) {
        if (entry.name.size() > kMaxName || entry.weave.size() > kMaxName || !validHooks(entry.firstHook, entry.hooks)
            || (entry.content == ReservedHooks::Content::Weave && entry.weave.empty()))
            return invalid("A value of the harness plan is out of range.");
    }
    return okStatus();
}

HarnessMap::HarnessMap(const HarnessPlan& plan) : m_hooks(plan.hooks)
{
    for (std::size_t number = 0; number < plan.sections.size(); ++number) {
        const HarnessSection& section = plan.sections[number];
        if (section.kind == HarnessSection::Kind::Manual) {
            if (const Result<std::vector<int>> order = parseHookOrder(section.order))
                m_hookOfEnd.insert(m_hookOfEnd.end(), order.value().begin(), order.value().end());
        } else {
            const int ends = static_cast<int>(endsOfSection(section));
            for (int thread = 0; thread < ends; ++thread)
                m_hookOfEnd.push_back(hookOfThread(section, thread));
        }
        m_sectionOfEnd.resize(m_hookOfEnd.size(), static_cast<int>(number));
    }
    for (const int hook : m_hookOfEnd)
        m_hooks = std::max(m_hooks, hook + 1);
    for (const ReservedHooks& entry : plan.reserved)
        m_hooks = std::max(m_hooks, entry.firstHook + entry.hooks);

    m_uses.resize(static_cast<std::size_t>(m_hooks));
    for (std::size_t end = 0; end < m_hookOfEnd.size(); ++end) {
        const int hook = m_hookOfEnd[end];
        if (hook < 0)
            continue;
        Use& use = m_uses[static_cast<std::size_t>(hook)];
        const int section = m_sectionOfEnd[end];
        if (plan.sections[static_cast<std::size_t>(section)].kind == HarnessSection::Kind::Selvedge) {
            // Both selvedges may share their hooks if they have the same weave.
            const bool same = use.selvedge >= 0
                && plan.sections[static_cast<std::size_t>(use.selvedge)].weave == plan.sections[static_cast<std::size_t>(section)].weave
                && plan.sections[static_cast<std::size_t>(use.selvedge)].firstHook
                    == plan.sections[static_cast<std::size_t>(section)].firstHook;
            if (use.selvedge != section && !same) {
                ++use.claims;
                use.selvedge = section;
            }
        } else if (!use.design) {
            ++use.claims;
            use.design = true;
        }
    }
    for (std::size_t number = 0; number < plan.reserved.size(); ++number) {
        const ReservedHooks& entry = plan.reserved[number];
        for (int hook = entry.firstHook; hook < entry.firstHook + entry.hooks; ++hook) {
            Use& use = m_uses[static_cast<std::size_t>(hook)];
            ++use.claims;
            use.reserved = static_cast<int>(number);
        }
    }
    m_designEnd.assign(static_cast<std::size_t>(m_hooks), -1);
    for (int hook = 0; hook < m_hooks; ++hook) {
        if (m_uses[static_cast<std::size_t>(hook)].design) {
            m_designEnd[static_cast<std::size_t>(hook)] = static_cast<int>(m_designHooks.size());
            m_designHooks.push_back(hook);
        }
    }
}

std::vector<int> HarnessMap::endsOf(int hook) const
{
    std::vector<int> list;
    for (std::size_t end = 0; end < m_hookOfEnd.size(); ++end) {
        if (hook >= 0 && m_hookOfEnd[end] == hook)
            list.push_back(static_cast<int>(end));
    }
    return list;
}

int HarnessMap::designEndOf(int hook) const
{
    return hook >= 0 && hook < m_hooks ? m_designEnd[static_cast<std::size_t>(hook)] : -1;
}

} // namespace loom
