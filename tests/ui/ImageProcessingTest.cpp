#include "ui/UiTest.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QLabel>
#include <QMenu>
#include <QSpinBox>

#include <algorithm>
#include <memory>

using namespace loom;
using namespace loom::ui;
using namespace Qt::StringLiterals;

using loom::test::kInk;

/// Drives the commands of the Image menu through their dialogs.
class ImageProcessingTest final : public loom::test::UiTest {
    Q_OBJECT

    void select(const Rect& rect)
    {
        DocumentState state = document().snapshot();
        auto mask = std::make_shared<MaskGrid>(state.size);
        for (int y = rect.top(); y < rect.bottom(); ++y)
            mask->fillSpan(y, rect.left(), rect.right(), 255);
        state.selection = mask;
        QVERIFY(document().apply(state, "Select"));
    }
    void waitForOperation() { QTRY_VERIFY(!m_window->operations().isRunning()); }
    static void press(QDialog& dialog, QDialogButtonBox::StandardButton button)
    {
        dialog.findChild<QDialogButtonBox*>()->button(button)->click();
    }
    /// The colour the canvas shows, which may be a preview.
    Rgba8 shown(int x, int y) { return document().displayState().layers[0].pixels.pixel(x, y); }

private Q_SLOTS:
    void initTestCase() { prepareApplication(); }
    void init() { openWindow(); }
    void cleanup() { closeWindow(); }

    void menuOffersEveryOperation()
    {
        QList<QAction*> actions;
        for (const QMenu* menu : m_window->findChildren<QMenu*>()) {
            if (menu->actions().contains(action("image.canvasSize")))
                actions = menu->actions();
        }
        int count = 0;
        for (const Operation& operation : m_window->operations().registry().all()) {
            if (operation.id.rfind("image.", 0) != 0)
                continue;
            ++count;
            QAction* entry = action(operation.id.c_str());
            QVERIFY2(entry, operation.id.c_str());
            QVERIFY2(actions.contains(entry), operation.id.c_str());
            QVERIFY(entry->isEnabled());
            QCOMPARE(entry->text().endsWith(u"…"_s), !operation.parameters.empty());
        }
        QVERIFY(count >= 21);
        QVERIFY(std::any_of(actions.begin(), actions.end(), [](const QAction* a) { return a->isSeparator(); }));
    }

    void invertWorksAtOnceAndIsOneUndoStep()
    {
        drag({10, 20}, {30, 20});
        action("image.invert")->trigger();
        waitForOperation();
        QCOMPARE(pixel(20, 20), (Rgba8{55, 245, 235, 255}));
        QCOMPARE(pixel(50, 50), kBlack);
        QVERIFY(action("edit.undo")->text().contains(u"Invert Colours"_s));
        action("edit.undo")->trigger();
        QCOMPARE(pixel(20, 20), kInk);
        QCOMPARE(pixel(50, 50), kWhite);
    }

    void levelsArePreviewedAndCanBeCancelled()
    {
        m_window->editor().setColor({100, 100, 100, 255});
        drag({10, 20}, {30, 20});
        withNextDialog([this](QDialog& dialog) {
            dialog.findChild<QSpinBox*>(u"black"_s)->setValue(100);
            QTRY_COMPARE(shown(20, 20), kBlack);
            QCOMPARE(pixel(20, 20), (Rgba8{100, 100, 100, 255}));
            // Impossible values are explained and the last picture stays.
            dialog.findChild<QSpinBox*>(u"white"_s)->setValue(50);
            QTRY_VERIFY([&] {
                const auto labels = dialog.findChildren<QLabel*>();
                return std::any_of(labels.begin(), labels.end(),
                                   [](const QLabel* l) { return l->text().contains(u"white point"_s); });
            }());
            press(dialog, QDialogButtonBox::Cancel);
        });
        action("image.levels")->trigger();
        QVERIFY(!document().hasPreview());
        QCOMPARE(pixel(20, 20), (Rgba8{100, 100, 100, 255}));

        withNextDialog([](QDialog& dialog) {
            dialog.findChild<QSpinBox*>(u"black"_s)->setValue(100);
            press(dialog, QDialogButtonBox::Ok);
        });
        action("image.levels")->trigger();
        waitForOperation();
        QCOMPARE(pixel(20, 20), kBlack);
        QCOMPARE(pixel(50, 50), kWhite);
    }

    void specksAreRemovedOnlyInTheSelection()
    {
        click({20, 20});
        click({70, 70});
        QCOMPARE(pixel(20, 20), kInk);
        select({0, 0, 50, 50});
        withNextDialog([](QDialog& dialog) { press(dialog, QDialogButtonBox::Ok); });
        action("image.removeSpecks")->trigger();
        waitForOperation();
        QCOMPARE(pixel(20, 20), kWhite);
        QCOMPARE(pixel(70, 70), kInk);
    }

    void outlinesBecomeANewLayer()
    {
        drag({10, 20}, {30, 20});
        withNextDialog([](QDialog& dialog) { press(dialog, QDialogButtonBox::Ok); });
        action("image.outlines")->trigger();
        waitForOperation();
        QCOMPARE(document().state().layers.size(), std::size_t{2});
        QCOMPARE(pixel(20, 20), kBlack);
        QCOMPARE(pixel(20, 21), kTransparent);
        action("edit.undo")->trigger();
        QCOMPARE(document().state().layers.size(), std::size_t{1});
        QCOMPARE(pixel(20, 20), kInk);
    }

    void backgroundIsRemovedAndTheDesignCropped()
    {
        drag({10, 20}, {30, 20});
        withNextDialog([](QDialog& dialog) { press(dialog, QDialogButtonBox::Ok); });
        action("image.removeBackground")->trigger();
        waitForOperation();
        QCOMPARE(pixel(50, 50), kTransparent);
        QCOMPARE(pixel(20, 20), kInk);

        withNextDialog([](QDialog& dialog) {
            dialog.findChild<QSpinBox*>(u"border"_s)->setValue(2);
            press(dialog, QDialogButtonBox::Ok);
        });
        action("image.cropToContent")->trigger();
        waitForOperation();
        QCOMPARE(document().size(), (Size{25, 5}));
        QCOMPARE(pixel(2, 2), kInk);
        (void)viewport().grab();
        action("edit.undo")->trigger();
        QCOMPARE(document().size(), (Size{100, 100}));
    }

    void failuresAreReported()
    {
        // Without a selection there is no dialog, only a hint.
        action("image.cutOut")->trigger();
        QVERIFY(!QApplication::activeModalWidget());
        QCOMPARE(document().state().layers.size(), std::size_t{1});

        // Nothing but white: no angle can be found.
        withNextDialog([](QDialog& dialog) {
            QVERIFY(dialog.findChild<QCheckBox*>(u"automatic"_s)->isChecked());
            QCOMPARE(dialog.findChild<QComboBox*>(u"sampling"_s)->count(), 2);
            QTRY_VERIFY([&] {
                const auto labels = dialog.findChildren<QLabel*>();
                return std::any_of(labels.begin(), labels.end(),
                                   [](const QLabel* l) { return l->text().contains(u"No straight lines"_s); });
            }());
            press(dialog, QDialogButtonBox::Cancel);
        });
        action("image.straighten")->trigger();
        QVERIFY(!document().isModified());
    }
};

QTEST_MAIN(ImageProcessingTest)
#include "ImageProcessingTest.moc"
