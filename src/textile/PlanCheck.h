#pragma once

#include "core/Geometry.h"
#include "core/Result.h"
#include "operations/Operation.h"
#include "pattern_fill/Weave.h"
#include "textile/LiftPlan.h"
#include "textile/LiftPlanBuilder.h"
#include "textile/TextileData.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace loom {

// ------------------------------------------------------------------- findings

enum class Severity { Error, Warning, Info };

/// One result of the technical check.
struct Finding {
    Severity severity = Severity::Info;
    std::string text;                ///< with %1, %2 ... for the values, so that it can be translated
    std::vector<std::string> values;
    std::optional<Rect> place;       ///< in ends and picks of the plan
};
/// The text with its values filled in.
[[nodiscard]] std::string describe(const Finding& finding);
/// At most two decimals, always with a point.
[[nodiscard]] std::string shortNumber(double value);

// --------------------------------------------------------------------- floats

/// Longest floats of a whole plan and the places where they are too long. The
/// repeat goes on beyond every edge, so a float may cross the edge.
struct PlanFloats {
    static constexpr std::size_t kMaxListed = 100; ///< for each of warp and weft

    FloatAnalysis summary;
    std::vector<Float> warp; ///< above the limit or never bound, longest first
    std::vector<Float> weft;
    std::uint64_t warpCount = 0; ///< all of them, listed or not
    std::uint64_t weftCount = 0;
};
/// A limit of 0 lists only threads that are never bound; their length is that
/// of the whole repeat.
[[nodiscard]] Result<PlanFloats> analyseFloats(const LiftPlan& plan, int maxWarpFloat, int maxWeftFloat,
                                               const OperationContext& context = {});

// ------------------------------------------------------------------ alignment

/// How a design size suits the repeats of its weaves in one direction.
struct AxisFit {
    int threads = 0; ///< of the design
    int period = 0;  ///< threads after which all weaves begin anew; 0: more than a plan can have
    bool fits = false;
    int smaller = 0; ///< nearest fitting design sizes, in pixels; 0: none
    int larger = 0;
    friend bool operator==(const AxisFit&, const AxisFit&) = default;
};
struct RepeatFit {
    AxisFit ends;
    AxisFit picks;
    [[nodiscard]] bool fits() const { return ends.fits && picks.fits; }
};
/// Looks at the weaves that occur, and at the ground weave if any pixel has it.
[[nodiscard]] RepeatFit fitRepeat(Size design, const TextileData& data, const WeaveUse& use);

// ----------------------------------------------------------------- validation

/// Compares a plan with its data and the machine profile. Errors come first.
[[nodiscard]] std::vector<Finding> checkPlan(const DocumentState& state, const TextileData& data, const WovenPlan& woven,
                                             const PlanFloats& floats);

} // namespace loom
