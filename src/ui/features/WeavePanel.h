#pragma once

#include "pattern_fill/Weave.h"

#include <QString>
#include <QWidget>

#include <string>
#include <vector>

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QListWidgetItem;
class QPushButton;
class QSpinBox;
class QToolButton;

namespace loom::ui {

class TextileWorkspace;
class WeaveGrid;
class WeaveRepeatView;

/// The weave library and the editor for one weave. What is edited here is a
/// draft; "Save in Design" and "Save in Library" keep it.
class WeavePanel final : public QWidget {
    Q_OBJECT

public:
    explicit WeavePanel(TextileWorkspace& workspace, QWidget* parent = nullptr);

    /// Loads a preset or a weave of the design into the editor.
    void editWeave(const std::string& id);
    /// Shows a new weave, which is not saved yet.
    void showNewWeave(const QString& name, const Weave& weave);
    [[nodiscard]] const Weave& weave() const;

private:
    void fillGroups();
    void fillList();
    void loadItem(const QListWidgetItem* item);
    void loadWeave(const QString& name, const Weave& weave);
    void replaceWeave(const Weave& weave); ///< by a command, which can be undone
    void rememberForUndo();
    void showWeave();
    void updateButtons();
    void changeSize();
    void paste();
    void saveInDesign();
    void saveInLibrary();
    void deleteSelected();

    TextileWorkspace& m_workspace;
    QComboBox* m_group;
    QListWidget* m_list;
    QLineEdit* m_name;
    WeaveGrid* m_grid;
    QSpinBox* m_ends;
    QSpinBox* m_picks;
    QToolButton* m_undo;
    QLabel* m_floats;
    QSpinBox* m_limit;
    QCheckBox* m_colored;
    WeaveRepeatView* m_repeat;
    QPushButton* m_saveDesign;
    QPushButton* m_saveLibrary;
    QPushButton* m_delete;
    std::vector<Weave> m_history; ///< earlier drafts, for the undo button
};

} // namespace loom::ui
