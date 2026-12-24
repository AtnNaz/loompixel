#include "textile/JacquardJob.h"

#include <utility>

namespace loom {

Result<JacquardJob> prepareJacquard(const DocumentState& state, const TextileData& data, const OperationContext& context)
{
    Result<WovenPlan> woven = buildLiftPlan(state, data, context);
    if (!woven)
        return woven.error();
    Result<PlanFloats> floats
        = data.isLayered() ? analyseLayeredFloats(woven.value().plan, data, floatLimits(data.machine), context)
                           : analyseFloats(woven.value().plan, floatLimits(data.machine), context);
    if (!floats)
        return floats.error();
    const Result<std::vector<MissingYarn>> missing = findMissingYarns(state, data, context);
    if (!missing)
        return missing.error();
    JacquardJob job;
    job.title = state.metadata.title;
    job.design = state.size;
    job.data = data;
    job.findings = checkPlan(state, data, woven.value(), floats.value(), missing.value());
    job.fit = fitRepeat(state.size, data, woven.value().use);
    job.plan = std::move(woven.value().plan);
    job.use = std::move(woven.value().use);
    job.floats = std::move(floats).value();
    if (data.isLayered()) {
        Result<std::shared_ptr<const ClothOverviews>> overviews = ClothView(job.plan, job.data).overviews(context);
        if (!overviews)
            return overviews.error();
        job.overviews = std::move(overviews).value();
    }
    return job;
}

} // namespace loom
