#include "ui/ScreenFit.h"

#include <QEvent>
#include <QScreen>
#include <QWidget>

#include <utility>

namespace loom::ui {

namespace {

class ScaleWatcher final : public QObject {
public:
    ScaleWatcher(QWidget& widget, std::function<void()> then) : QObject(&widget), m_then(std::move(then)) { widget.installEventFilter(this); }

    bool eventFilter(QObject* watched, QEvent* event) override
    {
        if (event->type() == QEvent::DevicePixelRatioChange)
            m_then();
        return QObject::eventFilter(watched, event);
    }

private:
    std::function<void()> m_then;
};

} // namespace

void onScreenScaleChange(QWidget& widget, std::function<void()> then) { new ScaleWatcher(widget, std::move(then)); }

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
