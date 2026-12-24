#pragma once

#include "textile/TextileData.h"

#include <QWidget>

#include <functional>
#include <string>
#include <vector>

class QComboBox;
class QDoubleSpinBox;
class QLineEdit;
class QToolButton;

namespace loom::ui {

class TextileWorkspace;
class ThreadSequenceEdit;

/// The warp or the weft systems of a cloth: names, densities, colours and the order
/// of their threads. One system at a time is shown; most cloths have only one.
class ThreadSystemsEdit final : public QWidget {
    Q_OBJECT

public:
    ThreadSystemsEdit(TextileWorkspace& workspace, bool warp, QWidget* parent = nullptr);

    void showData();

private:
    [[nodiscard]] int current() const;
    [[nodiscard]] int count() const;
    [[nodiscard]] ThreadSystem system(int index) const;
    [[nodiscard]] const SystemOrder& order() const;
    /// Changes the system that is shown.
    void edit(const char* undoName, const std::function<void(std::string& name, std::vector<ThreadGroup>& colors)>& change);
    void applyOrder();
    void applyDensity(double value);

    TextileWorkspace& m_workspace;
    bool m_warp;
    bool m_loading = false;
    QComboBox* m_systems;
    QToolButton* m_remove;
    QWidget* m_details; ///< only with several systems
    QLineEdit* m_name;
    QDoubleSpinBox* m_density;
    QLineEdit* m_order;
    ThreadSequenceEdit* m_colors;
};

/// The name of a system, or its number if it has none.
[[nodiscard]] QString systemLabel(const TextileData& data, bool warp, int index);

} // namespace loom::ui
