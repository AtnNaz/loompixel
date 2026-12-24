#include "ui/features/LayerMetadataDialog.h"

#include <QDialogButtonBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QPushButton>
#include <QSet>
#include <QTableWidget>
#include <QToolButton>
#include <QVBoxLayout>

namespace loom::ui {
namespace {

QString textAt(const QTableWidget& table, int row, int column)
{
    const QTableWidgetItem* item = table.item(row, column);
    return item ? item->text() : QString();
}

} // namespace

LayerMetadataDialog::LayerMetadataDialog(const QString& layerName, const Metadata& metadata, QWidget* parent)
    : QDialog(parent)
    , m_table(new QTableWidget(0, 2))
    , m_remove(new QToolButton)
    , m_problem(new QLabel)
    , m_buttons(new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel))
{
    setWindowTitle(tr("Layer Metadata"));
    auto* intro = new QLabel(
        tr("Notes kept with the layer “%1”, for example its yarn or its order number.").arg(layerName));
    intro->setTextFormat(Qt::PlainText);
    intro->setWordWrap(true);
    m_table->setHorizontalHeaderLabels({tr("Name"), tr("Value")});
    m_table->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    m_table->verticalHeader()->hide();
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    for (const auto& [key, value] : metadata)
        addRow(QString::fromStdString(key), QString::fromStdString(value));

    auto* add = new QToolButton;
    add->setObjectName(QStringLiteral("addEntry"));
    add->setText(tr("Add"));
    m_remove->setObjectName(QStringLiteral("removeEntry"));
    m_remove->setText(tr("Remove"));
    auto* tools = new QHBoxLayout;
    tools->addWidget(add);
    tools->addWidget(m_remove);
    tools->addWidget(m_problem, 1);
    auto* layout = new QVBoxLayout(this);
    layout->addWidget(intro);
    layout->addWidget(m_table, 1);
    layout->addLayout(tools);
    layout->addWidget(m_buttons);
    resize(440, 320);

    connect(add, &QToolButton::clicked, this, [this] {
        addRow({}, {});
        const int row = m_table->rowCount() - 1;
        m_table->setCurrentCell(row, 0);
        m_table->editItem(m_table->item(row, 0));
        check();
    });
    connect(m_remove, &QToolButton::clicked, this, [this] {
        m_table->removeRow(m_table->currentRow());
        check();
    });
    connect(m_table, &QTableWidget::itemChanged, this, &LayerMetadataDialog::check);
    connect(m_table, &QTableWidget::currentCellChanged, this, &LayerMetadataDialog::check);
    connect(m_buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(m_buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    check();
}

void LayerMetadataDialog::addRow(const QString& key, const QString& value)
{
    const int row = m_table->rowCount();
    m_table->insertRow(row);
    m_table->setItem(row, 0, new QTableWidgetItem(key));
    m_table->setItem(row, 1, new QTableWidgetItem(value));
}

/// Rows that are empty in both columns do not count.
void LayerMetadataDialog::check()
{
    QString problem;
    QSet<QString> names;
    for (int row = 0; row < m_table->rowCount(); ++row) {
        const QString name = textAt(*m_table, row, 0).trimmed();
        if (name.isEmpty()) {
            if (!textAt(*m_table, row, 1).isEmpty())
                problem = tr("Every entry needs a name.");
        } else if (names.contains(name)) {
            problem = tr("“%1” is there twice.").arg(name);
        }
        names.insert(name);
    }
    m_problem->setText(problem);
    m_buttons->button(QDialogButtonBox::Ok)->setEnabled(problem.isEmpty());
    m_remove->setEnabled(m_table->currentRow() >= 0);
}

LayerMetadataDialog::Metadata LayerMetadataDialog::metadata() const
{
    Metadata result;
    for (int row = 0; row < m_table->rowCount(); ++row) {
        const QString name = textAt(*m_table, row, 0).trimmed();
        if (!name.isEmpty())
            result[name.toStdString()] = textAt(*m_table, row, 1).toStdString();
    }
    return result;
}

} // namespace loom::ui
