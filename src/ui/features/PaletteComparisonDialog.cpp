#include "ui/features/PaletteComparisonDialog.h"

#include "colors/PaletteTools.h"
#include "ui/ColorPanel.h"

#include <QComboBox>
#include <QDialogButtonBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLocale>
#include <QTableWidget>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <utility>

namespace loom::ui {
namespace {

using namespace Qt::StringLiterals;

enum TableColumn { FirstColumn, SecondColumn, DifferenceColumn, MeaningColumn, ColumnCount };

QTableWidgetItem* colorItem(const PaletteEntry& entry)
{
    const QString hex = QString::fromStdString(toHex(entry.color));
    const QString name = QString::fromStdString(entry.name);
    auto* item = new QTableWidgetItem(name.isEmpty() || name == hex ? hex : u"%1  %2"_s.arg(hex, name));
    item->setData(Qt::DecorationRole, toQColor({entry.color.r, entry.color.g, entry.color.b, 255}));
    return item;
}

} // namespace

PaletteComparisonDialog::PaletteComparisonDialog(std::vector<Choice> choices, QWidget* parent)
    : QDialog(parent)
    , m_first(new QComboBox)
    , m_second(new QComboBox)
    , m_table(new QTableWidget(0, ColumnCount))
    , m_summary(new QLabel)
{
    setWindowTitle(tr("Compare Palettes"));
    setObjectName(u"paletteComparison"_s);
    m_first->setObjectName(u"first"_s);
    m_second->setObjectName(u"second"_s);
    m_table->setObjectName(u"pairs"_s);
    m_summary->setObjectName(u"summary"_s);
    m_table->setHorizontalHeaderLabels({tr("Colour"), tr("Most similar"), tr("ΔE 2000"), tr("Difference")});
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->setShowGrid(false);
    m_table->verticalHeader()->hide();
    m_table->horizontalHeader()->setStretchLastSection(true);

    auto* swap = new QToolButton;
    swap->setObjectName(u"swap"_s);
    swap->setText(u"⇄"_s);
    swap->setToolTip(tr("Compare the other way round"));
    auto* row = new QHBoxLayout;
    row->addWidget(m_first, 1);
    row->addWidget(swap);
    row->addWidget(m_second, 1);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    auto* layout = new QVBoxLayout(this);
    layout->addLayout(row);
    layout->addWidget(m_table, 1);
    layout->addWidget(m_summary);
    layout->addWidget(buttons);
    resize(640, 520);

    for (Choice& choice : choices)
        addChoice(std::move(choice));
    if (m_second->count() > 1)
        m_second->setCurrentIndex(1);
    connect(m_first, &QComboBox::currentIndexChanged, this, &PaletteComparisonDialog::compare);
    connect(m_second, &QComboBox::currentIndexChanged, this, &PaletteComparisonDialog::compare);
    connect(swap, &QToolButton::clicked, this, [this] {
        const int first = m_first->currentIndex();
        m_first->setCurrentIndex(m_second->currentIndex());
        m_second->setCurrentIndex(first);
    });
    compare();
}

void PaletteComparisonDialog::addChoice(Choice choice)
{
    // First the palette: adding an item to an empty box selects it at once.
    m_choices.push_back(std::move(choice));
    const QString text = tr("%1 (%2)").arg(m_choices.back().name).arg(m_choices.back().palette.entries.size());
    m_first->addItem(text);
    m_second->addItem(text);
}

void PaletteComparisonDialog::compare()
{
    if (m_first->currentIndex() < 0 || m_second->currentIndex() < 0)
        return;
    const Palette& first = m_choices[static_cast<std::size_t>(m_first->currentIndex())].palette;
    const Palette& second = m_choices[static_cast<std::size_t>(m_second->currentIndex())].palette;
    const std::vector<PalettePair> pairs = nearestPairs(first, second);
    m_table->setSortingEnabled(false);
    m_table->setRowCount(static_cast<int>(pairs.size()));
    double sum = 0.0;
    double largest = 0.0;
    int identical = 0;
    for (std::size_t i = 0; i < pairs.size(); ++i) {
        const PalettePair& pair = pairs[i];
        const Rgba8 a = first.entries[pair.first].color;
        const Rgba8 b = second.entries[pair.second].color;
        const bool same = a.r == b.r && a.g == b.g && a.b == b.b;
        auto* difference = new QTableWidgetItem;
        difference->setData(Qt::EditRole, qRound(pair.deltaE * 100.0) / 100.0); // a number, so that it sorts as one
        difference->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
        const QString meaning = same ? tr("identical")
            : pair.deltaE < 1.0      ? tr("not visible")
            : pair.deltaE < 3.0      ? tr("slight")
            : pair.deltaE < 10.0     ? tr("clear")
                                     : tr("different colour");
        const int row = static_cast<int>(i);
        m_table->setItem(row, FirstColumn, colorItem(first.entries[pair.first]));
        m_table->setItem(row, SecondColumn, colorItem(second.entries[pair.second]));
        m_table->setItem(row, DifferenceColumn, difference);
        m_table->setItem(row, MeaningColumn, new QTableWidgetItem(meaning));
        sum += pair.deltaE;
        largest = std::max(largest, pair.deltaE);
        identical += same ? 1 : 0;
    }
    m_table->setSortingEnabled(true);
    m_table->sortItems(DifferenceColumn, Qt::DescendingOrder);
    m_table->resizeColumnsToContents();
    const QLocale locale;
    m_summary->setText(pairs.empty()
                           ? tr("One of the palettes is empty.")
                           : tr("Identical: %1 of %2. Average ΔE: %3. Largest ΔE: %4.")
                                 .arg(identical)
                                 .arg(pairs.size())
                                 .arg(locale.toString(sum / double(pairs.size()), 'f', 2), locale.toString(largest, 'f', 2)));
}

} // namespace loom::ui
