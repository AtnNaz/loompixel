// Pile carpets with frames in the user interface.

#include "fileio/ProjectFile.h"
#include "production/PileStorage.h"
#include "textile/PileFiles.h"
#include "ui/UiTest.h"
#include "ui/features/PileDialog.h"
#include "ui/features/ProductionPanel.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFile>
#include <QImage>
#include <QListWidget>
#include <QPushButton>
#include <QSpinBox>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QTreeWidget>

using namespace loom;
using namespace loom::ui;
using namespace Qt::StringLiterals;

namespace {

constexpr Rgba8 kRed{200, 30, 40, 255};
constexpr Rgba8 kBlue{20, 60, 180, 255};

} // namespace

class PileTest final : public test::UiTest {
    Q_OBJECT

    [[nodiscard]] PileCarpet carpet() { return production::pileCarpet(document().state()).value(); }
    void withDialog(std::function<void(PileDialog&)> use)
    {
        withNextDialog([use = std::move(use)](QDialog& dialog) {
            auto& pile = dynamic_cast<PileDialog&>(dialog);
            QTRY_VERIFY(pile.findChild<QListWidget*>(u"pileFindings"_s)->count() > 0);
            use(pile);
        });
        action("textile.pile")->trigger();
    }
    template <typename T>
    static T* child(PileDialog& dialog, const char* name) { return dialog.findChild<T*>(QString::fromLatin1(name)); }
    static void press(PileDialog& dialog, const char* name) { child<QPushButton>(dialog, name)->click(); }
    static bool says(PileDialog& dialog, const QString& text)
    {
        return !child<QListWidget>(dialog, "pileFindings")->findItems(text, Qt::MatchContains).isEmpty();
    }
    static void accept(PileDialog& dialog) { dialog.findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok)->click(); }

private Q_SLOTS:
    void initTestCase() { prepareApplication(); }
    void cleanup() { closeWindow(); }
    void init()
    {
        openWindow();
        // 100 x 100: white, a red and a blue half in the rows 20 to 60.
        DocumentState state = document().snapshot();
        for (int y = 20; y < 60; ++y) {
            state.layers[0].pixels.fillSpan(y, 0, 50, kRed);
            state.layers[0].pixels.fillSpan(y, 50, 100, kBlue);
        }
        QVERIFY(document().apply(state, "Draw"));
    }

    void framesAreTakenFromTheDesign()
    {
        const DocumentState before = document().snapshot();
        withDialog([](PileDialog& dialog) {
            QVERIFY(says(dialog, u"no frames yet"_s));
            withNextDialog([](QDialog& question) {
                question.findChild<QSpinBox*>(u"arrangeFrames"_s)->setValue(2);
                question.accept();
            });
            press(dialog, "pileFromDesign");
            QTRY_COMPARE(child<QListWidget>(dialog, "pileFrames")->count(), 2);
            QTRY_VERIFY(says(dialog, u"10000 tufts"_s));
            QVERIFY(!says(dialog, u"no frame has"_s));
            // The second frame is planted red and blue.
            child<QListWidget>(dialog, "pileFrames")->setCurrentRow(1);
            QCOMPARE(child<QListWidget>(dialog, "pileGroups")->count(), 2);
            QCOMPARE(child<QSpinBox>(dialog, "pileGroupCount")->value(), 50);

            // One pixel makes two tufts across: the frames repeat after 100 threads.
            child<QSpinBox>(dialog, "pileTuftsX")->setValue(2);
            QTRY_VERIFY(says(dialog, u"stand where no frame has the yarn"_s));
            child<QCheckBox>(dialog, "pileSubstitute")->setChecked(true);
            QTRY_VERIFY(says(dialog, u"most similar yarn"_s));
            child<QCheckBox>(dialog, "pileSubstitute")->setChecked(false);
            child<QSpinBox>(dialog, "pileTuftsX")->setValue(1);
            QTRY_VERIFY(!says(dialog, u"no frame has"_s));
            child<QDoubleSpinBox>(dialog, "pileDeadCrimp")->setValue(5.0);
            accept(dialog);
        });
        QCOMPARE(carpet().frames.size(), std::size_t{2});
        QCOMPARE(carpet().deadCrimp, 5.0);
        action("edit.undo")->trigger();
        QCOMPARE(document().state().extensions, before.extensions);
        action("edit.redo")->trigger();
        QCOMPARE(carpet().frames.size(), std::size_t{2});

        withDialog([](PileDialog& dialog) { dialog.reject(); });
        QCOMPARE(carpet().frames.size(), std::size_t{2});
        withDialog([](PileDialog& dialog) { press(dialog, "pileNone"); });
        QVERIFY(document().state().extensions == before.extensions);
    }

    void framesAndColoursByHand()
    {
        withDialog([](PileDialog& dialog) {
            // White is used most and comes first; the frame of blue is planted by hand.
            press(dialog, "pileFrameAdd");
            press(dialog, "pileFrameAdd");
            auto* yarn = child<QComboBox>(dialog, "pileGroupYarn");
            const int blue = yarn->findData(QString::fromStdString(toHex(kBlue)));
            QVERIFY(blue >= 0);
            yarn->setCurrentIndex(blue);
            Q_EMIT yarn->activated(blue);
            press(dialog, "pileGroupAdd");
            QCOMPARE(dialog.carpet().frames[1].colors.size(), std::size_t{2});
            child<QSpinBox>(dialog, "pileGroupCount")->setValue(7);
            QCOMPARE(dialog.carpet().frames[1].colors[1].count, 7);
            press(dialog, "pileGroupRemove");
            QCOMPARE(dialog.carpet().frames[1].colors, (std::vector<ThreadGroup>{{kBlue, 1}}));
            QTRY_VERIFY(says(dialog, u"No frame has the yarn #C81E28"_s));

            // Red gets loops of blue yarn from the second frame with a height of its own.
            auto* colors = child<QTableWidget>(dialog, "pileColors");
            const int row = colors->row(colors->findItems(QString::fromStdString(toHex(kRed)), Qt::MatchExactly).front());
            const auto choose = [&](const char* name, int index) {
                auto* box = child<QComboBox>(dialog, (QByteArray(name) + QByteArray::number(row)).constData());
                box->setCurrentIndex(index);
                Q_EMIT box->activated(index);
                QCoreApplication::processEvents();
            };
            choose("pileYarn", child<QComboBox>(dialog, "pileYarn0")->findData(QString::fromStdString(toHex(kBlue))));
            QTRY_COMPARE(child<QComboBox>(dialog, (QByteArray("pileFrame") + QByteArray::number(row)).constData())->count(), 3);
            choose("pileFrame", 2);
            choose("pileKind", 1);
            child<QDoubleSpinBox>(dialog, (QByteArray("pileHeight") + QByteArray::number(row)).constData())->setValue(6.5);
            QCOMPARE(*dialog.carpet().findRule(kRed), (PileRule{kRed, kBlue, 1, PileKind::Loop, 6.5}));
            QTRY_VERIFY(!says(dialog, u"No frame has"_s));

            // The frame moves up; the rule follows it.
            press(dialog, "pileFrameUp");
            QCOMPARE(dialog.carpet().findRule(kRed)->frame, 0);
            child<QCheckBox>(dialog, "pileFaceToFace")->setChecked(true);
            QTRY_VERIFY(says(dialog, u"all pile is cut"_s));

            // The lower carpet is the mirror of the upper one.
            auto* look = child<QComboBox>(dialog, "pileLook");
            auto* view = dialog.findChild<PileView*>();
            view->fit();
            choose("pileYarn", child<QComboBox>(dialog, "pileYarn0")->findData(QString::fromStdString(toHex(kWhite))));
            choose("pileFrame", 0);
            QTRY_VERIFY(!says(dialog, u"most similar"_s));
            const auto shot = [&](int index) {
                look->setCurrentIndex(index);
                return view->viewport()->grab().toImage();
            };
            // The same until the new yarn of red has been calculated: all pile was blue.
            QTRY_VERIFY(shot(0) != shot(1));
            QVERIFY(shot(2) != shot(0));
            accept(dialog);
        });
        QVERIFY(carpet().faceToFace);
        const PileCarpet stored = carpet();
        // The project file keeps it.
        QTemporaryDir folder;
        const QString path = folder.filePath(u"carpet.loompixel"_s);
        QVERIFY(project::save(document().state(), path).ok());
        const auto loaded = project::load(path);
        QVERIFY(loaded.ok());
        QCOMPARE(production::pileCarpet(loaded.value().state).value(), stored);
    }

    void similarYarnsAreJoined()
    {
        const Rgba8 other{204, 34, 42, 255};
        DocumentState state = document().snapshot();
        state.layers[0].pixels.fillSpan(30, 0, 50, other);
        QVERIFY(document().apply(state, "Another red"));
        withDialog([&](PileDialog& dialog) {
            press(dialog, "pileJoin");
            QCOMPARE(dialog.carpet().ruleFor(other).yarn, kRed);
            QCOMPARE(dialog.carpet().rules.size(), std::size_t{1});
            dialog.reject();
        });
    }

    void rulesFollowTheirFrames()
    {
        DocumentState state = document().snapshot();
        PileCarpet start;
        start.frames = {{"", {{kWhite, 1}}}, {"", {{kRed, 1}}}, {"", {{kBlue, 1}}}};
        start.setRule({kBlue, kBlue, 2, PileKind::Cut, std::nullopt});
        start.setRule({kRed, kRed, 1, PileKind::Cut, std::nullopt});
        production::setPileCarpet(state, start);
        QVERIFY(document().apply(state, "Frames"));
        withDialog([](PileDialog& dialog) {
            auto* frames = child<QListWidget>(dialog, "pileFrames");
            QTRY_COMPARE(child<QTableWidget>(dialog, "pileColors")->rowCount(), 3);
            frames->setCurrentRow(0);
            press(dialog, "pileFrameAdd"); // becomes the second one
            QCOMPARE(dialog.carpet().findRule(kBlue)->frame, 3);
            QCOMPARE(dialog.carpet().findRule(kRed)->frame, 2);
            frames->setCurrentRow(2);
            press(dialog, "pileFrameRemove"); // that of red
            QCOMPARE(dialog.carpet().findRule(kBlue)->frame, 2);
            QCOMPARE(dialog.carpet().ruleFor(kRed).frame, -1);
            // The boxes on the other page know it at once.
            const auto* colors = child<QTableWidget>(dialog, "pileColors");
            for (int row = 0; row < 3; ++row) {
                const auto* box = qobject_cast<QComboBox*>(colors->cellWidget(row, 2));
                const bool isBlue = colors->item(row, 0)->text() == QString::fromStdString(toHex(kBlue));
                QCOMPARE(box->currentData().toInt(), isBlue ? 2 : -1);
            }
            // A mistake does not cost the work: the dialog stays open and says why.
            frames->setCurrentRow(0);
            press(dialog, "pileGroupAdd");
            child<QSpinBox>(dialog, "pileGroupCount")->setValue(LiftPlan::kMaxThreads);
            accept(dialog);
            QVERIFY(dialog.isVisible());
            QVERIFY(says(dialog, u"colours of a frame are not valid"_s));
            dialog.reject();
        });
    }

    void consumptionFollowsTheFrames()
    {
        action("production.show")->trigger();
        auto* panel = m_window->findChild<ProductionPanel*>();
        QTRY_VERIFY(panel->isUpToDate());
        DocumentState state = document().snapshot();
        PileCarpet next;
        next.frames = {{"", {{kWhite, 1}}}, {"", {{kRed, 50}, {kBlue, 50}}}};
        next.deadCrimp = 0.0;
        production::setPileCarpet(state, next);
        QVERIFY(document().apply(state, "Frames"));
        QTRY_VERIFY(!panel->isUpToDate());
        QTRY_VERIFY(panel->isUpToDate());
        const auto* results = panel->findChild<QTreeWidget*>(u"production.results"_s);
        QVERIFY(!results->findItems(u"Dead yarn"_s, Qt::MatchExactly).isEmpty());
        action("edit.undo")->trigger();
        QTRY_VERIFY(panel->isUpToDate() && results->findItems(u"Dead yarn"_s, Qt::MatchExactly).isEmpty());
    }

    void filesForTheCreel()
    {
        PileCarpet next;
        next.frames = {{"", {{kWhite, 1}}}, {"Planted", {{kRed, 1}}}};
        next.tuftsPerPixelY = 2;
        QTemporaryDir folder;
        const QString map = folder.filePath(u"map.png"_s);
        QVERIFY(writeFrameMap(document().state(), next, map).ok());
        const QImage image(map);
        QCOMPARE(image.size(), QSize(100, 200));
        QCOMPARE(image.format(), QImage::Format_Indexed8);
        QCOMPARE(image.pixelIndex(0, 0), 1);
        QCOMPARE(image.pixelIndex(0, 41), 2);
        QCOMPARE(image.pixelIndex(99, 41), 255);
        const QString list = folder.filePath(u"creel.csv"_s);
        QVERIFY(writeCreelList(document().state(), next, list).ok());
        QFile file(list);
        QVERIFY(file.open(QIODevice::ReadOnly));
        QVERIFY(file.readAll().contains("2,\"Planted\",1,100,100,#C81E28"));
        QVERIFY(!writeFrameMap(document().state(), next, folder.filePath(u"no/such/map.png"_s)).ok());
    }
};

QTEST_MAIN(PileTest)
#include "PileTest.moc"
