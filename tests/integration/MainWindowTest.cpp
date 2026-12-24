#include "fileio/ImageFile.h"
#include "ui/ActionRegistry.h"
#include "ui/CanvasView.h"
#include "ui/ColorPanel.h"
#include "ui/DesignPanel.h"
#include "ui/MainWindow.h"
#include "ui/ShortcutDialog.h"

#include <QApplication>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QKeySequenceEdit>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPushButton>
#include <QSettings>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTabWidget>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>
#include <QTreeWidget>

using namespace loom;
using namespace loom::ui;
using namespace Qt::StringLiterals;

namespace {
constexpr Rgba8 kInk{200, 10, 20, 255};
}

/// Drives the real main window with the CPU canvas, so it runs without a screen.
class MainWindowTest final : public QObject {
    Q_OBJECT

private:
    std::unique_ptr<MainWindow> m_window;

    CanvasViewport& viewport() { return m_window->currentView()->viewport(); }
    Document& document() { return m_window->currentSession()->document(); }
    Rgba8 pixel(int x, int y) { return document().activeLayer()->pixels.pixel(x, y); }
    QAction* action(const char* id) { return m_window->findChild<QAction*>(QLatin1StringView(id)); }

    /// Widget position of the middle of a design pixel.
    QPoint at(int x, int y)
    {
        const PointF device = viewport().view().toDevice({x + 0.5, y + 0.5});
        const double scale = viewport().devicePixelRatioF();
        return QPointF(device.x / scale, device.y / scale).toPoint();
    }
    void drag(Point from, Point to)
    {
        QTest::mousePress(&viewport(), Qt::LeftButton, {}, at(from.x, from.y));
        QTest::mouseMove(&viewport(), at((from.x + to.x) / 2, (from.y + to.y) / 2));
        QTest::mouseMove(&viewport(), at(to.x, to.y));
        QTest::mouseRelease(&viewport(), Qt::LeftButton, {}, at(to.x, to.y));
    }
    static void answerNextQuestion(QMessageBox::StandardButton button)
    {
        QTimer::singleShot(0, qApp, [button] {
            auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
            QVERIFY(box);
            box->button(button)->click();
        });
    }

private Q_SLOTS:
    void initTestCase()
    {
        QStandardPaths::setTestModeEnabled(true);
        QCoreApplication::setOrganizationName(u"LoomPixelTests"_s);
        QCoreApplication::setApplicationName(u"LoomPixelTests"_s);
        qputenv("LOOMPIXEL_RENDERER", "cpu");
    }
    void init()
    {
        QSettings().clear();
        m_window = std::make_unique<MainWindow>();
        m_window->resize(1360, 860); // independent of the size of the test screen
        m_window->show();
        QVERIFY(QTest::qWaitForWindowExposed(m_window.get()));
        m_window->addDocument(DocumentState::create({100, 100}, kWhite), u"Test"_s);
        m_window->editor().setColor(kInk);
        viewport().setZoom(4.0);
        QVERIFY(viewport().view().visibleCanvasRect().contains(Rect{0, 0, 100, 100}));
    }
    void cleanup() { m_window.reset(); }

    void pencilDrawsWhereTheCursorIs()
    {
        drag({10, 20}, {30, 20});
        for (int x = 0; x < 100; ++x)
            QCOMPARE(pixel(x, 20) == kInk, x >= 10 && x <= 30);
        QVERIFY(document().isModified());
        // The screen shows it, too.
        const QImage shown = viewport().grab().toImage();
        QCOMPARE(shown.pixelColor(QPointF(at(20, 20)).toPoint() * shown.devicePixelRatio()), QColor(200, 10, 20));
    }

    void undoAndRedoActionsFollowTheDocument()
    {
        QVERIFY(!action("edit.undo")->isEnabled());
        drag({10, 20}, {30, 20});
        QVERIFY(action("edit.undo")->isEnabled());
        action("edit.undo")->trigger();
        QCOMPARE(pixel(20, 20), kWhite);
        QVERIFY(!action("edit.undo")->isEnabled());
        QVERIFY(action("edit.redo")->isEnabled());
        action("edit.redo")->trigger();
        QCOMPARE(pixel(20, 20), kInk);
    }

    void eraserAndPickerWork()
    {
        drag({10, 20}, {30, 20});
        action("tools.eraser")->trigger();
        QTest::mouseClick(&viewport(), Qt::LeftButton, {}, at(20, 20));
        QCOMPARE(pixel(20, 20), kTransparent);
        action("tools.picker")->trigger();
        m_window->editor().setColor(kBlack);
        QTest::mouseClick(&viewport(), Qt::LeftButton, {}, at(12, 20));
        QCOMPARE(m_window->editor().toolSettings().color, kInk);
    }

    void escapeCancelsAStroke()
    {
        QTest::mousePress(&viewport(), Qt::LeftButton, {}, at(5, 5));
        QTest::mouseMove(&viewport(), at(50, 50));
        QCOMPARE(pixel(5, 5), kInk);
        QTest::keyClick(&viewport(), Qt::Key_Escape);
        QCOMPARE(pixel(5, 5), kWhite);
        QTest::mouseRelease(&viewport(), Qt::LeftButton, {}, at(50, 50));
        QVERIFY(!document().isModified());
    }

    void handAndMiddleButtonPanWithoutDrawing()
    {
        action("tools.hand")->trigger();
        const Point before = viewport().view().origin();
        QTest::mousePress(&viewport(), Qt::LeftButton, {}, QPoint(100, 100));
        QTest::mouseMove(&viewport(), QPoint(130, 90));
        QTest::mouseRelease(&viewport(), Qt::LeftButton, {}, QPoint(130, 90));
        const double scale = viewport().devicePixelRatioF();
        QCOMPARE(viewport().view().origin().x - before.x, qRound(30 * scale));
        QCOMPARE(viewport().view().origin().y - before.y, qRound(-10 * scale));
        QVERIFY(!document().isModified());
    }

    void gpuAndCpuCanBeSwitchedWhileOpen()
    {
        // Offscreen there is no GPU: the canvas has to fall back by itself.
        m_window->editor().setGpuEnabled(true);
        QTRY_COMPARE(viewport().backendName(), u"CPU"_s);
        drag({10, 20}, {30, 20});
        QCOMPARE(pixel(20, 20), kInk);
    }

    void canvasSurvivesResizingTheDocument()
    {
        QVERIFY(document().resizeCanvas({37, 211}, {-5, 20}));
        QCoreApplication::processEvents();
        (void)viewport().grab();
        QVERIFY(document().undo());
        (void)viewport().grab();
        QCOMPARE(viewport().view().canvas(), (Size{100, 100}));
    }

    void saveAndReopen()
    {
        const QTemporaryDir directory;
        const QString path = directory.filePath(u"test.loompixel"_s);
        drag({10, 20}, {30, 20});
        m_window->currentSession()->setFilePath(path);
        action("file.save")->trigger();
        QTRY_VERIFY(!document().isModified());
        action("file.close")->trigger();
        QVERIFY(!m_window->currentSession());

        m_window->openPaths({path});
        QTRY_VERIFY(m_window->currentSession());
        QCOMPARE(pixel(20, 20), kInk);
        QCOMPARE(m_window->currentSession()->filePath(), path);

        m_window->openPaths({path}); // already open: only shown
        QTest::qWait(50);
        QCOMPARE(m_window->findChild<QTabWidget*>()->count(), 1);
    }

    void closingAModifiedDocumentAsks()
    {
        drag({10, 20}, {30, 20});
        answerNextQuestion(QMessageBox::Cancel);
        action("file.close")->trigger();
        QVERIFY(m_window->currentSession());
        answerNextQuestion(QMessageBox::Discard);
        action("file.close")->trigger();
        QVERIFY(!m_window->currentSession());
    }

    void quittingSavesModifiedDocumentsFirst()
    {
        const QTemporaryDir directory;
        const QString path = directory.filePath(u"quit.loompixel"_s);
        drag({10, 20}, {30, 20});
        m_window->currentSession()->setFilePath(path);
        QTimer::singleShot(20, qApp, [] {
            auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
            QVERIFY(box);
            box->button(QMessageBox::Save)->click();
        });
        m_window->close();
        QVERIFY(m_window->isVisible());
        QTRY_VERIFY(!m_window->isVisible());
        const auto saved = project::load(path);
        QVERIFY(saved.ok());
        QCOMPARE(saved.value().state.layers[0].pixels.pixel(20, 20), kInk);
    }

    void drawingDuringAClosingSaveIsNotLost()
    {
        const QTemporaryDir directory;
        m_window->currentSession()->setFilePath(directory.filePath(u"busy.loompixel"_s));
        drag({10, 20}, {30, 20});
        answerNextQuestion(QMessageBox::Save);
        action("file.close")->trigger();
        QVERIFY(m_window->currentSession()->isSaving());
        drag({10, 40}, {30, 40});
        bool askedAgain = false;
        QTimer watcher;
        connect(&watcher, &QTimer::timeout, this, [&] {
            if (auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget())) {
                askedAgain = true;
                box->button(QMessageBox::Cancel)->click();
            }
        });
        watcher.start(5);
        QTRY_VERIFY(askedAgain);
        QVERIFY(m_window->currentSession());
        QCOMPARE(pixel(20, 40), kInk);
    }

    void aStrokeHeldDuringAClosingSaveIsNotLost()
    {
        const QTemporaryDir directory;
        m_window->currentSession()->setFilePath(directory.filePath(u"held.loompixel"_s));
        drag({10, 20}, {30, 20});
        answerNextQuestion(QMessageBox::Save);
        action("file.close")->trigger();
        QVERIFY(m_window->currentSession()->isSaving());
        QTest::mousePress(&viewport(), Qt::LeftButton, {}, at(10, 60));
        bool askedAgain = false;
        QTimer watcher;
        connect(&watcher, &QTimer::timeout, this, [&] {
            if (auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget())) {
                askedAgain = true;
                box->button(QMessageBox::Cancel)->click();
            }
        });
        watcher.start(5);
        QTRY_VERIFY(askedAgain);
        QVERIFY(m_window->currentSession());
        QCOMPARE(pixel(10, 60), kInk);
        QTest::mouseRelease(&viewport(), Qt::LeftButton, {}, at(10, 60));
    }

    void cancellingQuitKeepsEveryDocument()
    {
        drag({10, 20}, {30, 20});
        m_window->addDocument(DocumentState::create({10, 10}, kWhite), u"Second"_s);
        m_window->addDocument(DocumentState::create({10, 10}, kWhite), u"Third"_s);
        QTimer::singleShot(20, qApp, [] {
            auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
            QVERIFY(box);
            box->button(QMessageBox::Cancel)->click();
        });
        m_window->close();
        QTest::qWait(60);
        QVERIFY(m_window->isVisible());
        QCOMPARE(m_window->findChild<QTabWidget*>()->count(), 3);

        // A second attempt asks again and can succeed.
        QTimer::singleShot(20, qApp, [] {
            auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
            QVERIFY(box);
            box->button(QMessageBox::Discard)->click();
        });
        m_window->close();
        QTRY_VERIFY(!m_window->isVisible());
    }

    void windowCanBeDestroyedWithSeveralDocuments()
    {
        m_window->addDocument(DocumentState::create({10, 10}, kWhite), u"Second"_s);
        m_window->findChild<QTabWidget*>()->setCurrentIndex(0);
        m_window.reset(); // must not crash
    }

    void aLostMouseReleaseEndsTheStroke()
    {
        QTest::mousePress(&viewport(), Qt::LeftButton, {}, at(5, 5));
        // A dialog swallowed the release: the next move has no button.
        QMouseEvent move(QEvent::MouseMove, at(60, 60), viewport().mapToGlobal(at(60, 60)), Qt::NoButton,
                         Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(&viewport(), &move);
        QVERIFY(!viewport().isInteracting());
        QCOMPARE(pixel(5, 5), kInk);
        QCOMPARE(pixel(40, 40), kWhite);
        QTest::mouseRelease(&viewport(), Qt::LeftButton, {}, at(60, 60));
    }

    void typedDensityIsAppliedBeforeSaving()
    {
        const QTemporaryDir directory;
        const QString path = directory.filePath(u"density.loompixel"_s);
        m_window->currentSession()->setFilePath(path);
        auto* box = m_window->findChild<DesignPanel*>()->findChildren<QDoubleSpinBox*>().constFirst();
        box->setFocus();
        box->selectAll();
        QTest::keyClicks(box, u"77"_s);
        action("file.save")->trigger();
        QTRY_VERIFY(!m_window->currentSession()->isSaving());
        const auto saved = project::load(path);
        QVERIFY(saved.ok());
        QVERIFY(qAbs(saved.value().state.properties.pixelsPerInchX - 77 * 2.54) < 0.01);
    }

    void openingAFileTwiceAtOnceGivesOneTab()
    {
        const QTemporaryDir directory;
        const QString path = directory.filePath(u"twice.loompixel"_s);
        QVERIFY(project::save(DocumentState::create({50, 50}, kWhite), path).ok());
        m_window->openPaths({path, path});
        m_window->openPaths({path});
        QTRY_COMPARE(m_window->findChild<QTabWidget*>()->count(), 2);
        QTest::qWait(50);
        QCOMPARE(m_window->findChild<QTabWidget*>()->count(), 2);
    }

    void visitingAShortcutKeepsItsAlternatives()
    {
        ShortcutDialog dialog(m_window->actionRegistry());
        dialog.show();
        auto* list = dialog.findChild<QTreeWidget*>();
        auto* editor = dialog.findChild<QKeySequenceEdit*>();
        list->setCurrentItem(list->findItems(u"Zoom In"_s, Qt::MatchExactly).value(0));
        editor->setFocus();
        QTest::keyPress(editor, Qt::Key_Control, Qt::ControlModifier);
        list->setFocus();
        editor->setKeySequence(QKeySequence(Qt::CTRL | Qt::Key_7));
        dialog.accept();
        const QList<QKeySequence> expected{QKeySequence(Qt::CTRL | Qt::Key_7), QKeySequence(Qt::CTRL | Qt::Key_Equal)};
        QCOMPARE(action("view.zoomIn")->shortcuts(), expected);
    }

    void paletteEditsAreUndoable()
    {
        auto* panel = m_window->findChild<ColorPanel*>();
        const auto count = document().state().palette.entries.size();
        panel->addCurrentColor();
        QCOMPARE(document().state().palette.entries.size(), count + 1);
        panel->addCurrentColor(); // no duplicates
        QCOMPARE(document().state().palette.entries.size(), count + 1);
        QVERIFY(document().undo());
        QCOMPARE(document().state().palette.entries.size(), count);
    }

    void everyActionIsReachableAndNamed()
    {
        QSet<QString> ids;
        for (const auto& entry : m_window->actionRegistry().entries()) {
            QVERIFY2(!entry.name.isEmpty(), qPrintable(entry.id));
            QVERIFY2(!ids.contains(entry.id), qPrintable(entry.id));
            ids << entry.id;
            QVERIFY2(!entry.action->associatedObjects().isEmpty(), qPrintable(entry.id));
            if (!entry.iconName.isEmpty())
                QVERIFY2(!entry.action->icon().isNull(), qPrintable(entry.id));
        }
    }

    void defaultShortcutsDoNotConflict()
    {
        ShortcutDialog dialog(m_window->actionRegistry());
        QVERIFY(dialog.findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok)->isEnabled());
    }

    void changedShortcutsArePersistent()
    {
        ActionRegistry& registry = m_window->actionRegistry();
        action("tools.pencil")->setShortcut(QKeySequence(Qt::Key_P));
        action("tools.hand")->setShortcuts(QList<QKeySequence>{});
        QSettings settings;
        registry.saveShortcuts(settings);
        QCOMPARE(settings.allKeys().filter(u"shortcuts/"_s).size(), 2);
        MainWindow second;
        QCOMPARE(second.findChild<QAction*>(u"tools.pencil"_s)->shortcut(), QKeySequence(Qt::Key_P));
        QVERIFY(second.findChild<QAction*>(u"tools.hand"_s)->shortcut().isEmpty());
        QCOMPARE(second.findChild<QAction*>(u"tools.eraser"_s)->shortcut(), QKeySequence(Qt::Key_E));
    }

    void unreadableFilesReportAnError()
    {
        QTimer::singleShot(200, qApp, [] {
            for (QWidget* widget : QApplication::topLevelWidgets()) {
                if (auto* box = qobject_cast<QMessageBox*>(widget))
                    box->close();
            }
        });
        m_window->openPaths({u"/nowhere/missing.loompixel"_s});
        QTRY_VERIFY(!m_window->findChildren<QMessageBox*>().isEmpty());
        QTRY_VERIFY(m_window->findChildren<QMessageBox*>().isEmpty());
        QCOMPARE(m_window->findChild<QTabWidget*>()->count(), 1);
    }
};

QTEST_MAIN(MainWindowTest)
#include "MainWindowTest.moc"
