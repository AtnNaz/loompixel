#pragma once

#include "color_operations/ColorCounting.h"
#include "document/DocumentState.h"
#include "textile/ThreadSelection.h"
#include "ui/features/ColorTask.h"

#include <QDialog>
#include <QTimer>

#include <vector>

class QLabel;
class QPushButton;
class QTreeWidget;

namespace loom::ui {

class TextileWorkspace;

/// Says which yarn makes which colour of the design visible, and takes the colours
/// of all picks and ends from the design accordingly.
class YarnColorsDialog final : public QDialog {
    Q_OBJECT

public:
    YarnColorsDialog(TextileWorkspace& workspace, DocumentState design, QWidget* parent);

    [[nodiscard]] const std::vector<YarnRule>& rules() const { return m_rules; }
    /// Belongs to rules() when the dialog was accepted.
    [[nodiscard]] const ThreadSelection& selection() const { return m_selection; }

private:
    void countColors();
    void showRules();
    void setRule(Rgba8 design, bool warp, int system, std::optional<Rgba8> yarn);
    [[nodiscard]] const YarnRule* ruleOf(Rgba8 design, bool warp) const;
    void showNote(const QString& text);
    void calculate();

    TextileWorkspace& m_workspace;
    DocumentState m_design;
    std::vector<Rgba8> m_colors; ///< of the design, the most frequent first
    std::vector<double> m_shares;
    std::vector<YarnRule> m_rules;
    ThreadSelection m_selection;
    QTreeWidget* m_table;
    QString m_skipped; ///< that the list is not complete
    QLabel* m_note;
    QPushButton* m_ok = nullptr;
    QTimer m_delay;
    ColorTask m_count;
    ColorTask m_task;
};

} // namespace loom::ui
