#pragma once

#include "colors/Color.h"

#include <QIcon>
#include <QSize>

#include <vector>

class QWidget;

namespace loom::ui {

/// Colours side by side in one strip, each at least two pixels wide: as many as
/// fit. Semi-transparent colours are shown on a light pattern. Selected rows of a
/// list show the same colours, which Qt would tint otherwise.
[[nodiscard]] QIcon colorStrip(const std::vector<Rgba8>& colors, QSize size, const QWidget& widget);
[[nodiscard]] QIcon colorIcon(Rgba8 color, const QWidget& widget);

} // namespace loom::ui
