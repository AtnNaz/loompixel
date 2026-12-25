#include "ui/UiTest.h"

#include "database/Database.h"
#include "fileio/ProjectFile.h"
#include "textile/ClothView.h"
#include "textile/Harness.h"
#include "textile/LiftPlanBuilder.h"
#include "textile/TextileJson.h"
#include "ui/features/CompoundDialog.h"
#include "ui/features/JacquardPanel.h"
#include "ui/features/JacquardPreview.h"
#include "ui/features/SectionView.h"

#include <QCheckBox>
#include <QComboBox>
#include <QListWidget>
#include <QSpinBox>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPushButton>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QToolButton>
#include <QTreeWidget>

using namespace loom;
using namespace loom::ui;
using namespace Qt::StringLiterals;
using loom::test::kInk;

/// Cloths with several warp and weft systems in the user interface.
class CompoundTest final : public test::UiTest {
    Q_OBJECT

    template <typename T>
    T& find(const char* name)
    {
        T* found = m_window->findChild<T*>(QLatin1StringView(name));
        if (!found)
            qFatal("no control %s", name);
        return *found;
    }
    TextileData data() { return textileDataOf(document().state()).value(); }
    void press(const char* name) { find<QAbstractButton>(name).click(); }
    void type(const char* name, const QString& text)
    {
        auto& edit = find<QLineEdit>(name);
        edit.setText(text);
        Q_EMIT edit.editingFinished();
    }
    void twoSystems()
    {
        action("textile.jacquard")->trigger();
        press("warpSystemAdd");
        press("weftSystemAdd");
    }
    void withDialog(std::function<void(CompoundDialog&)> use)
    {
        withNextDialog([use = std::move(use)](QDialog& dialog) { use(dynamic_cast<CompoundDialog&>(dialog)); });
    }

private Q_SLOTS:
    void initTestCase() { prepareApplication(); }
    void init()
    {
        QDir(libraryDirectory()).removeRecursively();
        openWindow();
    }
    void cleanup() { closeWindow(); }

    void systemsAreAddedChangedAndRemoved()
    {
        action("textile.jacquard")->trigger();
        const double before = data().endsPerCm;
        QVERIFY(!find<QLineEdit>("warpSystemOrder").isVisible());
        QVERIFY(!find<QAbstractButton>("warpSystemRemove").isEnabled());
        press("warpSystemAdd");
        QCOMPARE(data().warpSystems(), 2);
        QVERIFY(find<QLineEdit>("warpSystemOrder").isVisible());
        QCOMPARE(find<QLineEdit>("warpSystemOrder").text(), u"1 2"_s);
        QCOMPARE(find<QComboBox>("warpSystems").currentIndex(), 1);
        QVERIFY(qAbs(find<QDoubleSpinBox>("warpSystemDensity").value() - before) < 0.01);

        type("warpSystemName", u"Arka çözgü"_s);
        QCOMPARE(data().extraWarps[0].name, std::string("Arka çözgü"));
        QCOMPARE(find<QComboBox>("warpSystems").currentText(), u"2: Arka çözgü"_s);
        type("warpSystemOrder", u"1, 1 2"_s);
        QCOMPARE(data().warpOrder, (SystemOrder{0, 0, 1}));
        QVERIFY(qAbs(data().endsPerCm - before * 1.5) < 0.01);
        // What makes no sense is put back.
        for (const QString& wrong : {u"1 1"_s, u"1 2 3"_s, u"x"_s, QString()}) {
            type("warpSystemOrder", wrong);
            QCOMPARE(data().warpOrder, (SystemOrder{0, 0, 1}));
            QCOMPARE(find<QLineEdit>("warpSystemOrder").text(), u"1 1 2"_s);
        }
        find<QDoubleSpinBox>("warpSystemDensity").setValue(10.0);
        QVERIFY(qAbs(data().endsPerCm - 30.0) < 0.01);

        press("warpSystemRemove");
        QCOMPARE(data().warpSystems(), 1);
        for (int i = 0; i < 5; ++i)
            action("edit.undo")->trigger();
        QCOMPARE(data(), defaultTextileData(document().state()));
    }

    void aDoubleClothIsMadeStoredAndShown()
    {
        twoSystems();
        action("textile.assign")->trigger();
        auto& colors = find<QTreeWidget>("jacquardColors");
        QTRY_VERIFY(colors.topLevelItemCount() > 0);
        colors.topLevelItem(0)->setSelected(true); // the ground
        withDialog([](CompoundDialog& dialog) {
            const auto box = [&](const char* name) { return dialog.findChild<QComboBox*>(QLatin1StringView(name)); };
            QVERIFY(!dialog.findChild<QLabel*>(u"compoundPicture"_s)->pixmap().isNull());
            QCOMPARE(dialog.findChild<SectionView*>()->section().runs.size(), std::size_t{2});
            box("faceWeave")->setCurrentIndex(box("faceWeave")->findData(u"twill22z"_s));
            box("binding")->setCurrentIndex(1);
            box("bindingWeave")->setCurrentIndex(box("bindingWeave")->findData(u"sateen5"_s));
            dialog.findChild<QPushButton*>(u"compoundBuild"_s)->click();
            auto* table = dialog.findChild<QTableWidget*>(u"compoundTable"_s);
            QCOMPARE(table->item(0, 0)->text(), u"Twill 2/2 Z"_s);
            QCOMPARE(table->item(0, 1)->text(), u"warp above"_s);
            // One crossing by hand.
            table->setCurrentCell(1, 1);
            box("crossingWeave")->setCurrentIndex(box("crossingWeave")->findData(u"basket22"_s));
            Q_EMIT box("crossingWeave")->activated(box("crossingWeave")->currentIndex());
            QCOMPARE(table->item(1, 1)->text(), u"Basket 2 x 2"_s);
            dialog.findChild<QLineEdit*>(u"compoundName"_s)->setText(u"Çift kat"_s);
            dialog.findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok)->click();
        });
        find<QAction>("compoundNew").trigger();
        QCOMPARE(data().compounds.size(), std::size_t{1});
        QCOMPARE(data().groundWeave, data().compounds[0].id);
        QCOMPARE(data().compounds[0].at(1, 0).weave, std::string("sateen5"));
        QCOMPARE(data().compounds[0].at(1, 1).weave, std::string("basket22"));
        QCOMPARE(find<QTreeWidget>("jacquardColors").topLevelItem(0)->text(2), u"Çift kat"_s);

        const QTemporaryDir folder;
        const QString path = folder.filePath(u"double.loompixel"_s);
        QVERIFY(project::save(document().state(), path).ok());
        QCOMPARE(textileDataOf(project::load(path).value().state).value(), data());

        action("textile.preview")->trigger();
        auto* preview = m_window->findChild<JacquardPreviewWindow*>();
        auto* look = preview->findChild<QComboBox*>(u"previewLook"_s);
        auto* cut = preview->findChild<QComboBox*>(u"previewCut"_s);
        PlanView& view = preview->view();
        QTRY_VERIFY(view.threadsAt(view.positionOf({40, 40})).has_value());
        view.setScale({16, 1});
        view.showPlace({80, 60, 1, 1});
        QCOMPARE(*view.threadsAt(view.positionOf({80, 60})), (Point{80, 60}));
        const QImage face = view.grab().toImage();
        look->setCurrentIndex(1); // the back
        view.showPlace({81, 61, 1, 1});
        QCOMPARE(view.threadsAt(view.positionOf({81, 61}))->x / 2, 40);
        QVERIFY(view.grab().toImage() != face);
        cut->setCurrentIndex(1);
        auto* section = preview->findChild<SectionView*>();
        QVERIFY(section->isVisible());
        QTest::mouseClick(view.viewport(), Qt::LeftButton, {}, view.positionOf({81, 61}).toPoint());
        QCOMPARE(section->section().runs.front().thread, 60);
        cut->setCurrentIndex(2);
        QVERIFY(!section->section().alongWeft);

        action("edit.undo")->trigger();
        QVERIFY(data().compounds.empty());
    }

    void aDraftOfAllThreadsIsTakenApart()
    {
        twoSystems();
        TextileData next = data();
        next.weaves.push_back({"w", "Whole", Weave::fromText("1000/1110/0010/1011").value()});
        next.groundWeave = "w";
        DocumentState state = document().snapshot();
        state.extensions[kTextileExtension] = writeTextileData(next);
        QVERIFY(document().apply(state, "Weave"));
        action("textile.assign")->trigger();
        find<QTreeWidget>("jacquardColors").topLevelItem(0)->setSelected(true);
        withDialog([](CompoundDialog& dialog) { dialog.accept(); });
        find<QAction>("compoundSplit").trigger();
        const TextileData after = data();
        QCOMPARE(after.compounds.size(), std::size_t{1});
        const CompoundWeave& compound = after.compounds[0];
        QCOMPARE(compound.at(0, 0).weave, std::string("plain"));
        QCOMPARE(compound.at(0, 1).kind, Crossing::Kind::WarpAbove);
        QCOMPARE(compound.at(1, 0).kind, Crossing::Kind::WarpBelow);
        QCOMPARE(after.draftOf(compound.id)->reduced(), after.findWeave("w")->reduced());

        find<QAction>("compoundDelete").trigger();
        QVERIFY(data().compounds.empty());
        QCOMPARE(data().groundWeave, std::string("plain"));
    }

    void threadColoursComeFromTheDesign()
    {
        // Rows 0 to 49 stay white, 50 to 99 are half ink.
        DocumentState state = document().snapshot();
        for (int y = 50; y < 100; ++y)
            state.layers[0].pixels.fillSpan(y, 0, 60, kInk);
        QVERIFY(document().apply(state, "Paint"));
        withNextDialog([](QDialog& dialog) {
            auto* ok = dialog.findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok);
            QTRY_VERIFY(ok->isEnabled());
            auto* note = dialog.findChild<QLabel*>(u"yarnNote"_s);
            QVERIFY(note->text().contains(u"50 times"_s)); // both colours in one row
            // White is left to the warp instead.
            auto* weft = dialog.findChild<QComboBox*>(u"yarnWeft0"_s);
            auto* warp = dialog.findChild<QComboBox*>(u"yarnWarp0"_s);
            weft->setCurrentIndex(0);
            Q_EMIT weft->activated(0);
            warp->setCurrentIndex(1);
            Q_EMIT warp->activated(1);
            QVERIFY(!ok->isEnabled());
            QTRY_VERIFY(ok->isEnabled());
            QVERIFY(note->text().contains(u"all the yarns"_s));
            ok->click();
        });
        action("textile.yarns")->trigger();
        TextileData found = data();
        QCOMPARE(found.weft, (std::vector<ThreadGroup>{{kInk, 1}}));
        QCOMPARE(found.warp, (std::vector<ThreadGroup>{{kWhite, 1}}));
        QCOMPARE(found.yarnRules.size(), std::size_t{2});

        // The strips appear; painting on them changes threads.
        QVERIFY(action("textile.stripes")->isChecked());
        auto& strip = find<QWidget>("weftStripes");
        QVERIFY(strip.isVisible());
        m_window->editor().setColor({0, 0, 255, 255});
        const auto row = [this](int y) { return QPoint(5, at(0, y).y()); };
        QTest::mousePress(&strip, Qt::LeftButton, {}, row(20));
        QTest::mouseMove(&strip, row(24));
        QTest::mouseRelease(&strip, Qt::LeftButton, {}, row(24));
        QCOMPARE(data().weft, (std::vector<ThreadGroup>{{kInk, 20}, {{0, 0, 255, 255}, 5}, {kInk, 75}}));
        QTest::mouseClick(&strip, Qt::RightButton, {}, row(70));
        QCOMPARE(m_window->editor().color(), kInk);
        const QImage picture = strip.grab().toImage();
        QCOMPARE(picture.pixelColor(row(22) * picture.devicePixelRatio()), QColor(0, 0, 255));
        action("edit.undo")->trigger();
        action("edit.undo")->trigger();
        QCOMPARE(data(), defaultTextileData(document().state()));
        action("textile.stripes")->trigger();
        QVERIFY(!m_window->findChild<QWidget*>(u"weftStripes"_s));
    }

    void longFloatsAreRepaired()
    {
        TextileData next = data();
        next.groundWeave = "satin8";
        next.machine.maxWarpFloat = 4;
        DocumentState state = document().snapshot();
        for (int y = 0; y < 100; ++y)
            state.layers[0].pixels.fillSpan(y, 0, 40, kInk);
        state.extensions[kTextileExtension] = writeTextileData(next);
        QVERIFY(document().apply(state, "Weave"));
        const TextileData before = data();
        const auto count = [&] { return allLongFloats(buildLiftPlan(document().state(), data()).value().plan, data(), {4, 4, 0, 0}, true).value().size(); };
        QVERIFY(count() > 1000);
        withNextDialog([](QDialog& dialog) {
            auto* ok = dialog.findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok);
            auto* note = dialog.findChild<QLabel*>(u"repairNote"_s);
            auto* colors = dialog.findChild<QListWidget*>(u"repairColors"_s);
            QTRY_VERIFY(ok->isEnabled());
            QVERIFY(!note->text().contains(u"stay too long"_s));
            QCOMPARE(dialog.findChild<QTreeWidget*>(u"repairFloats"_s)->topLevelItemCount(), 100);
            QVERIFY(!dialog.findChild<QPushButton*>(u"repairRemove"_s));
            // The ink keeps its floats, and that is said.
            QTRY_COMPARE(colors->count(), 2);
            const auto items = colors->findItems(QString::fromStdString(toHex(kInk)), Qt::MatchExactly);
            items.front()->setCheckState(Qt::Checked);
            QTRY_VERIFY(note->text().contains(u"stay too long"_s));
            QTRY_VERIFY(ok->isEnabled());
            auto* view = dialog.findChild<PlanView*>();
            view->setScale({8, 1});
            const QImage after = view->grab().toImage();
            auto* original = dialog.findChild<QPushButton*>(u"repairOriginal"_s);
            QTest::mousePress(original, Qt::LeftButton);
            QVERIFY(view->grab().toImage() != after);
            QTest::mouseRelease(original, Qt::LeftButton);
            QCOMPARE(view->grab().toImage(), after);
            ok->click();
        });
        action("textile.repairFloats")->trigger();
        QTRY_VERIFY(!data().bindings.empty());
        const TextileData repaired = data();
        bool closed = false;
        withNextDialog([&closed](QDialog& dialog) {
            auto* ok = dialog.findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok);
            auto* floats = dialog.findChild<QTreeWidget*>(u"repairFloats"_s);
            auto* all = dialog.findChild<QCheckBox*>(u"repairAll"_s);
            auto* limit = dialog.findChild<QSpinBox*>(u"repairLimit0"_s);
            QTRY_VERIFY(ok->isEnabled());
            // A new limit counts at once: nothing old can be accepted.
            limit->setValue(5);
            QVERIFY(!ok->isEnabled());
            QTRY_VERIFY(ok->isEnabled());
            // What is not ticked stays so in a new list.
            all->setChecked(false);
            QTRY_VERIFY(ok->isEnabled());
            for (int row = 1; row < floats->topLevelItemCount(); ++row)
                floats->topLevelItem(row)->setCheckState(0, Qt::Unchecked);
            const QString first = floats->topLevelItem(0)->text(0);
            QTRY_VERIFY(ok->isEnabled());
            limit->setValue(4);
            QVERIFY(!ok->isEnabled());
            QTRY_VERIFY(ok->isEnabled());
            for (int row = 0; row < floats->topLevelItemCount(); ++row) {
                if (floats->topLevelItem(row)->text(0) == first)
                    QCOMPARE(floats->topLevelItem(row)->checkState(0), Qt::Checked);
            }
            dialog.reject();
            closed = true;
        });
        action("textile.repairFloats")->trigger();
        // It opens when the plan has been calculated, which may take a while.
        QTRY_VERIFY(closed && !QApplication::activeModalWidget());
        QCOMPARE(data(), repaired);
        for (const BindingPoint& point : data().bindings)
            QVERIFY(point.end >= 40);
        const std::size_t left = count();
        QVERIFY(left > 0);

        // The rest, one step more; then everything out again.
        withNextDialog([](QDialog& dialog) {
            auto* ok = dialog.findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok);
            QTRY_VERIFY(ok->isEnabled());
            ok->click();
        });
        action("textile.repairFloats")->trigger();
        QTRY_COMPARE(count(), std::size_t{0});
        action("edit.undo")->trigger();
        QCOMPARE(count(), left);
        withNextDialog([](QDialog& dialog) { dialog.findChild<QPushButton*>(u"repairRemove"_s)->click(); });
        action("textile.repairFloats")->trigger();
        QTRY_COMPARE(data(), before);

        // A single mark by hand.
        action("textile.preview")->trigger();
        auto* preview = m_window->findChild<JacquardPreviewWindow*>();
        QTRY_VERIFY(preview->view().threadsAt(preview->view().positionOf({50, 50})).has_value());
        preview->view().setScale({16, 1});
        const bool up = buildLiftPlan(document().state(), data()).value().plan.isWarpUp(50, 50);
        const auto toggle = [&] {
            QTest::mouseClick(preview->view().viewport(), Qt::LeftButton, Qt::ControlModifier, preview->view().positionOf({50, 50}).toPoint());
            return !data().bindings.empty();
        };
        QTRY_VERIFY(toggle());
        QCOMPARE(data().bindings, (std::vector<BindingPoint>{{50, 50, !up}}));
    }

    void aHarnessIsPlannedAndLookedUp()
    {
        withNextDialog([](QDialog& dialog) {
            const auto spin = [&](const char* name) { return dialog.findChild<QSpinBox*>(QLatin1StringView(name)); };
            const auto box = [&](const char* name) { return dialog.findChild<QComboBox*>(QLatin1StringView(name)); };
            auto* findings = dialog.findChild<QListWidget*>(u"harnessFindings"_s);
            auto* found = dialog.findChild<QLabel*>(u"lookupResult"_s);
            QCOMPARE(findings->count(), 0); // straight, one hook for every end
            QCOMPARE(spin("sectionHooks0")->value(), 100);
            box("sectionKind0")->setCurrentIndex(1);
            Q_EMIT box("sectionKind0")->activated(1);
            QTRY_VERIFY(dialog.findChild<QCheckBox*>(u"sectionDouble0"_s));
            dialog.findChild<QCheckBox*>(u"sectionDouble0"_s)->setChecked(true);
            spin("sectionFirst0")->setValue(5);
            // A selvedge of four ends on hooks 1 to 4.
            dialog.findChild<QPushButton*>(u"sectionAdd"_s)->click();
            box("sectionKind1")->setCurrentIndex(3);
            Q_EMIT box("sectionKind1")->activated(3);
            QTRY_VERIFY(box("sectionWeave1"));
            spin("sectionFirst1")->setValue(1);
            spin("sectionHooks1")->setValue(4);
            QTRY_VERIFY(dialog.findChild<QLabel*>(u"harnessSummary"_s)->text().startsWith(u"204 ends"_s));
            QCOMPARE(findings->count(), 0);
            spin("lookupEnd")->setValue(200);
            QCOMPARE(spin("lookupHook")->value(), 5);
            QCOMPARE(found->text(), u"Hook 5 lifts the ends 1, 200. It follows end 1 of the design."_s);
            spin("lookupHook")->setValue(2);
            QCOMPARE(found->text(), u"Hook 2 lifts the ends 202."_s);
            // An overlap is reported at once.
            spin("sectionFirst0")->setValue(4);
            QTRY_VERIFY(findings->count() > 0);
            QVERIFY(findings->item(0)->text().contains(u"also a selvedge"_s));
            spin("sectionFirst0")->setValue(5);
            dialog.findChild<QLineEdit*>(u"harnessName"_s)->setText(u"Kenarlı"_s);
            dialog.findChild<QPushButton*>(u"harnessSave"_s)->click();
            QTRY_COMPARE(box("harnessLibrary")->count(), 2);
            dialog.findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok)->click();
        });
        action("textile.harness")->trigger();
        QVERIFY(data().harness.has_value());
        QCOMPARE(data().harness->sections.size(), std::size_t{2});
        QCOMPARE(HarnessMap(*data().harness).ends(), 204);
        QCOMPARE(textileDataOf(document().state()).value().harness->name, std::string("Kenarlı"));

        // Another design takes it from the library; the first one gives it up.
        const HarnessPlan plan = *data().harness;
        m_window->addDocument(DocumentState::create({50, 50}, kWhite), u"Second"_s, QString());
        withNextDialog([](QDialog& dialog) {
            auto* library = dialog.findChild<QComboBox*>(u"harnessLibrary"_s);
            library->setCurrentIndex(1);
            Q_EMIT library->activated(1);
            dialog.accept();
        });
        action("textile.harness")->trigger();
        QVERIFY(!data().harness); // closed without the button: nothing was taken over
        withNextDialog([](QDialog& dialog) {
            auto* library = dialog.findChild<QComboBox*>(u"harnessLibrary"_s);
            library->setCurrentIndex(1);
            Q_EMIT library->activated(1);
            dialog.findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok)->click();
        });
        action("textile.harness")->trigger();
        QCOMPARE(*data().harness, plan);
        withNextDialog([](QDialog& dialog) { dialog.findChild<QPushButton*>(u"harnessNone"_s)->click(); });
        action("textile.harness")->trigger();
        QVERIFY(!data().harness);
        action("edit.undo")->trigger();
        QCOMPARE(*data().harness, plan);
    }

    void cancellingChangesNothing()
    {
        twoSystems();
        const TextileData before = data();
        withDialog([](CompoundDialog& dialog) {
            dialog.findChild<QPushButton*>(u"compoundBuild"_s)->click();
            dialog.reject();
        });
        find<QAction>("compoundNew").trigger();
        QCOMPARE(data(), before);
    }
};

QTEST_MAIN(CompoundTest)
#include "CompoundTest.moc"
