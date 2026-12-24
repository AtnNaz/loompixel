// Names and formulas that the engine makes up, in the language of the interface.

#include "reports/ReportText.h"
#include "ui/GeneratedNames.h"
#include "ui/Translation.h"
#include "ui/UiTest.h"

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
