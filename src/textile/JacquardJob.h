#pragma once

#include "core/Geometry.h"
#include "core/Result.h"
#include "document/DocumentState.h"
#include "operations/Operation.h"
#include "textile/ClothView.h"
#include "textile/LiftPlan.h"
#include "textile/LiftPlanBuilder.h"
#include "textile/PlanCheck.h"
#include "textile/TextileData.h"

#include <memory>
#include <string>
#include <vector>

namespace loom {

/// A design made ready for weaving: the lift plan with everything known about
/// it. Exporters and the user interface work with this.
struct JacquardJob {
    std::string title;
    Size design; ///< in pixels
    TextileData data;
    LiftPlan plan;
    WeaveUse use;
    PlanFloats floats;
    RepeatFit fit;
    std::vector<Finding> findings;
    std::shared_ptr<const ClothOverviews> overviews; ///< only with several thread systems
    /// Colour of every column of the plan if that is not the design's, but one of hooks
    /// or of the whole cloth.
    std::vector<Rgba8> warpColors;
};

[[nodiscard]] Result<JacquardJob> prepareJacquard(const DocumentState& state, const TextileData& data,
                                                  const OperationContext& context = {});

} // namespace loom
