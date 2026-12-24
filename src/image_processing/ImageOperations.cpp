#include "image_processing/ImageOperations.h"

#include "image_processing/Groups.h"
#include "image_processing/OpenCv.h"

#include <utility>

namespace loom {

void image::addLayerOperation(OperationRegistry& registry, std::string id, std::string label,
                              std::vector<ParamSpec> parameters, OperationBody body,
                              Availability unavailable)
{
    Operation operation;
    operation.id = std::move(id);
    operation.label = std::move(label);
    operation.parameters = std::move(parameters);
    operation.unavailable = unavailable;
    operation.run = [body](DocumentState state, const ParamSet& values, const OperationContext& context) {
        return guarded([&] { return body(std::move(state), values, context); });
    };
    registry.add(std::move(operation));
}

void registerImageOperations(OperationRegistry& registry)
{
    image::addAdjustments(registry);
    image::addFilters(registry);
    image::addEdgeOperations(registry);
    image::addBackgroundOperations(registry);
    image::addStraighten(registry);
}

} // namespace loom
