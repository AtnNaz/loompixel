#pragma once

#include "application/Recovery.h"
#include "ui/ActionRegistry.h"
#include "ui/CanvasView.h"
#include "ui/MainWindow.h"

#include <QApplication>
#include <QDialog>
#include <QDir>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPointer>
#include <QPushButton>
#include <QSettings>
#include <QStandardPaths>
#include <QTest>
#include <QTimer>

#include <functional>
#include <memory>

// Qt waits five seconds, which is not enough where several tests share a slow
// computer. It only takes longer when a test fails.
#undef QTRY_VERIFY
#define QTRY_VERIFY(expression) QTRY_VERIFY_WITH_TIMEOUT(expression, 30000)
#undef QTRY_COMPARE
#define QTRY_COMPARE(computed, expected) QTRY_COMPARE_WITH_TIMEOUT(computed, expected, 30000)

namespace loom::test {

inline constexpr Rgba8 kInk{200, 10, 20, 255};

/// Base for tests that drive the real main window. Uses the CPU canvas, so it
/// runs without a screen, and separate settings and data folders. Each test
/// starts with a white 100 x 100 design at 400 % and the drawing colour kInk.
///
/// Derive with Q_OBJECT and call openWindow() from init(), closeWindow() from
/// cleanup() and prepareApplication() from initTestCase().
class UiTest : public QObject {
protected:
    std::unique_ptr<ui::MainWindow> m_window;

    static void prepareApplication()
    {
        QStandardPaths::setTestModeEnabled(true);
        QCoreApplication::setOrganizationName(QStringLiteral("LoomPixelTests"));
        // The same test may run at another scale at the same time.
        QCoreApplication::setApplicationName(QCoreApplication::applicationFilePath().section(u'/', -1) + qEnvironmentVariable("QT_SCALE_FACTOR"));
        qputenv("LOOMPIXEL_RENDERER", "cpu");
        // Left over from a test that crashed; the question about it would block.
        QDir(Recovery::defaultRoot()).removeRecursively();
    }
    void openWindow()
    {
        QSettings().clear();
        m_window = std::make_unique<ui::MainWindow>();
        m_window->resize(1360, 860); // independent of the size of the test screen
        m_window->show();
        QVERIFY(QTest::qWaitForWindowExposed(m_window.get()));
        m_window->addDocument(DocumentState::create({100, 100}, kWhite), QStringLiteral("Test"), QString());
        m_window->editor().setColor(kInk);
        viewport().setZoom(4.0);
        QVERIFY(viewport().view().visibleRect().contains(Rect{0, 0, 100, 100}));
    }
    void closeWindow() { m_window.reset(); }

    ui::CanvasViewport& viewport() { return m_window->currentView()->viewport(); }
    DocumentSession& session() { return *m_window->currentSession(); }
    Document& document() { return session().document(); }
    Rgba8 pixel(int x, int y) { return document().activeLayer()->pixels.pixel(x, y); }
    QAction* action(const char* id) { return m_window->findChild<QAction*>(QLatin1StringView(id)); }

    /// Widget position of the middle of a design pixel.
    QPoint at(int x, int y)
    {
        const PointF device = viewport().view().toDevice({x + 0.5, y + 0.5});
        const double scale = viewport().devicePixelRatioF();
        return QPointF(device.x / scale, device.y / scale).toPoint();
    }
    void click(Point p, Qt::KeyboardModifiers modifiers = {})
    {
        QTest::mouseClick(&viewport(), Qt::LeftButton, modifiers, at(p.x, p.y));
    }
    void drag(Point from, Point to, Qt::KeyboardModifiers modifiers = {})
    {
        // Sent directly: QTest::mouseMove would take the modifiers from the
        // keyboard and run the event loop in the middle of the stroke.
        QTest::mousePress(&viewport(), Qt::LeftButton, modifiers, at(from.x, from.y));
        for (const Point p : {Point{(from.x + to.x) / 2, (from.y + to.y) / 2}, to}) {
            QMouseEvent move(QEvent::MouseMove, at(p.x, p.y), viewport().mapToGlobal(at(p.x, p.y)), Qt::NoButton,
                             Qt::LeftButton, modifiers);
            QApplication::sendEvent(&viewport(), &move);
        }
        QTest::mouseRelease(&viewport(), Qt::LeftButton, modifiers, at(to.x, to.y));
    }

    /// Presses a button of the message box that is about to open.
    static void answerNextQuestion(QMessageBox::StandardButton button)
    {
        QTimer::singleShot(0, qApp, [button] {
            auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
            QVERIFY(box);
            box->button(button)->click();
        });
    }
    /// Calls `use` with the modal dialog that is about to open; close it there. Waits
    /// for one that opens after some work in the background.
    static void withNextDialog(std::function<void(QDialog&)> use, int attempts = 1000)
    {
        QTimer::singleShot(attempts == 1000 ? 0 : 10, qApp, [use = std::move(use), attempts] {
            auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
            if (!dialog && attempts > 0) {
                withNextDialog(use, attempts - 1);
                return;
            }
            QVERIFY(dialog);
            const QPointer<QDialog> guard = dialog;
            use(*dialog);
            // A failed check returns early; an open dialog would then block the
            // test until it times out.
            if (guard && guard->isVisible() && QTest::currentTestFailed())
                guard->reject();
        });
    }
    /// Runs an operation and waits until its result has been applied.
    void runOperation(const std::string& id, const ParamSet& parameters)
    {
        m_window->runOperation(id, parameters);
        QTRY_VERIFY(!m_window->operations().isRunning());
    }
};

} // namespace loom::test
