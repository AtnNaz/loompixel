#pragma once

#include "tools/Tool.h"

namespace loom::drawing {

/// Paints with a soft, elliptical tip. Overlapping dabs of one stroke do not
/// add up: the stroke is blended with the design once.
[[nodiscard]] ToolDescriptor softBrushTool();

} // namespace loom::drawing
