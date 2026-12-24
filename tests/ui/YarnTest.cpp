// Yarns in the user interface: scan, library, threads of a design, simulation.

#include "database/Database.h"
#include "production/PileStorage.h"
#include "production/ProductionData.h"
#include "textile/TextileJson.h"
#include "textile/YarnFiles.h"
#include "ui/UiTest.h"
#include "ui/features/SimulationDesign.h"
#include "ui/features/SimulationView.h"
#include "ui/features/SimulationWindow.h"
#include "ui/features/YarnDialog.h"
#include "ui/features/YarnScanDialog.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QImage>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPainter>
#include <QPushButton>
#include <QTemporaryDir>

using namespace loom;
using namespace loom::ui;
using namespace Qt::StringLiterals;

class YarnTest final : public test::UiTest {
    Q_OBJECT

    QTemporaryDir m_folder;
    QString m_picture;

    void withDialog(std::function<void(YarnDialog&)> use)
    {
        withNextDialog([use = std::move(use)](QDialog& dialog) { use(dynamic_cast<YarnDialog&>(dialog)); });
        action("textile.yarnLibrary")->trigger();
    }
    template <typename T>
    static T* child(QWidget& dialog, const char* name) { return dialog.findChild<T*>(QString::fromLatin1(name)); }
    static void accept(QDialog& dialog) { dialog.findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok)->click(); }
    static void choose(QComboBox* box, const QString& text)
    {
        const int index = box->findText(text);
        QVERIFY2(index >= 0, qPrintable(text));
        box->setCurrentIndex(index);
        Q_EMIT box->activated(index);
    }

private Q_SLOTS:
    void initTestCase()
    {
        prepareApplication();
        // A brown yarn, 24 pixels thick, on white paper at 600 pixels per inch.
        QImage image(600, 200, QImage::Format_RGB32);
        image.fill(Qt::white);
        QPainter painter(&image);
        painter.fillRect(0, 90, 600, 24, QColor(120, 70, 30));
        painter.end();
        image.setDotsPerMeterX(23622);
        image.setDotsPerMeterY(23622);
        m_picture = m_folder.filePath(u"yarn.png"_s);
        QVERIFY(image.save(m_picture));
    }
    void init()
    {
        QDir(QDir(libraryDirectory()).filePath(u"yarns"_s)).removeRecursively();
        openWindow();
    }
    void cleanup() { closeWindow(); }

    void aScanIsMeasured()
    {
        YarnScanDialog dialog(m_folder.path());
        dialog.show();
        auto* ok = dialog.findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok);
        QVERIFY(!ok->isEnabled());
        dialog.openPicture(m_picture);
        QTRY_VERIFY(ok->isEnabled());
        QCOMPARE(child<QDoubleSpinBox>(dialog, "yarnScanResolution")->value(), 600.0);
        QVERIFY(dialog.result()->diameter.has_value());
        QVERIFY(qAbs(*dialog.result()->diameter - 24.0 / 600.0 * 25.4) < 0.01);
        QCOMPARE(dialog.result()->color, (Rgba8{120, 70, 30, 255}));

        // A rectangle beside the yarn has none; one around it has.
        auto* view = dialog.findChild<ScanView*>();
        const auto dragOver = [&](QPointF from, QPointF to) {
            QTest::mousePress(view, Qt::LeftButton, {}, view->positionOf(from).toPoint());
            QMouseEvent move(QEvent::MouseMove, view->positionOf(to), view->mapToGlobal(view->positionOf(to)), Qt::NoButton, Qt::LeftButton, {});
            QApplication::sendEvent(view, &move);
            QTest::mouseRelease(view, Qt::LeftButton, {}, view->positionOf(to).toPoint());
        };
        dragOver({20, 10}, {300, 60});
        QTRY_VERIFY(child<QLabel>(dialog, "yarnScanValues")->text().contains(u"No yarn was found"_s));
        QVERIFY(!ok->isEnabled());
        dragOver({100, 40}, {400, 160});
        QTRY_VERIFY(ok->isEnabled());
        QVERIFY(qAbs(view->area().width - 300) <= 3);
        child<QDoubleSpinBox>(dialog, "yarnScanResolution")->setValue(0.0);
        QTRY_VERIFY(ok->isEnabled() && !dialog.result()->diameter);
        dialog.openPicture(m_folder.filePath(u"missing.png"_s));
        QTRY_VERIFY(child<QLabel>(dialog, "yarnScanValues")->text().size() > 0 && !ok->isEnabled());
        dialog.reject();
    }

    void theLibraryIsKeptAndYarnsAreLinked()
    {
        const auto before = document().state().extensions;
        withDialog([this](YarnDialog& dialog) {
            auto* list = child<QListWidget>(dialog, "yarnList");
            QCOMPARE(list->count(), 0);
            // From a scan.
            withNextDialog([this](QDialog& scan) {
                auto& scanner = dynamic_cast<YarnScanDialog&>(scan);
                scanner.openPicture(m_picture);
                QTRY_VERIFY(scanner.result().has_value());
                accept(scan);
            });
            child<QPushButton>(dialog, "yarnScanNew")->click();
            QTRY_COMPARE(list->count(), 1);
            QTRY_VERIFY(child<QDoubleSpinBox>(dialog, "yarnDiameter")->value() > 1.0);
            auto* name = child<QLineEdit>(dialog, "yarnName");
            name->selectAll();
            QTest::keyClicks(name, u"Brown wool"_s);
            child<QLineEdit>(dialog, "yarnMaterial")->setFocus();
            QTest::keyClicks(child<QLineEdit>(dialog, "yarnMaterial"), u"wool"_s);
            child<QDoubleSpinBox>(dialog, "yarnCount")->setValue(4.5);
            choose(child<QComboBox>(dialog, "yarnUnit"), u"Nm"_s);
            child<QDoubleSpinBox>(dialog, "yarnTurns")->setValue(250.0);
            choose(child<QComboBox>(dialog, "yarnTwist"), u"Z twist"_s);
            // Black warp, white weft.
            choose(child<QComboBox>(dialog, "threadYarn0"), u"Brown wool"_s);
            child<QCheckBox>(dialog, "yarnProduction")->setChecked(true);
            accept(dialog);
        });
        const YarnSet set = yarnsOf(document().state()).value();
        QCOMPARE(set.yarns.size(), std::size_t{1});
        const YarnSample yarn = set.yarns[0];
        QCOMPARE(yarn.name, std::string("Brown wool"));
        QCOMPARE(yarn.material, std::string("wool"));
        QCOMPARE(yarn.count, 4.5);
        QCOMPARE(yarn.unit, YarnCountUnit::Nm);
        QCOMPARE(yarn.twist, YarnTwist::Z);
        QVERIFY(yarn.texture.has_value());
        const production::ProductionData data = production::productionData(document().state()).value();
        QCOMPARE(data.yarns.size(), std::size_t{1});
        QCOMPARE(data.yarns[0].density, 4.5);
        const QList<LibraryYarn> library = loadYarns();
        QCOMPARE(library.size(), 1);
        QCOMPARE(library[0].yarn, yarn);
        action("edit.undo")->trigger();
        QVERIFY(document().state().extensions == before);
        action("edit.redo")->trigger();

        // Deleted from the library, the design keeps it.
        withDialog([](YarnDialog& dialog) {
            QTRY_COMPARE(child<QListWidget>(dialog, "yarnList")->count(), 1);
            answerNextQuestion(QMessageBox::Yes);
            child<QPushButton>(dialog, "yarnDelete")->click();
            QCOMPARE(child<QListWidget>(dialog, "yarnList")->count(), 0);
            QTRY_VERIFY(child<QComboBox>(dialog, "threadYarn0")->currentText().contains(u"only in this design"_s));
            accept(dialog);
        });
        QCOMPARE(loadYarns().size(), 0);
        QCOMPARE(yarnsOf(document().state()).value(), set);
        withDialog([](YarnDialog& dialog) {
            auto* box = child<QComboBox>(dialog, "threadYarn0");
            box->setCurrentIndex(0);
            Q_EMIT box->activated(0);
            accept(dialog);
        });
        QVERIFY(!document().state().extensions.contains(kYarnExtension));
    }

    void theLibraryKeepsWhatWasTypedLast()
    {
        withDialog([](YarnDialog& dialog) {
            child<QPushButton>(dialog, "yarnNew")->click();
            QTRY_COMPARE(child<QListWidget>(dialog, "yarnList")->count(), 1);
            auto* diameter = child<QDoubleSpinBox>(dialog, "yarnDiameter");
            diameter->setFocus();
            diameter->selectAll();
            QTest::keyClicks(diameter, diameter->locale().toString(0.7, 'f', 1));
            dialog.reject(); // as the escape key does
        });
        const QList<LibraryYarn> library = loadYarns();
        QCOMPARE(library.size(), 1);
        QCOMPARE(library[0].yarn.diameter, 0.7);
    }

    void theSimulationShowsWhatIsWoven()
    {
        DocumentState state = document().snapshot();
        TextileData data = defaultTextileData(state);
        data.warp = {{Rgba8{170, 40, 40, 255}, 1}};
        data.weft = {{Rgba8{40, 60, 150, 255}, 1}};
        data.groundWeave = "satin8";
        state.extensions[kTextileExtension] = writeTextileData(data);
        QVERIFY(document().apply(state, "Weave"));
        action("simulation.show")->trigger();
        auto* window = m_window->findChild<SimulationWindow*>();
        QVERIFY(window);
        auto* structure = child<QComboBox>(*window, "simulationStructure");
        QCOMPARE(structure->count(), 3);
        QTRY_VERIFY(!window->view().isDrawing());
        const auto mean = [&] {
            const QImage image = window->view().grab().toImage().scaled(1, 1, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
            return image.pixelColor(0, 0);
        };
        structure->setCurrentIndex(1);
        QTRY_VERIFY(!window->view().isDrawing() && mean().red() > mean().blue() + 20); // ends lie on top
        structure->setCurrentIndex(2);
        QTRY_VERIFY(!window->view().isDrawing() && mean().blue() > mean().red() + 20);
        QVERIFY(window->view().failure().isEmpty());

        // Frames of a carpet are offered as soon as there are some; the choice stays.
        state = document().snapshot();
        PileCarpet carpet;
        carpet.frames = {{"", {{kWhite, 1}}}};
        production::setPileCarpet(state, carpet);
        QVERIFY(document().apply(state, "Frames"));
        QTRY_COMPARE(structure->count(), 4);
        QCOMPARE(structure->currentIndex(), 2);
        structure->setCurrentIndex(3);
        QTRY_VERIFY(!window->view().isDrawing() && mean().red() > 120);
        QVERIFY(!child<QLabel>(*window, "simulationMessage")->text().contains(u"left out"_s));
        carpet.frames[0].colors = {{kBlack, 1}};
        state = document().snapshot();
        production::setPileCarpet(state, carpet);
        QVERIFY(document().apply(state, "Other frame"));
        QTRY_VERIFY(child<QLabel>(*window, "simulationMessage")->text().contains(u"left out"_s));
        action("edit.undo")->trigger();
        carpet.frames[0].colors = {{kWhite, 1}};
        action("edit.undo")->trigger();
        QTRY_COMPARE(structure->count(), 3);
        QCOMPARE(structure->currentIndex(), 0);
        QVERIFY(!child<QLabel>(*window, "simulationStructureNote")->text().isEmpty());
        // The picture follows: the design is white, the carpet was, too, but the cloth's
        // structure is gone from the view.
        QTRY_VERIFY(window->view().design()->simulatedAs() == SimulatedAs::Settings);
        QTRY_VERIFY(!window->view().isDrawing());
        // Errors are named, not blamed on the memory.
        state = document().snapshot();
        for (int i = 0; i < 400; ++i)
            state.layers[0].pixels.setPixel(i % 100, i / 100, {static_cast<std::uint8_t>(i % 256), static_cast<std::uint8_t>(i / 256), 9, 255});
        production::setPileCarpet(state, carpet);
        QVERIFY(document().apply(state, "Many colours"));
        QTRY_COMPARE(structure->count(), 4);
        structure->setCurrentIndex(3);
        QTRY_VERIFY(window->view().failure().contains(u"256"_s));
        window->close();
    }

    void damagedYarnsAreNotTrusted()
    {
        YarnSet set;
        const YarnSample yarn{"1", "Wool", "", {}, YarnCountUnit::Tex, {}, YarnTwist::Unknown, 0.5, kBlack,
                              YarnTexture{2, 1, 1.0, {kBlack, kWhite}}};
        set.link(kBlack, &yarn, true);
        const std::string text = writeYarnSet(set);
        QCOMPARE(readYarnSet(text).value(), set);
        for (const auto& [from, to] : {std::pair{"\"version\":1", "\"version\":2"}, {"\"tex\"", "\"kilo\""}, {"\"length\":1", "\"length\":-1"},
                                       {"\"yarn\":\"1\"", "\"yarn\":\"2\""}, {"\"png\":\"", "\"png\":\"AAAA"}, {"#000000", "black"}}) {
            QString changed = QString::fromStdString(text);
            changed.replace(QString::fromLatin1(from), QString::fromLatin1(to));
            QVERIFY(changed.toStdString() != text);
            QVERIFY2(!readYarnSet(changed.toStdString()).ok(), to);
        }
        QVERIFY(!readYarnSet("").ok());
    }
};

QTEST_MAIN(YarnTest)
#include "YarnTest.moc"
