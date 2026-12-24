#pragma once

#include "colorways/LibraryPalette.h"

#include <QDialog>

#include <array>
#include <optional>

class QCheckBox;
class QDoubleSpinBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QSpinBox;
class QTableWidget;
class QTableWidgetItem;

namespace loom::ui {

/// Edits one palette or colour book: its texts, and its colours by hex value,
/// RGB or Lab. Works on a copy; the caller stores result().
class PaletteLibraryEditor final : public QDialog {
    Q_OBJECT

public:
    /// `newColor` is what "Add" inserts first, normally the drawing colour.
    PaletteLibraryEditor(LibraryPalette palette, Rgba8 newColor, QWidget* parent = nullptr);
    [[nodiscard]] LibraryPalette result() const;

    void accept() override;

private:
    enum class Source { Hex, Rgb, Lab, Dialog };

    void fillTable();
    void fillRow(int row);
    void showColumns();
    void showColor(std::optional<Source> except = {});
    void setColor(Rgba8 color, Source source);
    void readCell(const QTableWidgetItem* item);
    void addColor();
    void removeColors();
    void move(int direction);
    void pickColor();
    [[nodiscard]] std::optional<std::size_t> currentIndex() const;

    LibraryPalette m_palette;
    Rgba8 m_newColor;
    bool m_loading = false;

    QLineEdit* m_name;
    QLineEdit* m_notes;
    QCheckBox* m_book;
    QTableWidget* m_table;
    QPushButton* m_swatch;
    QLineEdit* m_hex;
    std::array<QSpinBox*, 3> m_rgb;
    std::array<QDoubleSpinBox*, 3> m_lab;
    QLabel* m_hint;
    QPushButton* m_add;
    QPushButton* m_remove;
    QPushButton* m_up;
    QPushButton* m_down;
};

} // namespace loom::ui
