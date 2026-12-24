#pragma once

#include "macros/Macro.h"

#include <QString>

#include <vector>

namespace loom {

/// A workflow that comes with the program. It can be run and copied, but not
/// changed.
struct MacroTemplate {
    QString id;
    Macro macro;
};

/// In the user's language. The ids start with "template.", which no id in the
/// library does.
[[nodiscard]] std::vector<MacroTemplate> macroTemplates();

} // namespace loom
