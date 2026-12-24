#pragma once

#include "operations/Operation.h"

namespace loom {

/// "transform.*": operations on the selected pixels of the active layer, or all
/// of them, and "transform.canvas...": operations on the whole design with all
/// layers and the selection.
void registerTransformOperations(OperationRegistry& registry);

/// The "Resampling" choice shared by operations and the free transform tool.
[[nodiscard]] ParamSpec resamplingParameter();

} // namespace loom
