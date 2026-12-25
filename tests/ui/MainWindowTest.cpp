#include "ui/UiTest.h"

#include "fileio/ImageFile.h"
#include "ui/ActionRegistry.h"
#include "ui/CanvasView.h"
#include "ui/ColorPanel.h"
#include "ui/DesignPanel.h"
#include "ui/MainWindow.h"
#include "ui/ShortcutDialog.h"
#include "ui/features/OverviewPanel.h"

#include <QFileDialog>
#include <QLineEdit>
#include <QListView>
#include <QApplication>
#include <QDialogButtonBox>
#include <QDockWidget>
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

#include <cmath>

using namespace loom;
using namespace loom::ui;
using namespace Qt::StringLiterals;

using loom::test::kInk;

class MainWindowTest final : public loom::test::UiTest {
    Q_OBJECT

private Q_SLOTS:
    void initTestCase() { prepareApplication(); }
    void init() { openWindow(); }
    void cleanup() { closeWindow(); }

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
        QCOMPARE(m_window->editor().color(), kInk);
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
        QVERIFY(std::abs(viewport().view().origin().x - before.x - 30 * scale) <= 1.0);
        QVERIFY(std::abs(viewport().view().origin().y - before.y + 10 * scale) <= 1.0);
        QVERIFY(!document().isModified());
    }

    void historyGoesBackAndForward()
    {
        auto* dock = m_window->findChild<QDockWidget*>(u"panel.history"_s);
        QVERIFY(dock);
        dock->show();
        dock->raise();
        auto* list = m_window->findChild<QListView*>(u"historyList"_s);
        QVERIFY(list);
        QTRY_VERIFY(list->isVisible());
        QCOMPARE(list->model()->rowCount(), 1);
        for (const int y : {10, 20, 30})
            drag({10, y}, {30, y});
        QCOMPARE(list->model()->rowCount(), 4);
        QCOMPARE(list->currentIndex().row(), 3);
        const auto clickRow = [list](int row) {
            QTest::mouseClick(list->viewport(), Qt::LeftButton, {}, list->visualRect(list->model()->index(row, 0)).center());
        };
        clickRow(1);
        QCOMPARE(pixel(20, 10), kInk);
        QCOMPARE(pixel(20, 20), kWhite);
        QCOMPARE(pixel(20, 30), kWhite);
        clickRow(3);
        QCOMPARE(pixel(20, 30), kInk);
        clickRow(0);
        QCOMPARE(pixel(20, 10), kWhite);
        // A path that is not finished is given up on the way to an undone step, and
        // becomes a step of its own on the way back.
        action("tools.path")->trigger();
        click({50, 50});
        click({90, 50});
        clickRow(2);
        QCOMPARE(list->model()->rowCount(), 4);
        QCOMPARE(pixel(20, 20), kInk);
        QCOMPARE(pixel(70, 50), kWhite);
        click({50, 50});
        click({90, 50});
        clickRow(1);
        QCOMPARE(list->model()->rowCount(), 4); // the third stroke gave way to the path
        QCOMPARE(pixel(20, 10), kInk);
        QCOMPARE(pixel(70, 50), kWhite);
        clickRow(3);
        QCOMPARE(pixel(70, 50), kInk);
        clickRow(0);
        action("tools.pencil")->trigger();
        drag({10, 40}, {30, 40}); // what was undone is gone
        QCOMPARE(list->model()->rowCount(), 2);
        m_window->addDocument(DocumentState::create({10, 10}, kWhite), u"Other"_s, QString());
        QCOMPARE(list->model()->rowCount(), 1);
    }

    void overviewShowsAndMovesTheView()
    {
        auto* dock = m_window->findChild<QDockWidget*>(u"panel.overview"_s);
        QVERIFY(dock);
        dock->show();
        dock->raise();
        auto* overview = m_window->findChild<OverviewPanel*>();
        QVERIFY(overview);
        QTRY_VERIFY(!overview->picture().isNull());
        drag({10, 80}, {60, 80});
        const auto colorAt = [overview](int x, int y) {
            const QImage image = overview->picture();
            return image.pixelColor(x * image.width() / 100, y * image.height() / 100);
        };
        QTRY_VERIFY(colorAt(30, 80).green() < 160);
        QCOMPARE(colorAt(30, 20), QColor(Qt::white));

        viewport().setZoom(32.0);
        const QRectF whole = overview->designRect();
        QVERIFY(overview->frame().width() < whole.width());
        const QPoint target = (whole.topLeft() + QPointF(0.75 * whole.width(), 0.25 * whole.height())).toPoint();
        QTest::mouseClick(overview, Qt::LeftButton, {}, target);
        QVERIFY(overview->frame().contains(target));
        const Rect seen = viewport().view().visibleRect();
        QVERIFY(std::abs(seen.x + seen.width / 2 - 75) <= 3);
        QVERIFY(std::abs(seen.y + seen.height / 2 - 25) <= 3);

        m_window->addDocument(DocumentState::create({10, 40}, kBlack), u"Other"_s, QString());
        QTRY_COMPARE(overview->picture().size(), QSize(10, 40));
    }

    void logsAreSavedInOneFile()
    {
        const QTemporaryDir directory;
        const QString path = directory.filePath(u"günlük.txt"_s);
        QTimer::singleShot(0, qApp, [path] {
            auto* dialog = qobject_cast<QFileDialog*>(QApplication::activeModalWidget());
            QVERIFY(dialog);
            QVERIFY(dialog->selectedFiles().value(0).contains(u"LoomPixel-log-"_s));
            dialog->selectFile(path);
            QMetaObject::invokeMethod(dialog, "accept");
        });
        action("help.saveLogs")->trigger();
        QFile file(path);
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QByteArray text = file.readAll();
        QVERIFY2(text.contains("Canvas 100 x 100 px, drawn with CPU"), text.constData());
        QVERIFY(text.contains("Screen "));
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
        m_window->addDocument(DocumentState::create({10, 10}, kWhite), u"Second"_s, QString());
        m_window->addDocument(DocumentState::create({10, 10}, kWhite), u"Third"_s, QString());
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
        m_window->addDocument(DocumentState::create({10, 10}, kWhite), u"Second"_s, QString());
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

    void plusAndMinusZoomWithoutControl()
    {
        m_window->activateWindow();
        viewport().setFocus();
        QTRY_VERIFY(viewport().hasFocus());
        const double before = viewport().view().zoom();
        QTest::keyClick(&viewport(), Qt::Key_Plus);
        QVERIFY(viewport().view().zoom() > before);
        QTest::keyClick(&viewport(), Qt::Key_Minus);
        QCOMPARE(viewport().view().zoom(), before);
        QTest::keyClick(&viewport(), Qt::Key_Plus, Qt::KeypadModifier);
        QVERIFY(viewport().view().zoom() > before);
        QTest::keyClick(&viewport(), Qt::Key_Minus, Qt::KeypadModifier);
        QCOMPARE(viewport().view().zoom(), before);

        // In a text field they are ordinary characters.
        QLineEdit field(m_window.get());
        field.show();
        field.setFocus();
        QTRY_VERIFY(field.hasFocus());
        QTest::keyClicks(&field, u"a+b-c"_s);
        QCOMPARE(field.text(), u"a+b-c"_s);
        QCOMPARE(viewport().view().zoom(), before);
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
        const QList<QKeySequence> expected{QKeySequence(Qt::CTRL | Qt::Key_7), QKeySequence(Qt::Key_Equal)};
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
        m_window->openPaths({u"/nowhere/missing.loompixel"_s});
        QTRY_VERIFY(!m_window->findChildren<QMessageBox*>().isEmpty());
        m_window->findChild<QMessageBox*>()->close();
        QTRY_VERIFY(m_window->findChildren<QMessageBox*>().isEmpty());
        QCOMPARE(m_window->findChild<QTabWidget*>()->count(), 1);
    }
};

QTEST_MAIN(MainWindowTest)
#include "MainWindowTest.moc"
