#pragma once

#include <QString>

#include <string>

namespace loom::ui {

/// Names of layers, groups and palettes that the engine made up, such as "Layer 3" or
/// "Background copy 2", in the language of the interface. Other names stay as they are.
/// Only for showing: the design keeps the English name, so that it does not depend on
/// the language it was made in.
[[nodiscard]] QString shownName(const std::string& name);

} // namespace loom::ui
