#pragma once

#include <QIcon>
#include <QString>

namespace loom::ui {

/// Loads assets/icons/<name>.svg, drawn in the current palette's text colour.
/// Request icons again after the theme changes.
[[nodiscard]] QIcon themedIcon(const QString& name);

} // namespace loom::ui
