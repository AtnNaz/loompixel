#pragma once

#include "tools/Tool.h"

namespace loom::drawing {

/// Line, rectangles, ellipses, polygon and star.
void registerShapeTools(ToolRegistry& registry);
/// Bézier path, curve through points and freehand line.
void registerPathTools(ToolRegistry& registry);

} // namespace loom::drawing
