// The drawing tools in the real main window.

#include "curves/SpanRegion.h"
#include "curves/TilePaint.h"
#include "ui/UiTest.h"

#include "ui/ToolPanel.h"

#include <QCheckBox>
#include <QComboBox>
#include <QSignalSpy>
#include <QSpinBox>
#include <QToolButton>

#include <memory>
#include <string>

using namespace loom;
using loom::test::kInk;

class DrawingTest final : public loom::test::UiTest {
    Q_OBJECT

    template <typename Widget>
    Widget* option(const char* id)
    {
        return m_window->findChild<ui::ToolPanel*>()->findChild<Widget*>(QLatin1StringView(id));
    }
    int inked()
    {
        int count = 0;
        for (int y = 0; y < 100; ++y) {
            for (int x = 0; x < 100; ++x)
                count += pixel(x, y) == kInk ? 1 : 0;
        }
        return count;
    }
    static std::shared_ptr<PixelImage> chequered()
    {
        auto image = std::make_shared<PixelImage>(Size{2, 2}, kInk);
        image->row(0)[1] = kBlack;
        image->row(1)[0] = kBlack;
        return image;
    }

private Q_SLOTS:
    void initTestCase() { prepareApplication(); }
    void init() { openWindow(); }
    void cleanup() { closeWindow(); }

    void everyToolHasAnActionWithAnIcon()
    {
        for (const char* id : {"brush", "pattern-brush", "motif-brush", "symmetry-pencil", "fill", "line", "rectangle",
                               "filled-rectangle", "ellipse", "filled-ellipse", "polygon", "star", "path", "spline",
                               "freehand"}) {
            QAction* tool = action((std::string("tools.") + id).c_str());
            QVERIFY2(tool, id);
            QVERIFY2(!tool->icon().isNull(), id);
            tool->trigger();
            QCOMPARE(m_window->editor().tool().id, std::string(id));
        }
    }

    void softBrushStrokeIsOneUndoStep()
    {
        action("tools.brush")->trigger();
        m_window->editor().setBrushTip({15, BrushShape::Round});
        option<QSpinBox>("opacity")->setValue(50);
        drag({20, 50}, {80, 50});
        QCOMPARE(pixel(50, 50), mixColors(kWhite, kInk, 128));
        QCOMPARE(pixel(50, 70), kWhite);
        action("edit.undo")->trigger();
        QCOMPARE(pixel(50, 50), kWhite);
        QVERIFY(!action("edit.undo")->isEnabled());
    }

    void shapesUseTheOptionsPanelAndModifiers()
    {
        action("tools.rectangle")->trigger();
        option<QSpinBox>("width")->setValue(3);
        drag({10, 10}, {40, 30});
        QCOMPARE(pixel(12, 20), kInk);
        QCOMPARE(pixel(13, 20), kWhite);
        QCOMPARE(pixel(40, 30), kInk);

        action("tools.filled-rectangle")->trigger();
        drag({70, 70}, {75, 72}, Qt::ShiftModifier | Qt::AltModifier);
        for (int y = 60; y < 85; ++y) {
            for (int x = 60; x < 85; ++x)
                QCOMPARE(pixel(x, y) == kInk, x >= 65 && x <= 75 && y >= 65 && y <= 75);
        }

        action("tools.star")->trigger();
        const int before = inked();
        option<QCheckBox>("filled")->setChecked(true);
        drag({50, 40}, {90, 60});
        QVERIFY(inked() > before + 150);
    }

    void fillUsesColourAndPattern()
    {
        action("tools.rectangle")->trigger();
        drag({20, 20}, {60, 60});
        action("tools.fill")->trigger();
        m_window->editor().setColor(kBlack);
        click({40, 40});
        QCOMPARE(pixel(21, 21), kBlack);
        QCOMPARE(pixel(20, 20), kInk);
        QCOMPARE(pixel(5, 5), kWhite);

        auto* source = option<QComboBox>("source");
        source->setCurrentIndex(source->findData(QStringLiteral("pattern")));
        QSignalSpy refused(&viewport(), &ui::CanvasViewport::toolRefused);
        click({5, 5});
        QCOMPARE(refused.count(), 1);
        QCOMPARE(pixel(5, 5), kWhite);
        m_window->editor().setPattern(chequered());
        click({5, 5});
        QCOMPARE(pixel(0, 0), kInk);
        QCOMPARE(pixel(1, 0), kBlack);
        QCOMPARE(pixel(98, 99), kBlack);
        action("edit.undo")->trigger();
        QCOMPARE(pixel(0, 0), kWhite);
        QCOMPARE(pixel(40, 40), kBlack);
    }

    void pathByClicksEndsWithEnterAndTakesPointsBack()
    {
        action("tools.path")->trigger();
        click({10, 10});
        click({50, 10});
        click({50, 80});
        QVERIFY(viewport().isInteracting());
        QCOMPARE(inked(), 0);
        QTest::keyClick(&viewport(), Qt::Key_Backspace);
        click({90, 10});
        QTest::keyClick(&viewport(), Qt::Key_Return);
        QVERIFY(!viewport().isInteracting());
        QCOMPARE(inked(), 81);
        QCOMPARE(pixel(50, 10), kInk);
        QCOMPARE(pixel(50, 11), kWhite);

        click({10, 30});
        click({40, 30});
        QTest::keyClick(&viewport(), Qt::Key_Escape);
        QVERIFY(!viewport().isInteracting());
        QCOMPARE(inked(), 81);
    }

    void doubleClickEndsACurveAndAToolChangeKeepsIt()
    {
        action("tools.spline")->trigger();
        click({10, 50});
        click({50, 20});
        QTest::mousePress(&viewport(), Qt::LeftButton, {}, at(90, 50));
        QTest::mouseRelease(&viewport(), Qt::LeftButton, {}, at(90, 50));
        QTest::mouseDClick(&viewport(), Qt::LeftButton, {}, at(90, 50));
        QTest::mouseRelease(&viewport(), Qt::LeftButton, {}, at(90, 50));
        QVERIFY(!viewport().isInteracting());
        QCOMPARE(pixel(10, 50), kInk);
        QCOMPARE(pixel(90, 50), kInk);
        const int first = inked();
        QVERIFY(first >= 81);

        click({10, 90});
        click({90, 90});
        action("tools.pencil")->trigger();
        QVERIFY(!viewport().isInteracting());
        QCOMPARE(inked(), first + 81);
    }

    void draggingAPathPointBendsIt()
    {
        action("tools.path")->trigger();
        drag({20, 60}, {20, 30});
        drag({80, 60}, {80, 90});
        QTest::keyClick(&viewport(), Qt::Key_Return);
        QCOMPARE(pixel(20, 60), kInk);
        QCOMPARE(pixel(80, 60), kInk);
        QCOMPARE(pixel(50, 60), kWhite);
        bool above = false;
        for (int y = 30; y < 45; ++y)
            above = above || pixel(50, y) == kInk;
        QVERIFY(above);
    }

    void motifBrushNeedsAMotif()
    {
        action("tools.motif-brush")->trigger();
        QSignalSpy refused(&viewport(), &ui::CanvasViewport::toolRefused);
        click({30, 30});
        QCOMPARE(refused.count(), 1);
        QVERIFY(!document().isModified());
        auto motif = std::make_shared<PixelImage>(Size{3, 3}, kInk);
        motif->row(1)[1] = kBlack;
        m_window->editor().setMotif(motif);
        option<QSpinBox>("spacing")->setValue(400); // 12 px
        drag({30, 30}, {67, 30}); // a little further, as the pointer does not hit the middle at 125 %
        for (const int x : {30, 42, 54, 66}) {
            QCOMPARE(pixel(x - 1, 29), kInk);
            QCOMPARE(pixel(x, 30), kBlack);
        }
        QCOMPARE(pixel(36, 30), kWhite);
    }

    void symmetryPencilAndRepeat()
    {
        RapportSettings rapport = document().state().rapport;
        rapport.drawAcross = true;
        QVERIFY(document().setRapport(rapport));
        action("tools.symmetry-pencil")->trigger();
        auto* mode = option<QComboBox>("mode");
        mode->setCurrentIndex(mode->findData(QStringLiteral("both")));
        drag({3, 10}, {-2, 10});
        for (const int y : {10, 89}) {
            for (int x = 0; x < 100; ++x)
                QCOMPARE(pixel(x, y) == kInk, x <= 3 || x >= 96);
        }
        QCOMPARE(inked(), 16);
    }

    void freehandLineFollowsThePointer()
    {
        action("tools.freehand")->trigger();
        drag({10, 70}, {90, 70});
        QCOMPARE(inked(), 81);
        QTest::mousePress(&viewport(), Qt::LeftButton, {}, at(10, 20));
        QTest::keyClick(&viewport(), Qt::Key_Escape);
        QTest::mouseRelease(&viewport(), Qt::LeftButton, {}, at(10, 20));
        QCOMPARE(inked(), 81);
    }

    void protectedColoursStay()
    {
        const Rgba8 blue{0, 0, 200, 255};
        DocumentState state = document().snapshot();
        for (int y = 0; y < 100; ++y)
            state.layers[0].pixels.fillSpan(y, 40, 50, blue);
        QVERIFY(document().apply(state, "Stripe"));
        auto* protect = m_window->findChild<QToolButton*>(QStringLiteral("protectColor"));
        m_window->editor().setColor(blue);
        QVERIFY(!protect->isChecked());
        protect->click();
        QVERIFY(protect->isChecked());
        m_window->editor().setColor(kInk);
        QVERIFY(!protect->isChecked());
        m_window->editor().setTool("pencil");
        drag({20, 30}, {70, 30});
        QCOMPARE(pixel(35, 30), kInk);
        QCOMPARE(pixel(45, 30), blue);
        QCOMPARE(pixel(55, 30), kInk);
        m_window->findChild<QToolButton*>(QStringLiteral("protectNone"))->click();
        drag({20, 60}, {70, 60});
        QCOMPARE(pixel(45, 60), kInk);
    }

    void everyWayOfDrawingRespectsProtectedColours()
    {
        const Rgba8 blue{0, 0, 200, 255};
        DocumentState state = document().snapshot();
        for (int y = 0; y < 100; ++y)
            state.layers[0].pixels.fillSpan(y, 40, 50, blue);
        QVERIFY(document().apply(state, "Stripe"));
        document().setProtectedColors({blue});
        // The fill tool, on the stripe itself and in everything at once.
        m_window->editor().setTool("fill");
        click({45, 50});
        QCOMPARE(pixel(45, 50), blue);
        ParamSet options = m_window->editor().toolOptions("fill");
        options.set("contiguous", ParamValue{false});
        options.set("tolerance", ParamValue{std::int64_t{255}});
        m_window->editor().setToolOptions("fill", options);
        click({5, 5});
        QCOMPARE(pixel(5, 5), kInk);
        QCOMPARE(pixel(90, 90), kInk);
        QCOMPARE(pixel(45, 50), blue);
    }

    void hugeShapesRespectProtectedColours()
    {
        const Rgba8 blue{0, 0, 200, 255};
        DocumentState state = DocumentState::create({2300, 2300}, kWhite);
        for (int y = 0; y < 2300; ++y)
            state.layers[0].pixels.fillSpan(y, 1000, 1100, blue);
        // More pixels than a shape draws while it is dragged.
        loom::drawing::SpanRegion region(Rect{0, 0, 2300, 2300});
        for (int y = 10; y < 2290; ++y)
            region.add(y, 10, 2290);
        region.normalize();
        loom::drawing::paintRegion(state, state.activeLayer, region, {kInk, nullptr, {blue}});
        QCOMPARE(state.layers[0].pixels.pixel(500, 500), kInk);
        QCOMPARE(state.layers[0].pixels.pixel(1050, 500), blue);
        QCOMPARE(state.layers[0].pixels.pixel(5, 500), kWhite);
    }
};

QTEST_MAIN(DrawingTest)
#include "DrawingTest.moc"
