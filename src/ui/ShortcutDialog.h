#pragma once

#include <QDialog>
#include <QKeySequence>
#include <QList>

class QDialogButtonBox;
class QKeySequenceEdit;
class QLabel;
class QTreeWidget;
class QTreeWidgetItem;

namespace loom::ui {

class ActionRegistry;

/// Lets the user change the primary shortcut of every command. Nothing is
/// applied until the dialog is accepted, and conflicts must be resolved first.
class ShortcutDialog final : public QDialog {
    Q_OBJECT

public:
    explicit ShortcutDialog(ActionRegistry& registry, QWidget* parent = nullptr);

    void accept() override;

private:
    void selectRow(QTreeWidgetItem* item);
    void commitEditor();
    void setShortcuts(int entry, const QList<QKeySequence>& shortcuts);
    void updateConflicts();

    ActionRegistry& m_registry;
    QList<QList<QKeySequence>> m_shortcuts; ///< parallel to registry entries
    int m_edited = -1; ///< entry shown in the editor
    QTreeWidget* m_list;
    QKeySequenceEdit* m_editor;
    QLabel* m_conflict;
    QDialogButtonBox* m_buttons;
};

} // namespace loom::ui
