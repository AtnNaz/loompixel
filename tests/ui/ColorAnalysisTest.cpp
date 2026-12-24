#include "ui/UiTest.h"

#include "color_operations/ColorCounting.h"
#include "ui/OperationDialog.h"
#include "ui/ParamForm.h"
#include "ui/features/ColorReductionDialog.h"
#include "ui/features/ColorReductionView.h"
#include "ui/features/ColorStatisticsPanel.h"
#include "ui/features/PaletteComparisonDialog.h"

#include <QCheckBox>
#include <QClipboard>
#include <QColorDialog>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDockWidget>
#include <QFile>
#include <QGuiApplication>
#include <QLabel>
#include <QSpinBox>
#include <QTableView>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QTest>
#include <QToolButton>
#include <QWheelEvent>

using namespace loom;
using namespace loom::ui;
using namespace Qt::StringLiterals;

using loom::test::kInk;

namespace {

constexpr Rgba8 kBlue{10, 20, 200, 255};
constexpr Rgba8 kNearInk{204, 12, 22, 255};

/// White with 1000 pixels of ink, 300 of a similar red and 200 blue ones.
DocumentState fourColors()
{
    DocumentState state = DocumentState::create({100, 100}, kWhite);
    TileGrid& pixels = state.layers[0].pixels;
    for (int y = 0; y < 10; ++y)
        pixels.fillSpan(y, 0, 100, kInk);
    for (int y = 10; y < 13; ++y)
        pixels.fillSpan(y, 0, 100, kNearInk);
    for (int y = 50; y < 52; ++y)
        pixels.fillSpan(y, 0, 100, kBlue);
    return state;
}

template <typename T>
T* child(QWidget& parent, const char* name)
{
    return parent.findChild<T*>(QLatin1StringView(name));
}

} // namespace

class ColorAnalysisTest final : public loom::test::UiTest {
    Q_OBJECT

    ColorStatisticsPanel& panel() { return *m_window->findChild<ColorStatisticsPanel*>(); }
    QTableView& table() { return *child<QTableView>(panel(), "colorStatistics.table"); }
    void showPanel()
    {
        auto* dock = m_window->findChild<QDockWidget*>(u"panel.colorStatistics"_s);
        dock->show();
        dock->raise();
        QTRY_VERIFY(panel().isUpToDate());
    }
    QString cell(int row, int column) { return table().model()->index(row, column).data().toString(); }
    int rowOf(Rgba8 color)
    {
        for (int row = 0; row < table().model()->rowCount(); ++row) {
            if (cell(row, ColorTableModel::ColorColumn) == QString::fromStdString(toHex(color)))
                return row;
        }
        return -1;
    }
    static void replaceState(Document& document, DocumentState state)
    {
        QVERIFY(document.apply(std::move(state), "Test"));
    }
    static QPushButton* okButton(QDialog& dialog)
    {
        return dialog.findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok);
    }

private Q_SLOTS:
    void initTestCase() { prepareApplication(); }
    void init()
    {
        QLocale::setDefault(QLocale::c());
        openWindow();
    }
    void cleanup() { closeWindow(); }

    void panelFollowsTheDesign()
    {
        showPanel();
        QCOMPARE(table().model()->rowCount(), 1);
        replaceState(document(), fourColors());
        QTRY_VERIFY(panel().isUpToDate());
        QCOMPARE(table().model()->rowCount(), 4);
        QCOMPARE(cell(0, ColorTableModel::ColorColumn), u"#FFFFFF"_s);
        QCOMPARE(cell(0, ColorTableModel::PixelsColumn), QLocale().toString(8500));
        QCOMPARE(cell(1, ColorTableModel::ShareColumn), u"10.00 %"_s);
        QCOMPARE(panel().statistics()->counts.colors[3], (ColorCount{kBlue, 200}));

        drag({0, 80}, {99, 80});
        QTRY_VERIFY(panel().isUpToDate());
        QCOMPARE(panel().statistics()->counts.colors[1], (ColorCount{kInk, 1100}));
        action("edit.undo")->trigger();
        QTRY_VERIFY(panel().isUpToDate());
        QCOMPARE(panel().statistics()->counts.colors[1], (ColorCount{kInk, 1000}));
    }

    void areaComesFromTheDensity()
    {
        replaceState(document(), fourColors());
        DesignProperties properties;
        properties.pixelsPerInchX = 25.4; // 10 pixels per centimetre
        properties.pixelsPerInchY = 50.8;
        properties.unit = LengthUnit::Centimeter;
        QVERIFY(document().setProperties(properties, "x"));
        showPanel();
        QCOMPARE(cell(1, ColorTableModel::AreaColumn), u"5.00 cm²"_s);
        properties.unit = LengthUnit::Millimeter;
        QVERIFY(document().setProperties(properties, "x"));
        QTRY_COMPARE(cell(1, ColorTableModel::AreaColumn), QLocale().toString(500.0, 'f', 2) + u" mm²"_s);
    }

    void sourcesAreCountedSeparatelyAndCached()
    {
        DocumentState state = fourColors();
        Layer upper;
        upper.id = 2;
        upper.pixels = TileGrid(state.size);
        upper.pixels.fillSpan(99, 0, 100, kBlack);
        state.layers.push_back(upper);
        state.activeLayer = 2;
        auto mask = std::make_shared<MaskGrid>(state.size);
        mask->fillSpan(50, 0, 40, 255);
        state.selection = mask;
        replaceState(document(), std::move(state));
        showPanel();
        const ColorStatistics* whole = panel().statistics();
        QCOMPARE(whole->counts.colors.size(), std::size_t{5});

        auto* source = child<QComboBox>(panel(), "colorStatistics.source");
        source->setCurrentIndex(1);
        QTRY_VERIFY(panel().isUpToDate());
        QCOMPARE(panel().statistics()->counts.colors, (std::vector<ColorCount>{{kBlack, 100}}));
        QCOMPARE(panel().statistics()->counts.transparent, std::uint64_t{9900});
        source->setCurrentIndex(2);
        QTRY_VERIFY(panel().isUpToDate());
        QCOMPARE(panel().statistics()->counts.colors, (std::vector<ColorCount>{{kBlue, 40}}));
        source->setCurrentIndex(0);
        QCOMPARE(panel().statistics(), whole); // at once, from the cache
    }

    void sortingByColumns()
    {
        replaceState(document(), fourColors());
        showPanel();
        table().sortByColumn(ColorTableModel::PixelsColumn, Qt::AscendingOrder);
        QCOMPARE(rowOf(kBlue), 0);
        table().sortByColumn(ColorTableModel::LabColumn, Qt::DescendingOrder);
        QCOMPARE(rowOf(kWhite), 0);
        table().sortByColumn(ColorTableModel::ColorColumn, Qt::AscendingOrder);
        QCOMPARE(rowOf(kBlue), 0);
        QCOMPARE(rowOf(kInk), 1);
    }

    void clickPicksAndReplaceUsesTheColor()
    {
        replaceState(document(), fourColors());
        showPanel();
        const QModelIndex blue = table().model()->index(rowOf(kBlue), 0);
        table().scrollTo(blue);
        QTest::mouseClick(table().viewport(), Qt::LeftButton, {}, table().visualRect(blue).center());
        QCOMPARE(m_window->editor().color(), kBlue);

        child<QAction>(panel(), "colorStatistics.copy")->trigger();
        QCOMPARE(QGuiApplication::clipboard()->text(), u"#0A14C8"_s);

        withNextDialog([](QDialog& dialog) {
            auto* form = dialog.findChild<ParamForm*>();
            QCOMPARE(form->values().color("from"), kBlue);
            QCOMPARE(form->values().text("layers"), std::string("all"));
            ParamSet values = form->values();
            values.setColor("to", kBlack);
            form->setValues(values);
            dialog.accept();
        });
        child<QAction>(panel(), "colorStatistics.replace")->trigger();
        QTRY_COMPARE(pixel(5, 50), kBlack);
        QCOMPARE(pixel(5, 5), kInk);
        action("edit.undo")->trigger();
        QCOMPARE(pixel(5, 50), kBlue);
    }

    void severalRowsAreReplacedTogether()
    {
        replaceState(document(), fourColors());
        showPanel();
        table().sortByColumn(ColorTableModel::PixelsColumn, Qt::DescendingOrder);
        table().selectAll();
        withNextDialog([](QDialog& dialog) {
            QCOMPARE(dialog.findChild<ParamForm*>()->values().colors("from").size(), std::size_t{4});
            dialog.reject();
        });
        child<QAction>(panel(), "colorStatistics.replace")->trigger();
        QCOMPARE(pixel(5, 5), kInk);
    }

    void selectingNeedsTheSelectionModule()
    {
        replaceState(document(), fourColors());
        showPanel();
        auto* select = child<QAction>(panel(), "colorStatistics.select");
        const bool available = m_window->operations().registry().find("select.byColor") != nullptr;
        QCOMPARE(select->isVisible(), available);
        if (!available)
            return;
        table().selectRow(rowOf(kBlue));
        select->trigger();
        QTRY_VERIFY(document().state().selection);
        QCOMPARE(selectionBounds(document().state()), (Rect{0, 50, 100, 2}));
    }

    void csvHasAllColors()
    {
        replaceState(document(), fourColors());
        showPanel();
        const QTemporaryDir directory;
        const QString path = directory.filePath(u"colours.csv"_s);
        panel().exportCsv(path);
        QTRY_VERIFY(QFile::exists(path));
        QFile file(path);
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QList<QByteArray> lines = file.readAll().split('\n');
        QCOMPARE(lines.size(), 6); // header, four colours, end of the last line
        QCOMPARE(lines[0], QByteArray("colour,red,green,blue,alpha,L,a,b,pixels,percent,area_cm2\r"));
        QVERIFY(lines[1].startsWith("#FFFFFF,255,255,255,255,100.000,0.000,0.000,8500,85.000000,"));
        QVERIFY(lines[4].startsWith("#0A14C8,10,20,200,255,"));
    }

    void menuReplacesTheDrawingColor()
    {
        replaceState(document(), fourColors());
        withNextDialog([](QDialog& dialog) {
            auto* form = dialog.findChild<ParamForm*>();
            QCOMPARE(form->values().color("from"), kInk);
            ParamSet values = form->values();
            values.setColor("to", kBlue);
            form->setValues(values);
            dialog.accept();
        });
        action("colors.replace")->trigger();
        QTRY_COMPARE(pixel(5, 5), kBlue);
        QCOMPARE(pixel(5, 11), kNearInk);
    }

    void reductionDialogEditsThePaletteAndApplies()
    {
        replaceState(document(), fourColors());
        withNextDialog([](QDialog& box) {
            auto* dialog = qobject_cast<ColorReductionDialog*>(&box);
            QVERIFY(dialog);
            QVERIFY(!okButton(*dialog)->isEnabled());
            QTRY_VERIFY(okButton(*dialog)->isEnabled());
            QCOMPARE(dialog->entries().size(), std::size_t{4}); // no more than there are

            child<QSpinBox>(*dialog, "count")->setValue(3);
            QVERIFY(!okButton(*dialog)->isEnabled());
            QCOMPARE(child<QComboBox>(*dialog, "preset")->currentText(), u"Custom"_s);
            QTRY_VERIFY(okButton(*dialog)->isEnabled());
            QCOMPARE(dialog->entries().size(), std::size_t{3});
            QCOMPARE(dialog->entries()[0].output, kWhite);
            QCOMPARE(dialog->entries()[1].output, kInk); // the similar red has joined it
            QCOMPARE(dialog->entries()[1].pixels, std::uint64_t{1300});
            QCOMPARE(dialog->entries()[2].output, kBlue);
            QCOMPARE(dialog->after().state()->layers[0].pixels.pixel(5, 11), kInk);
            QCOMPARE(dialog->before().state()->layers[0].pixels.pixel(5, 11), kNearInk);

            // Change the red to black by hand.
            auto* palette = child<QTableWidget>(*dialog, "palette");
            palette->selectRow(1);
            withNextDialog([](QDialog& chooser) {
                auto* colors = qobject_cast<QColorDialog*>(&chooser);
                QVERIFY(colors);
                colors->setCurrentColor(Qt::black);
                colors->accept();
            });
            child<QPushButton>(*dialog, "change")->click();
            QCOMPARE(dialog->entries()[1].output, kBlack);
            QTRY_VERIFY(okButton(*dialog)->isEnabled());
            QCOMPARE(dialog->after().state()->layers[0].pixels.pixel(5, 5), kBlack);

            // Lock it: it survives a new calculation, with the change.
            palette->item(1, 2)->setCheckState(Qt::Checked);
            child<QSpinBox>(*dialog, "count")->setValue(2);
            QTRY_VERIFY(okButton(*dialog)->isEnabled());
            QCOMPARE(dialog->entries().size(), std::size_t{2});
            QCOMPARE(dialog->entries()[0].match, kInk);
            QCOMPARE(dialog->entries()[0].output, kBlack);
            dialog->accept();
        });
        action("colors.reduce")->trigger();
        QTRY_COMPARE(pixel(5, 5), kBlack);
        QCOMPARE(pixel(5, 11), kBlack);
        QCOMPARE(pixel(5, 90), kWhite);
        QCOMPARE(document().state().palette.entries.size(), std::size_t{2});
        action("edit.undo")->trigger();
        QCOMPARE(pixel(5, 5), kInk);
        QCOMPARE(document().state().palette.entries.size(), Palette::defaultPalette().entries.size());
    }

    void reductionDialogMergesColors()
    {
        replaceState(document(), fourColors());
        ParamSet parameters;
        withNextDialog([&parameters](QDialog& box) {
            auto* dialog = qobject_cast<ColorReductionDialog*>(&box);
            QVERIFY(dialog);
            QTRY_VERIFY(okButton(*dialog)->isEnabled());
            auto* palette = child<QTableWidget>(*dialog, "palette");
            QVERIFY(!child<QPushButton>(*dialog, "merge")->isEnabled());
            palette->selectAll();
            QVERIFY(!child<QPushButton>(*dialog, "change")->isEnabled());
            child<QPushButton>(*dialog, "merge")->click();
            QTRY_VERIFY(okButton(*dialog)->isEnabled());
            QCOMPARE(countColors(*dialog->after().state(), CountedPixels::Design).value().colors,
                     (std::vector<ColorCount>{{kWhite, 10000}}));
            parameters = dialog->parameters();
            child<QCheckBox>(*dialog, "updatePalette")->setChecked(false);
            QCOMPARE(parameters.colors("palette").size(), std::size_t{4});
            QCOMPARE(parameters.colors("output"), std::vector<Rgba8>(4, kWhite));
            dialog->reject();
        });
        action("colors.reduce")->trigger();
        QCOMPARE(pixel(5, 5), kInk);
        // What the dialog showed is what the operation does, for macros, too.
        runOperation("colors.reduce", parameters);
        QCOMPARE(pixel(5, 5), kWhite);
    }

    void reductionViewsMoveTogether()
    {
        replaceState(document(), fourColors());
        withNextDialog([](QDialog& box) {
            auto* dialog = qobject_cast<ColorReductionDialog*>(&box);
            QVERIFY(dialog);
            QTRY_VERIFY(okButton(*dialog)->isEnabled());
            auto* before = child<ColorReductionView>(*dialog, "before");
            auto* after = child<ColorReductionView>(*dialog, "after");
            const double fitted = before->view().zoom();
            QVERIFY(fitted > 1.0);
            QCOMPARE(after->view().zoom(), fitted);
            const QPointF middle = before->rect().center();
            QWheelEvent wheel(middle, before->mapToGlobal(middle), {}, QPoint(0, 240), Qt::NoButton, {}, Qt::NoScrollPhase,
                              false);
            QApplication::sendEvent(before, &wheel);
            QVERIFY(before->view().zoom() > fitted);
            QCOMPARE(after->view().zoom(), before->view().zoom());
            QCOMPARE(after->view().origin(), before->view().origin());

            const Point origin = after->view().origin();
            QTest::mousePress(after, Qt::LeftButton, {}, QPoint(60, 60));
            QTest::mouseMove(after, QPoint(80, 50));
            QTest::mouseRelease(after, Qt::LeftButton, {}, QPoint(80, 50));
            QVERIFY(after->view().origin().x > origin.x);
            QCOMPARE(before->view().origin(), after->view().origin());
            // The view shows the design's pixels, not blurred ones.
            const PointF spot = after->view().toDevice({50.5, 5.5});
            const QImage shown = after->grab().toImage();
            if (shown.rect().contains(qRound(spot.x), qRound(spot.y)))
                QCOMPARE(shown.pixelColor(qRound(spot.x), qRound(spot.y)), QColor(200, 10, 20));
            dialog->reject();
        });
        action("colors.reduce")->trigger();
    }

    void reductionDialogExplainsWhatIsWrong()
    {
        DocumentState state = fourColors();
        state.layers[0].locked = true;
        replaceState(document(), std::move(state));
        withNextDialog([](QDialog& dialog) {
            QTRY_VERIFY(!child<QLabel>(dialog, "problem")->text().isEmpty());
            QVERIFY(!okButton(dialog)->isEnabled());
            dialog.reject();
        });
        action("colors.reduce")->trigger();
    }

    void palettesAreCompared()
    {
        DocumentState state = fourColors();
        state.palette = {"Mine", {{kNearInk, "Red"}, {kWhite, "White"}}};
        replaceState(document(), std::move(state));
        withNextDialog([](QDialog& box) {
            auto* dialog = qobject_cast<PaletteComparisonDialog*>(&box);
            QVERIFY(dialog);
            auto* first = child<QComboBox>(*dialog, "first");
            auto* second = child<QComboBox>(*dialog, "second");
            QTRY_COMPARE(first->count(), 3); // the colours in use arrive later
            second->setCurrentIndex(2);
            auto* pairs = child<QTableWidget>(*dialog, "pairs");
            QCOMPARE(pairs->rowCount(), 2);
            QCOMPARE(pairs->item(0, 2)->data(Qt::EditRole).toDouble(), 0.0);
            QCOMPARE(pairs->item(0, 3)->text(), u"identical"_s);
            child<QToolButton>(*dialog, "swap")->click();
            QCOMPARE(first->currentIndex(), 2);
            QCOMPARE(pairs->rowCount(), 4);
            QVERIFY(pairs->item(0, 0)->text().startsWith(u"#0A14C8")); // the largest difference
            QVERIFY(pairs->item(0, 2)->data(Qt::EditRole).toDouble() > 10.0);
            dialog->reject();
        });
        action("colors.comparePalettes")->trigger();
    }

    void paletteCommandsWorkFromTheMenu()
    {
        replaceState(document(), fourColors());
        withNextDialog([](QDialog& dialog) { dialog.accept(); });
        action("colors.paletteFromDesign")->trigger();
        QTRY_COMPARE(document().state().palette.entries.size(), std::size_t{4});
        withNextDialog([](QDialog& dialog) {
            dialog.findChild<QComboBox*>(u"by"_s)->setCurrentIndex(1); // lightness
            dialog.accept();
        });
        action("colors.sortPalette")->trigger();
        QTRY_COMPARE(document().state().palette.entries[0].color, kBlue);
        QCOMPARE(document().state().palette.entries[3].color, kWhite);
    }

    void closingTheDocumentEmptiesThePanel()
    {
        showPanel();
        replaceState(document(), fourColors());
        answerNextQuestion(QMessageBox::Discard);
        action("file.close")->trigger();
        QTRY_VERIFY(!m_window->currentSession());
        QCOMPARE(table().model()->rowCount(), 0);
        QVERIFY(!panel().statistics());
        QVERIFY(!action("colors.reduce")->isEnabled());
    }
};

QTEST_MAIN(ColorAnalysisTest)
#include "ColorAnalysisTest.moc"
