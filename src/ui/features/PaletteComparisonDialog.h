#pragma once

#include "colors/Palette.h"

#include <QDialog>
#include <QString>

#include <vector>

class QComboBox;
class QLabel;
class QTableWidget;

namespace loom::ui {

/// Lists, for each colour of one palette, the most similar one of another.
class PaletteComparisonDialog final : public QDialog {
    Q_OBJECT

public:
    struct Choice {
        QString name;
        Palette palette;
    };

    /// Compares the first two choices to begin with.
    explicit PaletteComparisonDialog(std::vector<Choice> choices, QWidget* parent = nullptr);
    void addChoice(Choice choice);

private:
    void compare();

    std::vector<Choice> m_choices;
    QComboBox* m_first;
    QComboBox* m_second;
    QTableWidget* m_table;
    QLabel* m_summary;
};

} // namespace loom::ui
