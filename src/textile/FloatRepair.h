#pragma once

#include "core/Result.h"
#include "document/DocumentState.h"
#include "operations/Operation.h"
#include "textile/LiftPlan.h"
#include "textile/PlanCheck.h"
#include "textile/TextileData.h"

#include <cstddef>
#include <optional>
#include <vector>

namespace loom {

struct RepairOptions {
    FloatLimits limits;
    std::vector<Rgba8> keepColors; ///< of the visible design: no point is placed on them
    bool selectionOnly = false;    ///< only where the selection of the design covers a pixel by half
    /// Floats to be repaired, as the analysis lists them. Without a list all are.
    std::optional<std::vector<Float>> only;
};

struct Repair {
    std::vector<BindingPoint> points; ///< to be added
    /// Floats that are still too long because no place for a point was allowed.
    PlanFloats remaining;
};

/// The most points one repair may add. A weave with more long floats than that
/// should be another weave.
inline constexpr std::size_t kMaxRepairPoints = 200000;

/// Adds binding points until no float is longer than its limit. A thread is bound by
/// a thread of the system it weaves with. A place is only taken if the crossing thread
/// does not get a float that is too long itself; among the others, those far from
/// other points and with little change of colour come first. A float for which not
/// enough places are allowed is made as short as they permit. Limits of 0 are not
/// checked, but threads that are never bound are bound once.
[[nodiscard]] Result<Repair> repairFloats(const DocumentState& state, const TextileData& data, const LiftPlan& plan,
                                          const RepairOptions& options, const OperationContext& context = {});

/// The plan with some marks set as the points say. Points outside are left out.
[[nodiscard]] Result<LiftPlan> withBindings(const LiftPlan& plan, const std::vector<BindingPoint>& points,
                                            const OperationContext& context = {});

/// Adds points to those of the data; a later one for the same crossing wins.
void addBindings(TextileData& data, const std::vector<BindingPoint>& points, Size plan);

} // namespace loom
