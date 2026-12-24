#pragma once

#include "color_operations/ColorCounting.h"
#include "operations/Parameters.h"
#include "ui/features/ColorTask.h"

#include <QDialog>
#include <QTimer>

#include <cstdint>
#include <memory>
#include <vector>

class QCheckBox;
class QComboBox;
class QLabel;
class QPushButton;
class QSpinBox;
class QTableWidget;

namespace loom::ui {

class ColorReductionView;
class FeatureHost;

/// Chooses a small palette for a design, lets the user edit it and shows the
/// result beside the original. Works on a snapshot: nothing changes until the
/// caller runs "colors.reduce" with parameters().
class ColorReductionDialog final : public QDialog {
    Q_OBJECT

public:
    /// One colour of the palette. Pixels most similar to `match` are written as
    /// `output`: different after the user changed or merged colours.
    struct Entry {
        Rgba8 match;
        Rgba8 output;
        bool locked = false;
        std::uint64_t pixels = 0; ///< with this output colour in the result
    };

    ColorReductionDialog(FeatureHost& host, const DocumentState& state, QWidget* parent = nullptr);
    ~ColorReductionDialog() override;

    /// The palette is given explicitly, so that a macro repeats exactly this.
    [[nodiscard]] ParamSet parameters() const;
    [[nodiscard]] const std::vector<Entry>& entries() const { return m_entries; }
    [[nodiscard]] const ColorReductionView& before() const { return *m_beforeView; }
    [[nodiscard]] const ColorReductionView& after() const { return *m_afterView; }

private:
    struct Outcome {
        std::shared_ptr<const ColorCounts> original;
        std::vector<Entry> entries;
        std::shared_ptr<const DocumentState> state;
        std::size_t colors = 0;
    };

    QWidget* createOptions();
    QWidget* createPalette();
    void scheduleGenerate();
    void scheduleApply();
    void calculate();
    void show(Outcome outcome);
    void showEntries();
    void updateButtons();
    [[nodiscard]] std::vector<std::size_t> selectedRows() const;
    void changeSelected();
    void mergeSelected();
    void setLocked(std::size_t row, bool locked);

    FeatureHost& m_host;
    std::shared_ptr<const DocumentState> m_state;
    std::shared_ptr<const ColorCounts> m_counts; ///< of the layers chosen, once known
    std::vector<Entry> m_entries;
    bool m_generate = true; ///< the palette itself is out of date
    bool m_ready = false;   ///< m_entries and the view match the options

    ColorReductionView* m_beforeView;
    ColorReductionView* m_afterView;
    QLabel* m_beforeTitle;
    QLabel* m_afterTitle;
    QLabel* m_problem;
    QComboBox* m_method = nullptr;
    QComboBox* m_preset = nullptr;
    QSpinBox* m_count = nullptr;
    QCheckBox* m_existing = nullptr;
    QComboBox* m_dithering = nullptr;
    QCheckBox* m_stray = nullptr;
    QCheckBox* m_hardTransparency = nullptr;
    QComboBox* m_layers = nullptr;
    QCheckBox* m_updatePalette = nullptr;
    QTableWidget* m_table = nullptr;
    QPushButton* m_change = nullptr;
    QPushButton* m_merge = nullptr;
    QPushButton* m_apply = nullptr;
    QTimer m_delay;
    ColorTask m_task;
};

} // namespace loom::ui
