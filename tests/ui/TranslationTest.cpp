// Names and formulas that the engine makes up, in the language of the interface.

#include "reports/ReportText.h"
#include "ui/GeneratedNames.h"
#include "ui/HelpWindow.h"
#include "ui/Translation.h"
#include "ui/UiTest.h"

#include <QHash>
#include <QListWidget>
#include <QMenu>
#include <QRegularExpression>
#include <QScrollBar>
#include <QSet>
#include <QTextBrowser>
#include <QTreeView>

using namespace loom;
using namespace loom::ui;
using namespace Qt::StringLiterals;

class TranslationTest final : public test::UiTest {
    Q_OBJECT

private Q_SLOTS:
    void initTestCase()
    {
        prepareApplication();
        installLanguage(u"tr"_s);
    }
    void cleanupTestCase() { installLanguage(u"en"_s); }

    void generatedNames()
    {
        QCOMPARE(shownName("Background"), u"Zemin"_s);
        QCOMPARE(shownName("Layer 12"), u"Katman 12"_s);
        QCOMPARE(shownName("Layer 3 copy 2"), u"Katman 3 kopyası 2"_s);
        QCOMPARE(shownName("Background selection"), u"Zemin seçimi"_s);
        for (const char* own : {"Layer", "Layer one", "Yaprak", "Background 2x", "", "copy"})
            QCOMPARE(shownName(own), QString::fromUtf8(own));
    }

    void formulas()
    {
        QCOMPARE(reports::formulaText("40 dead tufts × 2.5 mm × (1 + 10 %) ÷ 1000 ÷ 2 carpets = 0.055 m"),
                 u"40 ölü ilme × 2.5 mm × (1 + 10 %) ÷ 1000 ÷ 2 halı = 0.055 m"_s);
        QCOMPARE(reports::formulaText("sum of 14 values = 3 g"), u"14 değerin toplamı = 3 g"_s);
        QCOMPARE(reports::formulaText("2 × 10 mm + 3 mm = 23 mm"), u"2 × 10 mm + 3 mm = 23 mm"_s);
    }

    /// Every command the guide names must be in that menu, in both languages.
    void theGuideNamesRealCommands()
    {
        const auto plain = [](QString text) { return text.remove(u'&'); };
        QStringList chapters;
        for (const QString& language : {u"en"_s, u"tr"_s}) {
            installLanguage(language);
            openWindow();
            const QString guide = HelpWindow::guide();
            QVERIFY(guide.size() > 3000);
            QVERIFY(guide.contains(language == u"tr"_s ? u"Bu kılavuz"_s : u"This guide"_s));
            chapters << QString::number(guide.count(u"\n## "_s));
            QHash<QString, QSet<QString>> commands;
            for (const QMenu* menu : m_window->findChildren<QMenu*>()) {
                for (const QAction* command : menu->actions())
                    commands[plain(menu->title())].insert(plain(command->text()));
            }
            static const QRegularExpression named(u"`([^`>]+) > ([^`]+)`"_s);
            int count = 0;
            for (auto match = named.globalMatch(guide); match.hasNext();) {
                const QRegularExpressionMatch found = match.next();
                if (found.captured(1) == u"Menu"_s || found.captured(1) == u"Menü"_s)
                    continue; // explains how commands are written
                ++count;
                QVERIFY2(commands.value(found.captured(1)).contains(found.captured(2)), qPrintable(found.captured(0)));
            }
            QVERIFY(count >= 15);

            action("help.guide")->trigger();
            auto* window = m_window->findChild<HelpWindow*>();
            QVERIFY(window);
            auto* list = window->findChild<QListWidget*>(u"helpChapters"_s);
            QCOMPARE(list->count(), 11);
            const auto* bar = window->findChild<QTextBrowser*>(u"helpText"_s)->verticalScrollBar();
            list->setCurrentRow(5);
            QVERIFY(bar->value() > 0);
            const int middle = bar->value();
            list->setCurrentRow(0);
            QVERIFY(bar->value() < middle);
            closeWindow();
        }
        QCOMPARE(chapters[0], chapters[1]);
    }

    /// A name that was only shown in another language must not be stored.
    void showingANameDoesNotChangeTheDesign()
    {
        openWindow();
        QCOMPARE(document().state().layers[0].name, std::string("Background"));
        const auto* tree = m_window->findChild<QTreeView*>(u"layers.list"_s);
        QVERIFY(tree);
        bool shown = false;
        for (int row = 0; row < tree->model()->rowCount(); ++row) {
            for (int column = 0; column < tree->model()->columnCount(); ++column)
                shown = shown || tree->model()->index(row, column).data().toString() == u"Zemin"_s;
        }
        QVERIFY(shown);
        for (int column = 0; column < tree->model()->columnCount(); ++column) {
            const QModelIndex index = tree->model()->index(0, column);
            if (index.data(Qt::EditRole).toString() == u"Zemin"_s)
                QVERIFY(!tree->model()->setData(index, index.data(Qt::EditRole)));
        }
        QCOMPARE(document().state().layers[0].name, std::string("Background"));
        closeWindow();
    }
};

QTEST_MAIN(TranslationTest)
#include "TranslationTest.moc"
