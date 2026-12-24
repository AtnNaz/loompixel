#pragma once

#include "pattern_fill/Weave.h"

#include <QDialog>

#include <optional>

class QCheckBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QSpinBox;

namespace loom::ui {

class WeaveRepeatView;

/// Makes a weave from the usual way of writing one down: the first pick and a step.
class WeaveGenerator final : public QDialog {
    Q_OBJECT

public:
    explicit WeaveGenerator(QWidget* parent);

    [[nodiscard]] const std::optional<Weave>& weave() const { return m_weave; }
    /// Such as "3/1 1/3, step 1".
    [[nodiscard]] QString name() const;

private:
    void calculate();

    std::optional<Weave> m_weave;
    QLineEdit* m_firstPick;
    QSpinBox* m_step;
    QCheckBox* m_pointedEnds;
    QCheckBox* m_pointedPicks;
    WeaveRepeatView* m_view;
    QLabel* m_note;
    QPushButton* m_ok = nullptr;
};

} // namespace loom::ui
