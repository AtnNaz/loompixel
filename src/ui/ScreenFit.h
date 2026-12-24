#pragma once

#include <QObject>

namespace loom::ui {

/// Keeps windows that open from being larger than the screen, whose buttons one could
/// not reach. Install it on the application.
class ScreenFit final : public QObject {
    Q_OBJECT

public:
    using QObject::QObject;

    bool eventFilter(QObject* watched, QEvent* event) override;
};

} // namespace loom::ui
