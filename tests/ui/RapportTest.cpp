// The Rapport menu and panel, seam tools, fills and the pattern library.

#include "ui/UiTest.h"

#include "database/Database.h"
#include "pattern_fill/PatternOperations.h"
#include "pattern_fill/PatternTile.h"
#include "ui/ParamForm.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QDockWidget>
#include <QFile>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QSpinBox>
#include <QStatusBar>
#include <QTreeWidget>

#include <algorithm>
#include <cmath>
#include <memory>

using namespace loom;
using namespace loom::ui;
using namespace Qt::StringLiterals;

using loom::test::kInk;

class RapportTest final : public loom::test::UiTest {
    Q_OBJECT

private:
    const RapportSettings& rapport() { return document().state().rapport; }
    template <typename T>
    T* find(const char* name)
    {
        return m_window->findChild<T*>(QLatin1StringView(name));
    }
    static QDir patternFolder() { return QDir(libraryDirectory() + u"/patterns"_s); }

    void select(const Rect& rect)
    {
        auto mask = std::make_shared<MaskGrid>(document().size());
        for (int y = rect.top(); y < rect.bottom(); ++y)
            mask->fillSpan(y, rect.left(), rect.right(), 255);
        DocumentState next = document().snapshot();
        next.selection = mask;
        QVERIFY(document().apply(next, "Select"));
    }
    void openDesign(const std::function<Rgba8(int, int)>& color, Size size)
    {
        DocumentState state = DocumentState::create(size, kWhite);
        for (int y = 0; y < size.height; ++y) {
            for (int x = 0; x < size.width; ++x)
                state.layers[0].pixels.setPixel(x, y, color(x, y));
        }
        m_window->addDocument(state, u"Design"_s, QString());
        viewport().setZoom(4.0);
    }
    QMessageBox* openBox() const
    {
        for (QMessageBox* box : m_window->findChildren<QMessageBox*>()) {
            if (box->isVisible())
                return box;
        }
        return nullptr;
    }
    /// Types a name into the input dialog that is about to open.
    static void enterName(const QString& name)
    {
        withNextDialog([name](QDialog& dialog) {
            dialog.findChild<QLineEdit*>()->setText(name);
            dialog.accept();
        });
    }

private Q_SLOTS:
    void initTestCase() { prepareApplication(); }
    void init()
    {
        patternFolder().removeRecursively();
        openWindow();
    }
    void cleanup() { closeWindow(); }

    void panelIsVisibleAndFollowsTheDesign()
    {
        QVERIFY(find<QDockWidget>("panel.rapport")->toggleViewAction()->isChecked());
        auto* preview = find<QCheckBox>("rapportPreview");
        auto* mode = find<QComboBox>("rapportArrangement");
        auto* shift = find<QSpinBox>("rapportShift");
        QVERIFY(!shift->isEnabled());

        preview->click();
        QVERIFY(rapport().preview);
        QVERIFY(action("rapport.preview")->isChecked());
        QVERIFY2(!document().canUndo(), "a viewing option");
        find<QSpinBox>("rapportRepeatsX")->setValue(5);
        QCOMPARE(rapport().repeatsX, 5);
        QCOMPARE(viewport().view().world(), (Rect{-200, -100, 500, 300}));

        mode->setCurrentIndex(mode->findText(u"Column offset"_s));
        Q_EMIT mode->activated(mode->currentIndex());
        QCOMPARE(rapport().shiftMode, RapportShift::Columns);
        QVERIFY(shift->isEnabled());
        shift->setValue(30);
        find<QCheckBox>("rapportMirrorY")->click();
        QCOMPARE(rapport().shift, 30);
        QVERIFY(rapport().mirrorY);

        action("edit.undo")->trigger();
        QVERIFY(!find<QCheckBox>("rapportMirrorY")->isChecked());
        action("edit.undo")->trigger();
        QCOMPARE(shift->value(), 0);
        action("edit.undo")->trigger();
        QCOMPARE(mode->currentText(), u"Straight"_s);
        QVERIFY(action("rapport.straight")->isChecked());
        QVERIFY(!shift->isEnabled());
        QVERIFY2(preview->isChecked(), "undo leaves the view alone");
        action("edit.redo")->trigger();
        QCOMPARE(mode->currentText(), u"Column offset"_s);
    }

    void menuControlsTheRepeat()
    {
        QCOMPARE(action("rapport.preview")->shortcut(), QKeySequence(Qt::CTRL | Qt::Key_R));
        action("rapport.preview")->trigger();
        QVERIFY(rapport().preview);
        QVERIFY(find<QCheckBox>("rapportPreview")->isChecked());
        action("rapport.halfDrop")->trigger();
        QCOMPARE(rapport().shiftMode, RapportShift::HalfDrop);
        QVERIFY(action("rapport.halfDrop")->isChecked());
        QVERIFY(!action("rapport.straight")->isChecked());
        action("rapport.halfDrop")->trigger(); // stays chosen
        QVERIFY(action("rapport.halfDrop")->isChecked());
        action("rapport.mirrorColumns")->trigger();
        QVERIFY(rapport().mirrorX);
        action("rapport.mirrorColumns")->trigger();
        QVERIFY(!rapport().mirrorX);

        // Each document has its own arrangement.
        m_window->addDocument(DocumentState::create({10, 10}, kWhite), u"Second"_s, QString());
        QVERIFY(action("rapport.straight")->isChecked());
        QVERIFY(!action("rapport.preview")->isChecked());
        action("file.close")->trigger();
        QVERIFY(action("rapport.halfDrop")->isChecked());
    }

    void drawingContinuesOnTheOppositeSide()
    {
        action("rapport.drawAcross")->trigger();
        QVERIFY(find<QCheckBox>("rapportDrawAcross")->isChecked());
        drag({90, 20}, {105, 20});
        QCOMPARE(pixel(95, 20), kInk);
        QCOMPARE(pixel(4, 20), kInk);
        QCOMPARE(pixel(10, 20), kWhite);
    }

    void seamsMoveToTheCentreAndBack()
    {
        click({0, 0});
        action("rapport.seamsToCentre")->trigger();
        QTRY_COMPARE(pixel(50, 50), kInk);
        QCOMPARE(pixel(0, 0), kWhite);
        action("rapport.seamsToEdges")->trigger();
        QTRY_COMPARE(pixel(0, 0), kInk);
        action("edit.undo")->trigger();
        action("edit.undo")->trigger();
        QCOMPARE(pixel(0, 0), kInk);
        QCOMPARE(pixel(50, 50), kWhite);
    }

    void seamCheckListsPlacesAndShowsThem()
    {
        openDesign([](int x, int y) { return x >= 200 && y >= 100 && y < 132 ? kInk : kWhite; }, {300, 400});
        action("rapport.checkSeams")->trigger();
        QTRY_VERIFY(find<QDialog>("seamDialog"));
        auto* dialog = find<QDialog>("seamDialog");
        QVERIFY(dialog->isVisible());
        QVERIFY(!dialog->isModal());
        auto* list = dialog->findChild<QTreeWidget*>();
        QCOMPARE(list->topLevelItemCount(), 1);
        QVERIFY2(!rapport().preview, "nothing is shown before a click");

        list->setCurrentItem(list->topLevelItem(0));
        QVERIFY(rapport().preview);
        const ViewTransform& view = viewport().view();
        const PointF middle = view.toCanvas({view.viewport().width / 2.0, view.viewport().height / 2.0});
        QVERIFY2(std::abs(middle.x - 300.0) <= 1.0, qPrintable(QString::number(middle.x)));
        QVERIFY2(middle.y > 100.0 && middle.y < 132.0, qPrintable(QString::number(middle.y)));
        auto* note = dialog->findChild<QLabel*>(u"seamNote"_s);
        QVERIFY2(note->text().isEmpty(), "the view is not the design");

        document().setProperties({50, 50, LengthUnit::Inch}, "x");
        QVERIFY(!note->text().isEmpty());
        QVERIFY(document().undo());
        QVERIFY(note->text().isEmpty());

        DocumentState repaired = document().snapshot();
        repaired.layers[0].pixels.fill(kWhite);
        QVERIFY(document().apply(repaired, "Repair"));
        for (QPushButton* button : dialog->findChildren<QPushButton*>()) {
            if (button->text() == u"Check Again"_s)
                button->click();
        }
        QTRY_COMPARE(list->topLevelItemCount(), 0);
        QVERIFY(note->text().isEmpty());
        m_window->addDocument(DocumentState::create({10, 10}, kWhite), u"Other"_s, QString());
        QVERIFY2(!find<QDialog>("seamDialog"), "the list belonged to the other design");
    }

    void matchingEdgesAsksAndCanBeUndone()
    {
        openDesign([](int x, int) { return x < 50 ? kInk : kWhite; }, {100, 100});
        withNextDialog([](QDialog& dialog) {
            dialog.findChild<QSpinBox*>(u"width"_s)->setValue(10);
            dialog.accept();
        });
        action("rapport.matchEdges")->trigger();
        QTRY_VERIFY(document().canUndo());
        for (int y = 0; y < 100; ++y)
            QCOMPARE(pixel(0, y), pixel(99, y));
        for (int y = 0; y < 100; ++y) {
            for (int x = 0; x < 100; ++x)
                QVERIFY(pixel(x, y) == kInk || pixel(x, y) == kWhite);
        }
        QVERIFY(document().undo());
        QCOMPARE(pixel(99, 5), kWhite);
        QVERIFY(!document().hasPreview());
    }

    void tilingMakesALargerDesign()
    {
        click({3, 4});
        action("rapport.halfDrop")->trigger();
        withNextDialog([](QDialog& dialog) { dialog.accept(); });
        action("rapport.tile")->trigger();
        QTRY_COMPARE(document().size(), (Size{200, 200}));
        QCOMPARE(pixel(3, 104), kInk);
        QCOMPARE(pixel(103, 54), kInk);
        QVERIFY2(action("rapport.straight")->isChecked(), "two half-drop columns repeat straight");
        action("edit.undo")->trigger();
        QCOMPARE(document().size(), (Size{100, 100}));
        QVERIFY(action("rapport.halfDrop")->isChecked());
    }

    void smallestRepeatIsOfferedForCropping()
    {
        action("rapport.findRepeat")->trigger();
        QTRY_VERIFY(openBox()); // one white pixel
        openBox()->button(QMessageBox::Cancel)->click();
        QTRY_VERIFY(!openBox());
        QCOMPARE(document().size(), (Size{100, 100}));

        openDesign([](int x, int y) { return x % 20 == 3 && y % 25 == 4 ? kInk : kWhite; }, {100, 100});
        action("rapport.findRepeat")->trigger();
        QTRY_VERIFY(openBox());
        QVERIFY(openBox()->text().contains(u"20 × 25"_s));
        openBox()->defaultButton()->click();
        QTRY_COMPARE(document().size(), (Size{20, 25}));
        QCOMPARE(pixel(3, 4), kInk);
        QVERIFY(document().undo());
        QCOMPARE(document().size(), (Size{100, 100}));

        DocumentState marked = document().snapshot();
        marked.layers[0].pixels.setPixel(70, 70, kBlack);
        QVERIFY(document().apply(marked, "Mark"));
        action("rapport.findRepeat")->trigger();
        QTRY_VERIFY(m_window->statusBar()->currentMessage().contains(u"no smaller repeat"_s));
    }

    void structureFillPreviewsAndFillsTheSelection()
    {
        select({10, 10, 40, 30});
        const QImage before = viewport().grab().toImage();
        withNextDialog([this](QDialog& dialog) {
            auto* structure = dialog.findChild<QComboBox*>(u"structure"_s);
            structure->setCurrentIndex(structure->findText(u"Checks"_s));
            dialog.findChild<QSpinBox*>(u"size"_s)->setValue(4);
            // Of two neighbouring fields, so that the preview of the default
            // structure, which may come first, does not count.
            const auto shown = [this](int x, int y) { return document().displayState().layers[0].pixels.pixel(x, y); };
            QTRY_VERIFY(shown(14, 12) == kBlack && shown(12, 12) == kWhite && shown(12, 14) == kBlack);
            QVERIFY(document().hasPreview());
            QCOMPARE(pixel(14, 12), kWhite);
            dialog.accept();
        });
        action("fill.structure")->trigger();
        QTRY_VERIFY(!m_window->operations().isRunning());
        for (int y = 0; y < 100; ++y) {
            for (int x = 0; x < 100; ++x) {
                const bool dark = Rect{10, 10, 40, 30}.contains(Point{x, y}) && (x % 4 / 2 + y % 4 / 2) % 2 != 0;
                QCOMPARE(pixel(x, y), dark ? kBlack : kWhite);
            }
        }
        QVERIFY(viewport().grab().toImage() != before);
        QVERIFY(document().undo());
        QCOMPARE(pixel(14, 12), kWhite);
    }

    void weaveFillReportsABadDraft()
    {
        withNextDialog([](QDialog& dialog) {
            auto* weave = dialog.findChild<QComboBox*>(u"weave"_s);
            weave->setCurrentIndex(weave->findText(u"Own draft"_s));
            auto* draft = dialog.findChild<QLineEdit*>(u"draft"_s);
            draft->selectAll();
            QTest::keyClicks(draft, u"110/01"_s);
            const auto problemShown = [&dialog] {
                const QList<QLabel*> labels = dialog.findChildren<QLabel*>();
                return std::any_of(labels.begin(), labels.end(),
                                   [](const QLabel* label) { return label->text().contains(u"same number of ends"_s); });
            };
            QTRY_VERIFY(problemShown());
            QTest::keyClicks(draft, u"1"_s);
            QTRY_VERIFY(!problemShown());
            dialog.accept();
        });
        action("fill.weave")->trigger();
        QTRY_COMPARE(pixel(0, 0), kBlack);
        QCOMPARE(pixel(1, 0), kBlack);
        QCOMPARE(pixel(2, 0), kWhite);
        QCOMPARE(pixel(0, 1), kWhite);
        QCOMPARE(pixel(1, 1), kBlack);
    }

    void aPatternIsDefinedSavedReloadedAndUsed()
    {
        action("fill.pattern")->trigger(); // nothing defined yet: no dialog
        QVERIFY(m_window->statusBar()->currentMessage().contains(u"Define a pattern"_s));

        click({10, 10});
        select({10, 10, 3, 2});
        action("fill.definePattern")->trigger();
        const PixelImagePtr pattern = m_window->editor().pattern();
        QVERIFY(pattern);
        QCOMPARE(pattern->size, (Size{3, 2}));
        QCOMPARE(pattern->at(0, 0), kInk);
        QVERIFY(find<QDockWidget>("panel.pattern")->isVisible());
        QVERIFY(find<QLabel>("patternCaption")->text().contains(u"3 × 2"_s));

        auto* list = find<QListWidget>("patternList");
        enterName(u"Little dot"_s);
        find<QPushButton>("patternSave")->click();
        QTRY_COMPARE(list->count(), 1);
        QVERIFY(find<QLabel>("patternCaption")->text().startsWith(u"Little dot"_s));
        QCOMPARE(patternFolder().entryList({u"*.json"_s}).size(), 1);

        // The same name again asks before it replaces the first one.
        enterName(u"little DOT"_s);
        QTimer watcher;
        connect(&watcher, &QTimer::timeout, this, [] {
            if (auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget()))
                box->button(QMessageBox::Yes)->click();
        });
        watcher.start(5);
        find<QPushButton>("patternSave")->click();
        watcher.stop();
        QTRY_COMPARE(list->item(0)->text(), u"little DOT"_s);
        QCOMPARE(list->count(), 1);

        QVERIFY(document().undo()); // the selection
        withNextDialog([](QDialog& dialog) {
            QVERIFY2(!dialog.findChild<QWidget*>(u"pattern"_s), "its data is not for reading");
            dialog.findChild<QSpinBox*>(u"scale"_s)->setValue(2);
            dialog.accept();
        });
        action("fill.pattern")->trigger();
        QTRY_COMPARE(pixel(7, 5), kInk);
        for (int y = 0; y < 100; ++y) {
            for (int x = 0; x < 100; ++x)
                QCOMPARE(pixel(x, y), x % 6 < 2 && y % 4 < 2 ? kInk : kWhite);
        }

        // A damaged file must not hide the good one.
        QFile broken(patternFolder().filePath(u"broken.json"_s));
        QVERIFY(broken.open(QIODevice::WriteOnly));
        broken.write(R"({"format": "loompixel-pattern", "version": 1, "name": "Bad", "pattern": "LP1;9x9;;AAAA"})");
        broken.close();
        closeWindow();
        openWindow();
        QVERIFY(!m_window->editor().pattern());
        list = find<QListWidget>("patternList");
        QTRY_COMPARE(list->count(), 1);
        find<QDockWidget>("panel.pattern")->show();
        find<QDockWidget>("panel.pattern")->raise();
        QTest::mouseClick(list->viewport(), Qt::LeftButton, {}, list->visualItemRect(list->item(0)).center());
        QVERIFY(m_window->editor().pattern());
        QCOMPARE(*m_window->editor().pattern(), *pattern);

        answerNextQuestion(QMessageBox::Yes);
        find<QPushButton>("patternDelete")->click();
        QTRY_COMPARE(list->count(), 0);
        QCOMPARE(patternFolder().entryList({u"*.json"_s}), QStringList{u"broken.json"_s});
        QVERIFY2(m_window->editor().pattern(), "the current pattern stays usable");
    }

    void tooLargePatternsAreRefused()
    {
        m_window->addDocument(DocumentState::create({3000, 40}, kWhite), u"Wide"_s, QString());
        action("fill.definePattern")->trigger();
        QTRY_VERIFY(openBox());
        openBox()->close();
        QVERIFY(!m_window->editor().pattern());
    }
};

QTEST_MAIN(RapportTest)
#include "RapportTest.moc"
