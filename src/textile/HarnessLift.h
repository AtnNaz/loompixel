#pragma once

#include "core/Result.h"
#include "operations/Operation.h"
#include "textile/Harness.h"
#include "textile/LiftPlan.h"
#include "textile/PlanCheck.h"
#include "textile/TextileData.h"

#include <vector>

namespace loom {

/// What does not fit between the harness, the design and the machine. Errors make a
/// wrong cloth; the rest are hints.
[[nodiscard]] std::vector<Finding> checkHarness(const HarnessPlan& harness, const TextileData& data, int designEnds);

/// The lifting of every hook: the design for its hooks, the weaves of the selvedges
/// and what is said about reserved hooks. Hooks x picks, with a set mark for "lifted".
[[nodiscard]] Result<LiftPlan> hookPlan(const LiftPlan& design, const HarnessPlan& harness, const TextileData& data,
                                        const OperationContext& context = {});

/// What the harness makes of it: all ends across the cloth x picks. Ends without a
/// hook stay down. Fails for more than 32768 ends.
[[nodiscard]] Result<LiftPlan> clothPlan(const LiftPlan& hooks, const HarnessMap& map, const OperationContext& context = {});

} // namespace loom
