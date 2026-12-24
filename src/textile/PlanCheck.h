#pragma once

#include "core/Geometry.h"
#include "core/Result.h"
#include "operations/Operation.h"
#include "pattern_fill/Weave.h"
#include "textile/LiftPlan.h"
#include "textile/LiftPlanBuilder.h"
#include "textile/TextileData.h"
#include "textile/ThreadSelection.h"

#include <cstddef>
#include <cstdint>
#include <functional>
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

/// Threads that a float may pass over on each side of the cloth; 0: any number.
struct FloatLimits {
    int warpFace = 0;
    int warpBack = 0;
    int weftFace = 0;
    int weftBack = 0;
};
/// As the machine profile states them. The back takes the limit of the face
/// unless it has its own.
[[nodiscard]] FloatLimits floatLimits(const MachineProfile& machine);

/// Longest floats of a whole plan and the places where they are too long. The
/// repeat goes on beyond every edge, so a float may cross the edge.
struct PlanFloats {
    static constexpr std::size_t kMaxListed = 100; ///< for each of warp and weft

    FloatAnalysis summary;
    std::vector<Float> warp; ///< above the limit or never bound, longest first
    std::vector<Float> weft;
    std::uint64_t warpCount = 0; ///< all of them, listed or not
    std::uint64_t weftCount = 0;
    /// Threads and cells of one round of the order that the floats pass over. The
    /// lengths count cells; with a single system those are threads.
    struct Round {
        int threads = 1;
        int cells = 1;
    };
    Round warpRound;
    Round weftRound;
};
/// Works on plans with a single system; see analyseLayeredFloats(). A limit of 0 lists only threads that are never bound; their length is that
/// of the whole repeat.
[[nodiscard]] Result<PlanFloats> analyseFloats(const LiftPlan& plan, const FloatLimits& limits,
                                               const OperationContext& context = {});

/// Runs of set marks along the ends of a plan, which goes on beyond its edges.
struct FloatRuns {
    struct Run {
        int thread = 0;
        int start = 0;
        int length = 0;
    };
    int longest = 0;
    std::uint64_t count = 0; ///< longer than the limit
    std::vector<Run> worst;  ///< at most PlanFloats::kMaxListed of them, unless all are asked for
};
/// Ends that are set everywhere are left out.
[[nodiscard]] Result<FloatRuns> longRuns(const LiftPlan& plan, int limit, const OperationContext& context = {}, bool all = false,
                                          const std::function<bool(const FloatRuns::Run&)>& wanted = {}); ///< the others are only counted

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
                                             const PlanFloats& floats, const std::vector<MissingYarn>& missing = {});

} // namespace loom
