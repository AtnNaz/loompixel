#include "ui/UiTest.h"

#include "layers/LayerStack.h"
#include "ui/features/LayerMetadataDialog.h"
#include "ui/features/LayerPanel.h"
#include "ui/features/LayerTreeModel.h"
#include "ui/features/LayerTreeView.h"

#include <QDialogButtonBox>
#include <QDockWidget>
#include <QLineEdit>
#include <QMimeData>
#include <QSlider>
#include <QSpinBox>
#include <QStatusBar>
#include <QTableWidget>
#include <QToolButton>
#include <QWheelEvent>

#include <map>
#include <memory>
#include <string>

using namespace loom;
using namespace loom::ui;
using namespace Qt::StringLiterals;

using loom::test::kInk;

class LayersTest final : public loom::test::UiTest {
    Q_OBJECT

    LayerTreeView& view() { return *m_window->findChild<LayerTreeView*>(u"layers.list"_s); }
    LayerTreeModel& model() { return *qobject_cast<LayerTreeModel*>(view().model()); }
    QSlider& slider() { return *m_window->findChild<QSlider*>(u"layers.opacitySlider"_s); }
    QSpinBox& opacity() { return *m_window->findChild<QSpinBox*>(u"layers.opacity"_s); }

    /// The list as shown, top layer first: "Layer 2, Group 1[Layer 3], Background".
    QString shown(const QModelIndex& parent = {})
    {
        QStringList rows;
        for (int row = 0; row < model().rowCount(parent); ++row) {
            const QModelIndex index = model().index(row, 0, parent);
            const QString name = index.data().toString();
            rows << (model().rowCount(index) > 0 ? u"%1[%2]"_s.arg(name, shown(index)) : name);
        }
        return rows.join(u", "_s);
    }
    QModelIndex rowOf(const QString& name, int column = 0)
    {
        const QModelIndexList found = model().match(model().index(0, 0), Qt::DisplayRole, name, 1,
                                                    Qt::MatchExactly | Qt::MatchRecursive);
        return found.isEmpty() ? QModelIndex() : found.first().siblingAtColumn(column);
    }
    void clickRow(const QString& name, int column = 0, Qt::KeyboardModifiers modifiers = {})
    {
        const QModelIndex index = rowOf(name, column);
        QVERIFY2(index.isValid(), qPrintable(name));
        view().scrollTo(index);
        QTest::mouseClick(view().viewport(), Qt::LeftButton, modifiers, view().visualRect(index).center());
    }
    bool drop(const QStringList& names, int row, const QModelIndex& parent)
    {
        QModelIndexList indexes;
        for (const QString& name : names)
            indexes << rowOf(name);
        const std::unique_ptr<QMimeData> data(model().mimeData(indexes));
        return model().canDropMimeData(data.get(), Qt::MoveAction, row, 0, parent)
            && model().dropMimeData(data.get(), Qt::MoveAction, row, 0, parent);
    }
    QString activeName() { return QString::fromStdString(document().activeLayer()->name); }
    QString currentName() { return view().currentIndex().data().toString(); }
    int undoSteps()
    {
        const LayerId active = document().state().activeLayer;
        int steps = 0;
        while (document().undo())
            ++steps;
        for (int i = 0; i < steps; ++i)
            document().redo();
        document().setActiveLayer(active); // is not part of the history
        return steps;
    }

private Q_SLOTS:
    void initTestCase() { prepareApplication(); }
    void init() { openWindow(); }
    void cleanup() { closeWindow(); }

    void panelIsVisibleAndListsTheTopLayerFirst()
    {
        QVERIFY(m_window->findChild<QDockWidget*>(u"panel.layers"_s)->isVisible());
        QCOMPARE(shown(), u"Background"_s);
        action("layer.new")->trigger();
        QCOMPARE(shown(), u"Layer 2, Background"_s);
        QCOMPARE(activeName(), u"Layer 2"_s);
        QCOMPARE(currentName(), u"Layer 2"_s);
        QCOMPARE(action("layer.new")->shortcut(), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_N));

        // Drawing goes to the new layer only.
        drag({10, 20}, {30, 20});
        QCOMPARE(pixel(20, 20), kInk);
        QCOMPARE(document().state().layers[0].pixels.pixel(20, 20), kWhite);
        document().undo();
        action("edit.undo")->trigger();
        QCOMPARE(shown(), u"Background"_s);
        QCOMPARE(currentName(), u"Background"_s);
    }

    void clickingARowMakesItsLayerCurrent()
    {
        action("layer.new")->trigger();
        clickRow(u"Background"_s);
        QCOMPARE(activeName(), u"Background"_s);
        QVERIFY(rowOf(u"Background"_s).data(Qt::FontRole).value<QFont>().bold());
        QVERIFY(!rowOf(u"Layer 2"_s).data(Qt::FontRole).value<QFont>().bold());
        QCOMPARE(undoSteps(), 1); // choosing a layer is not an edit
        document().setActiveLayer(2);
        QCOMPARE(currentName(), u"Layer 2"_s);
    }

    void iconsSwitchVisibilityAndLockWithoutSelecting()
    {
        action("layer.new")->trigger();
        clickRow(u"Background"_s, LayerTreeModel::VisibleColumn);
        QVERIFY(!document().state().layers[0].visible);
        QCOMPARE(activeName(), u"Layer 2"_s);
        QCOMPARE(currentName(), u"Layer 2"_s);
        clickRow(u"Background"_s, LayerTreeModel::VisibleColumn);
        QVERIFY(document().state().layers[0].visible);
        clickRow(u"Layer 2"_s, LayerTreeModel::LockColumn);
        QVERIFY(document().activeLayer()->locked);
        QVERIFY(!slider().isEnabled());
        click({20, 20});
        QCOMPARE(pixel(20, 20), kTransparent);
        QCOMPARE(undoSteps(), 4);
        action("layer.locked")->trigger();
        QVERIFY(!document().activeLayer()->locked);
        action("layer.visible")->trigger();
        QVERIFY(!document().activeLayer()->visible);
    }

    void renamesInTheList()
    {
        action("layer.rename")->trigger();
        auto* editor = view().findChild<QLineEdit*>();
        QVERIFY(editor);
        QCOMPARE(editor->text(), u"Background"_s);
        editor->setText(u"Zemin ışığı"_s);
        model().setThumbnail(1, QImage(60, 60, QImage::Format_RGBA8888)); // must not undo the typing
        QTest::keyClick(editor, Qt::Key_Return);
        QTRY_COMPARE(activeName(), u"Zemin ışığı"_s);
        QCOMPARE(document().undoName(), std::string("Rename Layer"));
        QVERIFY(model().setData(rowOf(u"Zemin ışığı"_s), u"   "_s, Qt::EditRole));
        QCOMPARE(shown(), u"Zemin ışığı"_s); // refused
    }

    void opacityPreviewsWhileDraggingAndIsOneUndoStep()
    {
        action("layer.new")->trigger();
        QVERIFY(document().beginPixelEdit(2, "x")->isOpen());
        QSlider& s = slider();
        QTest::mousePress(&s, Qt::LeftButton, {}, QPoint(s.width() * 3 / 4, s.height() / 2));
        QVERIFY(s.isSliderDown());
        QVERIFY(document().hasPreview());
        for (const int percent : {80, 60, 30}) {
            s.setSliderPosition(percent);
            QCOMPARE(document().displayState().layers[1].opacity, static_cast<float>(percent) / 100.0F);
            QCOMPARE(document().state().layers[1].opacity, 1.0F);
            QCOMPARE(opacity().value(), percent);
        }
        QTest::mouseRelease(&s, Qt::LeftButton, {}, QPoint(s.width() * 3 / 4, s.height() / 2));
        QVERIFY(!document().hasPreview());
        QCOMPARE(document().state().layers[1].opacity, 0.3F);
        QCOMPARE(s.value(), 30);
        QCOMPARE(undoSteps(), 2);
        document().undo();
        QCOMPARE(s.value(), 100);
        QCOMPARE(opacity().value(), 100);

        // Back at the old value: nothing to undo and no preview left behind.
        document().redo();
        s.setSliderDown(true);
        s.setSliderPosition(55);
        s.setSliderPosition(30);
        s.setSliderDown(false);
        QVERIFY(!document().hasPreview());
        QCOMPARE(undoSteps(), 2);

        opacity().setValue(45);
        QCOMPARE(document().state().layers[1].opacity, 0.45F);
        QWheelEvent wheel(QPointF(5, 5), s.mapToGlobal(QPointF(5, 5)), {}, QPoint(0, 120), Qt::NoButton, {},
                          Qt::NoScrollPhase, false);
        QApplication::sendEvent(&s, &wheel);
        QCOMPARE(document().state().layers[1].opacity, 0.45F);
    }

    void groupsHoldLayersAndCanBeDissolved()
    {
        action("layer.new")->trigger();
        action("layer.new")->trigger();
        clickRow(u"Layer 3"_s);
        clickRow(u"Layer 2"_s, 0, Qt::ControlModifier);
        QCOMPARE(view().selectionModel()->selectedRows().size(), 2);
        action("layer.group")->trigger();
        QCOMPARE(shown(), u"Group 1[Layer 3, Layer 2], Background"_s);
        QCOMPARE(currentName(), u"Group 1"_s);
        QVERIFY(!action("layer.group")->isEnabled()); // groups do not nest
        QVERIFY(!action("layer.metadata")->isEnabled());

        // With the group selected, everything applies to the group.
        opacity().setValue(50);
        QCOMPARE(document().state().groups[0].opacity, 0.5F);
        clickRow(u"Group 1"_s, LayerTreeModel::VisibleColumn);
        QVERIFY(!document().state().groups[0].visible);
        clickRow(u"Group 1"_s, LayerTreeModel::VisibleColumn);
        clickRow(u"Group 1"_s, LayerTreeModel::LockColumn);
        QVERIFY(document().state().groups[0].locked);
        action("layer.locked")->trigger();
        QVERIFY(!document().state().groups[0].locked);
        QVERIFY(model().setData(rowOf(u"Group 1"_s), u"Border"_s, Qt::EditRole));
        QCOMPARE(document().state().groups[0].name, std::string("Border"));
        action("layer.down")->trigger();
        QCOMPARE(shown(), u"Background, Border[Layer 3, Layer 2]"_s);
        QCOMPARE(currentName(), u"Border"_s);
        action("layer.duplicate")->trigger();
        QCOMPARE(shown(), u"Background, Border copy[Layer 3, Layer 2], Border[Layer 3, Layer 2]"_s);
        QCOMPARE(currentName(), u"Border copy"_s);
        action("layer.delete")->trigger();
        QCOMPARE(shown(), u"Background, Border[Layer 3, Layer 2]"_s);

        clickRow(u"Border"_s);
        action("layer.ungroup")->trigger();
        QCOMPARE(shown(), u"Background, Layer 3, Layer 2"_s);
        QCOMPARE(document().state().layers[0].opacity, 0.5F);
    }

    void foldedGroupsStayFolded()
    {
        action("layer.new")->trigger();
        action("layer.group")->trigger();
        view().collapse(rowOf(u"Group 1"_s));
        clickRow(u"Background"_s);
        action("layer.new")->trigger();
        QCOMPARE(shown(), u"Group 1[Layer 2], Layer 3, Background"_s);
        QVERIFY(!view().isExpanded(rowOf(u"Group 1"_s)));
    }

    void dragAndDropReorders()
    {
        for (int i = 0; i < 3; ++i)
            action("layer.new")->trigger();
        QCOMPARE(shown(), u"Layer 4, Layer 3, Layer 2, Background"_s);
        QVERIFY(drop({u"Layer 4"_s}, 2, {})); // between 3 and 2
        QCOMPARE(shown(), u"Layer 3, Layer 4, Layer 2, Background"_s);
        QVERIFY(drop({u"Background"_s}, 0, {}));
        QVERIFY(drop({u"Layer 3"_s}, -1, {})); // the free area
        QCOMPARE(shown(), u"Background, Layer 4, Layer 2, Layer 3"_s);
        QCOMPARE(undoSteps(), 6);

        clickRow(u"Layer 4"_s);
        action("layer.group")->trigger();
        QVERIFY(drop({u"Layer 3"_s, u"Layer 2"_s}, -1, rowOf(u"Group 1"_s))); // onto the group
        QCOMPARE(shown(), u"Background, Group 1[Layer 2, Layer 3, Layer 4]"_s);
        QVERIFY(drop({u"Layer 2"_s}, 3, rowOf(u"Group 1"_s)));
        QCOMPARE(shown(), u"Background, Group 1[Layer 3, Layer 4, Layer 2]"_s);
        QVERIFY(drop({u"Layer 4"_s}, 1, {}));
        QCOMPARE(shown(), u"Background, Layer 4, Group 1[Layer 3, Layer 2]"_s);
        QVERIFY(drop({u"Group 1"_s}, 0, {}));
        QCOMPARE(shown(), u"Group 1[Layer 3, Layer 2], Background, Layer 4"_s);

        clickRow(u"Layer 4"_s);
        action("layer.group")->trigger();
        QCOMPARE(shown(), u"Group 1[Layer 3, Layer 2], Background, Group 2[Layer 4]"_s);
        QVERIFY(!drop({u"Group 1"_s}, -1, rowOf(u"Group 2"_s)));
        QMimeData foreign;
        foreign.setText(u"x"_s);
        QVERIFY(!model().canDropMimeData(&foreign, Qt::MoveAction, 0, 0, {}));
    }

    void deletesSeveralLayersButNeverTheLast()
    {
        QVERIFY(!action("layer.delete")->isEnabled());
        action("layer.new")->trigger();
        action("layer.new")->trigger();
        clickRow(u"Layer 3"_s);
        clickRow(u"Layer 2"_s, 0, Qt::ShiftModifier);
        QTest::keyClick(&view(), Qt::Key_Delete);
        QCOMPARE(shown(), u"Background"_s);
        QCOMPARE(activeName(), u"Background"_s);
        QTest::keyClick(&view(), Qt::Key_Delete);
        QCOMPARE(shown(), u"Background"_s);
        document().undo();
        QCOMPARE(shown(), u"Layer 3, Layer 2, Background"_s);
        view().selectAll();
        QVERIFY(!action("layer.delete")->isEnabled());
    }

    void mergesWithoutChangingTheScreen()
    {
        action("layer.new")->trigger();
        drag({10, 20}, {30, 20});
        opacity().setValue(50);
        const QImage before = viewport().grab().toImage();
        action("layer.mergeDown")->trigger();
        QTRY_COMPARE(shown(), u"Background"_s);
        QTRY_VERIFY(!m_window->operations().isRunning());
        QCOMPARE(viewport().grab().toImage(), before);
        QVERIFY(!action("layer.mergeDown")->isEnabled());
        QVERIFY(!action("layer.flatten")->isEnabled());
        document().undo();
        QVERIFY(action("layer.mergeVisible")->isEnabled());
        action("layer.flatten")->trigger();
        QTRY_COMPARE(shown(), u"Background"_s);
        QTRY_VERIFY(!m_window->operations().isRunning());
        QCOMPARE(viewport().grab().toImage(), before);
    }

    void makesLayersFromASelection()
    {
        QVERIFY(!action("layer.copySelection")->isEnabled());
        DocumentState state = document().snapshot();
        auto mask = std::make_shared<MaskGrid>(state.size);
        for (int y = 10; y < 20; ++y)
            mask->fillSpan(y, 10, 20, 255);
        state.selection = mask;
        QVERIFY(document().apply(state, "Select"));
        QVERIFY(action("layer.cutSelection")->isEnabled());
        action("layer.cutSelection")->trigger();
        QTRY_COMPARE(shown(), u"Background cut, Background"_s);
        QCOMPARE(pixel(15, 15), kWhite);
        QCOMPARE(pixel(25, 15), kTransparent);
        QCOMPARE(document().state().layers[0].pixels.pixel(15, 15), kTransparent);
    }

    void thumbnailsFollowThePixels()
    {
        const auto middle = [&](const QString& name) {
            const QPixmap icon = rowOf(name).data(Qt::DecorationRole).value<QIcon>().pixmap(QSize(60, 60), 1.0);
            return icon.isNull() ? QColor() : icon.toImage().pixelColor(icon.width() / 2, icon.height() / 2);
        };
        QTRY_COMPARE(middle(u"Background"_s), QColor(Qt::white));
        const auto edit = document().beginPixelEdit(1, "Fill");
        for (int y = 0; y < 100; ++y)
            edit->fillSpan(y, 0, 100, kInk);
        edit->commit();
        QTRY_COMPARE(middle(u"Background"_s), QColor(200, 10, 20));
        document().undo();
        QTRY_COMPARE(middle(u"Background"_s), QColor(Qt::white));

        // Closed panels do no work; they catch up when shown.
        auto* dock = m_window->findChild<QDockWidget*>(u"panel.layers"_s);
        dock->hide();
        document().redo();
        dock->show();
        QTRY_COMPARE(middle(u"Background"_s), QColor(200, 10, 20));
    }

    void metadataDialogEditsTheLayer()
    {
        withNextDialog([](QDialog& dialog) {
            auto* table = dialog.findChild<QTableWidget*>();
            QPushButton* ok = dialog.findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok);
            auto* add = dialog.findChild<QToolButton*>(u"addEntry"_s);
            add->click();
            add->click();
            table->item(0, 0)->setText(u"yarn"_s);
            table->item(0, 1)->setText(u"wool"_s);
            table->item(1, 0)->setText(u"yarn"_s);
            QVERIFY(!ok->isEnabled()); // twice the same name
            table->item(1, 0)->setText({});
            QVERIFY(ok->isEnabled()); // empty rows do not count
            table->item(1, 1)->setText(u"x"_s);
            QVERIFY(!ok->isEnabled());
            table->setCurrentCell(1, 0);
            dialog.findChild<QToolButton*>(u"removeEntry"_s)->click();
            QVERIFY(ok->isEnabled());
            ok->click();
        });
        action("layer.metadata")->trigger();
        QCOMPARE(document().activeLayer()->metadata, (std::map<std::string, std::string>{{"yarn", "wool"}}));
        QCOMPARE(undoSteps(), 1);
    }

    void changesAreRecordedForMacros()
    {
        QStringList recorded;
        connect(&m_window->operations(), &OperationRunner::operationApplied, this,
                [&](const std::string& id) { recorded << QString::fromStdString(id); });
        action("layer.new")->trigger();
        action("layer.down")->trigger();
        action("layer.down")->trigger(); // not possible any more
        opacity().setValue(20);
        clickRow(u"Layer 2"_s, LayerTreeModel::VisibleColumn);
        QCOMPARE(recorded, (QStringList{u"layer.new"_s, u"layer.down"_s, u"layer.opacity"_s, u"layer.visible"_s}));
    }

    void nothingChangesWhileAnOperationRuns()
    {
        action("layer.new")->trigger();
        session().setBusy(true);
        action("layer.new")->trigger();
        opacity().setValue(10);
        QCOMPARE(opacity().value(), 100);
        clickRow(u"Background"_s);
        QTRY_COMPARE(currentName(), u"Layer 2"_s);
        QCOMPARE(activeName(), u"Layer 2"_s);
        QCOMPARE(document().state().layers.size(), std::size_t{2});
        QVERIFY(!m_window->statusBar()->currentMessage().isEmpty());
        session().setBusy(false);
    }

    void aRunningStrokeIsKept()
    {
        QTest::mousePress(&viewport(), Qt::LeftButton, {}, at(5, 5));
        action("layer.new")->trigger();
        QCOMPARE(document().state().layers.size(), std::size_t{2});
        QCOMPARE(document().state().layers[0].pixels.pixel(5, 5), kInk);
        QTest::mouseRelease(&viewport(), Qt::LeftButton, {}, at(5, 5));
        QCOMPARE(undoSteps(), 2);
    }

    void followsTheCurrentDocument()
    {
        action("layer.new")->trigger();
        m_window->addDocument(DocumentState::create({20, 20}, kTransparent), u"Second"_s, QString());
        QCOMPARE(shown(), u"Layer 1"_s);
        action("window.next")->trigger();
        QCOMPARE(shown(), u"Layer 2, Background"_s);
        document().markSaved(document().stateId());
        action("file.close")->trigger();
        action("file.close")->trigger();
        QVERIFY(!m_window->currentSession());
        QCOMPARE(model().rowCount(), 0);
        QVERIFY(!action("layer.new")->isEnabled());
        QVERIFY(!slider().isEnabled());
    }

    void commandsWorkWithTheirPanelClosed()
    {
        action("layer.new")->trigger();
        action("layer.group")->trigger();
        QCOMPARE(currentName(), u"Group 1"_s);
        m_window->findChild<QDockWidget*>(u"panel.layers"_s)->hide();
        withNextDialog([](QDialog& dialog) {
            dialog.findChild<QLineEdit*>()->setText(u"Leaf"_s);
            dialog.accept();
        });
        action("layer.rename")->trigger();
        QCOMPARE(activeName(), u"Leaf"_s); // the layer, not the unseen group
        action("layer.duplicate")->trigger();
        QCOMPARE(activeName(), u"Leaf copy"_s);
    }

    void survivesAThemeChange()
    {
        action("layer.new")->trigger();
        action("layer.group")->trigger();
        const QPalette palette = QApplication::palette();
        QPalette light = palette;
        light.setColor(QPalette::ButtonText, Qt::black);
        QApplication::setPalette(light);
        QCoreApplication::processEvents();
        QCOMPARE(currentName(), u"Group 1"_s);
        QApplication::setPalette(palette);
    }
};

QTEST_MAIN(LayersTest)
#include "LayersTest.moc"
