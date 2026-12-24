#include "ui/UiTest.h"

#include "database/Database.h"
#include "ui/ParamForm.h"
#include "ui/features/SimulationExport.h"
#include "ui/features/SimulationLight.h"
#include "ui/features/SimulationMaterials.h"
#include "ui/features/SimulationView.h"
#include "ui/features/SimulationWindow.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFile>
#include <QImage>
#include <QInputDialog>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QPointer>
#include <QSignalSpy>
#include <QSpinBox>
#include <QTemporaryDir>
#include <QToolButton>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>
#include <memory>
#include <utility>

using namespace loom;
using namespace loom::ui;
using namespace Qt::StringLiterals;

using loom::test::kInk;

class SimulationTest final : public loom::test::UiTest {
    Q_OBJECT

    static constexpr int kPatience = 60000; ///< ms; a debug build on a busy computer

    SimulationWindow& window() { return *m_window->findChild<SimulationWindow*>(); }
    template <typename T>
    T* control(const char* name)
    {
        T* found = window().findChild<T*>(QLatin1StringView(name));
        if (!found)
            qFatal("no control %s", name);
        return found;
    }
    SimulationWindow* openSimulation()
    {
        action("simulation.show")->trigger();
        auto* opened = m_window->findChild<SimulationWindow*>();
        // Small, as most tests need no more than a few tiles.
        opened->resize(opened->minimumSizeHint().expandedTo({700, 420}));
        return opened;
    }
    static QImage shot(SimulationView& view) { return view.grab().toImage().convertToFormat(QImage::Format_RGB32); }
    /// Mean colour around the middle of the view.
    static QColor middle(const QImage& image, int side = 60)
    {
        double r = 0.0;
        double g = 0.0;
        double b = 0.0;
        for (int y = 0; y < side; ++y) {
            for (int x = 0; x < side; ++x) {
                const QRgb c = image.pixel((image.width() - side) / 2 + x, (image.height() - side) / 2 + y);
                r += qRed(c);
                g += qGreen(c);
                b += qBlue(c);
            }
        }
        const double count = side * side;
        return QColor(static_cast<int>(r / count), static_cast<int>(g / count), static_cast<int>(b / count));
    }
    static bool isNear(QColor a, QColor b, int limit)
    {
        return std::abs(a.red() - b.red()) <= limit && std::abs(a.green() - b.green()) <= limit && std::abs(a.blue() - b.blue()) <= limit;
    }
    /// The whole design in ink, 1 mm per pixel.
    void paintDesign()
    {
        DocumentState next = document().snapshot();
        next.properties.pixelsPerInchX = 25.4;
        next.properties.pixelsPerInchY = 25.4;
        next.layers.front().pixels.fill(kInk);
        QVERIFY(document().apply(std::move(next), "Paint"));
    }

private Q_SLOTS:
    void initTestCase() { prepareApplication(); }
    void init()
    {
        QDir(libraryDirectory()).removeRecursively();
        openWindow();
    }
    void cleanup() { closeWindow(); }

    void showsTheDesignAndNeverChangesIt()
    {
        drag({10, 50}, {90, 50});
        const DocumentState before = document().snapshot();
        const bool modified = document().isModified();
        QVERIFY(action("simulation.show")->isEnabled());
        openSimulation();
        QVERIFY(!window().isModal());
        QVERIFY(control<QLabel>("simulationNote")->text().contains(u"not a physically accurate"_s));
        SimulationView& view = window().view();
        QTRY_VERIFY_WITH_TIMEOUT(view.isComplete(), kPatience);
        // White carpet with a shaded surface on a dark ground.
        const QImage fitted = shot(view);
        QVERIFY(fitted.pixelColor(1, 1).lightness() < 200);
        QVERIFY(middle(fitted.copy(0, 0, fitted.width(), 2 * fitted.height() / 3), 20).lightness() > 190);

        action("simulation.show")->trigger(); // comes to the front, no second one
        QCOMPARE(m_window->findChildren<SimulationWindow*>().size(), 1);

        control<QToolButton>("tufts")->click();
        QVERIFY(view.showsTufts());
        QTRY_VERIFY_WITH_TIMEOUT(view.isComplete(), kPatience);
        control<QComboBox>("construction")->setCurrentIndex(1);
        QTRY_VERIFY_WITH_TIMEOUT(view.isComplete(), kPatience);
        QCOMPARE(compareStates(before, document().state()).isEmpty(), true);
        QCOMPARE(document().isModified(), modified);

        const QPointer<SimulationWindow> watched(&window());
        window().close();
        QTRY_VERIFY(!watched);
        action("simulation.show")->trigger(); // the last settings come back
        QCOMPARE(control<QComboBox>("construction")->currentIndex(), 1);
    }

    void zoomsAndPans()
    {
        openSimulation();
        SimulationView& view = window().view();
        const double fitted = view.scale();
        QWheelEvent turn(QPointF(view.rect().center()), view.mapToGlobal(QPointF(view.rect().center())), {}, {0, 360}, Qt::NoButton, Qt::NoModifier,
                         Qt::NoScrollPhase, false);
        QApplication::sendEvent(&view, &turn);
        QVERIFY(std::abs(view.scale() - fitted * std::pow(1.25, 3.0)) < 1e-6);
        QTest::keyClick(&view, Qt::Key_1);
        QVERIFY(std::abs(view.tuftPixels() - 24.0) < 0.01);

        const Rect before = view.visiblePicture();
        const double ratio = view.devicePixelRatioF();
        QTest::mousePress(&view, Qt::LeftButton, {}, {100, 100});
        QMouseEvent move(QEvent::MouseMove, QPointF(70, 90), view.mapToGlobal(QPointF(70, 90)), Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(&view, &move);
        QTest::mouseRelease(&view, Qt::LeftButton, {}, {70, 90});
        QVERIFY(std::abs(view.visiblePicture().x - before.x - 30 * ratio) <= 1.0);
        QVERIFY(std::abs(view.visiblePicture().y - before.y - 10 * ratio) <= 1.0);
        QTRY_VERIFY_WITH_TIMEOUT(view.isComplete(), kPatience);

        // Far beyond both ends of the range.
        for (int i = 0; i < 60; ++i)
            view.zoomIn();
        QVERIFY(view.tuftPixels() < 260.0);
        for (int i = 0; i < 60; ++i)
            view.zoomOut();
        QVERIFY(view.scale() > 0.2 * fitted);
        control<QToolButton>("fit")->click();
        QCOMPARE(view.scale(), fitted);
        QTRY_VERIFY_WITH_TIMEOUT(view.isComplete(), kPatience);
    }

    void changedSettingsReplaceAPictureThatIsBeingDrawn()
    {
        paintDesign();
        openSimulation();
        SimulationView& view = window().view();
        view.zoomToTufts();
        auto* azimuth = control<QDoubleSpinBox>("azimuth");
        for (int i = 0; i < 40; ++i) { // as when dragging; must not wait for any of them
            azimuth->setValue(i * 7.0);
            QCoreApplication::processEvents();
        }
        azimuth->setValue(270.0);
        QTRY_VERIFY_WITH_TIMEOUT(view.isComplete(), kPatience);
        const QImage left = shot(view);
        azimuth->setValue(90.0);
        QVERIFY(!view.isComplete());
        QTRY_VERIFY_WITH_TIMEOUT(view.isComplete(), kPatience);
        const QImage right = shot(view);
        QVERIFY(left != right);
        azimuth->setValue(270.0);
        QTRY_VERIFY_WITH_TIMEOUT(view.isComplete(), kPatience);
        QCOMPARE(shot(view), left); // the same settings give the same picture

        control<QDoubleSpinBox>("intensity")->setValue(0.0);
        control<QDoubleSpinBox>("ambient")->setValue(0.0);
        QTRY_VERIFY_WITH_TIMEOUT(view.isComplete(), kPatience);
        QVERIFY(middle(shot(view)).lightness() < 3);
    }

    void lightDialAndNumbersAgree()
    {
        openSimulation();
        auto* dial = control<LightDial>("lightDial");
        auto* azimuth = control<QDoubleSpinBox>("azimuth");
        auto* elevation = control<QDoubleSpinBox>("elevation");
        QTest::mouseClick(dial, Qt::LeftButton, {}, QPoint(dial->width() - 1, dial->height() / 2));
        QVERIFY(std::abs(azimuth->value() - 90.0) < 3.0);
        QCOMPARE(elevation->value(), 10.0);
        QCOMPARE(window().view().settings().light.elevation, 10.0);
        azimuth->setValue(180.0);
        QCOMPARE(dial->azimuth(), 180.0);
        QVERIFY(dial->sunPosition().y() > dial->height() * 0.8);
        QTest::keyClick(dial, Qt::Key_Up);
        QCOMPARE(elevation->value(), 15.0);
    }

    void switchesToTheFlatDesign()
    {
        paintDesign();
        openSimulation();
        SimulationView& view = window().view();
        QTRY_VERIFY_WITH_TIMEOUT(view.isComplete(), kPatience);
        const QColor simulated = middle(shot(view));
        QVERIFY(isNear(simulated, QColor(200, 10, 20), 45));
        auto* flat = control<QToolButton>("showFlat");
        flat->click();
        QTRY_VERIFY_WITH_TIMEOUT(view.isComplete(), kPatience);
        const QImage plain = shot(view);
        QCOMPARE(plain.pixelColor(plain.rect().center()), QColor(200, 10, 20));
        QCOMPARE(middle(plain), QColor(200, 10, 20));
        flat->click();
        QVERIFY(view.isComplete()); // both pictures are kept
        QCOMPARE(middle(shot(view)), simulated);
    }

    void followsTheDesign()
    {
        openSimulation();
        SimulationView& view = window().view();
        control<QToolButton>("showFlat")->click();
        QTRY_VERIFY_WITH_TIMEOUT(view.isComplete(), kPatience);
        QCOMPARE(middle(shot(view)), QColor(Qt::white));
        paintDesign();
        QTRY_COMPARE_WITH_TIMEOUT(middle(shot(view)), QColor(200, 10, 20), kPatience);

        auto* live = control<QCheckBox>("simulationLive");
        auto* now = control<QPushButton>("simulationUpdate");
        QVERIFY(!now->isEnabled());
        live->click();
        QVERIFY(document().undo());
        QVERIFY(now->isEnabled());
        QTRY_VERIFY_WITH_TIMEOUT(view.isComplete(), kPatience);
        QCOMPARE(middle(shot(view)), QColor(200, 10, 20));
        now->click();
        QTRY_COMPARE_WITH_TIMEOUT(middle(shot(view)), QColor(Qt::white), kPatience);
        QVERIFY(!now->isEnabled());
    }

    void aSmallChangeGivesTheSamePictureAsAFreshStart()
    {
        openSimulation();
        SimulationView& view = window().view();
        view.zoomToTufts();
        view.setScale(view.scale() * 0.5);
        QTRY_VERIFY_WITH_TIMEOUT(view.isComplete(), kPatience);
        const QImage before = shot(view);
        drag({48, 48}, {54, 52});
        QTRY_VERIFY_WITH_TIMEOUT(shot(view) != before && view.isComplete(), kPatience);
        const QImage updated = shot(view);
        view.setDesign(std::make_shared<const SimulationDesign>(document().snapshot(), false));
        QVERIFY(!view.isComplete());
        QTRY_VERIFY_WITH_TIMEOUT(view.isComplete(), kPatience);
        QCOMPARE(shot(view), updated);
    }

    void showsRepeatsAndColourways()
    {
        paintDesign();
        action("colorways.fromDesign")->trigger();
        QTRY_COMPARE(document().state().colorways.size(), 1U);
        DocumentState changed = document().snapshot();
        changed.colorways[0].mappings = {{kInk, {0, 120, 130, 255}}};
        QVERIFY(document().apply(changed, "Change"));

        openSimulation();
        SimulationView& view = window().view();
        const Rect one = view.outline()->pictureArea(1.0);
        control<QCheckBox>("simulationRepeats")->click();
        QCOMPARE(view.outline()->pictureArea(1.0).size(), (Size{one.width * 3, one.height * 3}));
        control<QToolButton>("showFlat")->click();
        auto* colors = control<QComboBox>("simulationColors");
        QCOMPARE(colors->count(), 2);
        colors->setCurrentIndex(1);
        QTRY_VERIFY_WITH_TIMEOUT(view.isComplete(), kPatience);
        QCOMPARE(middle(shot(view)), QColor(0, 120, 130));
        changed.colorways.clear();
        QVERIFY(document().apply(changed, "Delete"));
        QCOMPARE(colors->currentIndex(), 0);
        QTRY_COMPARE_WITH_TIMEOUT(middle(shot(view)), QColor(200, 10, 20), kPatience);
    }

    void onlyControlsWithAnEffectAreEnabled()
    {
        openSimulation();
        auto* construction = control<QComboBox>("construction");
        construction->setCurrentIndex(0);
        QVERIFY(!control<QComboBox>("weave")->isEnabled());
        QVERIFY(control<QDoubleSpinBox>("pileHeight")->isEnabled());
        construction->setCurrentIndex(2);
        QVERIFY(control<QComboBox>("weave")->isEnabled());
        QVERIFY(!control<QDoubleSpinBox>("pileHeight")->isEnabled());
        QVERIFY(!control<QPushButton>("warpColor")->isEnabled());
        control<QCheckBox>("warpFollowsDesign")->click();
        QVERIFY(control<QPushButton>("warpColor")->isEnabled());
    }

    void ownMaterialsAreKept()
    {
        openSimulation();
        auto* list = control<QComboBox>("simulationMaterial");
        const int presets = list->count();
        list->setCurrentIndex(list->findData(u"viscose"_s));
        auto* sheen = control<QDoubleSpinBox>("sheen");
        QCOMPARE(sheen->value(), 0.75);
        QVERIFY(!control<QToolButton>("resetMaterial")->isEnabled());
        sheen->setValue(0.5);
        QVERIFY(control<QToolButton>("resetMaterial")->isEnabled());
        QVERIFY(!control<QToolButton>("saveMaterial")->isEnabled()); // presets stay
        QVERIFY(!control<QToolButton>("deleteMaterial")->isEnabled());
        withNextDialog([](QDialog& dialog) {
            static_cast<QInputDialog&>(dialog).setTextValue(u"  Hall \n runner "_s);
            dialog.accept();
        });
        control<QToolButton>("saveMaterialAs")->click();
        QCOMPARE(list->currentText(), u"Hall runner"_s);
        sheen->setValue(0.25);
        control<QToolButton>("saveMaterial")->click();
        QCOMPARE(SimulationMaterials().materials().at(0).sheen, 0.25);

        list->setCurrentIndex(0);
        QCOMPARE(sheen->value(), 0.12);
        list->setCurrentIndex(list->count() - 1);
        QCOMPARE(sheen->value(), 0.25);
        answerNextQuestion(QMessageBox::Yes);
        control<QToolButton>("deleteMaterial")->click();
        QCOMPARE(list->count(), presets);
        QVERIFY(SimulationMaterials().materials().empty());
    }

    void damagedMaterialFilesAreRefused()
    {
        const simulation::Material wool = simulation::builtInMaterial("wool");
        const QByteArray good = SimulationMaterials::toJson(wool);
        QVERIFY(SimulationMaterials::fromJson(good, "x"));
        const auto edited = [&](const QString& key, const QJsonValue& value) {
            QJsonObject object = QJsonDocument::fromJson(good).object();
            object[key] = value;
            return QJsonDocument(object).toJson();
        };
        QVERIFY(!SimulationMaterials::fromJson("", "x"));
        QVERIFY(!SimulationMaterials::fromJson("[1, 2", "x"));
        QVERIFY(!SimulationMaterials::fromJson(edited(u"format"_s, u"other"_s), "x"));
        QCOMPARE(SimulationMaterials::fromJson(edited(u"version"_s, 2), "x").error().code, ErrorCode::UnsupportedVersion);
        QVERIFY(!SimulationMaterials::fromJson(edited(u"name"_s, u" \n "_s), "x"));
        QVERIFY(!SimulationMaterials::fromJson(edited(u"parameters"_s, QJsonObject{{u"twist"_s, 1.0e300}}), "x"));
        QVERIFY(!SimulationMaterials::fromJson(edited(u"parameters"_s, QJsonObject{{u"twist"_s, u"high"_s}}), "x"));
        QCOMPARE(SimulationMaterials::fromJson(edited(u"name"_s, QString(500, u'x')), "x").value().name.size(), std::size_t{80});

        QTemporaryDir folder;
        const auto write = [&](const QString& name, const QByteArray& content) {
            QFile file(folder.filePath(name));
            QVERIFY(file.open(QIODevice::WriteOnly));
            file.write(content);
        };
        write(u"0f0e4a3c-6c1e-4a57-9f3c-3a0c9a1f0001.json"_s, good);
        write(u"0f0e4a3c-6c1e-4a57-9f3c-3a0c9a1f0002.json"_s, "{}");
        write(u"0f0e4a3c-6c1e-4a57-9f3c-3a0c9a1f0003.json"_s, QByteArray(100'000, ' '));
        write(u"wool.json"_s, good); // must not take the place of the preset
        const SimulationMaterials materials(folder.path());
        QCOMPARE(materials.materials().size(), 1U);
        QCOMPARE(materials.problems().size(), 3);
    }

    void exportsAPicture()
    {
        paintDesign();
        openSimulation();
        QTemporaryDir folder;
        const QString path = folder.filePath(u"carpet.png"_s);
        withNextDialog([&](QDialog& dialog) {
            auto* file = dialog.findChild<QLineEdit*>(u"exportPath"_s);
            auto* accept = dialog.findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok);
            file->setText(folder.filePath(u"carpet.doc"_s));
            QVERIFY(!accept->isEnabled());
            file->setText(path);
            QVERIFY(accept->isEnabled());
            dialog.findChild<QDoubleSpinBox*>(u"exportScale"_s)->setValue(4.0);
            QCOMPARE(dialog.findChild<QSpinBox*>(u"exportWidth"_s)->value(), 400);
            dialog.findChild<QSpinBox*>(u"exportWidth"_s)->setValue(500);
            QCOMPARE(dialog.findChild<QDoubleSpinBox*>(u"exportScale"_s)->value(), 5.0);
            accept->click();
        });
        control<QPushButton>("exportPicture")->click();
        QTRY_VERIFY_WITH_TIMEOUT(!window().isExporting(), kPatience);
        const QImage image(path);
        QCOMPARE(image.size(), QSize(500, 500));
        QCOMPARE(image.dotsPerMeterX(), 5000);
        QVERIFY(isNear(middle(image.convertToFormat(QImage::Format_RGB32), 200), QColor(200, 10, 20), 45));
        QTRY_VERIFY_WITH_TIMEOUT(control<QLabel>("simulationMessage")->text().contains(u"carpet.png"_s), kPatience);
    }

    void aStoppedExportKeepsTheOldFile()
    {
        paintDesign();
        const auto design = std::make_shared<const SimulationDesign>(document().snapshot(), false);
        QTemporaryDir folder;
        SimulationExport request;
        request.design = design;
        request.scale = 4.0;
        request.area = design->outline({})->pictureArea(4.0);
        request.path = folder.filePath(u"carpet.png"_s);
        QFile old(request.path);
        QVERIFY(old.open(QIODevice::WriteOnly));
        old.write("old");
        old.close();
        double last = 0.0;
        OperationContext context;
        context.progress = [&](double fraction) { last = fraction; };
        context.cancelled = [&] { return last > 0.3; };
        const Status stopped = exportSimulation(request, context);
        QVERIFY(!stopped);
        QCOMPARE(stopped.error().code, ErrorCode::Cancelled);
        QCOMPARE(QFile(request.path).size(), 3);

        if (isImageFormatAvailable(ImageFormat::Tiff)) {
            request.path = folder.filePath(u"carpet.tif"_s);
            QVERIFY(exportSimulation(request, {}));
            const Result<DocumentState> read = importImage(request.path);
            QVERIFY(read);
            QCOMPARE(read.value().size, (Size{400, 400}));
        }
        request.area = {0, 0, 40000, 10};
        QVERIFY(!exportSimulation(request, {}));
    }

    void closingEndsEverything()
    {
        paintDesign();
        openSimulation();
        window().view().zoomToTufts();
        QTemporaryDir folder;
        withNextDialog([&](QDialog& dialog) {
            dialog.findChild<QLineEdit*>(u"exportPath"_s)->setText(folder.filePath(u"large.png"_s));
            dialog.findChild<QSpinBox*>(u"exportWidth"_s)->setValue(6000);
            dialog.accept();
        });
        control<QPushButton>("exportPicture")->click();
        QVERIFY(window().isExporting());
        const QPointer<SimulationWindow> watched(&window());
        window().close();
        QTRY_VERIFY(!watched);
        closeWindow(); // waits for file tasks
        QVERIFY(!QFile::exists(folder.filePath(u"large.png"_s)));
    }
};

QTEST_MAIN(SimulationTest)
#include "SimulationTest.moc"
