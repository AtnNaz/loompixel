#include "ui/ScreenFit.h"

#include <QEvent>
#include <QScreen>
#include <QWidget>

namespace loom::ui {

bool ScreenFit::eventFilter(QObject* watched, QEvent* event)
{
    if (event->type() == QEvent::Show && !event->spontaneous() && watched->isWidgetType()) {
        auto* window = static_cast<QWidget*>(watched);
        const Qt::WindowType type = window->windowType();
        // The main window looks after itself.
        const bool isFree = !window->inherits("QMainWindow") && (type == Qt::Window || type == Qt::Dialog || type == Qt::Sheet);
        if (window->isWindow() && isFree && window->screen() && !(window->windowState() & (Qt::WindowMaximized | Qt::WindowFullScreen))) {
            // The frame is not known before the window is shown for the first time.
            constexpr QSize kFrame{16, 40};
            const QSize room = window->screen()->availableGeometry().size() - kFrame;
            if (window->width() > room.width() || window->height() > room.height())
                window->resize(window->size().boundedTo(room).expandedTo(window->minimumSize()));
        }
    }
    return QObject::eventFilter(watched, event);
}

} // namespace loom::ui
