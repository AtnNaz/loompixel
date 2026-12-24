#include "ui/UiTest.h"

#include "ui/ParamForm.h"

#include <QDoubleSpinBox>
#include <QImage>
#include <QKeySequence>
#include <QMenu>
#include <QSet>
#include <QStatusBar>
#include <QSpinBox>

using namespace loom;
using namespace loom::ui;
using namespace Qt::StringLiterals;

using loom::test::kInk;

/// Transformations through the real window: menus, keys, dialogs and tools.
class TransformTest final : public loom::test::UiTest {
    Q_OBJECT

private:
    /// A filled rectangle in the ink colour on a transparent layer, selected.
    void selectRectangle(const Rect& rect)
    {
        DocumentState state = document().snapshot();
        state.layers[0].pixels.fill(kTransparent);
        auto mask = std::make_shared<MaskGrid>(state.size);
        for (int y = rect.top(); y < rect.bottom(); ++y) {
            state.layers[0].pixels.fillSpan(y, rect.left(), rect.right(), kInk);
            mask->fillSpan(y, rect.left(), rect.right(), 255);
        }
        state.selection = std::move(mask);
        QVERIFY(document().apply(std::move(state), "Prepare"));
        m_steps = 1;
    }
    /// Exactly this rectangle is drawn and selected.
    bool isRectangle(const Rect& rect)
    {
        for (int y = 0; y < document().size().height; ++y) {
            for (int x = 0; x < document().size().width; ++x) {
                const bool inside = rect.contains(Point{x, y});
                if (pixel(x, y) != (inside ? kInk : kTransparent) || (document().state().selection->pixel(x, y) != 0) != inside)
                    return false;
            }
        }
        return true;
    }
    bool isIdle() { return !m_window->operations().isRunning() && !session().isBusy(); }
    void trigger(const char* id)
    {
        action(id)->trigger();
        QTRY_VERIFY(isIdle());
    }
    int undoAll()
    {
        int steps = 0;
        while (document().undo())
            ++steps;
        return steps;
    }

    int m_steps = 0;

private Q_SLOTS:
    void initTestCase() { prepareApplication(); }
    void init() { openWindow(); }
    void cleanup() { closeWindow(); }

    void menusHoldTheOperations()
    {
        // In the same menu as a command that is known to be there.
        const auto isWith = [this](const char* id, const char* other) {
            for (const QMenu* menu : m_window->findChildren<QMenu*>()) {
                if (menu->actions().contains(action(id)) && menu->actions().contains(action(other)))
                    return true;
            }
            return false;
        };
        for (const char* id : {"transform.flipHorizontal", "transform.rotate", "transform.scale", "transform.skew",
                               "transform.offset", "transform.moveLeft1", "transform.moveDown10"})
            QVERIFY2(isWith(id, "transform.nudge"), id);
        for (const char* id : {"transform.canvasResize", "transform.canvasRotate90", "transform.canvasFlipVertical"})
            QVERIFY2(isWith(id, "image.canvasSize"), id);
        QCOMPARE(action("transform.moveLeft1")->shortcut(), QKeySequence(Qt::CTRL | Qt::Key_Left));
        QCOMPARE(action("transform.moveDown10")->shortcut(), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_Down));
        QVERIFY(!action("tools.move")->icon().isNull());
        QVERIFY(!action("tools.transform")->icon().isNull());
        // No shortcut is used twice.
        QSet<QKeySequence> seen;
        for (const QAction* entry : m_window->findChildren<QAction*>()) {
            for (const QKeySequence& key : entry->shortcuts()) {
                QVERIFY2(!seen.contains(key), qPrintable(key.toString()));
                seen.insert(key);
            }
        }
    }

    void flippingAndTurningTheSelection()
    {
        selectRectangle({10, 20, 30, 10});
        trigger("transform.rotate90");
        QVERIFY(isRectangle({20, 10, 10, 30}));
        trigger("transform.rotate270");
        QVERIFY(isRectangle({10, 20, 30, 10}));
        QCOMPARE(QString::fromStdString(document().undoName()), u"Rotate 90° Anticlockwise"_s);
        trigger("transform.canvasFlipHorizontal");
        QVERIFY(isRectangle({60, 20, 30, 10}));
        QCOMPARE(undoAll(), 3 + m_steps);
    }

    void arrowKeysAddUpHoweverFastTheyCome()
    {
        selectRectangle({10, 20, 30, 10});
        for (int i = 0; i < 25; ++i)
            QTest::keyClick(&viewport(), Qt::Key_Right, Qt::ControlModifier);
        QTest::keyClick(&viewport(), Qt::Key_Down, Qt::ControlModifier | Qt::ShiftModifier);
        QTest::keyClick(&viewport(), Qt::Key_Up, Qt::ControlModifier);
        QTRY_VERIFY(isIdle() && isRectangle({35, 29, 30, 10}));
        undoAll();
        QCOMPARE(pixel(40, 30), kWhite);
    }

    void scaleDialogPreviewsAndApplies()
    {
        selectRectangle({40, 40, 20, 10});
        withNextDialog([this](QDialog& dialog) {
            auto* form = dialog.findChild<ParamForm*>();
            QVERIFY(form);
            const QList<QDoubleSpinBox*> fields = form->findChildren<QDoubleSpinBox*>();
            QCOMPARE(fields.size(), 2);
            fields[0]->setValue(200);
            fields[1]->setValue(300);
            QTRY_COMPARE(document().displayState().layers[0].pixels.pixel(31, 31), kInk);
            QCOMPARE(pixel(31, 31), kTransparent);
            dialog.accept();
        });
        trigger("transform.scale");
        QVERIFY(isRectangle({30, 30, 40, 30}));
        QCOMPARE(undoAll(), 1 + m_steps);
    }

    void resizeDialogStartsWithTheCurrentSize()
    {
        drag({0, 0}, {99, 0});
        withNextDialog([](QDialog& dialog) {
            const QList<QSpinBox*> fields = dialog.findChildren<QSpinBox*>();
            QCOMPARE(fields.size(), 2);
            QCOMPARE(fields[0]->value(), 100);
            QCOMPARE(fields[1]->value(), 100);
            fields[0]->setValue(200);
            fields[1]->setValue(300);
            dialog.accept();
        });
        trigger("transform.canvasResize");
        QCOMPARE(document().size(), (Size{200, 300}));
        QCOMPARE(document().state().properties.pixelsPerInchX, 200.0);
        QCOMPARE(pixel(199, 2), kInk);
        QCOMPARE(pixel(199, 3), kWhite);
        trigger("transform.canvasRotate90");
        QCOMPARE(document().size(), (Size{300, 200}));
        QCOMPARE(viewport().view().canvas(), (Size{300, 200}));
    }

    void moveToolDragsTheSelection()
    {
        selectRectangle({10, 20, 30, 10});
        action("tools.move")->trigger();
        drag({20, 25}, {50, 60});
        QVERIFY(isRectangle({40, 55, 30, 10}));
        drag({50, 60}, {60, 58}, Qt::ShiftModifier);
        QVERIFY(isRectangle({50, 55, 30, 10}));
        QCOMPARE(undoAll(), 2 + m_steps);
    }

    void freeTransformScalesMovesAndAppliesWithEnter()
    {
        selectRectangle({20, 20, 20, 20});
        action("tools.transform")->trigger();
        QVERIFY(viewport().isInteracting());
        QVERIFY(!document().hasPreview());
        drag({40, 40}, {60, 50}); // the corner lies between the pixels 39 and 40
        QVERIFY(document().hasPreview());
        QCOMPARE(document().displayState().layers[0].pixels.pixel(59, 49), kInk);
        // The screen shows the preview.
        const QImage shown = viewport().grab().toImage();
        QCOMPARE(shown.pixelColor(QPointF(at(50, 45)).toPoint() * shown.devicePixelRatio()), QColor(200, 10, 20));
        drag({30, 30}, {35, 40});
        QTest::keyClick(&viewport(), Qt::Key_Return);
        QVERIFY(!viewport().isInteracting());
        QVERIFY(isRectangle({25, 30, 40, 30}));
        QCOMPARE(undoAll(), 1 + m_steps);
    }

    void freeTransformKeepsWorkWhenTheModeOrToolChanges()
    {
        selectRectangle({20, 20, 20, 20});
        action("tools.transform")->trigger();
        drag({30, 30}, {50, 30});
        m_window->editor().setToolOptions("transform", {{"mode", "warp"}, {"resampling", "nearest"}});
        QVERIFY(viewport().isInteracting());
        drag({40, 20}, {30, 10}); // the upper left control point
        QCOMPARE(document().displayState().layers[0].pixels.pixel(33, 14), kInk);
        viewport().zoomOut();
        QVERIFY(document().hasPreview());
        action("tools.pencil")->trigger();
        QVERIFY(!viewport().isInteracting());
        QCOMPARE(pixel(33, 14), kInk);
        QCOMPARE(pixel(59, 39), kInk);
        QCOMPARE(pixel(25, 30), kTransparent);
        QCOMPARE(undoAll(), 1 + m_steps);
    }

    void escapeRestoresAndADoubleClickApplies()
    {
        selectRectangle({20, 20, 20, 20});
        action("tools.transform")->trigger();
        drag({30, 30}, {50, 30});
        QTest::keyClick(&viewport(), Qt::Key_Escape);
        QVERIFY(!document().hasPreview());
        QVERIFY(isRectangle({20, 20, 20, 20}));

        action("tools.transform")->trigger(); // choosing it again starts again
        QVERIFY(viewport().isInteracting());
        drag({30, 30}, {50, 30});
        click({50, 30});
        QVERIFY(viewport().isInteracting());
        QTest::mouseDClick(&viewport(), Qt::LeftButton, {}, at(50, 30)); // sends no release
        QTest::mouseRelease(&viewport(), Qt::LeftButton, {}, at(50, 30));
        QVERIFY(!viewport().isInteracting());
        QVERIFY(isRectangle({40, 20, 20, 20}));
    }

    void anEmptyLayerIsRefused()
    {
        DocumentState state = document().snapshot();
        state.layers[0].pixels.fill(kTransparent);
        QVERIFY(document().apply(std::move(state), "Clear"));
        action("tools.transform")->trigger();
        QVERIFY(!viewport().isInteracting());
        QTRY_VERIFY(m_window->statusBar()->currentMessage().contains(u"nothing"_s));
        drag({10, 10}, {50, 50});
        QVERIFY(!document().hasPreview());
        QCOMPARE(undoAll(), 1);
    }
};

QTEST_MAIN(TransformTest)
#include "TransformTest.moc"
