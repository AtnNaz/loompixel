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
/// With `faceDown` the design and the selvedges are inverted, because the cloth lies
/// with its back up in the loom. Reserved hooks state what is lifted and stay.
[[nodiscard]] Result<LiftPlan> hookPlan(const LiftPlan& design, const HarnessPlan& harness, const TextileData& data, bool faceDown = false,
                                        const OperationContext& context = {});

/// Warp colours for the columns of hookPlan(), or of clothPlan() with `ends`: those of
/// the ends of the design that they follow. Selvedges and reserved hooks have no colour
/// of their own in the data and get that of the first end.
[[nodiscard]] std::vector<Rgba8> harnessColors(const HarnessMap& map, const TextileData& data, int designEnds, bool ends);

/// What the harness makes of it: all ends across the cloth x picks. Ends without a
/// hook stay down. Fails for more than 32768 ends.
[[nodiscard]] Result<LiftPlan> clothPlan(const LiftPlan& hooks, const HarnessMap& map, const OperationContext& context = {});

} // namespace loom
