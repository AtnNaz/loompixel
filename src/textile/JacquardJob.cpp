#include "textile/JacquardJob.h"

#include <utility>

namespace loom {

Result<JacquardJob> prepareJacquard(const DocumentState& state, const TextileData& data, const OperationContext& context)
{
    Result<WovenPlan> woven = buildLiftPlan(state, data, context);
    if (!woven)
        return woven.error();
    Result<PlanFloats> floats
        = analyseFloats(woven.value().plan, data.machine.maxWarpFloat, data.machine.maxWeftFloat, context);
    if (!floats)
        return floats.error();
    JacquardJob job;
    job.title = state.metadata.title;
    job.design = state.size;
    job.data = data;
    job.findings = checkPlan(state, data, woven.value(), floats.value());
    job.fit = fitRepeat(state.size, data, woven.value().use);
    job.plan = std::move(woven.value().plan);
    job.use = std::move(woven.value().use);
    job.floats = std::move(floats).value();
    return job;
}

} // namespace loom
