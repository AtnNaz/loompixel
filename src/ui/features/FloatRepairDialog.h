#pragma once

#include "textile/FloatRepair.h"
#include "textile/JacquardJob.h"
#include "ui/features/ColorTask.h"

#include <QDialog>
#include <QTimer>

#include <memory>
#include <optional>
#include <vector>

class QCheckBox;
class QLabel;
class QListWidget;
class QPushButton;
class QSpinBox;
class QTreeWidget;

namespace loom::ui {

class PlanView;
class TextileWorkspace;

/// Shortens floats by further binding points and shows the cloth before and after.
class FloatRepairDialog final : public QDialog {
    Q_OBJECT

public:
    using JobPtr = std::shared_ptr<const JacquardJob>;
    /// `job` must belong to `design`.
    FloatRepairDialog(TextileWorkspace& workspace, DocumentState design, JobPtr job, QWidget* parent);

    [[nodiscard]] const std::vector<BindingPoint>& points() const { return m_points; }
    /// All added points are to be taken out of the design instead.
    [[nodiscard]] bool removesAll() const { return m_removeAll; }

private:
    struct Outcome {
        Repair repair;
        PlanFloats found; ///< with the limits as they are now
        JobPtr after;
    };
    [[nodiscard]] FloatLimits limits() const;
    [[nodiscard]] std::vector<Float> chosen() const; ///< the ticked ones
    void changed();
    void listColors();
    void calculate();
    void showOutcome(Outcome outcome);
    void showSide();

    TextileWorkspace& m_workspace;
    DocumentState m_design;
    JobPtr m_before;
    JobPtr m_after;
    std::vector<BindingPoint> m_points;
    std::vector<Float> m_listed; ///< floats in the list, row by row
    std::optional<std::vector<Float>> m_used; ///< what the last calculation was to repair; nothing: all
    bool m_removeAll = false;
    bool m_loading = false;

    QSpinBox* m_limits[4];
    QCheckBox* m_all;
    QTreeWidget* m_floats;
    QListWidget* m_colors;
    QCheckBox* m_selection;
    PlanView* m_view;
    QPushButton* m_original;
    QLabel* m_note;
    QPushButton* m_ok = nullptr;
    QTimer m_delay;
    ColorTask m_count;
    ColorTask m_task;
};

} // namespace loom::ui
