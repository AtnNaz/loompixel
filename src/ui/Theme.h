#pragma once

#include <QString>

namespace loom::ui {

enum class Theme { System, Light, Dark };

[[nodiscard]] QString themeName(Theme theme); ///< identifier used in settings
[[nodiscard]] Theme themeFromName(const QString& name);

/// Applies style and palette to the whole application.
void applyTheme(Theme theme);
[[nodiscard]] bool isDarkThemeActive();

} // namespace loom::ui
