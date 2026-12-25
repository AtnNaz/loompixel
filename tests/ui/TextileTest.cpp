// The Textile menu: weave editor, weaves of a design, check, preview, export.

#include "ui/UiTest.h"

#include "database/Database.h"
#include "textile/TextileData.h"
#include "textile/TextileJson.h"
#include "textile/TextileLibrary.h"
#include "ui/ParamForm.h"
#include "ui/features/JacquardDialogs.h"
#include "ui/features/JacquardPanel.h"
#include "ui/features/JacquardPreview.h"
#include "ui/features/WeaveGenerator.h"
#include "ui/features/WeaveGrid.h"
#include "ui/features/WeavePanel.h"
#include "ui/features/WifImportDialog.h"

#include <QClipboard>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QDockWidget>
#include <QDoubleSpinBox>
#include <QFile>
#include <QFileDialog>
#include <QImage>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QPushButton>
#include <QRadioButton>
#include <QScrollBar>
#include <QSpinBox>
#include <QTemporaryDir>
#include <QToolButton>
#include <QTreeWidget>

#include <cmath>
#include <functional>
#include <memory>
#include <string>
#include <utility>

using namespace loom;
using namespace loom::ui;
using namespace Qt::StringLiterals;

using loom::test::kInk;

class TextileTest final : public loom::test::UiTest {
    Q_OBJECT

private:
    template <typename T>
    T* find(const char* name)
    {
        T* found = m_window->findChild<T*>(QLatin1StringView(name));
        if (!found)
            qFatal("There is no %s.", name);
        return found;
    }
    TextileData data() { return textileDataOf(document().state()).value(); }
    WeavePanel& weaves() { return *m_window->findChild<WeavePanel*>(); }
    void press(const char* name) { find<QAbstractButton>(name)->click(); }
    void choose(QComboBox* box, int index)
    {
        QVERIFY(index >= 0);
        box->setCurrentIndex(index);
        Q_EMIT box->activated(index);
    }
    void chooseText(const char* name, const QString& text) { choose(find<QComboBox>(name), find<QComboBox>(name)->findText(text)); }

    /// Calls `use` as soon as a dialog of type D is open, however long that takes.
    template <typename D>
    void whenDialogOpens(std::function<void(D&)> use)
    {
        auto* timer = new QTimer(this);
        connect(timer, &QTimer::timeout, this, [timer, use = std::move(use)] {
            if (auto* dialog = qobject_cast<D*>(QApplication::activeModalWidget())) {
                timer->stop();
                timer->deleteLater();
                use(*dialog);
            }
        });
        timer->start(5);
    }

    /// Ink in the left 40 columns on white, checked at 100 x 100 pixels.
    void paintInk()
    {
        DocumentState next = document().snapshot();
        for (int y = 0; y < 100; ++y)
            next.layers[0].pixels.fillSpan(y, 0, 40, kInk);
        QVERIFY(document().apply(std::move(next), "Paint"));
    }
    QTreeWidgetItem* colorRow(const QString& name)
    {
        const QList<QTreeWidgetItem*> items = find<QTreeWidget>("jacquardColors")->findItems(name, Qt::MatchExactly, 0);
        return items.isEmpty() ? nullptr : items.front();
    }
    void check()
    {
        action("textile.check")->trigger();
        QTRY_VERIFY(!find<QLabel>("jacquardCheckNote")->text().startsWith(u"Checking"_s));
    }
    QTreeWidgetItem* finding(const QString& text)
    {
        const QList<QTreeWidgetItem*> items = find<QTreeWidget>("jacquardFindings")->findItems(text, Qt::MatchContains, 0);
        return items.isEmpty() ? nullptr : items.front();
    }

private Q_SLOTS:
    void initTestCase() { prepareApplication(); }
    void init()
    {
        for (const QString& folder : {u"/weaves"_s, u"/machines"_s})
            QDir(libraryDirectory() + folder).removeRecursively();
        openWindow();
    }
    void cleanup() { closeWindow(); }

    void panelsOpenFromTheMenu()
    {
        for (const auto& [id, panel] : {std::pair{"textile.weaves", "panel.weave"}, std::pair{"textile.jacquard", "panel.jacquard"}}) {
            QVERIFY(!find<QDockWidget>(panel)->toggleViewAction()->isChecked());
            QVERIFY(!action(id)->icon().isNull());
            action(id)->trigger();
            QVERIFY(find<QDockWidget>(panel)->toggleViewAction()->isChecked());
        }
        action("file.close")->trigger();
        QVERIFY(action("textile.weaves")->isEnabled());
        QVERIFY(!action("textile.export")->isEnabled());
        QVERIFY(!find<QTabWidget>("jacquardPages")->isEnabled());
    }

    void weaveEditorChangesCells()
    {
        action("textile.weaves")->trigger();
        auto* list = find<QListWidget>("weaveList");
        chooseText("weaveGroup", u"Twills"_s);
        list->setCurrentItem(list->findItems(u"Twill 2/1 S"_s, Qt::MatchExactly).value(0));
        const Weave twill = Weave::twill(2, 1, TwillLine::S);
        QCOMPARE(weaves().weave(), twill);
        QCOMPARE(find<QLineEdit>("weaveName")->text(), u"Twill 2/1 S"_s);
        QVERIFY2(find<QLabel>("weaveFloats")->text().contains(u"warp 2 on the face, 1 on the back"_s),
                 qPrintable(find<QLabel>("weaveFloats")->text()));

        auto* grid = find<WeaveGrid>("weaveGrid");
        QTest::mouseClick(grid, Qt::LeftButton, {}, grid->cellRect(2, 0).center());
        QCOMPARE(weaves().weave().toText(), std::string("111/011/101"));
        QVERIFY(find<QLabel>("weaveFloats")->text().contains(u"Never bound: 1 ends, 1 picks."_s));
        // One drag is one step.
        QTest::mousePress(grid, Qt::LeftButton, {}, grid->cellRect(0, 0).center());
        QTest::mouseMove(grid, grid->cellRect(1, 0).center());
        QTest::mouseMove(grid, grid->cellRect(2, 0).center());
        QTest::mouseRelease(grid, Qt::LeftButton, {}, grid->cellRect(2, 0).center());
        QCOMPARE(weaves().weave().toText(), std::string("000/011/101"));
        press("weaveUndo");
        press("weaveUndo");
        QCOMPARE(weaves().weave(), twill);

        press("weaveInvert");
        QCOMPARE(weaves().weave().toText(), std::string("001/100/010"));
        press("weaveRight");
        QCOMPARE(weaves().weave().toText(), std::string("100/010/001"));
        press("weaveDown");
        press("weaveLeft");
        press("weaveUp");
        QCOMPARE(weaves().weave().toText(), std::string("001/100/010"));
        press("weaveMirror");
        QCOMPARE(weaves().weave().toText(), std::string("100/001/010"));
        press("weaveFlip");
        QCOMPARE(weaves().weave().toText(), std::string("010/001/100"));
        press("weaveRotate");
        QCOMPARE(weaves().weave().toText(), std::string("100/001/010"));
        find<QSpinBox>("weavePicks")->setValue(2);
        QCOMPARE(weaves().weave().toText(), std::string("100/001"));

        QApplication::clipboard()->setText(u"1010\r\n0101\r\n"_s);
        press("weavePaste");
        QCOMPARE(find<QSpinBox>("weaveEnds")->value(), 4);
        press("weaveReduce");
        QCOMPARE(weaves().weave(), Weave::plain());
        QApplication::clipboard()->setText(u"102"_s);
        press("weavePaste");
        QCOMPARE(weaves().weave(), Weave::plain());

        grid->setFocus();
        QTest::keyClick(grid, Qt::Key_Right);
        QTest::keyClick(grid, Qt::Key_Down);
        const bool before = weaves().weave().isWarpUp(1, 1);
        QTest::keyClick(grid, Qt::Key_Space);
        QCOMPARE(weaves().weave().isWarpUp(1, 1), !before);
        QVERIFY2(!document().canUndo(), "the draft is not part of the design");
    }

    void weavesAreKeptInDesignAndLibrary()
    {
        action("textile.weaves")->trigger();
        QVERIFY2(!find<QPushButton>("weaveSaveDesign")->isEnabled(), "a weave needs a name");
        find<QLineEdit>("weaveName")->setText(u"  My   weave "_s);
        press("weaveInvert");
        press("weaveSaveDesign");
        QCOMPARE(data().weaves.size(), std::size_t{1});
        QCOMPARE(data().weaves[0].name, std::string("My weave"));
        QCOMPARE(data().weaves[0].weave.toText(), std::string("01/10"));
        auto* list = find<QListWidget>("weaveList");
        QCOMPARE(list->count(), 1);

        find<QSpinBox>("weaveEnds")->setValue(3);
        press("weaveSaveDesign");
        QCOMPARE(data().weaves.size(), std::size_t{1}); // the same name
        QCOMPARE(data().weaves[0].weave.ends(), 3);
        action("edit.undo")->trigger();
        QCOMPARE(data().weaves[0].weave.ends(), 2);

        press("weaveSaveLibrary");
        chooseText("weaveGroup", u"My library"_s);
        QTRY_COMPARE(list->count(), 1);
        QCOMPARE(loadWeaves().size(), 1);
        list->setCurrentRow(0);
        QCOMPARE(weaves().weave().ends(), 3);
        press("weaveInvert");
        const Weave inverted = weaves().weave();
        answerNextQuestion(QMessageBox::No);
        press("weaveSaveLibrary");
        answerNextQuestion(QMessageBox::Yes);
        press("weaveSaveLibrary");
        QTRY_COMPARE(loadWeaves().value(0).weave, inverted);
        QCOMPARE(loadWeaves().size(), 1);

        // Another window finds it; deleting asks first.
        closeWindow();
        openWindow();
        action("textile.weaves")->trigger();
        list = find<QListWidget>("weaveList");
        chooseText("weaveGroup", u"My library"_s);
        QTRY_COMPARE(list->count(), 1);
        list->setCurrentRow(0);
        answerNextQuestion(QMessageBox::Yes);
        press("weaveDelete");
        QTRY_COMPARE(list->count(), 0);
        QVERIFY(loadWeaves().isEmpty());
    }

    void coloursGetWeaves()
    {
        paintInk();
        QVERIFY(saveWeave({{}, u"Mine"_s, Weave::twill(4, 2, TwillLine::S)}));
        closeWindow();
        openWindow();
        paintInk();
        action("textile.assign")->trigger();
        const QString ink = QString::fromStdString(toHex(kInk));
        QTRY_VERIFY(colorRow(ink));
        QVERIFY(colorRow(u"Ground"_s));
        QCOMPARE(colorRow(ink)->text(1), QLocale().toString(40.0, 'f', 1) + u" %"_s);
        QCOMPARE(colorRow(ink)->text(2), u"as the ground"_s);
        auto* weave = find<QComboBox>("jacquardWeave");
        QVERIFY(!weave->isEnabled());

        colorRow(ink)->setSelected(true);
        QVERIFY(weave->isEnabled());
        chooseText("jacquardWeave", u"Satin, 5 ends"_s);
        QCOMPARE(data().findAssignment(kInk)->weave, std::string("satin5"));
        QCOMPARE(colorRow(ink)->text(2), u"Satin, 5 ends"_s);
        QVERIFY2(colorRow(ink)->isSelected(), "the selection stays");

        // A library weave becomes part of the design.
        QTRY_VERIFY(weave->findText(u"Mine (library)"_s) >= 0);
        chooseText("jacquardWeave", u"Mine (library)"_s);
        QCOMPARE(data().weaves.size(), std::size_t{1});
        QCOMPARE(data().findAssignment(kInk)->weave, data().weaves[0].id);
        chooseText("jacquardWeave", u"Mine (library)"_s);
        QCOMPARE(data().weaves.size(), std::size_t{1}); // not twice

        press("jacquardEditWeave");
        QCOMPARE(weaves().weave(), Weave::twill(4, 2, TwillLine::S));
        QCOMPARE(find<QLineEdit>("weaveName")->text(), u"Mine"_s);
        // Deleting it from the design gives the colour back to the ground.
        press("weaveDelete");
        QVERIFY(data().weaves.empty());
        QVERIFY(data().assignments.empty());
        action("edit.undo")->trigger();
        QCOMPARE(data().assignments.size(), std::size_t{1});

        action("textile.assign")->trigger();
        press("jacquardClear");
        QVERIFY(data().assignments.empty());
        colorRow(ink)->setSelected(false);
        colorRow(u"Ground"_s)->setSelected(true);
        chooseText("jacquardWeave", u"Twill 2/2 Z"_s);
        QCOMPARE(data().groundWeave, std::string("twill22z"));
        chooseText("jacquardOrigin", u"Begins anew in every area"_s);
        QCOMPARE(data().origin, WeaveOrigin::Area);
        QCOMPARE(pixel(5, 5), kInk);
    }

    void clothDataIsUndoable()
    {
        action("textile.jacquard")->trigger();
        auto* ends = find<QDoubleSpinBox>("jacquardEndsPerCm");
        QCOMPARE(ends->value(), 39.37); // from the density of the design
        QVERIFY(!document().state().extensions.contains("textile"));
        ends->setValue(20.0);
        find<QSpinBox>("jacquardPicksPerPixel")->setValue(3);
        QCOMPARE(data().endsPerCm, 20.0);
        QCOMPARE(data().picksPerPixel, 3);
        QVERIFY(find<QLabel>("jacquardRepeat")->text().contains(u"100 ends × 300 picks"_s));
        auto* warp = find<ThreadSequenceEdit>("jacquardWarp");
        warp->findChild<QPushButton*>(u"add"_s)->click();
        warp->findChild<QSpinBox*>()->setValue(4);
        QCOMPARE(data().warp, (std::vector<ThreadGroup>{{kBlack, 1}, {kInk, 4}}));
        warp->findChild<QListWidget*>()->setCurrentRow(0);
        warp->findChild<QPushButton*>(u"remove"_s)->click();
        QCOMPARE(data().warp, (std::vector<ThreadGroup>{{kInk, 4}}));
        QCOMPARE(warp->findChild<QListWidget*>()->currentRow(), 0);
        QVERIFY(!warp->findChild<QPushButton*>(u"remove"_s)->isEnabled());
        for (int i = 0; i < 5; ++i)
            action("edit.undo")->trigger();
        QVERIFY(!document().canUndo());
        QCOMPARE(ends->value(), 39.37);
        QCOMPARE(warp->sequence(), (std::vector<ThreadGroup>{{kBlack, 1}}));
    }

    void checkListsPlacesAndShowsThem()
    {
        paintInk();
        TextileData cloth = defaultTextileData(document().state());
        cloth.assign(kWhite, "satin5");
        cloth.assign(kInk, "satin8");
        cloth.machine.name = "Loom";
        cloth.machine.maxWarpFloat = 6;
        DocumentState next = document().snapshot();
        next.extensions["textile"] = writeTextileData(cloth);
        QVERIFY(document().apply(std::move(next), "Weave"));
        viewport().setZoom(32.0);

        check();
        QVERIFY(finding(u"The weaves repeat after 40 picks, which does not divide the 100 picks"_s));
        QTreeWidgetItem* place = finding(u"warp float over 7 picks on the face"_s);
        QVERIFY(place);
        auto* list = find<QTreeWidget>("jacquardFindings");
        list->scrollToItem(place);
        viewport().centreOn({95.0, 95.0});
        Q_EMIT list->itemClicked(place, 0);
        const ViewTransform& view = viewport().view();
        const PointF middle = view.toCanvas({view.viewport().width / 2.0, view.viewport().height / 2.0});
        QVERIFY2(middle.x < 40.0, qPrintable(QString::number(middle.x)));

        // The satin of eight breaks at the seam, so longer floats occur there.
        find<QSpinBox>("machineWarpFloat")->setValue(14);
        QVERIFY(find<QLabel>("jacquardCheckNote")->text().contains(u"has changed since"_s));
        check();
        QVERIFY(!finding(u"warp float"_s));
    }

    void previewFollowsTheDesign()
    {
        action("textile.preview")->trigger();
        auto* window = find<JacquardPreviewWindow>("jacquardPreview");
        PlanView& view = window->view();
        auto* status = window->findChild<QLabel*>(u"previewStatus"_s);
        QTRY_VERIFY(status->text().contains(u"100 ends × 100 picks"_s));
        view.setScale({8, 1});
        const QPoint middle = view.positionOf({50, 50}).toPoint();
        // Sent directly: QTest::mouseMove depends on which window is in front.
        QMouseEvent move(QEvent::MouseMove, middle, view.viewport()->mapToGlobal(middle), Qt::NoButton, Qt::NoButton, {});
        QApplication::sendEvent(view.viewport(), &move);
        QVERIFY2(status->text().contains(u"End 51, pick 51: warp"_s), qPrintable(status->text()));
        // Black warp and white weft: neighbours differ.
        QImage image = view.viewport()->grab().toImage();
        const double ratio = image.devicePixelRatio();
        QCOMPARE(image.pixelColor((view.positionOf({50, 50}) * ratio).toPoint()), QColor(Qt::black));
        QCOMPARE(image.pixelColor((view.positionOf({51, 50}) * ratio).toPoint()), QColor(Qt::white));

        // Zooming keeps the thread under the pointer.
        const std::optional<Point> before = view.threadsAt(middle);
        QWheelEvent wheel(middle, view.viewport()->mapToGlobal(middle), {}, QPoint(0, 120), Qt::NoButton, {},
                          Qt::NoScrollPhase, false);
        QApplication::sendEvent(view.viewport(), &wheel);
        QCOMPARE(view.scale(), (PlanScale{16, 1}));
        QCOMPARE(view.threadsAt(middle), before);

        action("textile.jacquard")->trigger();
        find<QSpinBox>("jacquardEndsPerPixel")->setValue(2);
        QTRY_VERIFY(status->text().contains(u"200 ends × 100 picks"_s));
        answerNextQuestion(QMessageBox::Discard);
        action("file.close")->trigger();
        QTRY_VERIFY(status->text().contains(u"no design"_s));
        window->close();
    }

    void exportWritesTheChosenFormat()
    {
        paintInk();
        const QTemporaryDir folder;
        const QString png = folder.filePath(u"plan.png"_s);
        const auto saveAs = [this](const QString& path) {
            whenDialogOpens<QFileDialog>([path](QFileDialog& dialog) {
                dialog.findChild<QLineEdit*>(u"fileNameEdit"_s)->setText(path);
                static_cast<QDialog&>(dialog).findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Save)->click();
            });
        };
        whenDialogOpens<JacquardExportDialog>([&](JacquardExportDialog& dialog) {
            QCOMPARE(dialog.exporter()->id(), std::string("lift.png"));
            QVERIFY(dialog.findChild<QLabel*>(u"exportNeutral"_s)->text().contains(u"belong to no manufacturer"_s));
            auto* button = dialog.findChild<QPushButton*>(u"exportButton"_s);
            QTRY_VERIFY(button->isEnabled());
            saveAs(png);
            button->click();
        });
        action("textile.export")->trigger(); // the plan is calculated first
        QTRY_VERIFY(QFile::exists(png)); // appears only when complete
        const QImage image(png);
        QCOMPARE(image.size(), QSize(100, 100));
        QCOMPARE(image.pixelColor(0, 0), QColor(Qt::black));
        QCOMPARE(image.pixelColor(1, 0), QColor(Qt::white));

        // WIF refuses what does not fit on the shafts.
        const QString wif = folder.filePath(u"plan.wif"_s);
        whenDialogOpens<JacquardExportDialog>([&](JacquardExportDialog& dialog) {
            auto* format = dialog.findChild<QComboBox*>(u"exportFormat"_s);
            format->setCurrentIndex(format->findData(u"lift.wif"_s));
            auto* button = dialog.findChild<QPushButton*>(u"exportButton"_s);
            auto* form = dialog.findChild<ParamForm*>();
            auto* shafts = form->findChild<QSpinBox*>();
            shafts->setValue(1);
            QTRY_VERIFY(dialog.findChild<QLabel*>(u"exportResult"_s)->text().contains(u"more than 1 shafts"_s));
            QVERIFY(!button->isEnabled());
            shafts->setValue(2);
            QTRY_VERIFY(button->isEnabled());
            saveAs(wif);
            button->click();
        });
        action("textile.export")->trigger();
        QTRY_VERIFY(QFile::exists(wif));
        QFile file(wif);
        QVERIFY(file.open(QIODevice::ReadOnly));
        QVERIFY(file.readAll().contains("Shafts=2\r\n"));
        QVERIFY2(!document().state().extensions.contains("textile"), "exporting changes nothing");
    }

    void sizeIsFittedToTheWeaves()
    {
        paintInk();
        TextileData cloth = defaultTextileData(document().state());
        cloth.assign(kWhite, "satin8");
        cloth.assign(kInk, "satin8");
        DocumentState next = document().snapshot();
        next.extensions["textile"] = writeTextileData(cloth);
        QVERIFY(document().apply(std::move(next), "Weave"));
        whenDialogOpens<RepeatFitDialog>([](RepeatFitDialog& dialog) {
            const QList<QRadioButton*> choices = dialog.findChildren<QRadioButton*>();
            QCOMPARE(choices.size(), 5); // 96 or 104 in both directions, or twice
            QCOMPARE(choices[0]->text(), u"Crop to 96 × 96 pixels"_s);
            QCOMPARE(choices[4]->text(), u"Repeat the design 2 × 2 times: 200 × 200 pixels"_s);
            choices[4]->click();
            dialog.accept();
        });
        action("textile.fitRepeat")->trigger();
        QTRY_COMPARE(document().size(), (Size{200, 200}));
        QCOMPARE(pixel(105, 105), kInk);
        action("edit.undo")->trigger();
        QCOMPARE(document().size(), (Size{100, 100}));

        whenDialogOpens<RepeatFitDialog>([](RepeatFitDialog& dialog) { dialog.accept(); });
        action("textile.fitRepeat")->trigger();
        QTRY_COMPARE(document().size(), (Size{96, 96}));
        bool closed = false;
        whenDialogOpens<RepeatFitDialog>([&closed](RepeatFitDialog& dialog) {
            QVERIFY(dialog.findChildren<QRadioButton*>().isEmpty());
            QVERIFY(dialog.findChild<QLabel*>(u"repeatFitSummary"_s)->text().contains(u"96 ends of the design hold"_s));
            dialog.reject();
            closed = true;
        });
        action("textile.fitRepeat")->trigger();
        QTRY_VERIFY(closed && !QApplication::activeModalWidget());
    }

    void machineProfilesAreShared()
    {
        action("textile.jacquard")->trigger();
        QVERIFY(!find<QPushButton>("machineSave")->isEnabled());
        auto* name = find<QLineEdit>("machineName");
        name->setText(u"Loom 7"_s);
        Q_EMIT name->editingFinished();
        find<QSpinBox>("machineHooks")->setValue(64);
        QCOMPARE(data().machine.hooks, 64);
        press("machineSave");
        auto* list = find<QComboBox>("machineList");
        QTRY_VERIFY(list->findText(u"Loom 7"_s) > 0);

        m_window->addDocument(DocumentState::create({65, 65}, kWhite), u"Second"_s, QString());
        QCOMPARE(data().machine.hooks, 0);
        chooseText("machineList", u"Loom 7"_s);
        QCOMPARE(data().machine.hooks, 64);
        check();
        QVERIFY(finding(u"One repeat needs 65 hooks, but the machine has 64."_s));

        // Limits that contradict each other are refused.
        find<QDoubleSpinBox>("machineMaxEnds")->setValue(20.0);
        find<QDoubleSpinBox>("machineMinEnds")->setValue(30.0);
        QCOMPARE(find<QDoubleSpinBox>("machineMinEnds")->value(), 0.0);
        answerNextQuestion(QMessageBox::Yes);
        press("machineDelete");
        QTRY_VERIFY(list->findText(u"Loom 7"_s) < 0);
        QCOMPARE(data().machine.hooks, 64); // the design keeps its copy
    }

    void damagedDataIsReportedAndKept()
    {
        for (const char* content : {"{\"version\": 1, \"hooks\": -4}", "{\"version\": 99}"}) {
            DocumentState state = DocumentState::create({20, 20}, kWhite);
            state.extensions["textile"] = content;
            m_window->addDocument(state, u"Damaged"_s, QString());
            action("textile.jacquard")->trigger();
            QVERIFY(!find<QLabel>("jacquardProblem")->text().isEmpty());
            QVERIFY(!find<QTabWidget>("jacquardPages")->isEnabled());
            action("textile.export")->trigger();
            QVERIFY(!QApplication::activeModalWidget());
            QCOMPARE(document().state().extensions.at("textile").str(), std::string(content));
            press("jacquardReset");
            QVERIFY(find<QLabel>("jacquardProblem")->text().isEmpty());
            QVERIFY(find<QTabWidget>("jacquardPages")->isEnabled());
            action("edit.undo")->trigger();
            QVERIFY(!find<QTabWidget>("jacquardPages")->isEnabled());
            action("edit.redo")->trigger();
        }
    }

    void weavesAreMadeFromAFormula()
    {
        auto* panel = m_window->findChild<WeavePanel*>();
        whenDialogOpens<WeaveGenerator>([](WeaveGenerator& dialog) {
            auto* ok = dialog.findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok);
            auto* line = dialog.findChild<QLineEdit*>(u"generatorFirstPick"_s);
            line->setText(u"2/"_s);
            QVERIFY(!ok->isEnabled());
            QVERIFY(!dialog.findChild<QLabel*>(u"generatorNote"_s)->text().isEmpty());
            line->setText(u"2/1"_s);
            dialog.findChild<QSpinBox*>(u"generatorStep"_s)->setValue(-1);
            QVERIFY(ok->isEnabled());
            ok->click();
        });
        m_window->findChild<QToolButton*>(u"weaveGenerate"_s)->click();
        QCOMPARE(panel->weave().toText(), std::string("110/101/011"));
        QCOMPARE(m_window->findChild<QLineEdit*>(u"weaveName"_s)->text(), u"2/1, step -1"_s);
    }

    void wifFilesBecomeWeavesAndDesigns()
    {
        const QTemporaryDir folder;
        const QString path = folder.filePath(u"köper.wif"_s);
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("[WIF]\r\nVersion=1.1\r\n[TEXT]\r\nTitle=K\xC3\xB6per\r\n[WEAVING]\r\nRising Shed=true\r\n[WARP]\r\nThreads=6\r\nColor=1\r\n"
                   "[WEFT]\r\nThreads=6\r\nColor=2\r\n[COLOR TABLE]\r\n1=200,10,20\r\n2=255,255,255\r\n[THREADING]\r\n1=1\r\n2=2\r\n3=3\r\n4=1\r\n"
                   "5=2\r\n6=3\r\n[LIFTPLAN]\r\n1=1\r\n2=2\r\n3=3\r\n4=1\r\n5=2\r\n6=3\r\n");
        file.close();
        const auto import = [&](const char* choice) {
            whenDialogOpens<QFileDialog>([path](QFileDialog& dialog) {
                dialog.findChild<QLineEdit*>(u"fileNameEdit"_s)->setText(path);
                static_cast<QDialog&>(dialog).findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Open)->click();
            });
            bool seen = false;
            whenDialogOpens<WifImportDialog>([&](WifImportDialog& dialog) {
                seen = true;
                QVERIFY(dialog.findChild<QLabel*>(u"wifAbout"_s)->text().contains(u"Köper"_s));
                dialog.findChild<QRadioButton*>(QLatin1StringView(choice))->setChecked(true);
                dialog.findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok)->click();
            });
            action("textile.importWif")->trigger();
            QTRY_VERIFY(seen);
        };
        import("wifAsWeave");
        auto* panel = m_window->findChild<WeavePanel*>();
        QTRY_COMPARE(panel->weave().toText(), std::string("100/010/001"));

        const DocumentSession* before = m_window->currentSession();
        import("wifAsDesign");
        QTRY_VERIFY(m_window->currentSession() != before);
        QCOMPARE(document().size(), (Size{6, 6}));
        QCOMPARE(pixel(1, 1), (Rgba8{200, 10, 20, 255}));
        QCOMPARE(pixel(1, 0), kWhite);
        const TextileData data = textileDataOf(document().state()).value();
        QVERIFY(buildLiftPlan(document().state(), data).value().plan.isWarpUp(4, 1));
    }
};

QTEST_MAIN(TextileTest)
#include "TextileTest.moc"
