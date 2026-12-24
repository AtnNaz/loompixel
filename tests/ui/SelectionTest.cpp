#include "ui/UiTest.h"

#include "selection/Mask.h"

#include <QClipboard>
#include <QDockWidget>
#include <QGuiApplication>
#include <QImage>
#include <QMenu>
#include <QMimeData>
#include <QSpinBox>
#include <QStatusBar>

using namespace loom;
using namespace loom::ui;
using namespace Qt::StringLiterals;

using loom::test::kInk;

class SelectionTest final : public loom::test::UiTest {
    Q_OBJECT

    int coverage(int x, int y)
    {
        const auto& mask = document().state().selection;
        return mask ? mask->pixel(x, y) : 0;
    }
    bool isSelected(const Rect& rect)
    {
        return selection::sameMask(document().state().selection, selection::rectangle(document().size(), rect));
    }
    void useTool(const char* id) { m_window->editor().setTool(id); }
    void key(Qt::Key k, Qt::KeyboardModifiers modifiers = {}) { QTest::keyClick(&viewport(), k, modifiers); }
    /// Triggers a command that runs in the background and waits for its end.
    void run(const char* id)
    {
        QVERIFY2(action(id), id);
        action(id)->trigger();
        QTRY_VERIFY(!m_window->operations().isRunning());
    }

    QMenu* menuWith(const char* id)
    {
        for (QObject* object : action(id)->associatedObjects()) {
            if (auto* menu = qobject_cast<QMenu*>(object))
                return menu;
        }
        return nullptr;
    }

private Q_SLOTS:
    void initTestCase() { prepareApplication(); }
    void init()
    {
        QGuiApplication::clipboard()->clear();
        openWindow();
    }
    void cleanup() { closeWindow(); }

    void rectanglesCombineAndLimitDrawing()
    {
        action("tools.select-rectangle")->trigger();
        drag({10, 10}, {29, 29});
        QVERIFY(isSelected({10, 10, 20, 20}));
        drag({50, 10}, {59, 29}, Qt::ShiftModifier);
        QCOMPARE(coverage(55, 20), 255);
        QCOMPARE(coverage(40, 20), 0);
        drag({10, 10}, {29, 19}, Qt::AltModifier);
        QCOMPARE(coverage(15, 15), 0);
        QCOMPARE(coverage(15, 20), 255);

        useTool("pencil");
        drag({0, 25}, {99, 25});
        for (int x = 0; x < 100; ++x)
            QCOMPARE(pixel(x, 25) == kInk, (x >= 10 && x < 30) || (x >= 50 && x < 60));
        QCOMPARE(document().undoName(), std::string("Pencil"));
        for (int i = 0; i < 4; ++i)
            action("edit.undo")->trigger();
        QVERIFY(!document().canUndo());
        QVERIFY(!document().state().selection);
    }

    void draggingInsideMovesTheOutlineOnly()
    {
        useTool("select-rectangle");
        drag({10, 10}, {29, 29});
        drag({20, 20}, {45, 30});
        QVERIFY(isSelected({35, 20, 20, 20}));
        QCOMPARE(pixel(40, 25), kWhite);
        // Escape while dragging keeps the old place.
        QTest::mousePress(&viewport(), Qt::LeftButton, {}, at(40, 30));
        QMouseEvent move(QEvent::MouseMove, at(80, 80), viewport().mapToGlobal(at(80, 80)), Qt::NoButton,
                         Qt::LeftButton, {});
        QApplication::sendEvent(&viewport(), &move);
        QVERIFY(document().hasPreview());
        key(Qt::Key_Escape);
        QTest::mouseRelease(&viewport(), Qt::LeftButton, {}, at(80, 80));
        QVERIFY(!document().hasPreview());
        QVERIFY(isSelected({35, 20, 20, 20}));
        click({5, 5});
        QVERIFY(!document().state().selection);
    }

    void polygonWorksWithTheKeyboard()
    {
        useTool("select-polygon");
        click({10, 10});
        click({60, 10});
        click({90, 90});
        key(Qt::Key_Backspace); // must not clear pixels: it belongs to the tool
        click({60, 40});
        click({10, 40});
        QVERIFY(viewport().isInteracting());
        key(Qt::Key_Return);
        QVERIFY(!viewport().isInteracting());
        QCOMPARE(coverage(30, 25), 255);
        QCOMPARE(coverage(62, 25), 0);
        QCOMPARE(coverage(30, 42), 0);
        QCOMPARE(pixel(30, 25), kWhite);

        // A double click closes; choosing another tool would do so, too.
        document().undo();
        click({10, 10});
        click({60, 10});
        click({60, 40});
        // What a system sends for the second click; mouseDClick() adds a press.
        QMouseEvent second(QEvent::MouseButtonDblClick, at(60, 40), viewport().mapToGlobal(at(60, 40)),
                           Qt::LeftButton, Qt::LeftButton, {});
        QApplication::sendEvent(&viewport(), &second);
        QTest::mouseRelease(&viewport(), Qt::LeftButton, {}, at(60, 40));
        QVERIFY(!viewport().isInteracting());
        QCOMPARE(coverage(50, 20), 255);
        QCOMPARE(coverage(20, 35), 0);
    }

    void wandUsesTheOptionsPanel()
    {
        useTool("pencil");
        drag({50, 0}, {50, 99}); // two halves
        useTool("select-wand");
        click({10, 10});
        QVERIFY(isSelected({0, 0, 50, 100}));
        for (QSpinBox* box : m_window->findChild<QDockWidget*>(u"panel.tool"_s)->findChildren<QSpinBox*>()) {
            if (box->isVisible())
                box->setValue(255);
        }
        QCOMPARE(m_window->editor().toolOptions("select-wand").integer("tolerance"), 255);
        click({80, 10});
        QVERIFY(isSelected({0, 0, 100, 100}));
    }

    void menuCommandsChangeTheSelection()
    {
        key(Qt::Key_A, Qt::ControlModifier);
        QTRY_VERIFY(isSelected({0, 0, 100, 100}));
        key(Qt::Key_D, Qt::ControlModifier);
        QTRY_VERIFY(!document().state().selection);
        useTool("select-rectangle");
        drag({0, 0}, {99, 39});
        key(Qt::Key_I, Qt::ControlModifier | Qt::ShiftModifier);
        QTRY_VERIFY(isSelected({0, 40, 100, 60}));

        QTRY_VERIFY(!m_window->operations().isRunning());
        withNextDialog([](QDialog& dialog) {
            dialog.findChild<QSpinBox*>()->setValue(10);
            dialog.accept();
        });
        run("selection.contract");
        QVERIFY(isSelected({10, 50, 80, 40}));
        const UndoStack::StateId before = document().stateId();
        withNextDialog([](QDialog& dialog) { dialog.reject(); });
        run("selection.border");
        QCOMPARE(document().stateId(), before);
        QVERIFY(!document().hasPreview());
    }

    void fillClearAndCrop()
    {
        useTool("select-rectangle");
        drag({20, 30}, {59, 69});
        run("selection.fillWithDrawingColor");
        QCOMPARE(pixel(20, 30), kInk);
        QCOMPARE(pixel(19, 30), kWhite);
        drag({30, 40}, {39, 49}, Qt::AltModifier);
        key(Qt::Key_Delete);
        QTRY_COMPARE(pixel(20, 30), kTransparent);
        QCOMPARE(pixel(30, 40), kInk);
        QTRY_VERIFY(!m_window->operations().isRunning());
        run("selection.crop");
        QCOMPARE(document().size(), (Size{40, 40}));
        QCOMPARE(pixel(10, 10), kInk);
        QVERIFY(document().undo());
        QCOMPARE(document().size(), (Size{100, 100}));
    }

    void selectByColourStartsWithTheDrawingColour()
    {
        useTool("pencil");
        drag({5, 5}, {24, 5});
        withNextDialog([](QDialog& dialog) { dialog.accept(); });
        run("selection.byColor");
        QVERIFY(isSelected({5, 5, 20, 1}));
    }

    void copyAndPasteKeepPlaceAndPixels()
    {
        useTool("pencil");
        drag({12, 12}, {17, 12});
        useTool("select-rectangle");
        drag({10, 10}, {29, 19});
        key(Qt::Key_C, Qt::ControlModifier);
        QCOMPARE(document().state().layers.size(), 1u);
        key(Qt::Key_V, Qt::ControlModifier);
        const DocumentState& state = document().state();
        QCOMPARE(state.layers.size(), 2u);
        QCOMPARE(state.layers[1].name, std::string("Pasted"));
        QCOMPARE(state.activeLayer, state.layers[1].id);
        QVERIFY(!state.selection);
        const TileGrid& pasted = state.layers[1].pixels;
        for (int y = 0; y < 100; ++y) {
            for (int x = 0; x < 100; ++x) {
                const Rgba8 expected = !Rect{10, 10, 20, 10}.contains(Point{x, y}) ? kTransparent
                    : y == 12 && x >= 12 && x <= 17                              ? kInk
                                                                                 : kWhite;
                QCOMPARE(pasted.pixel(x, y), expected);
            }
        }
        QCOMPARE(document().undoName(), std::string("Paste"));
        viewport().cancelInteraction(); // the transform tool, if there is one
        QVERIFY(document().undo());
        QCOMPARE(document().state().layers.size(), 1u);

        // Into a smaller design: centred.
        m_window->addDocument(DocumentState::create({28, 20}, kBlack), u"Small"_s, QString());
        action("edit.paste")->trigger();
        QCOMPARE(document().state().layers[1].pixels.pixel(6, 7), kInk);
        QCOMPARE(document().state().layers[1].pixels.pixel(3, 7), kTransparent);
    }

    void cutIsOneStepAndNeedsAnEditableLayer()
    {
        useTool("select-rectangle");
        drag({10, 10}, {19, 19});
        const auto selection = document().state().selection;
        key(Qt::Key_X, Qt::ControlModifier);
        QCOMPARE(pixel(15, 15), kTransparent);
        QCOMPARE(pixel(20, 15), kWhite);
        QCOMPARE(document().undoName(), std::string("Cut"));
        QVERIFY(document().undo());
        QCOMPARE(pixel(15, 15), kWhite);
        QCOMPARE(document().state().selection, selection);

        QGuiApplication::clipboard()->clear();
        DocumentState locked = document().snapshot();
        locked.layers[0].locked = true;
        QVERIFY(document().apply(locked, "Lock"));
        action("edit.cut")->trigger();
        QCOMPARE(pixel(15, 15), kWhite);
        QVERIFY(!m_window->statusBar()->currentMessage().isEmpty());
        action("edit.paste")->trigger(); // nothing was copied
        QCOMPARE(document().state().layers.size(), 1u);
    }

    void otherProgramsGetAnImageWithStraightAlpha()
    {
        const Rgba8 thin{201, 33, 7, 3};
        DocumentState state = document().snapshot();
        state.layers[0].pixels.setPixel(10, 10, thin);
        QVERIFY(document().apply(state, "Dot"));
        useTool("select-rectangle");
        drag({10, 10}, {14, 12});
        action("edit.copy")->trigger();
        const QMimeData* data = QGuiApplication::clipboard()->mimeData();
        QVERIFY(data->hasImage());
        const auto image = qvariant_cast<QImage>(data->imageData());
        QCOMPARE(image.size(), QSize(5, 3));
        QCOMPARE(image.pixel(0, 0), qRgba(201, 33, 7, 3));
        QCOMPARE(image.pixel(4, 2), qRgba(255, 255, 255, 255));
        QCOMPARE(QImage::fromData(data->data(u"image/png"_s)).pixel(0, 0), qRgba(201, 33, 7, 3));

        // As another LoomPixel sees it: only the bytes, in no particular place
        // unless the origin is valid.
        for (const bool valid : {true, false}) {
            auto* copy = new QMimeData;
            copy->setData(u"image/png"_s, data->data(u"image/png"_s));
            copy->setData(u"application/x-loompixel-origin"_s, valid ? "10 10 5 3"_ba : "10 10 5 99999999999"_ba);
            QGuiApplication::clipboard()->setMimeData(copy);
            data = QGuiApplication::clipboard()->mimeData();
            action("edit.paste")->trigger();
            const TileGrid& pasted = document().state().layers.back().pixels;
            const Point place = valid ? Point{10, 10} : Point{47, 48};
            QCOMPARE(pasted.pixel(place.x, place.y), thin);
            QCOMPARE(pasted.pixel(place.x + 4, place.y + 2), kWhite);
            QCOMPARE(pasted.pixel(place.x + 5, place.y + 2), kTransparent);
        }
    }

    void imagesFromOtherProgramsArePasted()
    {
        QImage image(120, 10, QImage::Format_RGB32);
        image.fill(QColor(200, 10, 20));
        QGuiApplication::clipboard()->setImage(image);
        action("edit.paste")->trigger();
        QCOMPARE(document().state().layers.size(), 2u);
        const TileGrid& pasted = document().state().layers[1].pixels;
        for (int y = 0; y < 100; ++y)
            QCOMPARE(pasted.pixel(0, y), y >= 45 && y < 55 ? kInk : kTransparent);
        QVERIFY(!m_window->statusBar()->currentMessage().isEmpty()); // says that it was cut off
        QGuiApplication::clipboard()->setText(u"no image"_s);
        action("edit.paste")->trigger();
        QCOMPARE(document().state().layers.size(), 2u);
    }

    void copyMergedAndDuplicate()
    {
        DocumentState state = document().snapshot();
        Layer top;
        top.id = 2;
        top.name = "Top";
        top.pixels = TileGrid(state.size);
        top.pixels.setPixel(20, 20, kInk);
        state.layers.push_back(top);
        state.activeLayer = 2;
        QVERIFY(document().apply(state, "Layer"));
        useTool("select-rectangle");
        drag({18, 18}, {22, 22});
        action("edit.copyMerged")->trigger();
        const auto image = qvariant_cast<QImage>(QGuiApplication::clipboard()->mimeData()->imageData());
        QCOMPARE(image.pixel(2, 2), qRgba(200, 10, 20, 255));
        QCOMPARE(image.pixel(0, 0), qRgba(255, 255, 255, 255));

        runOperation("selection.duplicate", {});
        QCOMPARE(document().state().layers.size(), 3u);
        QCOMPARE(document().state().layers[2].name, std::string("Top copy"));
        QCOMPARE(pixel(20, 20), kInk);
        QCOMPARE(pixel(18, 18), kTransparent);
    }

    void menusAreInOrder()
    {
        QStringList ids;
        QMenu* edit = menuWith("edit.undo");
        QVERIFY(edit);
        for (const QAction* entry : edit->actions())
            ids << entry->objectName();
        QVERIFY(ids.indexOf(u"edit.redo"_s) < ids.indexOf(u"edit.cut"_s));
        QVERIFY(ids.indexOf(u"edit.paste"_s) < ids.indexOf(u"edit.shortcuts"_s));
        QCOMPARE(ids.count(u"edit.cut"_s), 1);
        QMenu* select = menuWith("selection.all");
        QVERIFY(select);
        QVERIFY(edit->actions().contains(select->menuAction()));
        QVERIFY(select->menuAction()->isVisible());
        QCOMPARE(menuWith("selection.crop"), menuWith("image.canvasSize"));
    }
};

QTEST_MAIN(SelectionTest)
#include "SelectionTest.moc"
