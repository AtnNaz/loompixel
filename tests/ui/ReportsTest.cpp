#include "ui/UiTest.h"

#include "database/Database.h"
#include "reports/ReportLibrary.h"
#include "ui/features/ReportDesigner.h"
#include "ui/features/ReportPrintDialog.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QLocale>
#include <QMenu>
#include <QPlainTextEdit>
#include <QPointer>
#include <QPrintPreviewWidget>
#include <QPrinter>
#include <QPushButton>
#include <QSpinBox>
#include <QTabWidget>
#include <QTemporaryDir>
#include <QToolButton>

#include <functional>
#include <utility>

using namespace loom;
using namespace loom::reports;
using namespace loom::ui;
using namespace Qt::StringLiterals;

class ReportsTest final : public loom::test::UiTest {
    Q_OBJECT

    QPointer<ReportDesigner> m_designer;

    template <typename T>
    T& child(const char* name)
    {
        auto* found = m_designer->findChild<T*>(QLatin1StringView(name));
        Q_ASSERT(found);
        return *found;
    }
    void openDesigner()
    {
        action("report.designer")->trigger();
        QTRY_VERIFY(m_window->findChild<ReportDesigner*>());
        m_designer = m_window->findChild<ReportDesigner*>();
        QTRY_VERIFY(m_designer->isUpToDate());
    }
    void closeDesigner()
    {
        m_designer->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Close)->click();
        QTRY_VERIFY(!m_designer);
    }
    void addBlock(BlockType type)
    {
        for (QAction* entry : child<QToolButton>("report.addBlock").menu()->actions()) {
            if (entry->data().toInt() == static_cast<int>(type))
                entry->trigger();
        }
    }
    QStringList blocks()
    {
        QStringList names;
        for (int i = 0; i < child<QListWidget>("report.blocks").count(); ++i)
            names << child<QListWidget>("report.blocks").item(i)->text();
        return names;
    }
    QString shownText()
    {
        QStringList lines;
        for (const ReportPage& page : m_designer->document()->pages) {
            for (const TextLine& line : page.lines)
                lines << line.text;
        }
        return lines.join(u'\n');
    }
    static QList<ReportTemplate> ownTemplates()
    {
        QList<ReportTemplate> own;
        for (const StoredTemplate& stored : loadTemplates(templateDirectory())) {
            if (!stored.builtIn())
                own << stored.report;
        }
        return own;
    }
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
    void chooseFile(const QString& path, QDialogButtonBox::StandardButton button = QDialogButtonBox::Save)
    {
        whenDialogOpens<QFileDialog>([path, button](QFileDialog& dialog) {
            dialog.findChild<QLineEdit*>(u"fileNameEdit"_s)->setText(path);
            static_cast<QDialog&>(dialog).findChild<QDialogButtonBox*>()->button(button)->click();
        });
    }
    static QByteArray content(const QString& path)
    {
        QFile file(path);
        return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
    }

private Q_SLOTS:
    void initTestCase() { prepareApplication(); }
    void init()
    {
        QLocale::setDefault(QLocale::c());
        QDir(templateDirectory()).removeRecursively();
        openWindow();
        document().setMetadata({"Uşak", "Ayşe", "", ""}, "x");
    }
    void cleanup() { closeWindow(); }

    void commandsAreInTheMenus()
    {
        QStringList file;
        for (QMenu* menu : m_window->findChildren<QMenu*>()) {
            if (menu->actions().contains(action("file.quit"))) {
                for (const QAction* entry : menu->actions())
                    file << entry->objectName();
            }
        }
        QCOMPARE(file.last(), u"file.quit"_s);
        QVERIFY(file.contains(u"file.print"_s) && file.contains(u"file.exportPdf"_s));
        QCOMPARE(action("file.print")->shortcuts(), QKeySequence::keyBindings(QKeySequence::Print));
        answerNextQuestion(QMessageBox::Discard);
        action("file.close")->trigger();
        for (const char* id : {"file.print", "file.exportPdf", "report.designer", "report.exportExcel"})
            QTRY_VERIFY(!action(id)->isEnabled());
    }

    void builtInTemplatesAreReadOnly()
    {
        openDesigner();
        QVERIFY(child<QWidget>("report.builtIn").isVisible());
        QVERIFY(!child<QTabWidget>("report.tabs").isEnabled());
        QVERIFY(!child<QAction>("report.delete").isEnabled());
        QVERIFY(shownText().contains(u"Uşak"_s));
        QVERIFY(!child<QLabel>("report.page").pixmap().isNull());
        // Leaf through the pages.
        QVERIFY(m_designer->document()->pages.size() > 1);
        QCOMPARE(m_designer->pageIndex(), 0);
        child<QToolButton>("report.forward").click();
        QTRY_VERIFY(m_designer->isUpToDate());
        QCOMPARE(m_designer->pageIndex(), 1);
        QVERIFY(child<QLabel>("report.pageLabel").text().startsWith(u"Page 2 of"_s));
        child<QToolButton>("report.back").click();
        QTRY_VERIFY(m_designer->isUpToDate());
        QVERIFY(!child<QToolButton>("report.back").isEnabled());
        closeDesigner();
        QVERIFY(ownTemplates().isEmpty());
    }

    void aTemplateIsMadeAndKept()
    {
        openDesigner();
        child<QAction>("report.new").trigger();
        QVERIFY(child<QTabWidget>("report.tabs").isEnabled());
        QCOMPARE(blocks(), QStringList{u"Title"_s});
        addBlock(BlockType::FreeText);
        QCOMPARE(child<QListWidget>("report.blocks").currentRow(), 1);
        child<QPlainTextEdit>("report.text").insertPlainText(u"Teslim: {date}, İzmir"_s);
        addBlock(BlockType::Palette);
        child<QSpinBox>("columns").setValue(6);
        child<QToolButton>("report.up").click();
        QCOMPARE(blocks(), (QStringList{u"Title"_s, u"Colour palette"_s, u"Text"_s}));
        QTRY_VERIFY(m_designer->isUpToDate());
        QVERIFY(shownText().contains(u", İzmir"_s));
        QVERIFY(!shownText().contains(u"{date}"_s));

        child<QTabWidget>("report.tabs").setCurrentIndex(1);
        child<QCheckBox>("landscape").setChecked(true);
        child<QLineEdit>("footerRight").setFocus();
        QTest::keyClicks(&child<QLineEdit>("footerRight"), u"{page}/{pages}"_s);
        QTRY_VERIFY(m_designer->isUpToDate());
        QCOMPARE(m_designer->document()->paper, QSizeF(297.0, 210.0));
        QVERIFY(shownText().contains(u"1/1"_s));

        child<QTabWidget>("report.tabs").setCurrentIndex(0);
        child<QListWidget>("report.blocks").setCurrentRow(0);
        child<QToolButton>("report.removeBlock").click();
        QCOMPARE(blocks(), (QStringList{u"Colour palette"_s, u"Text"_s}));
        closeDesigner();

        QTRY_COMPARE(ownTemplates().size(), 1);
        QTRY_COMPARE(ownTemplates().first().blocks.size(), 2);
        const ReportTemplate saved = ownTemplates().first();
        QCOMPARE(saved.blocks[0].columns, 6);
        QCOMPARE(saved.blocks[1].text, u"Teslim: {date}, İzmir"_s);
        QCOMPARE(saved.footer[2], u"{page}/{pages}"_s);
        QVERIFY(saved.landscape);

        // Another start of the program finds it, and it is still the chosen one.
        const QVariant last = QSettings().value(u"reports/template"_s);
        closeWindow();
        openWindow();
        QSettings().setValue(u"reports/template"_s, last);
        openDesigner();
        QCOMPARE(child<QComboBox>("report.templates").currentText(), saved.name);
        QCOMPARE(m_designer->document()->paper, QSizeF(297.0, 210.0));
        closeDesigner();
    }

    void templatesAreRenamedDeletedExportedAndImported()
    {
        const QTemporaryDir folder;
        openDesigner();
        child<QAction>("report.duplicate").trigger();
        QCOMPARE(child<QComboBox>("report.templates").currentText(), u"Production sheet copy"_s);
        whenDialogOpens<QInputDialog>([](QInputDialog& dialog) {
            dialog.setTextValue(u"Colour card"_s); // taken by a built-in one
            dialog.accept();
        });
        child<QAction>("report.rename").trigger();
        QCOMPARE(child<QComboBox>("report.templates").currentText(), u"Colour card (2)"_s);
        QTRY_COMPARE(ownTemplates().value(0).name, u"Colour card (2)"_s);

        const QString path = folder.filePath(u"card.json"_s);
        chooseFile(path);
        child<QAction>("report.export").trigger();
        QTRY_VERIFY(QFile::exists(path));
        whenDialogOpens<QMessageBox>([](QMessageBox& box) { box.button(QMessageBox::Yes)->click(); });
        child<QAction>("report.delete").trigger();
        QTRY_VERIFY(ownTemplates().isEmpty());

        chooseFile(path, QDialogButtonBox::Open);
        child<QAction>("report.import").trigger();
        QTRY_COMPARE(child<QComboBox>("report.templates").currentText(), u"Colour card (2)"_s);
        QTRY_COMPARE(ownTemplates().size(), 1);
        QTRY_VERIFY(m_designer->isUpToDate());

        QFile broken(folder.filePath(u"broken.json"_s));
        QVERIFY(broken.open(QIODevice::WriteOnly));
        broken.write("{}");
        broken.close();
        chooseFile(broken.fileName(), QDialogButtonBox::Open);
        child<QAction>("report.import").trigger();
        QTRY_VERIFY(m_window->findChild<QMessageBox*>());
        m_window->findChild<QMessageBox*>()->close();
        QCOMPARE(ownTemplates().size(), 1);
        closeDesigner();
    }

    void designerExportsPdfAndExcel()
    {
        const QTemporaryDir folder;
        openDesigner();
        const QString pdf = folder.filePath(u"föy.pdf"_s);
        chooseFile(pdf);
        child<QPushButton>("report.pdf").click();
        QTRY_VERIFY(content(pdf).startsWith("%PDF-"));
        QTRY_COMPARE(child<QLabel>("report.status").text(), u"Exported föy.pdf"_s);
        const QString excel = folder.filePath(u"föy.xlsx"_s);
        chooseFile(excel);
        child<QPushButton>("report.excel").click();
        QTRY_VERIFY(content(excel).startsWith("PK\x03\x04"));
        QTRY_COMPARE(child<QLabel>("report.status").text(), u"Exported föy.xlsx"_s);
        closeDesigner();
    }

    void menuExportsWithTheLastTemplate()
    {
        const QTemporaryDir folder;
        const QString pdf = folder.filePath(u"menu.pdf"_s);
        chooseFile(pdf);
        action("file.exportPdf")->trigger();
        QTRY_VERIFY(content(pdf).contains("%%EOF"));
        const QString excel = folder.filePath(u"menu.xlsx"_s);
        chooseFile(excel);
        action("report.exportExcel")->trigger();
        QTRY_VERIFY(content(excel).startsWith("PK\x03\x04"));
    }

    void previewShowsPagesAndPrints()
    {
        action("file.print")->trigger();
        QTRY_VERIFY(m_window->findChild<ReportPrintDialog*>());
        const QPointer<ReportPrintDialog> dialog = m_window->findChild<ReportPrintDialog*>();
        QTRY_VERIFY(dialog->isUpToDate());
        auto* preview = dialog->findChild<QPrintPreviewWidget*>();
        const int pages = static_cast<int>(dialog->document()->pages.size());
        QVERIFY(pages > 1);
        QTRY_COMPARE(preview->pageCount(), pages);
        QCOMPARE(dialog->findChild<QLabel*>(u"reportPrint.page"_s)->text(), u"Page 1 of %1"_s.arg(pages));

        // Another template: the preview follows.
        dialog->findChild<QComboBox*>(u"reportPrint.template"_s)->setCurrentIndex(2);
        QTRY_VERIFY(dialog->isUpToDate());
        QCOMPARE(dialog->document()->paper, QSizeF(297.0, 210.0));
        QTRY_COMPARE(preview->pageCount(), static_cast<int>(dialog->document()->pages.size()));

        const QTemporaryDir folder;
        QPrinter printer(QPrinter::HighResolution);
        printer.setOutputFormat(QPrinter::PdfFormat);
        printer.setOutputFileName(folder.filePath(u"out.pdf"_s));
        printer.setPageLayout(dialog->document()->pageLayout);
        dialog->printTo(printer);
        QVERIFY(content(folder.filePath(u"out.pdf"_s)).contains("%%EOF"));
        dialog->reject();
        QTRY_VERIFY(!dialog);
        QVERIFY(!m_window->findChild<QMessageBox*>());
    }
};

QTEST_MAIN(ReportsTest)
#include "ReportsTest.moc"
