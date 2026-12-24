#pragma once

#include "core/Result.h"
#include "operations/Operation.h"
#include "textile/JacquardExporter.h"
#include "textile/LiftPlan.h"

#include <memory>
#include <vector>

namespace loom {

/// A plan woven with shafts: ends that always move together share one.
struct ShaftDraft {
    int shafts = 0;
    int treadles = 0;
    std::vector<int> threading;         ///< shaft of every end, from 1
    std::vector<int> treadling;         ///< treadle of every pick, from 1
    std::vector<std::vector<int>> tieUp; ///< shafts lifted by each treadle, ascending
};

/// Shafts and treadles are numbered in the order in which they first occur.
/// Fails with LimitExceeded if the plan needs more shafts than allowed.
[[nodiscard]] Result<ShaftDraft> reduceToShafts(const LiftPlan& plan, int maxShafts, const OperationContext& context = {});

/// Weaving Information File 1.1, the public exchange format for shaft looms.
[[nodiscard]] std::unique_ptr<JacquardExporter> createWifExporter();

} // namespace loom
