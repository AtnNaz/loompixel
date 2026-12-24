#include "ui/UiTest.h"

#include "database/Database.h"
#include "macros/BatchRunner.h"
#include "macros/Macro.h"
#include "macros/MacroFile.h"
#include "macros/MacroTemplates.h"
#include "ui/ParamForm.h"
#include "ui/features/MacroBatchDialog.h"
#include "ui/features/MacroDialogs.h"
#include "ui/features/MacroPanel.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QDockWidget>
#include <QFile>
#include <QFileDialog>
#include <QImage>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QPushButton>
#include <QSpinBox>
#include <QTableWidget>
#include <QTabWidget>
#include <QTemporaryDir>
#include <QToolButton>
#include <QTreeWidget>

#include <functional>
#include <utility>

using namespace loom;
using namespace loom::ui;
using namespace Qt::StringLiterals;

using loom::test::kInk;

class MacrosTest final : public loom::test::UiTest {
    Q_OBJECT

    static QString folder() { return QDir(libraryDirectory()).filePath(u"macros"_s); }
    template <typename T>
    T& child(const char* name)
    {
        T* found = m_window->findChild<T*>(QLatin1StringView(name));
        Q_ASSERT(found);
        return *found;
    }
    MacroPanel& panel() { return *m_window->findChild<MacroPanel*>(); }
    QTreeWidget& list() { return child<QTreeWidget>("macroList"); }
    QTreeWidget& steps() { return child<QTreeWidget>("macroSteps"); }
    QToolButton& recordingStatus() { return child<QToolButton>("macroRecordingStatus"); }
    const OperationRegistry& registry() { return m_window->operations().registry(); }

    QStringList names(int group = 0)
    {
        QStringList result;
        for (int i = 0; i < list().topLevelItem(group)->childCount(); ++i) {
            if (!list().topLevelItem(group)->child(i)->data(0, Qt::UserRole).toString().isEmpty())
                result << list().topLevelItem(group)->child(i)->text(0);
        }
        return result;
    }
    QStringList stepTexts()
    {
        QStringList result;
        for (int i = 0; i < steps().topLevelItemCount(); ++i)
            result << steps().topLevelItem(i)->text(0);
        return result;
    }
    void choose(const QString& name)
    {
        const QList<QTreeWidgetItem*> found = list().findItems(name, Qt::MatchExactly | Qt::MatchRecursive);
        QCOMPARE(found.size(), 1);
        list().setCurrentItem(found.constFirst());
    }
    /// Puts a macro into the library through a file, as a user would import it.
    void import(const Macro& macro)
    {
        const QTemporaryDir files;
        const QString path = files.filePath(u"m.loommacro"_s);
        QVERIFY(macro_file::write(macro, path).ok());
        panel().importPaths({path});
        QTRY_VERIFY(names().contains(macro.name));
        QTRY_COMPARE(list().currentItem()->text(0), macro.name);
    }
    static MacroStep fill(Rgba8 color) { return {"selection.fill", {{"color", toHex(color)}}, true}; }

    /// Calls `use` as soon as a dialog of type D is open.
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
    static void press(QDialog& dialog, QDialogButtonBox::StandardButton button)
    {
        dialog.findChild<QDialogButtonBox*>()->button(button)->click();
    }

private Q_SLOTS:
    void initTestCase() { prepareApplication(); }
    void init()
    {
        QDir(folder()).removeRecursively();
        openWindow();
        m_window->findChild<QDockWidget*>(u"panel.macros"_s)->show();
        QTRY_VERIFY(list().topLevelItem(0)->childCount() > 0); // the hint: the library has been read
    }
    void cleanup() { closeWindow(); }

    void recordsSavesAndRepeats()
    {
        QVERIFY(recordingStatus().isHidden());
        QCOMPARE(action("macro.record")->shortcut(), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_R));
        for (const QAction* other : m_window->findChildren<QAction*>()) {
            if (other != action("macro.record"))
                QVERIFY(!other->shortcuts().contains(action("macro.record")->shortcut()));
        }
        action("macro.record")->trigger();
        QVERIFY(action("macro.record")->isChecked());
        QVERIFY(!recordingStatus().isHidden());

        runOperation("selection.fill", {{"color", toHex(kInk)}});
        runOperation("image.invert", {});
        QVERIFY(recordingStatus().text().endsWith(u": 2"_s));

        withNextDialog([](QDialog& dialog) {
            QCOMPARE(dialog.findChild<QListWidget*>(u"recordedSteps"_s)->count(), 2);
            QVERIFY(dialog.findChild<QLabel*>(u"recordingMessage"_s)->isHidden());
            dialog.findChild<QLineEdit*>(u"macroName"_s)->setText(u"Ink and invert"_s);
            press(dialog, QDialogButtonBox::Save);
        });
        action("macro.record")->trigger();
        QVERIFY(recordingStatus().isHidden());
        QVERIFY(!action("macro.record")->isChecked());
        QCOMPARE(names(), QStringList{u"Ink and invert"_s});
        QCOMPARE(list().currentItem()->text(0), u"Ink and invert"_s);
        QCOMPARE(steps().topLevelItemCount(), 2);

        m_window->addDocument(DocumentState::create({8, 8}, kWhite), u"Second"_s, QString());
        action("macro.run")->trigger();
        QTRY_VERIFY(!m_window->operations().isRunning());
        QCOMPARE(pixel(3, 3), (Rgba8{55, 245, 235, 255}));
        QCOMPARE(document().undoName(), std::string("Macro “Ink and invert”"));
        document().undo();
        QCOMPARE(pixel(3, 3), kWhite);
        QVERIFY(!document().canUndo());

        // It is still there after a restart.
        closeWindow();
        openWindow();
        QTRY_COMPARE(names(), QStringList{u"Ink and invert"_s});
    }

    void tellsWhatIsMissingFromARecording()
    {
        action("macro.record")->trigger();
        drag({10, 10}, {20, 10}); // the pencil
        QTRY_VERIFY(recordingStatus().text().contains(u"missing: 1"_s));
        runOperation("image.invert", {});
        withNextDialog([](QDialog& dialog) {
            auto* recorded = dialog.findChild<QListWidget*>(u"recordedSteps"_s);
            QCOMPARE(recorded->count(), 2);
            QVERIFY(recorded->item(0)->text().startsWith(u"Missing:"_s));
            QVERIFY(!dialog.findChild<QLabel*>(u"recordingMessage"_s)->isHidden());
            dialog.findChild<QPushButton*>(u"continueRecording"_s)->click();
        });
        recordingStatus().click();
        QVERIFY(panel().recorder().isRecording());
        QVERIFY(action("macro.record")->isChecked());

        // Undone work is not part of the macro, whatever it was.
        document().undo();
        document().undo();
        withNextDialog([](QDialog& dialog) {
            QCOMPARE(dialog.findChild<QListWidget*>(u"recordedSteps"_s)->count(), 0);
            QVERIFY(!dialog.findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Save)->isEnabled());
            press(dialog, QDialogButtonBox::Discard);
        });
        recordingStatus().click();
        QVERIFY(!panel().recorder().isRecording());
        QVERIFY(names().isEmpty());
    }

    void keepsARecordingWhenTheDesignOrWindowCloses()
    {
        DocumentSession* second = m_window->addDocument(DocumentState::create({8, 8}, kWhite), u"Second"_s, QString());
        action("macro.record")->trigger();
        runOperation("image.invert", {});
        second->document().markSaved(second->document().stateId());
        bool asked = false;
        whenDialogOpens<MacroRecordingDialog>([&](MacroRecordingDialog& dialog) {
            asked = true;
            QVERIFY(!dialog.findChild<QPushButton*>(u"continueRecording"_s));
            press(dialog, QDialogButtonBox::Save);
        });
        action("file.close")->trigger();
        QTRY_VERIFY(asked);
        QTRY_COMPARE(names(), QStringList{u"Recorded Macro"_s});

        action("macro.record")->trigger();
        runOperation("image.invert", {});
        document().markSaved(document().stateId());
        withNextDialog([](QDialog& dialog) { dialog.findChild<QPushButton*>(u"continueRecording"_s)->click(); });
        m_window->close();
        QVERIFY(m_window->isVisible());
        QVERIFY(panel().recorder().isRecording());
        withNextDialog([](QDialog& dialog) { press(dialog, QDialogButtonBox::Discard); });
        m_window->close();
        QTRY_VERIFY(!m_window->isVisible());
    }

    void editsSteps()
    {
        import({u"Edit me"_s, {}, {fill(kInk), {"image.median", {{"radius", std::int64_t{2}}}, true}}});
        QCOMPARE(steps().topLevelItemCount(), 2);

        // Add
        steps().setCurrentItem(steps().topLevelItem(0));
        withNextDialog([](QDialog& dialog) {
            auto* tree = dialog.findChild<QTreeWidget*>(u"stepOperations"_s);
            QPushButton* ok = dialog.findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok);
            QVERIFY(!ok->isEnabled());
            dialog.findChild<QLineEdit*>(u"stepSearch"_s)->setText(u"nothing like this"_s);
            QVERIFY(!ok->isEnabled());
            dialog.findChild<QLineEdit*>(u"stepSearch"_s)->setText(u"image.smooth"_s);
            QCOMPARE(tree->currentItem()->data(0, Qt::UserRole).toString(), u"image.smooth"_s);
            ok->click();
        });
        child<QToolButton>("macroAddStep").click();
        QTRY_COMPARE(steps().topLevelItemCount(), 3);
        QCOMPARE(steps().indexOfTopLevelItem(steps().currentItem()), 1);

        // Parameters, without losing the field that is being used
        auto* form = m_window->findChild<ParamForm*>(u"macroForm"_s);
        QPointer<QSpinBox> radius = form->findChild<QSpinBox*>(u"radius"_s);
        QVERIFY(radius);
        radius->setValue(7);
        radius->setValue(9);
        QTRY_VERIFY(steps().topLevelItem(1)->toolTip(0).contains(u"Radius: 9 px"_s));
        QVERIFY(radius);
        QCOMPARE(steps().indexOfTopLevelItem(steps().currentItem()), 1);

        // Move, switch off, remove
        child<QToolButton>("macroStepDown").click();
        QTRY_COMPARE(steps().indexOfTopLevelItem(steps().currentItem()), 2);
        QVERIFY(!child<QToolButton>("macroStepDown").isEnabled());
        child<QToolButton>("macroStepUp").click();
        QTRY_COMPARE(steps().indexOfTopLevelItem(steps().currentItem()), 1);
        steps().topLevelItem(1)->setCheckState(0, Qt::Unchecked);
        QTRY_COMPARE(steps().topLevelItem(1)->checkState(0), Qt::Unchecked);
        steps().setCurrentItem(steps().topLevelItem(2));
        child<QToolButton>("macroStepRemove").click();
        QTRY_COMPARE(steps().topLevelItemCount(), 2);

        const QTemporaryDir files;
        const QString path = files.filePath(u"out.loommacro"_s);
        panel().exportTo(path);
        QTRY_VERIFY(QFile::exists(path)); // appears only when it is complete
        const Result<Macro> written = macro_file::read(path);
        QVERIFY(written.ok());
        QCOMPARE(written.value().steps.size(), 2U);
        QCOMPARE(written.value().steps[1].operation, std::string("image.smooth"));
        QVERIFY(!written.value().steps[1].enabled);
        QCOMPARE(written.value().steps[1].parameters.integer("radius"), 9);
    }

    void marksAndRepairsWrongSteps()
    {
        import({u"Wrong"_s,
                {},
                {{"future.magic", {}, true}, {"image.median", {{"radius", std::int64_t{5000}}, {"x", true}}, true}}});
        QVERIFY(!steps().topLevelItem(0)->icon(0).isNull());
        QVERIFY(child<QPushButton>("macroRepair").isHidden()); // there is nothing to repair it with
        QVERIFY(!child<QLabel>("macroProblem").isHidden());

        action("macro.run")->trigger();
        QTRY_VERIFY(QApplication::activeModalWidget());
        auto* error = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
        QVERIFY(error);
        QVERIFY(error->informativeText().startsWith(u"Step 1, “future.magic”"_s));
        error->button(QMessageBox::Ok)->click();
        QVERIFY(!document().canUndo());

        steps().setCurrentItem(steps().topLevelItem(1));
        QVERIFY(!child<QPushButton>("macroRepair").isHidden());
        child<QPushButton>("macroRepair").click();
        QTRY_VERIFY(steps().topLevelItem(1)->icon(0).isNull());
        QVERIFY(child<QPushButton>("macroRepair").isHidden());
        steps().topLevelItem(0)->setCheckState(0, Qt::Unchecked);
        QTRY_COMPARE(steps().currentItem(), steps().topLevelItem(0));
        document().setPalette({}, "Change");
        action("macro.run")->trigger(); // changes nothing in a white design, but works
        QTRY_VERIFY(!m_window->operations().isRunning());
        QVERIFY(!QApplication::activeModalWidget());
    }

    void managesTheLibrary()
    {
        // Templates can be copied, but not changed.
        choose(names(1).constFirst());
        QVERIFY(panel().isTemplateSelected());
        QVERIFY(!action("macro.delete")->isEnabled());
        QVERIFY(!action("macro.rename")->isEnabled());
        QVERIFY(!child<QToolButton>("macroAddStep").isEnabled());
        QVERIFY(!child<ParamForm>("macroForm").isEnabled());
        QVERIFY(!(steps().topLevelItem(0)->flags() & Qt::ItemIsUserCheckable));
        const QString original = names(1).constFirst();
        action("macro.duplicate")->trigger();
        QCOMPARE(names(), QStringList{original});
        QVERIFY(!panel().isTemplateSelected());
        QVERIFY(child<ParamForm>("macroForm").isEnabled());

        withNextDialog([](QDialog& dialog) {
            auto* name = dialog.findChild<QLineEdit*>(u"macroName"_s);
            name->setText(u"  "_s);
            QVERIFY(!dialog.findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok)->isEnabled());
            name->setText(u"Mine"_s);
            press(dialog, QDialogButtonBox::Ok);
        });
        action("macro.rename")->trigger();
        QCOMPARE(names(), QStringList{u"Mine"_s});
        action("macro.duplicate")->trigger();
        QCOMPARE(names(), (QStringList{u"Mine"_s, u"Mine (2)"_s}));

        withNextDialog([](QDialog& dialog) { press(dialog, QDialogButtonBox::Ok); });
        action("macro.new")->trigger();
        QCOMPARE(list().currentItem()->text(0), u"New Macro"_s);
        QCOMPARE(steps().topLevelItemCount(), 0);
        answerNextQuestion(QMessageBox::Cancel);
        action("macro.delete")->trigger();
        QCOMPARE(names().size(), 3);
        answerNextQuestion(QMessageBox::Yes);
        QTest::keyClick(&list(), Qt::Key_Delete);
        QCOMPARE(names(), (QStringList{u"Mine"_s, u"Mine (2)"_s}));
        QVERIFY(panel().selectedId().isEmpty());

        // A damaged file is reported.
        const QTemporaryDir files;
        QFile damaged(files.filePath(u"bad.loommacro"_s));
        QVERIFY(damaged.open(QIODevice::WriteOnly));
        damaged.write("{}");
        damaged.close();
        panel().importPaths({damaged.fileName()});
        QTRY_VERIFY(QApplication::activeModalWidget());
        qobject_cast<QMessageBox*>(QApplication::activeModalWidget())->button(QMessageBox::Ok)->click();
        QCOMPARE(names().size(), 2);
    }

    void asksBeforeDestructiveMacros()
    {
        import({u"Cut"_s,
                {},
                {{"transform.canvasResize", {{"width", std::int64_t{50}}, {"height", std::int64_t{40}}}, true}}});
        answerNextQuestion(QMessageBox::Cancel);
        action("macro.run")->trigger();
        QVERIFY(!m_window->operations().isRunning());
        QCOMPARE(document().size(), (Size{100, 100}));
        answerNextQuestion(QMessageBox::Yes);
        action("macro.run")->trigger();
        QTRY_COMPARE(document().size(), (Size{50, 40}));
    }

    void runsOnAllOpenDesigns()
    {
        import({u"All"_s, {}, {fill(kInk)}});
        DocumentSession& first = session();
        DocumentState locked = DocumentState::create({8, 8}, kWhite);
        locked.layers.front().locked = true;
        m_window->addDocument(std::move(locked), u"Locked"_s, QString());
        DocumentSession* third = m_window->addDocument(DocumentState::create({9, 9}, kWhite), u"Third"_s, QString());
        action("macro.runAll")->trigger();
        // The one that cannot be changed is reported after the others are done.
        QTRY_VERIFY(QApplication::activeModalWidget());
        auto* error = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
        QVERIFY(error);
        QVERIFY(error->informativeText().startsWith(u"Locked: Step 1"_s));
        QVERIFY(!error->informativeText().contains(u'\n'));
        error->button(QMessageBox::Ok)->click();
        QCOMPARE(first.document().activeLayer()->pixels.pixel(1, 1), kInk);
        QCOMPARE(third->document().activeLayer()->pixels.pixel(1, 1), kInk);
    }

    void macrosRunFromTheMenuAreRecorded()
    {
        import({u"Fill && more"_s, {}, {fill(kInk)}});
        action("macro.record")->trigger();
        auto* menu = m_window->findChild<QMenu*>(u"macroRunMenu"_s);
        Q_EMIT menu->aboutToShow();
        QCOMPARE(menu->actions().constFirst()->text(), u"Fill &&&& more"_s);
        QVERIFY(menu->actions().contains(action("macro.runAll")));
        menu->actions().constFirst()->trigger();
        QTRY_COMPARE(pixel(1, 1), kInk);
        const MacroRecorder::Recording recording = panel().recorder().recording();
        QCOMPARE(recording.steps, std::vector<MacroStep>{fill(kInk)});
        QVERIFY(recording.gaps.empty());
        withNextDialog([](QDialog& dialog) { press(dialog, QDialogButtonBox::Discard); });
        action("macro.record")->trigger();
    }

    /// Only here are all operations registered.
    void templatesWorkWithRealOperations()
    {
        DocumentState state = DocumentState::create({120, 90}, kWhite);
        std::vector<Rgba8> row(40);
        for (int y = 20; y < 60; ++y) {
            for (int x = 0; x < 40; ++x)
                row[static_cast<std::size_t>(x)]
                    = {static_cast<std::uint8_t>(x * 6), static_cast<std::uint8_t>(y * 4), 120, 255};
            state.layers.front().pixels.writeRect({30, y, 40, 1}, row.data(), 40);
        }
        for (const MacroTemplate& entry : macroTemplates()) {
            for (const MacroStep& step : entry.macro.steps) {
                const std::optional<QString> problem = stepProblem(registry(), step);
                QVERIFY2(!problem, qPrintable(problem.value_or(QString())));
            }
            const Result<DocumentState> result = runMacro(registry(), entry.macro, state);
            QVERIFY2(result.ok(), result.ok() ? "" : result.error().message.c_str());
            if (entry.id == u"template.production"_s)
                QCOMPARE(result.value().size, (Size{1000, 750}));
        }
    }

    void processesFilesWithoutADesign()
    {
        import({u"Ink"_s, {}, {fill(kInk)}});
        action("file.close")->trigger();
        QTRY_VERIFY(!m_window->currentSession());

        const QTemporaryDir files;
        QVERIFY(QDir(files.path()).mkpath(u"in/sub"_s));
        QImage image(5, 5, QImage::Format_RGB888);
        image.fill(Qt::white);
        QVERIFY(image.save(files.filePath(u"in/a.png"_s)));
        QVERIFY(image.save(files.filePath(u"in/sub/c.png"_s)));
        QFile damaged(files.filePath(u"in/b.png"_s));
        QVERIFY(damaged.open(QIODevice::WriteOnly));
        damaged.write("no image");
        damaged.close();

        QVERIFY(action("macro.batch")->isEnabled());
        action("macro.batch")->trigger();
        auto* dialog = m_window->findChild<MacroBatchDialog*>();
        QVERIFY(dialog && dialog->isVisible());
        QCOMPARE(dialog->findChild<QComboBox*>(u"batchMacro"_s)->currentText(), u"Ink"_s);
        auto* start = dialog->findChild<QPushButton*>(u"batchStart"_s);
        QVERIFY(!start->isEnabled());
        dialog->addInputs({files.filePath(u"in"_s)});
        dialog->findChild<QCheckBox*>(u"batchSubfolders"_s)->setChecked(true);
        dialog->findChild<QLineEdit*>(u"batchOutput"_s)->setText(files.filePath(u"out"_s));
        auto* fileName = dialog->findChild<QLineEdit*>(u"batchFileName"_s);
        fileName->setText(u"{nothing}"_s);
        QVERIFY(!start->isEnabled());
        fileName->setText(u"{index}-{name}-{macro}"_s);
        QCOMPARE(dialog->findChild<QLabel*>(u"batchExample"_s)->text(), u"Example: 001-Design-Ink"_s);
        QVERIFY(start->isEnabled());
        start->click();
        QTRY_VERIFY(!dialog->isRunning());
        auto* table = dialog->findChild<QTableWidget*>(u"batchResults"_s);
        QCOMPARE(table->rowCount(), 3);
        QStringList status;
        for (int row = 0; row < 3; ++row)
            status << table->item(row, 1)->text();
        QCOMPARE(status, (QStringList{u"Done"_s, u"Failed"_s, u"Done"_s}));
        QVERIFY(!table->item(1, 3)->text().isEmpty());
        QCOMPARE(QImage(files.filePath(u"out/1-a-Ink.png"_s)).pixelColor(2, 2), QColor(kInk.r, kInk.g, kInk.b));
        QVERIFY(QFile::exists(files.filePath(u"out/sub/3-c-Ink.png"_s)));

        const QString log = files.filePath(u"log.csv"_s);
        withNextDialog([&](QDialog& chooser) {
            auto* files2 = qobject_cast<QFileDialog*>(&chooser);
            QVERIFY(files2);
            files2->selectFile(log);
            QMetaObject::invokeMethod(files2, "accept");
        });
        dialog->findChild<QPushButton*>(u"batchLog"_s)->click();
        QTRY_VERIFY(QFile::exists(log));

        // Replacing files is confirmed first.
        auto* collisions = dialog->findChild<QComboBox*>(u"batchCollisions"_s);
        collisions->setCurrentIndex(collisions->findData(static_cast<int>(CollisionPolicy::Overwrite)));
        answerNextQuestion(QMessageBox::Cancel);
        start->click();
        QVERIFY(!dialog->isRunning());
        answerNextQuestion(QMessageBox::Yes);
        start->click();
        QTRY_VERIFY(!dialog->isRunning());
        QCOMPARE(QDir(files.filePath(u"out"_s)).entryList(QDir::Files), QStringList{u"1-a-Ink.png"_s});
    }
};

QTEST_MAIN(MacrosTest)
#include "MacrosTest.moc"
