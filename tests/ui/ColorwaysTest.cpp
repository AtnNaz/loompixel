#include "ui/UiTest.h"

#include "colorways/Colorway.h"
#include "colorways/PaletteFile.h"
#include "colorways/PaletteLibrary.h"
#include "ui/features/ColorwayCompare.h"
#include "ui/features/ColorwayDialogs.h"
#include "ui/features/ColorwayPanel.h"
#include "ui/features/PaletteLibraryEditor.h"
#include "ui/features/PaletteLibraryPanel.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QDoubleSpinBox>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QSpinBox>
#include <QStatusBar>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QToolButton>
#include <QTreeWidget>
#include <QWheelEvent>

using namespace loom;
using namespace loom::ui;
using namespace Qt::StringLiterals;

using loom::test::kInk;

namespace {

constexpr Rgba8 kTeal{0, 120, 130, 255};

} // namespace

class ColorwaysTest final : public loom::test::UiTest {
    Q_OBJECT

    ColorwayPanel& panel() { return *m_window->findChild<ColorwayPanel*>(); }
    PaletteLibraryPanel& library() { return *m_window->findChild<PaletteLibraryPanel*>(); }
    const std::vector<Colorway>& colorways() { return document().state().colorways; }
    QListWidget* list() { return panel().findChild<QListWidget*>(u"colorwayList"_s); }
    QTreeWidget* colors() { return panel().findChild<QTreeWidget*>(u"colorwayColors"_s); }
    QListWidget* paletteList() { return library().findChild<QListWidget*>(u"paletteList"_s); }
    QWidget* previewBar() { return viewport().findChild<QWidget*>(u"colorwayPreviewBar"_s); }

    template <typename Button>
    static void press(QWidget& parent, const QString& text)
    {
        const auto buttons = parent.findChildren<Button*>();
        for (Button* button : buttons) {
            if (button->text() == text) {
                QVERIFY2(button->isEnabled(), qPrintable(text));
                button->click();
                return;
            }
        }
        QFAIL(qPrintable(u"no button "_s + text));
    }
    QColor shownColor(int x, int y)
    {
        const QImage image = viewport().grab().toImage();
        return image.pixelColor(QPointF(at(x, y)).toPoint() * image.devicePixelRatio());
    }
    /// A white design with an ink line in row 60 and a colourway that turns the
    /// ink into teal.
    void makeColorway()
    {
        drag({10, 60}, {90, 60});
        action("colorways.fromDesign")->trigger();
        QTRY_COMPARE(colorways().size(), 1U);
        QCOMPARE(colorways()[0].mappings, (std::vector<ColorMapping>{{kWhite, kWhite}, {kInk, kInk}}));
        colors()->setCurrentItem(colors()->topLevelItem(1));
        m_window->editor().setColor(kTeal);
        press<QToolButton>(panel(), u"Use Drawing Colour"_s);
        QCOMPARE(colorways()[0].mappings[1], (ColorMapping{kInk, kTeal}));
        m_window->editor().setColor(kInk);
    }
    void showPreview()
    {
        action("colorways.preview")->trigger();
        QTRY_VERIFY(document().hasPreview());
        QVERIFY(action("colorways.preview")->isChecked());
        QCOMPARE(shownColor(50, 60), QColor(0, 120, 130));
    }

private Q_SLOTS:
    void initTestCase() { prepareApplication(); }
    void init()
    {
        QDir(libraryDirectory()).removeRecursively();
        openWindow();
    }
    void cleanup() { closeWindow(); }

    void editingAColorwayNeverChangesTheDesign()
    {
        makeColorway();
        QCOMPARE(pixel(50, 60), kInk);
        press<QToolButton>(panel(), u"Duplicate"_s);
        QCOMPARE(colorways().size(), 2U);
        QCOMPARE(colorways()[1].name, "Colourway 2");
        QCOMPARE(colorways()[1].mappings, colorways()[0].mappings);
        QCOMPARE(list()->currentRow(), 1);

        list()->currentItem()->setText(u"Sea"_s);
        QTRY_COMPARE(colorways()[1].name, "Sea");
        list()->currentItem()->setText(u"  "_s); // not a name
        QTRY_COMPARE(list()->currentItem()->text(), u"Sea"_s);

        withNextDialog([](QDialog& dialog) {
            static_cast<QInputDialog&>(dialog).setTextValue(u"for the hall"_s);
            dialog.accept();
        });
        press<QToolButton>(panel(), u"Notes…"_s);
        QCOMPARE(colorways()[1].notes, "for the hall");

        colors()->setCurrentItem(colors()->topLevelItem(1));
        press<QToolButton>(panel(), u"Reset"_s);
        QCOMPARE(colorways()[1].mappings[1].to, kInk);
        press<QToolButton>(panel(), u"Remove Colour"_s);
        QCOMPARE(colorways()[1].mappings.size(), 1U);
        press<QToolButton>(panel(), u"Add Colour"_s);
        QCOMPARE(colorways()[1].mappings.back(), (ColorMapping{kInk, kInk}));
        press<QToolButton>(panel(), u"Add Colour"_s); // listed already
        QCOMPARE(colorways()[1].mappings.size(), 2U);

        press<QToolButton>(panel(), u"Delete"_s);
        QCOMPARE(colorways().size(), 1U);
        QVERIFY(document().undo());
        QCOMPARE(colorways()[1].name, "Sea");
        QCOMPARE(pixel(50, 60), kInk);
    }

    void paletteColorwayListsThePalette()
    {
        action("colorways.fromPalette")->trigger();
        QCOMPARE(colorways().size(), 1U);
        QCOMPARE(colorways()[0].mappings.size(), document().state().palette.entries.size());
        QCOMPARE(colors()->topLevelItemCount(), 16);
        QVERIFY(document().undo());
        QCOMPARE(list()->count(), 0);
    }

    void previewShowsColorsAndLeavesTheDesignAlone()
    {
        makeColorway();
        const auto state = document().stateId();
        showPreview();
        QVERIFY(previewBar() && previewBar()->isVisible());
        QCOMPARE(document().stateId(), state);
        QCOMPARE(pixel(50, 60), kInk);

        // It lasts while looking around and while editing the colourway.
        viewport().setZoom(3.0);
        QVERIFY(document().hasPreview());
        colors()->setCurrentItem(colors()->topLevelItem(1));
        m_window->editor().setColor({250, 200, 0, 255});
        press<QToolButton>(panel(), u"Use Drawing Colour"_s);
        QTRY_COMPARE(shownColor(50, 60), QColor(250, 200, 0));
        QVERIFY(document().undo());
        QTRY_COMPARE(shownColor(50, 60), QColor(0, 120, 130));

        // Another document is not affected.
        m_window->addDocument(DocumentState::create({10, 10}, kWhite), u"Second"_s, QString());
        QVERIFY(!action("colorways.preview")->isChecked());
        QVERIFY(!document().hasPreview());
        m_window->findChild<QTabWidget*>()->setCurrentIndex(0);
        QVERIFY(action("colorways.preview")->isChecked());
        QVERIFY(document().hasPreview());

        press<QPushButton>(*previewBar(), u"End Preview"_s);
        QVERIFY(!document().hasPreview());
        QVERIFY(!action("colorways.preview")->isChecked());
        QCOMPARE(shownColor(50, 60), QColor(kInk.r, kInk.g, kInk.b));
        QTRY_VERIFY(!previewBar());
    }

    void previewFollowsTheListAndEndsWithTheLastColorway()
    {
        makeColorway();
        press<QToolButton>(panel(), u"Duplicate"_s);
        colors()->setCurrentItem(colors()->topLevelItem(1));
        press<QToolButton>(panel(), u"Reset"_s);
        list()->setCurrentRow(0);
        showPreview();
        list()->setCurrentRow(1);
        QTRY_COMPARE(shownColor(50, 60), QColor(kInk.r, kInk.g, kInk.b));
        QVERIFY(document().hasPreview());
        press<QToolButton>(panel(), u"Delete"_s);
        QTRY_COMPARE(shownColor(50, 60), QColor(0, 120, 130));
        press<QToolButton>(panel(), u"Delete"_s);
        QTRY_VERIFY(!action("colorways.preview")->isChecked());
        QVERIFY(!document().hasPreview());
    }

    void drawingEndsThePreview()
    {
        makeColorway();
        showPreview();
        drag({10, 80}, {90, 80});
        QVERIFY(!document().hasPreview());
        QVERIFY(!action("colorways.preview")->isChecked());
        QCOMPARE(pixel(50, 80), kInk);
        QTRY_VERIFY(!previewBar());
        QTest::qWait(30); // nothing brings it back
        QVERIFY(!document().hasPreview());
    }

    void anotherPreviewTakesOver()
    {
        makeColorway();
        showPreview();
        DocumentState other = document().snapshot();
        other.layers[0].pixels.fill(kBlack);
        document().setPreview(other); // as an operation's dialog does
        QVERIFY(!action("colorways.preview")->isChecked());
        QVERIFY(document().hasPreview());
        QCOMPARE(shownColor(50, 60), QColor(Qt::black));
        QTest::qWait(30);
        QCOMPARE(shownColor(50, 60), QColor(Qt::black));
        document().clearPreview();
    }

    void previewRespectsTheSelectionLikeApplying()
    {
        makeColorway();
        DocumentState state = document().snapshot();
        MaskGrid mask(state.size);
        for (int y = 0; y < 100; ++y)
            mask.fillSpan(y, 0, 40, 255);
        state.selection = std::make_shared<const MaskGrid>(mask);
        QVERIFY(document().apply(state, "Select"));
        action("colorways.preview")->trigger();
        QTRY_VERIFY(document().hasPreview());
        const auto shown = [this](int x) { return document().displayState().layers[0].pixels.pixel(x, 60); };
        QCOMPARE(shown(20), kTeal);
        QCOMPARE(shown(60), kInk);
        action("colorways.apply")->trigger();
        QTRY_COMPARE(pixel(20, 60), kTeal);
        QCOMPARE(pixel(60, 60), kInk);
        QVERIFY(!document().hasPreview());
    }

    void applyRecolorsTheDesignInOneStep()
    {
        makeColorway();
        action("colorways.apply")->trigger();
        QTRY_COMPARE(pixel(50, 60), kTeal);
        QCOMPARE(pixel(50, 61), kWhite);
        QCOMPARE(document().undoName(), "Apply Colourway");
        QVERIFY(document().undo());
        QCOMPARE(pixel(50, 60), kInk);
    }

    void applyAsksAboutLockedLayers()
    {
        makeColorway();
        DocumentState state = document().snapshot();
        state.layers[0].locked = true;
        QVERIFY(document().apply(state, "Lock"));
        answerNextQuestion(QMessageBox::Cancel);
        action("colorways.apply")->trigger();
        QVERIFY(!m_window->operations().isRunning());
        answerNextQuestion(QMessageBox::Yes);
        action("colorways.apply")->trigger();
        QTRY_COMPARE(pixel(50, 60), kTeal);
    }

    void generatingAddsSeveralInOneStep()
    {
        makeColorway();
        withNextDialog([](QDialog& dialog) {
            dialog.findChild<QSpinBox*>(u"count"_s)->setValue(3);
            QCOMPARE(static_cast<ColorwayGenerateDialog&>(dialog).results().size(), 3U);
            auto* method = dialog.findChild<QComboBox*>(u"method"_s);
            QCOMPARE(method->count(), 4); // the design's own palette is always offered
            for (int i = 0; i < method->count(); ++i) {
                method->setCurrentIndex(i);
                QVERIFY(!static_cast<ColorwayGenerateDialog&>(dialog).results().empty());
            }
            method->setCurrentIndex(0);
            dialog.accept();
        });
        action("colorways.generate")->trigger();
        QCOMPARE(colorways().size(), 4U);
        QCOMPARE(list()->currentRow(), 1);
        for (std::size_t i = 1; i < 4; ++i)
            QCOMPARE(colorways()[i].mappings[1].from, kInk);
        QVERIFY(document().undo());
        QCOMPARE(colorways().size(), 1U);
    }

    void compareWindowMovesAllPicturesTogether()
    {
        makeColorway();
        action("colorways.compare")->trigger();
        auto* window = m_window->findChild<ColorwayCompareWindow*>();
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        ColorwayCompareView& view = window->view();
        QCOMPARE(view.pictureCount(), 2);

        const auto colorAt = [&view](int picture, int x, int y) {
            const QImage image = view.grab().toImage();
            const PointF device = view.view().toDevice({x + 0.5, y + 0.5});
            const QPointF position = QPointF(view.pictureRect(picture).topLeft())
                + QPointF(device.x, device.y) / view.devicePixelRatioF();
            return image.pixelColor((position * image.devicePixelRatio()).toPoint());
        };
        QCOMPARE(colorAt(0, 50, 60), QColor(kInk.r, kInk.g, kInk.b));
        QCOMPARE(colorAt(1, 50, 60), QColor(0, 120, 130));
        QCOMPARE(colorAt(1, 50, 50), QColor(Qt::white));

        // Zoom with the pointer in the second picture, then move the view.
        const double before = view.view().zoom();
        const PointF device = view.view().toDevice({50.5, 60.5});
        const QPointF position = QPointF(view.pictureRect(1).topLeft()) + QPointF(device.x, device.y) / view.devicePixelRatioF();
        QWheelEvent wheel(position, view.mapToGlobal(position), {}, {0, 240}, Qt::NoButton, Qt::NoModifier,
                          Qt::NoScrollPhase, false);
        QApplication::sendEvent(&view, &wheel);
        QVERIFY(view.view().zoom() > before * 1.5);
        QCOMPARE(view.view().pixelAt(device), (Point{50, 60}));
        const Point origin = view.view().origin();
        QTest::mousePress(&view, Qt::LeftButton, {}, QPoint(200, 200));
        QTest::mouseMove(&view, QPoint(215, 190));
        QTest::mouseRelease(&view, Qt::LeftButton, {}, QPoint(215, 190));
        QCOMPARE(view.view().origin().x - origin.x, qRound(15 * view.devicePixelRatioF()));
        QCOMPARE(colorAt(0, 50, 60), QColor(kInk.r, kInk.g, kInk.b));
        QCOMPARE(colorAt(1, 50, 60), QColor(0, 120, 130));

        // Edits of the design and of the list appear.
        press<QToolButton>(panel(), u"Duplicate"_s);
        QTRY_COMPARE(view.pictureCount(), 3);
        window->findChild<QListWidget*>()->item(0)->setCheckState(Qt::Unchecked);
        QCOMPARE(view.pictureCount(), 2);
        const QPointer<ColorwayCompareWindow> guard = window;
        answerNextQuestion(QMessageBox::Discard);
        action("file.close")->trigger();
        QTRY_VERIFY(!guard);
    }

    void exportWritesPicturesInTheBackground()
    {
        makeColorway();
        const QTemporaryDir directory;
        withNextDialog([&](QDialog& dialog) {
            dialog.findChild<QLineEdit*>(u"directory"_s)->setText(directory.path());
            dialog.accept();
        });
        action("colorways.export")->trigger();
        const QDir folder(directory.path());
        QTRY_VERIFY(m_window->statusBar()->currentMessage().startsWith(u"Exported 3"_s));
        QStringList files = folder.entryList(QDir::Files);
        files.sort();
        QCOMPARE(files, (QStringList{u"Test - Colourway.png"_s, u"Test - Original.png"_s, u"Test - contact sheet.png"_s}));
        QCOMPARE(QImage(folder.filePath(u"Test - Colourway.png"_s)).pixelColor(50, 60), QColor(0, 120, 130));
        QCOMPARE(QImage(folder.filePath(u"Test - Original.png"_s)).pixelColor(50, 60), QColor(kInk.r, kInk.g, kInk.b));
        QCOMPARE(pixel(50, 60), kInk);

        // Files that exist are not replaced without asking.
        withNextDialog([&](QDialog& dialog) {
            dialog.findChild<QLineEdit*>(u"directory"_s)->setText(directory.path());
            answerNextQuestion(QMessageBox::No);
            dialog.accept();
            QVERIFY(dialog.isVisible());
            dialog.findChild<QLineEdit*>(u"directory"_s)->clear();
            QVERIFY(!dialog.findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok)->isEnabled());
            dialog.reject();
        });
        action("colorways.export")->trigger();
    }

    void designPaletteGoesToTheLibraryAndBack()
    {
        withNextDialog([](QDialog& dialog) {
            static_cast<QInputDialog&>(dialog).setTextValue(u"House colours"_s);
            dialog.accept();
        });
        action("palettes.save")->trigger();
        QCOMPARE(paletteList()->count(), 1);
        QCOMPARE(paletteList()->currentItem()->text(), u"House colours"_s);

        const Palette original = document().state().palette;
        QVERIFY(document().setPalette({"Two", {{kInk, "Ink"}, {kWhite, "Paper"}}}, "Test"));
        action("palettes.append")->trigger();
        QCOMPARE(document().state().palette.entries.size(), original.entries.size() + 1); // white was there
        QCOMPARE(document().state().palette.name, "Two");
        QVERIFY(document().undo());
        QCOMPARE(document().state().palette.entries.size(), 2U);
        action("palettes.load")->trigger();
        QCOMPARE(document().state().palette.entries, original.entries);
        QCOMPARE(document().state().palette.name, "House colours");
    }

    void colorBookIsEditedSearchedAndMatched()
    {
        QVERIFY(action("palettes.import")->isEnabled());
        const QTemporaryDir directory;
        const QString path = directory.filePath(u"yarn.csv"_s);
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("code,name,hex\nW1,Madder,#C80A15\nW2,Indigo,#1E2878\n");
        file.close();
        library().parentWidget()->raise();
        library().importFiles({path});
        QTRY_COMPARE(paletteList()->count(), 1);

        // The drawing colour is close to the first yarn.
        auto* closest = library().findChild<QListWidget*>(u"closestColors"_s);
        QCOMPARE(closest->count(), 2);
        QVERIFY2(closest->item(0)->text().startsWith(u"W1 Madder"_s), qPrintable(closest->item(0)->text()));
        library().findChild<QComboBox*>(u"closestScope"_s)->setCurrentIndex(1);
        QCOMPARE(closest->count(), 2);
        Q_EMIT closest->itemClicked(closest->item(0));
        QCOMPARE(m_window->editor().color(), (Rgba8{0xC8, 0x0A, 0x15, 255}));

        withNextDialog([](QDialog& dialog) {
            auto* table = dialog.findChild<QTableWidget*>(u"colors"_s);
            QCOMPARE(table->rowCount(), 2);
            QVERIFY(!table->isColumnHidden(2));
            table->setCurrentCell(1, 1);
            table->item(1, 4)->setText(u"dark"_s);
            dialog.findChild<QSpinBox*>(u"red"_s)->setValue(255);
            QCOMPARE(dialog.findChild<QLineEdit*>(u"hex"_s)->text(), u"#FF2878"_s);
            press<QPushButton>(dialog, u"Move Up"_s);
            QCOMPARE(table->item(0, 1)->text(), u"Indigo"_s);
            table->setCurrentCell(1, 1);
            dialog.findChild<QDoubleSpinBox*>(u"labA"_s)->setValue(0);
            dialog.findChild<QDoubleSpinBox*>(u"labB"_s)->setValue(0);
            dialog.findChild<QDoubleSpinBox*>(u"labL"_s)->setValue(100);
            QCOMPARE(dialog.findChild<QLineEdit*>(u"hex"_s)->text(), u"#FFFFFF"_s);
            dialog.findChild<QLineEdit*>(u"paletteName"_s)->setText(u"Wool"_s);
            dialog.accept();
        });
        press<QToolButton>(library(), u"Edit…"_s);
        QCOMPARE(paletteList()->currentItem()->text(), u"Wool"_s);
        auto stored = PaletteLibrary::open();
        QVERIFY(stored.ok());
        const auto book = stored.value().load(paletteList()->currentItem()->data(Qt::UserRole).toLongLong());
        QVERIFY(book.ok());
        QCOMPARE(book.value().colors.size(), 2U);
        QVERIFY(book.value().colors[0] == (LibraryColor{{255, 0x28, 0x78, 255}, "Indigo", "W2", {}, "dark"}));
        QVERIFY(book.value().colors[1] == (LibraryColor{kWhite, "Madder", "W1", {}, {}}));

        auto* search = library().findChild<QLineEdit*>(u"paletteSearch"_s);
        search->setText(u"nothing like it"_s);
        QTRY_COMPARE(paletteList()->count(), 0);
        search->setText(u"DARK"_s);
        QTRY_COMPARE(paletteList()->count(), 1);

        const QString exported = directory.filePath(u"out.gpl"_s);
        library().exportTo(exported);
        QTRY_VERIFY(QFile::exists(exported));
        QTRY_VERIFY(m_window->statusBar()->currentMessage().contains(u"left out"_s));
        const auto read = readPaletteFile(exported);
        QVERIFY(read.ok());
        QCOMPARE(read.value().name, "Wool");
    }

    void damagedPaletteFilesAreReported()
    {
        const QTemporaryDir directory;
        const QString path = directory.filePath(u"bad.ase"_s);
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("ASEF nonsense");
        file.close();
        library().importFiles({path});
        QTRY_VERIFY(m_window->findChild<QMessageBox*>());
        m_window->findChild<QMessageBox*>()->close();
        QCOMPARE(paletteList()->count(), 0);
    }

    void closingADocumentWithAPreviewIsSafe()
    {
        makeColorway();
        showPreview();
        answerNextQuestion(QMessageBox::Discard);
        action("file.close")->trigger();
        QVERIFY(!m_window->currentSession());
        QVERIFY(!action("colorways.preview")->isChecked());
        m_window->addDocument(DocumentState::create({100, 100}, kWhite), u"Next"_s, QString());
        makeColorway();
        showPreview();
        m_window.reset(); // must not crash
    }
};

QTEST_MAIN(ColorwaysTest)
#include "ColorwaysTest.moc"
