#pragma once

#include "operations/Operation.h"

#include <optional>
#include <string>
#include <vector>

namespace loom::image {

// One function per source file; together they are registerImageOperations().
void addAdjustments(OperationRegistry& registry);
void addFilters(OperationRegistry& registry);
void addEdgeOperations(OperationRegistry& registry);
void addBackgroundOperations(OperationRegistry& registry);
void addStraighten(OperationRegistry& registry);

using OperationBody = Result<DocumentState> (*)(DocumentState, const ParamSet&, const OperationContext&);
using Availability = std::optional<std::string> (*)(const DocumentState&);

/// Adds an operation whose exceptions (from OpenCV, or for lack of memory)
/// become errors. By default it is unavailable while the active layer cannot be
/// changed.
void addLayerOperation(OperationRegistry& registry, std::string id, std::string label,
                       std::vector<ParamSpec> parameters, OperationBody body,
                       Availability unavailable = activeLayerProblem);

} // namespace loom::image
