#include "ui/ShortcutDialog.h"

#include "ui/ActionRegistry.h"

#include <QDialogButtonBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QKeySequenceEdit>
#include <QLabel>
#include <QMap>
#include <QPushButton>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace loom::ui {
namespace {

QString describe(const QList<QKeySequence>& shortcuts)
{
    return QKeySequence::listToString(shortcuts, QKeySequence::NativeText);
}

} // namespace

ShortcutDialog::ShortcutDialog(ActionRegistry& registry, QWidget* parent)
    : QDialog(parent)
    , m_registry(registry)
    , m_list(new QTreeWidget)
    , m_editor(new QKeySequenceEdit)
    , m_conflict(new QLabel)
    , m_buttons(new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel))
{
    setWindowTitle(tr("Keyboard Shortcuts"));
    resize(520, 560);

    m_list->setColumnCount(2);
    m_list->setHeaderLabels({tr("Command"), tr("Shortcut")});
    m_list->setRootIsDecorated(false);
    m_list->setAlternatingRowColors(true);
    m_list->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    const auto& entries = registry.entries();
    for (int i = 0; i < entries.size(); ++i) {
        m_shortcuts.append(entries[i].action->shortcuts());
        auto* item = new QTreeWidgetItem(m_list, {entries[i].name, describe(m_shortcuts[i])});
        item->setData(0, Qt::UserRole, i);
    }

    m_editor->setMaximumSequenceLength(1);
    m_editor->setClearButtonEnabled(true);
    auto* restore = new QPushButton(tr("Restore Default"));
    auto* restoreAll = m_buttons->addButton(tr("Restore All Defaults"), QDialogButtonBox::ResetRole);
    m_conflict->setWordWrap(true);

    auto* editRow = new QHBoxLayout;
    editRow->addWidget(new QLabel(tr("New shortcut:")));
    editRow->addWidget(m_editor, 1);
    editRow->addWidget(restore);
    auto* layout = new QVBoxLayout(this);
    layout->addWidget(m_list);
    layout->addLayout(editRow);
    layout->addWidget(m_conflict);
    layout->addWidget(m_buttons);

    connect(m_list, &QTreeWidget::currentItemChanged, this, [this](QTreeWidgetItem* item) { selectRow(item); });
    // The field is also empty for a moment while only Ctrl or Shift is down, so
    // an empty one counts only once editing has ended.
    connect(m_editor, &QKeySequenceEdit::keySequenceChanged, this, [this](const QKeySequence& sequence) {
        if (!sequence.isEmpty())
            commitEditor();
    });
    connect(m_editor, &QKeySequenceEdit::editingFinished, this, &ShortcutDialog::commitEditor);
    connect(restore, &QPushButton::clicked, this, [this] {
        if (QTreeWidgetItem* item = m_list->currentItem()) {
            const int entry = item->data(0, Qt::UserRole).toInt();
            setShortcuts(entry, m_registry.entries()[entry].defaultShortcuts);
            selectRow(item);
        }
    });
    connect(restoreAll, &QPushButton::clicked, this, [this] {
        for (int i = 0; i < m_shortcuts.size(); ++i)
            setShortcuts(i, m_registry.entries()[i].defaultShortcuts);
        selectRow(m_list->currentItem());
    });
    connect(m_buttons, &QDialogButtonBox::accepted, this, &ShortcutDialog::accept);
    connect(m_buttons, &QDialogButtonBox::rejected, this, &ShortcutDialog::reject);
    m_list->setCurrentItem(m_list->topLevelItem(0));
    updateConflicts();
}

void ShortcutDialog::selectRow(QTreeWidgetItem* item)
{
    if (!item)
        return;
    m_edited = item->data(0, Qt::UserRole).toInt();
    const QSignalBlocker blocker(m_editor);
    m_editor->setKeySequence(m_shortcuts[m_edited].value(0));
}

/// Replaces the primary shortcut and keeps any further ones. Clearing the field
/// removes them all.
void ShortcutDialog::commitEditor()
{
    if (m_edited < 0)
        return;
    const QKeySequence sequence = m_editor->keySequence();
    QList<QKeySequence> shortcuts = m_shortcuts[m_edited];
    if (sequence == shortcuts.value(0))
        return;
    if (sequence.isEmpty())
        shortcuts.clear();
    else if (shortcuts.isEmpty())
        shortcuts.append(sequence);
    else
        shortcuts[0] = sequence;
    setShortcuts(m_edited, shortcuts);
}

void ShortcutDialog::setShortcuts(int entry, const QList<QKeySequence>& shortcuts)
{
    m_shortcuts[entry] = shortcuts;
    m_list->topLevelItem(entry)->setText(1, describe(shortcuts));
    updateConflicts();
}

void ShortcutDialog::updateConflicts()
{
    QMap<QKeySequence, int> owners;
    QString conflict;
    for (int i = 0; i < m_shortcuts.size() && conflict.isEmpty(); ++i) {
        for (const QKeySequence& shortcut : std::as_const(m_shortcuts[i])) {
            if (shortcut.isEmpty())
                continue;
            const auto owner = owners.constFind(shortcut);
            if (owner != owners.constEnd() && owner.value() != i) {
                conflict = tr("%1 is assigned to both “%2” and “%3”. Change one of them to continue.")
                               .arg(shortcut.toString(QKeySequence::NativeText),
                                    m_registry.entries()[owner.value()].name,
                                    m_registry.entries()[i].name);
                break;
            }
            owners.insert(shortcut, i);
        }
    }
    m_conflict->setText(conflict);
    m_buttons->button(QDialogButtonBox::Ok)->setEnabled(conflict.isEmpty());
}

void ShortcutDialog::accept()
{
    commitEditor();
    if (!m_buttons->button(QDialogButtonBox::Ok)->isEnabled())
        return; // the last entry caused a conflict
    const auto& entries = m_registry.entries();
    for (int i = 0; i < entries.size(); ++i)
        entries[i].action->setShortcuts(m_shortcuts[i]);
    QDialog::accept();
}

} // namespace loom::ui
