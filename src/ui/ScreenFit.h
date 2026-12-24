#pragma once

#include <QObject>

#include <functional>

class QWidget;

namespace loom::ui {

/// Keeps windows that open from being larger than the screen, whose buttons one could
/// not reach. Install it on the application.
class ScreenFit final : public QObject {
    Q_OBJECT

public:
    using QObject::QObject;

    bool eventFilter(QObject* watched, QEvent* event) override;
};

/// Calls `then` when the widget comes to a screen of another scale. Its size in points
/// stays the same then, so there is no resize event, but its size in pixels does not.
void onScreenScaleChange(QWidget& widget, std::function<void()> then);

} // namespace loom::ui
