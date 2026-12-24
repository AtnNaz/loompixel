#pragma once

#include "colors/Color.h"
#include "operations/Operation.h"
#include "tools/Tool.h"

#include <functional>

namespace loom {

/// Rectangle, ellipse, lasso, polygon and magic wand.
void registerSelectionTools(ToolRegistry& registry);

/// Everything the menus do to a selection and to selected pixels. If
/// `drawingColor` is given, it proposes the colour for the dialogs.
void registerSelectionOperations(OperationRegistry& registry, std::function<Rgba8()> drawingColor = {});

} // namespace loom
