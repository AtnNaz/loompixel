#pragma once

#include "colors/Palette.h"
#include "colorways/ColorVariations.h"
#include "colorways/ColorwayExport.h"

#include <QDialog>
#include <QString>

#include <vector>

class QCheckBox;
class QComboBox;
class QFormLayout;
class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;
class QSpinBox;

namespace loom::ui {

/// Chooses how to make new colourways and shows their colours at once.
class ColorwayGenerateDialog final : public QDialog {
    Q_OBJECT

public:
    /// `base` is varied. `palettes` are offered as sources of colours.
    ColorwayGenerateDialog(std::vector<ColorMapping> base, const QString& baseName, std::vector<Palette> palettes,
                           QWidget* parent = nullptr);
    [[nodiscard]] const std::vector<std::vector<ColorMapping>>& results() const { return m_results; }

private:
    void regenerate();

    std::vector<ColorMapping> m_base;
    std::vector<Palette> m_palettes;
    std::vector<std::vector<ColorMapping>> m_results;
    QFormLayout* m_form;
    QComboBox* m_method;
    QSpinBox* m_count;
    QSpinBox* m_strength;
    QComboBox* m_palette;
    QSpinBox* m_seed;
    QListWidget* m_preview;
    QLabel* m_problem;
    QPushButton* m_accept;
};

/// Chooses which pictures to write and where.
class ColorwayExportDialog final : public QDialog {
    Q_OBJECT

public:
    ColorwayExportDialog(const DocumentState& state, const QString& baseName, const QString& directory,
                         QWidget* parent = nullptr);
    /// Complete but for the design itself.
    [[nodiscard]] ColorwayExport request() const;

    void done(int result) override;

private:
    void updateButtons();

    QString m_baseName;
    std::vector<Colorway> m_colorways;
    QListWidget* m_list;
    QCheckBox* m_images;
    QCheckBox* m_sheet;
    QSpinBox* m_size;
    QLineEdit* m_directory;
    QPushButton* m_accept;
};

} // namespace loom::ui
