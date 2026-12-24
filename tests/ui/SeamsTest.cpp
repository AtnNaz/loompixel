#include "ui/UiTest.h"

#include "fileio/ProjectFile.h"
#include "ui/ColorPanel.h"

#include <QDockWidget>
#include <QSpinBox>
#include <QTabWidget>
#include <QTemporaryDir>

#include <atomic>
#include <chrono>
#include <thread>

using namespace loom;
using namespace Qt::StringLiterals;
using loom::test::kInk;

/// Where features meet: tools, panels, saving and running operations.
class SeamsTest final : public test::UiTest {
    Q_OBJECT

private Q_SLOTS:
    void initTestCase() { prepareApplication(); }
    void init() { openWindow(); }
    void cleanup() { closeWindow(); }

    void panelEditsKeepAPendingTransform()
    {
        DocumentState state = document().snapshot();
        state.layers[0].pixels.fill(kTransparent);
        for (int y = 40; y < 50; ++y)
            state.layers[0].pixels.fillSpan(y, 40, 50, kBlack);
        QVERIFY(document().apply(state, "Square"));
        action("tools.transform")->trigger();
        QVERIFY(viewport().isInteracting());
        drag({45, 45}, {65, 45});
        m_window->findChild<ui::ColorPanel*>()->addCurrentColor();
        QCOMPARE(pixel(65, 45), kBlack);
        QCOMPARE(pixel(42, 45), kTransparent);
        QVERIFY(document().state().palette.indexOf(kInk));
    }

    void savingUnderTheNameOfAnOpenDesignIsRefused()
    {
        const QTemporaryDir directory;
        const QString path = directory.filePath(u"open.loompixel"_s);
        session().setFilePath(path);
        DocumentSession* second = m_window->addDocument(DocumentState::create({10, 10}, kInk), u"Second"_s, QString());
        // The native dialog cannot be driven; this is the check behind it.
        QVERIFY(m_window->isOpenElsewhere(path, second));
        QVERIFY(!m_window->isOpenElsewhere(directory.filePath(u"other.loompixel"_s), second));
        QVERIFY(!m_window->isOpenElsewhere(QString(), second));
    }

    void typedNumbersAreAppliedBeforeSaving()
    {
        const QTemporaryDir directory;
        const QString path = directory.filePath(u"typed.loompixel"_s);
        session().setFilePath(path);
        action("rapport.columnOffset")->trigger();
        auto* dock = m_window->findChild<QDockWidget*>(u"panel.rapport"_s);
        dock->raise();
        m_window->activateWindow();
        QSpinBox* offset = nullptr;
        for (QSpinBox* box : dock->findChildren<QSpinBox*>()) {
            if (box->isEnabled() && box->suffix().contains(u"px"_s))
                offset = box;
        }
        QVERIFY(offset);
        offset->setFocus();
        QTRY_VERIFY(offset->hasFocus());
        offset->selectAll();
        QTest::keyClicks(offset, u"25"_s);
        action("file.save")->trigger();
        QTRY_VERIFY(!session().isSaving() && !document().isModified());
        QCOMPARE(project::load(path).value().state.rapport.shift, 25);
    }

    void closingWaitsForARunningOperation()
    {
        static std::atomic<bool> release;
        release = false;
        Operation slow;
        slow.id = "test.slow";
        slow.label = "Slow";
        slow.run = [](DocumentState state, const ParamSet&, const OperationContext&) -> Result<DocumentState> {
            while (!release)
                std::this_thread::sleep_for(std::chrono::milliseconds(5));
            state.layers[0].pixels.fill(kInk);
            return state;
        };
        m_window->operations().registry().add(slow);
        m_window->runOperation("test.slow", {});
        QVERIFY(session().isBusy());
        action("file.close")->trigger();
        QCoreApplication::processEvents();
        QVERIFY(m_window->currentSession());

        // Its result is an unsaved change, so there has to be a question.
        bool asked = false;
        QTimer watcher;
        connect(&watcher, &QTimer::timeout, this, [&] {
            if (auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget())) {
                asked = true;
                box->button(QMessageBox::Cancel)->click();
            }
        });
        watcher.start(5);
        release = true;
        QTRY_VERIFY(asked);
        QVERIFY(m_window->currentSession());
        QCOMPARE(pixel(1, 1), kInk);
    }
};

QTEST_MAIN(SeamsTest)
#include "SeamsTest.moc"
