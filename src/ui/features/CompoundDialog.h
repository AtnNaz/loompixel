#pragma once

#include "textile/CompoundWeave.h"
#include "textile/LiftPlan.h"
#include "textile/TextileData.h"

#include <QDialog>

#include <optional>
#include <vector>

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QSpinBox;
class QTableWidget;

namespace loom::ui {

class SectionView;
class TextileWorkspace;

/// Edits a compound weave: how every warp system crosses every weft system. Shows
/// the cloth that it makes from the front, from the back and in section.
class CompoundDialog final : public QDialog {
    Q_OBJECT

public:
    /// `compound` must suit the systems of the current design. `weaves` take the
    /// place of those of the design.
    CompoundDialog(TextileWorkspace& workspace, CompoundWeave compound, QWidget* parent,
                   std::optional<std::vector<DesignWeave>> weaves = std::nullopt);

    /// The data with the compound weave, and with base weaves taken from the library.
    [[nodiscard]] const TextileData& data() const { return m_data; }
    [[nodiscard]] const CompoundWeave& compound() const { return m_compound; }

private:
    [[nodiscard]] QWidget* createCrossing();
    [[nodiscard]] QWidget* createBuilder();
    void showTable();
    void showCrossing();
    void changeCrossing();
    void build();
    void refresh();

    TextileWorkspace& m_workspace;
    TextileData m_data;
    CompoundWeave m_compound;
    int m_warp = 0; ///< crossing that is edited
    int m_weft = 0;
    bool m_loading = false;

    QLineEdit* m_name;
    QTableWidget* m_table;
    QLabel* m_crossing;
    QComboBox* m_weave;
    QSpinBox* m_shiftEnds;
    QSpinBox* m_shiftPicks;
    QCheckBox* m_inverted;
    QComboBox* m_look;
    QLabel* m_picture;
    QComboBox* m_cut;
    SectionView* m_section;
    QLabel* m_note;
    QPushButton* m_ok;
};

} // namespace loom::ui
