#include "ui/UiTest.h"

#include "ui/features/ColorReductionView.h"
#include "ui/features/ColorwayCompare.h"
#include "ui/features/JacquardPreview.h"
#include "ui/features/SimulationView.h"
#include "ui/features/SimulationWindow.h"

#include <QLabel>
#include <QScreen>
#include <QWindow>

#include <algorithm>
#include <cmath>
#include <cstdlib>

using namespace loom;
using namespace loom::ui;
using namespace loom::test;
using namespace Qt::StringLiterals;

/// Runs with the two screens of data/two-screens.json: 100 % and, beside it, 150 %.
class ScreensTest final : public UiTest {
    Q_OBJECT

    static QImage shot(QWidget& view) { return view.grab().toImage().convertToFormat(QImage::Format_RGB32); }
    /// Mean difference of two pictures of the same size, 0 to 255.
    static double difference(const QImage& a, const QImage& b)
    {
        double sum = 0.0;
        for (int y = 0; y < a.height(); ++y) {
            for (int x = 0; x < a.width(); ++x) {
                const QRgb p = a.pixel(x, y);
                const QRgb q = b.pixel(x, y);
                sum += std::abs(qRed(p) - qRed(q)) + std::abs(qGreen(p) - qGreen(q)) + std::abs(qBlue(p) - qBlue(q));
            }
        }
        return sum / (3.0 * a.width() * a.height());
    }
    /// The offscreen platform does not notice by itself where a window is, and puts it
    /// back once because of events that were on their way.
    static void toSharpScreen(QWidget& window)
    {
        for (int i = 0; i < 2; ++i) {
            window.windowHandle()->setScreen(QGuiApplication::screens().at(1));
            QCoreApplication::processEvents();
        }
    }
    /// On the other screen a view has to show at once what it shows after it was resized.
    static void moveAndCompare(QWidget& view, const std::function<bool()>& isReady)
    {
        QCOMPARE(view.devicePixelRatioF(), 1.0);
        QTRY_VERIFY(isReady());
        // Windows keeps the size of a window in points, so nothing is resized.
        const QSize size = view.size();
        view.setFixedSize(size);
        toSharpScreen(*view.window());
        QCOMPARE(view.devicePixelRatioF(), 1.5);
        QTRY_VERIFY(isReady());
        QCOMPARE(view.size(), size);
        const QImage moved = shot(view);
        QCOMPARE(moved.size(), (QSizeF(size) * 1.5).toSize());
        view.setFixedSize(size + QSize(9, 9));
        QCoreApplication::processEvents();
        view.setFixedSize(size);
        QCoreApplication::processEvents();
        QTRY_VERIFY(isReady());
        const double changed = difference(moved, shot(view));
        QVERIFY2(changed < 1.0, qPrintable(u"mean difference %1"_s.arg(changed)));
    }

private Q_SLOTS:
    void initTestCase()
    {
        prepareApplication();
        if (QGuiApplication::screens().size() != 2)
            QSKIP("Needs the two screens of data/two-screens.json");
    }
    void init()
    {
        openWindow();
        m_window->move(20, 20);
        // Large areas, whose edges move if the scale is wrong.
        DocumentState next = document().snapshot();
        for (int y = 20; y < 70; ++y) {
            for (int x = 10; x < 60; ++x)
                next.layers.front().pixels.setPixel(x, y, kInk);
        }
        QVERIFY(document().apply(std::move(next), "Paint"));
    }
    void cleanup() { closeWindow(); }

    void simulation()
    {
        action("simulation.show")->trigger();
        auto* window = m_window->findChild<SimulationWindow*>();
        window->move(40, 40);
        SimulationView& view = window->view();
        moveAndCompare(view, [&view] { return view.isComplete(); });
    }

    void lookingAtTheDraft()
    {
        action("textile.preview")->trigger();
        auto* window = m_window->findChild<JacquardPreviewWindow*>();
        QVERIFY(window);
        window->move(40, 40);
        PlanView& view = window->view();
        view.fit();
        auto* status = window->findChild<QLabel*>(u"previewStatus"_s);
        moveAndCompare(view, [status] { return status->text().contains(u"100 ends"_s); });
    }

    void colourways()
    {
        action("colorways.compare")->trigger();
        auto* window = m_window->findChild<ColorwayCompareWindow*>();
        QVERIFY(window);
        window->move(40, 40);
        moveAndCompare(window->view(), [] { return true; });
    }

    void colourReduction()
    {
        withNextDialog([](QDialog& dialog) {
            dialog.move(40, 40);
            auto* view = dialog.findChild<ColorReductionView*>(u"before"_s);
            QVERIFY(view);
            auto* after = dialog.findChild<ColorReductionView*>(u"after"_s);
            after->setFixedSize(after->size()); // the two always show the same part
            moveAndCompare(*view, [] { return true; });
            dialog.reject();
        });
        action("colors.reduce")->trigger();
    }

    /// The canvas keeps its zoom in pixels of the screen, so it is drawn smaller; what
    /// matters is that the pointer still meets the pixel under it.
    void canvas()
    {
        toSharpScreen(*m_window);
        QCOMPARE(viewport().devicePixelRatioF(), 1.5);
        const Size size = viewport().view().viewport();
        QCOMPARE(size.width, qRound(viewport().width() * 1.5));
        QCOMPARE(size.height, qRound(viewport().height() * 1.5));
        click({80, 85});
        QCOMPARE(pixel(80, 85), kInk);
    }
};

QTEST_MAIN(ScreensTest)
#include "ScreensTest.moc"
