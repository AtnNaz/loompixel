#include "ui/features/PaletteLibraryEditor.h"

#include "colorways/ColorDifferenceLocal.h"
#include "ui/ColorPanel.h"
#include "ui/features/ColorwaySwatches.h"

#include <QCheckBox>
#include <QColorDialog>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QSpinBox>
#include <QTableWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <functional>
#include <utility>

namespace loom::ui {
namespace {

using namespace Qt::StringLiterals;

enum Column { ColorColumn, NameColumn, CodeColumn, SupplierColumn, NotesColumn, ColumnCount };

std::string* textOf(LibraryColor& color, int column)
{
    switch (column) {
    case NameColumn: return &color.name;
    case CodeColumn: return &color.code;
    case SupplierColumn: return &color.supplier;
    case NotesColumn: return &color.notes;
    default: return nullptr;
    }
}

} // namespace

PaletteLibraryEditor::PaletteLibraryEditor(LibraryPalette palette, Rgba8 newColor, QWidget* parent)
    : QDialog(parent)
    , m_palette(std::move(palette))
    , m_newColor(newColor)
    , m_name(new QLineEdit(QString::fromStdString(m_palette.name)))
    , m_notes(new QLineEdit(QString::fromStdString(m_palette.notes)))
    , m_book(new QCheckBox(tr("Colour book: with code, supplier and notes for each colour")))
    , m_table(new QTableWidget(0, ColumnCount))
    , m_swatch(new QPushButton)
    , m_hex(new QLineEdit)
    , m_rgb{new QSpinBox, new QSpinBox, new QSpinBox}
    , m_lab{new QDoubleSpinBox, new QDoubleSpinBox, new QDoubleSpinBox}
    , m_hint(new QLabel)
    , m_add(new QPushButton(tr("Add")))
    , m_remove(new QPushButton(tr("Remove")))
    , m_up(new QPushButton(tr("Move Up")))
    , m_down(new QPushButton(tr("Move Down")))
{
    setWindowTitle(tr("Edit Palette"));
    m_name->setObjectName(u"paletteName"_s);
    m_book->setObjectName(u"isBook"_s);
    m_book->setChecked(m_palette.isBook);
    m_table->setObjectName(u"colors"_s);
    m_table->setHorizontalHeaderLabels({tr("Colour"), tr("Name"), tr("Code"), tr("Supplier"), tr("Notes")});
    m_table->horizontalHeader()->setSectionResizeMode(QHeaderView::Interactive);
    m_table->horizontalHeader()->setStretchLastSection(true);
    m_table->setColumnWidth(ColorColumn, 120);
    m_table->setColumnWidth(NameColumn, 170);
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->setIconSize({28, 16});
    m_hex->setObjectName(u"hex"_s);
    m_hex->setMaxLength(9);
    m_hex->setToolTip(tr("#RRGGBB, or #RRGGBBAA for a semi-transparent colour"));
    m_swatch->setToolTip(tr("Choose the colour in a dialog"));
    m_swatch->setIconSize({28, 16});
    m_hint->setWordWrap(true);
    m_add->setToolTip(tr("Add a colour below the current one: first the drawing colour, then copies"));

    auto* head = new QFormLayout;
    head->addRow(tr("Name:"), m_name);
    head->addRow(tr("Notes:"), m_notes);
    head->addRow(m_book);
    auto* order = new QHBoxLayout;
    for (QPushButton* button : {m_add, m_remove, m_up, m_down}) {
        button->setAutoDefault(false);
        order->addWidget(button);
    }
    order->addStretch();
    auto* values = new QGridLayout;
    m_swatch->setAutoDefault(false);
    values->addWidget(new QLabel(tr("Hex:")), 0, 0);
    values->addWidget(m_hex, 0, 1);
    values->addWidget(m_swatch, 0, 2);
    values->addWidget(new QLabel(tr("RGB:")), 1, 0);
    values->addWidget(new QLabel(tr("Lab (D65):")), 2, 0);
    const QStringList rgbNames{u"red"_s, u"green"_s, u"blue"_s};
    const QStringList labNames{u"labL"_s, u"labA"_s, u"labB"_s};
    for (std::size_t i = 0; i < 3; ++i) {
        const int column = static_cast<int>(i) + 1;
        m_rgb[i]->setObjectName(rgbNames[static_cast<qsizetype>(i)]);
        m_rgb[i]->setRange(0, 255);
        m_lab[i]->setObjectName(labNames[static_cast<qsizetype>(i)]);
        m_lab[i]->setDecimals(2);
        m_lab[i]->setRange(i == 0 ? 0.0 : -128.0, i == 0 ? 100.0 : 128.0);
        values->addWidget(m_rgb[i], 1, column);
        values->addWidget(m_lab[i], 2, column);
        values->setColumnStretch(column, 1);
    }
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel);
    buttons->button(QDialogButtonBox::Save)->setDefault(true);
    auto* layout = new QVBoxLayout(this);
    layout->addLayout(head);
    layout->addWidget(m_table, 1);
    layout->addLayout(order);
    layout->addLayout(values);
    layout->addWidget(m_hint);
    layout->addWidget(buttons);
    resize(640, 560);

    connect(buttons, &QDialogButtonBox::accepted, this, &PaletteLibraryEditor::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &PaletteLibraryEditor::reject);
    connect(m_book, &QCheckBox::toggled, this, &PaletteLibraryEditor::showColumns);
    connect(m_table, &QTableWidget::itemChanged, this, &PaletteLibraryEditor::readCell);
    connect(m_table, &QTableWidget::currentCellChanged, this, [this] { showColor(); });
    connect(m_table, &QTableWidget::itemSelectionChanged, this, [this] {
        m_remove->setEnabled(!m_table->selectionModel()->selectedRows().isEmpty());
    });
    connect(m_table, &QTableWidget::cellDoubleClicked, this, [this](int, int column) {
        if (column == ColorColumn)
            pickColor();
    });
    connect(m_add, &QPushButton::clicked, this, &PaletteLibraryEditor::addColor);
    connect(m_remove, &QPushButton::clicked, this, &PaletteLibraryEditor::removeColors);
    connect(m_up, &QPushButton::clicked, this, [this] { move(-1); });
    connect(m_down, &QPushButton::clicked, this, [this] { move(1); });
    connect(m_swatch, &QPushButton::clicked, this, &PaletteLibraryEditor::pickColor);
    connect(m_hex, &QLineEdit::textEdited, this, [this](const QString& text) {
        if (const auto color = colorFromHex(text.trimmed().toStdString()))
            setColor(*color, Source::Hex);
    });
    connect(m_hex, &QLineEdit::editingFinished, this, [this] { showColor(Source::Lab); });
    for (std::size_t i = 0; i < 3; ++i) {
        connect(m_rgb[i], &QSpinBox::valueChanged, this, [this] {
            const auto index = currentIndex();
            if (m_loading || !index)
                return;
            setColor({static_cast<std::uint8_t>(m_rgb[0]->value()), static_cast<std::uint8_t>(m_rgb[1]->value()),
                      static_cast<std::uint8_t>(m_rgb[2]->value()), m_palette.colors[*index].color.a},
                     Source::Rgb);
        });
        connect(m_lab[i], &QDoubleSpinBox::valueChanged, this, [this] {
            const auto index = currentIndex();
            if (m_loading || !index)
                return;
            const localcolor::Lab lab{m_lab[0]->value(), m_lab[1]->value(), m_lab[2]->value()};
            Rgba8 color = localcolor::reducedToSrgb(lab);
            color.a = m_palette.colors[*index].color.a;
            setColor(color, Source::Lab);
            m_hint->setText(localcolor::isInSrgb(lab)
                                ? QString()
                                : tr("Screens cannot show this colour. The most similar one of the same lightness and hue is used."));
        });
    }
    fillTable();
    showColumns();
    if (!m_palette.colors.empty())
        m_table->setCurrentCell(0, NameColumn);
    showColor();
    m_remove->setEnabled(!m_palette.colors.empty());
}

LibraryPalette PaletteLibraryEditor::result() const
{
    LibraryPalette palette = m_palette;
    palette.name = m_name->text().trimmed().toStdString();
    // A line edit shows line breaks as spaces; unchanged notes keep them.
    if (m_notes->isModified())
        palette.notes = m_notes->text().trimmed().toStdString();
    palette.isBook = m_book->isChecked();
    return palette;
}

void PaletteLibraryEditor::accept()
{
    if (m_name->text().trimmed().isEmpty()) {
        QMessageBox::warning(this, windowTitle(), tr("A palette needs a name."));
        m_name->setFocus();
        return;
    }
    QDialog::accept();
}

std::optional<std::size_t> PaletteLibraryEditor::currentIndex() const
{
    const int row = m_table->currentRow();
    return row < 0 || static_cast<std::size_t>(row) >= m_palette.colors.size() ? std::nullopt
                                                                             : std::optional(static_cast<std::size_t>(row));
}

void PaletteLibraryEditor::fillTable()
{
    m_loading = true;
    m_table->setRowCount(static_cast<int>(m_palette.colors.size()));
    for (int row = 0; row < m_table->rowCount(); ++row)
        fillRow(row);
    m_loading = false;
}

void PaletteLibraryEditor::fillRow(int row)
{
    const bool wasLoading = std::exchange(m_loading, true);
    LibraryColor& color = m_palette.colors[static_cast<std::size_t>(row)];
    auto* value = new QTableWidgetItem(colorIcon(color.color, *this), QString::fromStdString(toHex(color.color)));
    value->setFlags(value->flags() & ~Qt::ItemIsEditable);
    m_table->setItem(row, ColorColumn, value);
    for (int column = NameColumn; column < ColumnCount; ++column)
        m_table->setItem(row, column, new QTableWidgetItem(QString::fromStdString(*textOf(color, column))));
    m_loading = wasLoading;
}

void PaletteLibraryEditor::showColumns()
{
    for (const int column : {CodeColumn, SupplierColumn, NotesColumn})
        m_table->setColumnHidden(column, !m_book->isChecked());
}

void PaletteLibraryEditor::showColor(std::optional<Source> except)
{
    const auto index = currentIndex();
    m_loading = true;
    m_hex->setEnabled(index.has_value());
    m_swatch->setEnabled(index.has_value());
    for (std::size_t i = 0; i < 3; ++i) {
        m_rgb[i]->setEnabled(index.has_value());
        m_lab[i]->setEnabled(index.has_value());
    }
    m_up->setEnabled(index && *index > 0);
    m_down->setEnabled(index && *index + 1 < m_palette.colors.size());
    if (!except)
        m_hint->clear();
    if (index) {
        const Rgba8 color = m_palette.colors[*index].color;
        m_swatch->setIcon(colorIcon(color, *this));
        // The field being typed in is left alone: it may hold an unfinished
        // number, or a Lab value finer than the 8-bit colour.
        if (except != Source::Hex)
            m_hex->setText(QString::fromStdString(toHex(color)));
        if (except != Source::Rgb) {
            m_rgb[0]->setValue(color.r);
            m_rgb[1]->setValue(color.g);
            m_rgb[2]->setValue(color.b);
        }
        if (except != Source::Lab) {
            const localcolor::Lab lab = localcolor::toLab(color);
            m_lab[0]->setValue(lab.l);
            m_lab[1]->setValue(lab.a);
            m_lab[2]->setValue(lab.b);
        }
    } else {
        m_hex->clear();
        m_swatch->setIcon({});
    }
    m_loading = false;
}

void PaletteLibraryEditor::setColor(Rgba8 color, Source source)
{
    const auto index = currentIndex();
    if (m_loading || !index)
        return;
    LibraryColor& entry = m_palette.colors[*index];
    if (entry.color != color) {
        const bool namedByValue = entry.name == toHex(entry.color);
        entry.color = color;
        if (namedByValue)
            entry.name = toHex(color);
        fillRow(static_cast<int>(*index));
    }
    if (source != Source::Lab)
        m_hint->clear();
    showColor(source);
}

void PaletteLibraryEditor::readCell(const QTableWidgetItem* item)
{
    if (m_loading || static_cast<std::size_t>(item->row()) >= m_palette.colors.size())
        return;
    if (std::string* text = textOf(m_palette.colors[static_cast<std::size_t>(item->row())], item->column()))
        *text = item->text().trimmed().toStdString();
}

void PaletteLibraryEditor::addColor()
{
    if (m_palette.colors.size() >= kMaxLibraryColors) {
        m_hint->setText(tr("A palette can have up to %1 colours.").arg(kMaxLibraryColors));
        return;
    }
    const auto index = currentIndex();
    LibraryColor color;
    color.color = m_newColor;
    const bool exists = std::any_of(m_palette.colors.begin(), m_palette.colors.end(),
                                    [this](const LibraryColor& c) { return c.color == m_newColor; });
    if (exists && index)
        color = m_palette.colors[*index];
    const std::size_t at = index ? *index + 1 : m_palette.colors.size();
    m_palette.colors.insert(m_palette.colors.begin() + static_cast<std::ptrdiff_t>(at), color);
    m_loading = true;
    m_table->insertRow(static_cast<int>(at));
    fillRow(static_cast<int>(at));
    m_loading = false;
    m_table->setCurrentCell(static_cast<int>(at), NameColumn);
    showColor();
}

void PaletteLibraryEditor::removeColors()
{
    QList<int> rows;
    const QModelIndexList selected = m_table->selectionModel()->selectedRows();
    for (const QModelIndex& index : selected)
        rows << index.row();
    std::sort(rows.begin(), rows.end(), std::greater<>());
    for (const int row : std::as_const(rows)) {
        m_palette.colors.erase(m_palette.colors.begin() + row);
        m_table->removeRow(row);
    }
    showColor();
}

void PaletteLibraryEditor::move(int direction)
{
    const auto index = currentIndex();
    if (!index || (direction < 0 && *index == 0) || (direction > 0 && *index + 1 >= m_palette.colors.size()))
        return;
    const int row = static_cast<int>(*index);
    std::swap(m_palette.colors[*index], m_palette.colors[static_cast<std::size_t>(row + direction)]);
    fillRow(row);
    fillRow(row + direction);
    m_table->setCurrentCell(row + direction, NameColumn);
}

void PaletteLibraryEditor::pickColor()
{
    const auto index = currentIndex();
    if (!index)
        return;
    const QColor chosen = QColorDialog::getColor(toQColor(m_palette.colors[*index].color), this, tr("Palette Colour"),
                                                 QColorDialog::ShowAlphaChannel);
    if (chosen.isValid())
        setColor(fromQColor(chosen), Source::Dialog);
}

} // namespace loom::ui
