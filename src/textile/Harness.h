#pragma once

#include "colors/Color.h"
#include "core/Result.h"

#include <cstddef>
#include <string>
#include <vector>

namespace loom {

/// Neighbouring ends of the cloth and the hooks that lift them. Hooks count from 0
/// here and from 1 for the user.
struct HarnessSection {
    enum class Kind {
        Straight, ///< every hook once, then from the first one again
        Pointed,  ///< up to the last hook and back: the cloth is mirrored
        Manual,   ///< as written in `order`
        Selvedge  ///< as Straight, but the hooks follow a weave instead of the design
    };
    Kind kind = Kind::Straight;
    int firstHook = 0;
    int hooks = 1;
    int repeats = 1;
    bool reversed = false; ///< begins with the last hook
    /// Pointed: both turning hooks lift two neighbouring ends, not one.
    bool doublePoints = false;
    /// Manual: numbers from 1 on and ranges, such as "1-400 399-2 5 5". A range
    /// followed by x3 comes three times. 0 is an end without a hook.
    std::string order;
    std::string weave = "plain"; ///< Selvedge
    friend bool operator==(const HarnessSection&, const HarnessSection&) = default;
};

/// Hooks that lift no ends of the cloth.
struct ReservedHooks {
    enum class Content {
        Empty,    ///< without a cord
        Down,     ///< with a function, never lifted
        Up,       ///< always lifted
        Weave,    ///< lifted as a weave says
        WeftColor ///< lifted at the picks of one colour, as for a weft selector
    };
    std::string name;
    Content content = Content::Empty;
    int firstHook = 0;
    int hooks = 1;
    std::string weave = "plain";
    Rgba8 color = kBlack;
    friend bool operator==(const ReservedHooks&, const ReservedHooks&) = default;
};

/// How the hooks of a jacquard machine lift the ends across the whole width.
struct HarnessPlan {
    static constexpr int kMaxHooks = 32768; ///< as many as a lift plan has columns
    static constexpr int kMaxEnds = 200000;
    static constexpr std::size_t kMaxSections = 256;
    static constexpr std::size_t kMaxOrderLength = 20000;

    std::string name;
    int hooks = 0; ///< of the machine; 0: as many as are used
    std::vector<HarnessSection> sections; ///< from the left selvedge to the right one
    std::vector<ReservedHooks> reserved;
    friend bool operator==(const HarnessPlan&, const HarnessPlan&) = default;
};

/// Reads the order of a manual section.
[[nodiscard]] Result<std::vector<int>> parseHookOrder(const std::string& text);

/// Values within their limits, and manual orders that can be read.
[[nodiscard]] Status checkHarnessValues(const HarnessPlan& plan);

/// A plan worked out: which hook lifts which end, and the other way round.
class HarnessMap {
public:
    static constexpr int kNoHook = -1;

    /// The plan must have passed checkHarnessValues().
    explicit HarnessMap(const HarnessPlan& plan);

    [[nodiscard]] int hooks() const { return m_hooks; } ///< of the machine, or up to the last one used
    [[nodiscard]] int ends() const { return static_cast<int>(m_hookOfEnd.size()); }
    [[nodiscard]] int hookOf(int end) const { return m_hookOfEnd[static_cast<std::size_t>(end)]; }
    [[nodiscard]] int sectionOf(int end) const { return m_sectionOfEnd[static_cast<std::size_t>(end)]; }
    [[nodiscard]] std::vector<int> endsOf(int hook) const;
    /// Hooks that follow the design, in rising order: the first lifts as the first end
    /// of the design says, and so on.
    [[nodiscard]] const std::vector<int>& designHooks() const { return m_designHooks; }
    /// The end of the design that a hook follows, or -1.
    [[nodiscard]] int designEndOf(int hook) const;

    /// What claims a hook.
    struct Use {
        bool design = false;
        int selvedge = -1; ///< number of the section
        int reserved = -1; ///< number of the entry
        int claims = 0;    ///< by how many different things
    };
    [[nodiscard]] const Use& useOf(int hook) const { return m_uses[static_cast<std::size_t>(hook)]; }

private:
    int m_hooks = 0;
    std::vector<int> m_hookOfEnd;
    std::vector<int> m_sectionOfEnd;
    std::vector<int> m_designHooks;
    std::vector<int> m_designEnd; ///< per hook
    std::vector<Use> m_uses;      ///< per hook
};

} // namespace loom
