#pragma once

#include "operations/Operation.h"

namespace loom {

/// Adds the layer commands, "layer.new" and so on. They work on the active
/// layer, because ids mean nothing in another design a macro is used on.
void registerLayerOperations(OperationRegistry& registry);

} // namespace loom
