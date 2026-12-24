#pragma once

#include "application/EditorState.h"
#include "color_operations/ColorCounting.h"
#include "textile/JacquardJob.h"
#include "textile/TextileData.h"
#include "ui/features/ColorTask.h"

#include <QTimer>
#include <QWidget>

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

class QAction;
class QComboBox;
class QDoubleSpinBox;
class QFormLayout;
class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;
class QSpinBox;
class QTabWidget;
class QTreeWidget;
class QTreeWidgetItem;

namespace loom::ui {

class TextileWorkspace;
class ThreadSystemsEdit;

/// Groups of threads of one colour, in the order in which they repeat.
class ThreadSequenceEdit final : public QWidget {
    Q_OBJECT

public:
    /// `purpose` tells screen readers which threads these are.
    ThreadSequenceEdit(EditorState& editor, const QString& purpose, QWidget* parent = nullptr);

    [[nodiscard]] const std::vector<ThreadGroup>& sequence() const { return m_sequence; }
    /// Does not emit changed().
    void setSequence(const std::vector<ThreadGroup>& sequence);

Q_SIGNALS:
    void changed();

private:
    void showSequence(int row);
    void edit(std::vector<ThreadGroup> sequence, int row);

    EditorState& m_editor;
    std::vector<ThreadGroup> m_sequence;
    QListWidget* m_list;
    QSpinBox* m_count;
    QPushButton* m_remove;
};

/// Everything needed to weave the current design: cloth data, the weaves of its
/// colours, the limits of the machine and the technical check.
class JacquardPanel final : public QWidget {
    Q_OBJECT

public:
    enum Page { ClothPage, WeavesPage, MachinePage, CheckPage };

    explicit JacquardPanel(TextileWorkspace& workspace, QWidget* parent = nullptr);

    void showPage(Page page);
    /// Commands of the menu that are offered on the page with the findings.
    void addCheckAction(QAction* action);

Q_SIGNALS:
    void weaveEditRequested(const std::string& id);
    void findingActivated(const loom::Rect& threads);

protected:
    void showEvent(QShowEvent* event) override;

private:
    [[nodiscard]] QWidget* createClothPage();
    [[nodiscard]] QWidget* createWeavesPage();
    [[nodiscard]] QWidget* createMachinePage();
    [[nodiscard]] QWidget* createCheckPage();
    /// Connects a box with a field of the data; the value is written on every
    /// change and shown again by showData().
    void bindInteger(QSpinBox* box, const char* undoName, std::function<int&(TextileData&)> field);
    void bindReal(QDoubleSpinBox* box, const char* undoName, std::function<double&(TextileData&)> field);
    void showData();
    void showMachines();
    void showColors();
    void showJob();
    void countColors();
    void assignSelected();
    /// The weave of the first selected colour; the ground weave if it has none.
    [[nodiscard]] std::string selectedWeave() const;
    void editWeave(const std::string& id);
    void newCompound();
    void splitWeave();
    /// `assign` gives the weave to the selected colours. `weaves` replace those of
    /// the design if the compound weave needs further ones.
    void editCompound(CompoundWeave compound, bool assign, std::optional<std::vector<DesignWeave>> weaves = std::nullopt);
    void deleteCompound();
    void saveMachine();
    void deleteMachine();

    TextileWorkspace& m_workspace;
    std::vector<std::function<void(TextileData&)>> m_loaders; ///< show the values of the data
    bool m_loading = false;

    QLabel* m_problem = nullptr;
    QPushButton* m_reset = nullptr;
    QTabWidget* m_pages = nullptr;

    QLabel* m_repeat = nullptr;
    ThreadSystemsEdit* m_warp = nullptr;
    ThreadSystemsEdit* m_weft = nullptr;

    QComboBox* m_origin = nullptr;
    QTreeWidget* m_colors = nullptr;
    QLabel* m_colorNote = nullptr;
    QComboBox* m_weave = nullptr;
    ColorTask m_count;
    QTimer m_countDelay;
    bool m_countStale = true;
    ColorCounts m_counts;

    QComboBox* m_machines = nullptr;
    QLineEdit* m_machineName = nullptr;
    QPushButton* m_saveMachine = nullptr;
    QPushButton* m_deleteMachine = nullptr;

    QLabel* m_checkNote = nullptr;
    QTreeWidget* m_findings = nullptr;
    QWidget* m_checkButtons = nullptr;
    std::shared_ptr<const JacquardJob> m_shown; ///< whose findings are listed
};

} // namespace loom::ui
