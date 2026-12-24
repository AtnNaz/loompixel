#pragma once

#include "colors/Palette.h"

#include <QString>

#include <string>

namespace loom::ui {

/// Names of layers, groups and palettes that the engine made up, such as "Layer 3" or
/// "Background copy 2", in the language of the interface. Other names stay as they are.
/// Only for showing: the design keeps the English name, so that it does not depend on
/// the language it was made in.
[[nodiscard]] QString shownName(const std::string& name);

/// A colour with the name it has in a palette, such as "Indigo (#223A66)"; the code
/// alone if it has none. The name is that of the opaque colour.
[[nodiscard]] QString colorLabel(const Palette& palette, Rgba8 color);

} // namespace loom::ui
