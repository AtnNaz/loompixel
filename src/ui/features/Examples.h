#pragma once

#include "document/DocumentState.h"

namespace loom::ui {

// Small designs that are ready for the weaving functions, to try them with. Densities,
// weaves and yarns are chosen for that and come from no mill.

/// Six colours that five frames can weave, as two of them lie side by side.
[[nodiscard]] DocumentState exampleCarpet();
/// Two layers that change places in the figure.
[[nodiscard]] DocumentState exampleDoubleCloth();

} // namespace loom::ui
