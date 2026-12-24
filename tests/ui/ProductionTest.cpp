#include "ui/UiTest.h"

#include "database/Database.h"
#include "production/ProductionData.h"
#include "ui/features/ProductionPanel.h"
#include "ui/features/ProductionProfiles.h"
#include "ui/features/ProductionWidgets.h"

#include <QComboBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QDockWidget>
#include <QFile>
#include <QFileDialog>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QMenu>
#include <QPlainTextEdit>
#include <QTabWidget>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QToolButton>
#include <QTreeWidget>

#include <functional>
#include <utility>

using namespace loom;
using namespace loom::production;
using namespace loom::ui;
using namespace Qt::StringLiterals;

using loom::test::kInk;

class ProductionTest final : public loom::test::UiTest {
    Q_OBJECT

    ProductionPanel& panel() { return *m_window->findChild<ProductionPanel*>(); }
    template <typename T>
    T& child(const char* name)
    {
        auto* found = panel().findChild<T*>(QLatin1StringView(name));
        Q_ASSERT(found);
        return *found;
    }
    ProductionData stored() { return productionData(document().state()).value(); }
    void openPage(int index) { child<QTabWidget>("production.pages").setCurrentIndex(index); }
    void enter(const char* field, const QString& text)
    {
        auto& edit = child<NumberEdit>(field);
        edit.setFocus();
        edit.selectAll();
        QTest::keyClicks(&edit, text.isEmpty() ? u" "_s : text);
        QTest::keyClick(&edit, Qt::Key_Return);
    }
    static void pick(QComboBox& box, const QString& text)
    {
        const int index = box.findText(text);
        QVERIFY2(index >= 0, qPrintable(text));
        box.setCurrentIndex(index);
        Q_EMIT box.activated(index); // as a click in the list does
    }
    QComboBox& yarnOf(int color) { return *qobject_cast<QComboBox*>(child<QTableWidget>("production.colors").cellWidget(color, 2)); }
    /// The value of a line in the results, such as "Totals/Cost".
    QString value(const QString& path)
    {
        QTreeWidgetItem* item = child<QTreeWidget>("production.results").invisibleRootItem();
        for (const QString& name : path.split(u'/')) {
            QTreeWidgetItem* next = nullptr;
            for (int i = 0; i < item->childCount(); ++i) {
                if (item->child(i)->text(0) == name)
                    next = item->child(i);
            }
            if (!next)
                return u"(missing)"_s;
            item = next;
        }
        return item->text(1);
    }
    /// 1 m x 0.25 m, 60 % white and 40 % ink.
    void useCarpetDesign()
    {
        DocumentState state = document().snapshot();
        for (int y = 0; y < 40; ++y)
            state.layers[0].pixels.fillSpan(y, 0, 100, kInk);
        state.properties = {2.54, 10.16, LengthUnit::Millimeter};
        QVERIFY(document().apply(std::move(state), "Design"));
    }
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

private Q_SLOTS:
    void initTestCase() { prepareApplication(); }
    void init()
    {
        QLocale::setDefault(QLocale::c());
        QDir(profileDirectory()).removeRecursively();
        openWindow();
        useCarpetDesign();
        action("production.show")->trigger();
        QTRY_VERIFY(panel().isVisible() && panel().isUpToDate());
    }
    void cleanup() { closeWindow(); }

    void notesStayWithTheirDesign()
    {
        openPage(1);
        auto* notes = panel().findChild<QPlainTextEdit*>(u"production.notes"_s);
        DocumentSession* first = &session();
        m_window->activateWindow();
        notes->setFocus();
        QTRY_COMPARE(QApplication::focusWidget(), notes);
        QTest::keyClicks(notes, u"notes of A"_s);

        // Another design with notes of its own opens while the cursor is there.
        DocumentState other = DocumentState::create({20, 20}, kWhite);
        ProductionData data;
        data.notes = "notes of B";
        setProductionData(other, data);
        DocumentSession* second = m_window->addDocument(other, u"B"_s, QString());
        QCOMPARE(productionData(first->document().state()).value().notes, std::string("notes of A"));
        QTRY_COMPARE(notes->toPlainText(), u"notes of B"_s);
        notes->setFocus();
        notes->clearFocus();
        QCOMPARE(productionData(second->document().state()).value().notes, std::string("notes of B"));
        QVERIFY(!second->document().isModified());
    }

    void nothingIsInventedForANewDesign()
    {
        openPage(2);
        QCOMPARE(value(u"Design/Area"_s), u"0.2500 m²"_s);
        QCOMPARE(value(u"Colours/#C80A14"_s), u"40.00 %"_s);
        QCOMPARE(value(u"Construction/Yarn per tuft"_s), u"Not available"_s);
        QCOMPARE(value(u"Totals/Cost"_s), u"Not available"_s);
        for (const NumberEdit* edit : panel().findChildren<NumberEdit*>())
            QVERIFY(edit->text().isEmpty());
        QVERIFY(child<QLabel>("production.warnings").text().contains(u"Colours without a yarn: 2."_s));
        QVERIFY(document().state().extensions.empty());
    }

    void inputsLeadToResults()
    {
        // A yarn of Nm 2 at 10 per kg for the ink, and the ground shows through white.
        child<QToolButton>("production.addYarn").click();
        auto& yarns = child<QTableWidget>("production.yarns");
        QCOMPARE(yarns.rowCount(), 1);
        yarns.item(0, 0)->setText(u"Yün ş"_s);
        yarns.item(0, 1)->setText(u"2"_s);
        yarns.item(0, 3)->setText(u"10"_s);
        pick(*qobject_cast<QComboBox*>(yarns.cellWidget(0, 2)), u"Nm"_s);
        QTRY_VERIFY(panel().isUpToDate());
        QCOMPARE(stored().yarns, (std::vector<Yarn>{{1, "Yün ş", 2.0, DensityUnit::Nm, 10.0}}));
        QCOMPARE(child<QTableWidget>("production.colors").rowCount(), 2);
        pick(yarnOf(0), u"No yarn (ground shows)"_s);
        pick(yarnOf(1), u"Yün ş"_s);
        QCOMPARE(stored().yarnFor(kInk), YarnId{1});
        QCOMPARE(stored().yarnFor(kWhite), kNoYarn);

        openPage(1);
        pick(child<QComboBox>("production.construction"), u"Pile carpet"_s);
        enter("production.tuftDensity", u"25"_s);
        pick(child<QComboBox>("production.tuftUnit"), u"per cm²"_s);
        enter("production.pileHeight", u"10"_s);
        enter("production.backLength", u"3"_s);
        enter("production.pieces", u"5"_s);
        QTRY_VERIFY(panel().isUpToDate());
        // 0.25 m² x 40 % x 250000 tufts x 23 mm = 575 m of 500 tex.
        QCOMPARE(value(u"Colours/#C80A14/Length per piece"_s), u"575.0 m"_s);
        QCOMPARE(value(u"Totals/All yarn per piece"_s), u"287.5 g"_s);
        QCOMPARE(value(u"Totals/Mass to order"_s), u"Not available"_s);
        enter("production.waste", u"5"_s);
        QTRY_COMPARE(value(u"Totals/Mass to order"_s), u"1.509 kg"_s);
        QCOMPARE(value(u"Totals/Cost"_s), u"15.094"_s);

        // The formula of the selected line.
        openPage(2);
        auto& results = child<QTreeWidget>("production.results");
        const QList<QTreeWidgetItem*> found = results.findItems(u"Yarn per tuft"_s, Qt::MatchExactly | Qt::MatchRecursive);
        QCOMPARE(found.size(), 1);
        results.setCurrentItem(found.first());
        QCOMPARE(child<QLabel>("production.formula").text(), u"Calculated estimate: 2 × 10 mm + 3 mm = 23 mm"_s);

        // Every input is one undo step, and the fields follow.
        action("edit.undo")->trigger();
        QTRY_COMPARE(value(u"Totals/Cost"_s), u"Not available"_s);
        QVERIFY(child<NumberEdit>("production.waste").text().isEmpty());
        QVERIFY(!stored().waste);
        QCOMPARE(stored().pieces, 5.0);
        action("edit.redo")->trigger();
        QTRY_COMPARE(child<NumberEdit>("production.waste").text(), u"5"_s);
    }

    void wrongNumbersAreNotTaken()
    {
        openPage(1);
        enter("production.waste", u"abc"_s);
        QVERIFY(child<NumberEdit>("production.waste").isInvalid());
        QVERIFY(!stored().waste);
        enter("production.waste", u"-3"_s);
        QVERIFY(child<NumberEdit>("production.waste").isInvalid());
        enter("production.pieces", u"2.5"_s);
        QVERIFY(child<NumberEdit>("production.pieces").isInvalid());
        enter("production.waste", u"0"_s);
        QVERIFY(!child<NumberEdit>("production.waste").isInvalid());
        QCOMPARE(stored().waste, 0.0);
        enter("production.waste", {});
        QVERIFY(!stored().waste);

        child<QToolButton>("production.addYarn").click();
        auto& yarns = child<QTableWidget>("production.yarns");
        yarns.item(0, 1)->setText(u"-1"_s);
        QTRY_COMPARE(yarns.item(0, 1)->text(), QString());
        QVERIFY(!stored().yarns[0].density);
    }

    void numbersFollowTheLanguage()
    {
        QLocale::setDefault(QLocale(QLocale::Turkish));
        enter("production.pileHeight", u"12,5"_s);
        QCOMPARE(stored().pileHeight, 12.5);
        QCOMPARE(child<NumberEdit>("production.pileHeight").text(), u"12,5"_s);
        QTRY_COMPARE(value(u"Design/Area"_s), u"0,2500 m²"_s);
    }

    void onlyFieldsThatCountAreShown()
    {
        openPage(1);
        QVERIFY(child<NumberEdit>("production.pileHeight").isVisible());
        pick(child<QComboBox>("production.construction"), u"Flat woven"_s);
        pick(child<QComboBox>("production.lengthMethod"), u"Entered per area"_s);
        QTRY_VERIFY(!child<NumberEdit>("production.pileHeight").isVisible());
        QVERIFY(!child<NumberEdit>("production.tuftDensity").isVisible());
        QVERIFY(child<NumberEdit>("production.lengthPerArea").isVisible());
        enter("production.lengthPerArea", u"1000"_s);
        QTRY_COMPARE(value(u"Colours/#C80A14/Length per piece"_s), u"100.0 m"_s);
    }

    void resultsFollowDrawingAndDensity()
    {
        openPage(2);
        DocumentState state = document().snapshot();
        state.layers[0].pixels.fillSpan(99, 0, 100, kInk);
        QVERIFY(document().apply(std::move(state), "Line"));
        QTRY_COMPARE(value(u"Colours/#C80A14"_s), u"41.00 %"_s);
        QVERIFY(document().setProperties({2.54, 5.08, LengthUnit::Millimeter}, "Density"));
        QTRY_COMPARE(value(u"Design/Area"_s), u"0.5000 m²"_s);
    }

    void severalColoursGetTheirYarnTogether()
    {
        child<QToolButton>("production.addYarn").click();
        QTRY_VERIFY(panel().isUpToDate());
        auto& colors = child<QTableWidget>("production.colors");
        colors.selectAll();
        pick(yarnOf(0), u"Yarn 1"_s);
        QCOMPARE(stored().assignments.size(), std::size_t{2});
        QTRY_COMPARE(yarnOf(1).currentText(), u"Yarn 1"_s);
        // Removing the yarn frees its colours.
        child<QTableWidget>("production.yarns").selectRow(0);
        child<QToolButton>("production.removeYarn").click();
        QTRY_COMPARE(child<QTableWidget>("production.yarns").rowCount(), 0);
        QVERIFY(stored().assignments.empty());
        QTRY_COMPARE(yarnOf(1).currentText(), u"Not assigned"_s);
    }

    void savingTakesInWhatIsBeingTyped()
    {
        const QTemporaryDir folder;
        session().setFilePath(folder.filePath(u"rug.loompixel"_s));
        openPage(1);
        auto& notes = child<QPlainTextEdit>("production.notes");
        notes.setFocus();
        QTRY_VERIFY(notes.hasFocus());
        notes.insertPlainText(u"Yıkama 30 °C"_s);
        action("file.save")->trigger();
        QCOMPARE(QString::fromStdString(stored().notes), u"Yıkama 30 °C"_s);
        QTRY_VERIFY(!session().isSaving() && !document().isModified());
        const Result<project::Loaded> loaded = project::load(session().filePath());
        QVERIFY(loaded.ok());
        QCOMPARE(productionData(loaded.value().state).value().notes, stored().notes);
    }

    void profilesCarryParametersToOtherDesigns()
    {
        openPage(1);
        enter("production.pileHeight", u"9"_s);
        enter("production.pieces", u"7"_s);
        QTRY_VERIFY(child<QToolButton>("production.profiles").isEnabled());
        whenDialogOpens<QInputDialog>([](QInputDialog& dialog) {
            dialog.setTextValue(u"Shaggy"_s);
            dialog.accept();
        });
        child<QAction>("production.saveProfile").trigger();
        QTRY_COMPARE(panel().profiles().size(), 1);
        QVERIFY(!panel().profiles()[0].data.pieces);

        m_window->addDocument(DocumentState::create({10, 10}, kWhite), u"Second"_s, QString());
        QTRY_VERIFY(panel().isUpToDate());
        QVERIFY(child<NumberEdit>("production.pileHeight").text().isEmpty());
        enter("production.pieces", u"2"_s);
        child<QAction>("production.loadProfile").trigger();
        QCOMPARE(stored().pileHeight, 9.0);
        QCOMPARE(stored().pieces, 2.0);
        QTRY_COMPARE(child<NumberEdit>("production.pileHeight").text(), u"9"_s);

        // A file that does not belong there does no harm.
        QFile broken(QDir(profileDirectory()).filePath(u"broken.json"_s));
        QVERIFY(broken.open(QIODevice::WriteOnly));
        broken.write("[]");
        broken.close();
        whenDialogOpens<QMessageBox>([](QMessageBox& box) { box.button(QMessageBox::Yes)->click(); });
        child<QAction>("production.deleteProfile").trigger();
        QTRY_COMPARE(panel().profiles().size(), 0);
        QCOMPARE(QDir(profileDirectory()).entryList(QDir::Files), QStringList{u"broken.json"_s});
    }

    void csvIsWritten()
    {
        const QTemporaryDir folder;
        const QString path = folder.filePath(u"üretim.csv"_s);
        openPage(1);
        enter("production.pileHeight", u"10"_s);
        whenDialogOpens<QFileDialog>([path](QFileDialog& dialog) {
            dialog.findChild<QLineEdit*>(u"fileNameEdit"_s)->setText(path);
            static_cast<QDialog&>(dialog).findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Save)->click();
        });
        action("production.exportCsv")->trigger();
        QTRY_VERIFY(QFile::exists(path));
        QFile file(path);
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QByteArray csv = file.readAll();
        QVERIFY(csv.startsWith("\xEF\xBB\xBFsection,item,quantity,value,unit,kind,formula\r\n"));
        QVERIFY(csv.contains("colour,#C80A14,share,40,%,Measured from the design"));
        QVERIFY(csv.contains("enter the yarn length in the back"));
    }

    void dataOfANewerVersionIsLeftAlone()
    {
        DocumentState state = document().snapshot();
        state.extensions["production"] = "{\"version\":7,\"future\":true}";
        QVERIFY(document().apply(std::move(state), "x"));
        QTRY_VERIFY(child<QLabel>("production.problem").isVisible());
        QVERIFY(!child<QTabWidget>("production.pages").isEnabled());
        QCOMPARE(document().state().extensions.at("production").str(), std::string("{\"version\":7,\"future\":true}"));
    }

    void worksWithoutADesign()
    {
        answerNextQuestion(QMessageBox::Discard);
        action("file.close")->trigger();
        QTRY_VERIFY(!m_window->currentSession());
        QVERIFY(!child<QTabWidget>("production.pages").isEnabled());
        QVERIFY(!action("production.exportCsv")->isEnabled());
    }
};

QTEST_MAIN(ProductionTest)
#include "ProductionTest.moc"
