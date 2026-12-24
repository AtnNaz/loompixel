#pragma once

#include "tools/Tool.h"

namespace loom::drawing {

/// A pencil that repeats every stroke mirrored or turned about a centre.
[[nodiscard]] ToolDescriptor symmetryPencilTool();

} // namespace loom::drawing
