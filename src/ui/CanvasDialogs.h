#pragma once

#include "document/DocumentState.h"
#include "rendering/ViewStyle.h"

#include <QDialog>

class QButtonGroup;
class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QSpinBox;

namespace loom::ui {

class NewDesignDialog final : public QDialog {
    Q_OBJECT

public:
    explicit NewDesignDialog(QWidget* parent = nullptr);
    [[nodiscard]] DocumentState createState() const;

private:
    void updateSummary();
    [[nodiscard]] LengthUnit unit() const;

    QSpinBox* m_width;
    QSpinBox* m_height;
    QComboBox* m_unit;
    QDoubleSpinBox* m_densityX;
    QDoubleSpinBox* m_densityY;
    QComboBox* m_background;
    QLabel* m_summary;
    LengthUnit m_shownUnit = LengthUnit::Centimeter;
};

/// Asks for a new canvas size and for the edge or corner that stays in place.
class CanvasSizeDialog final : public QDialog {
    Q_OBJECT

public:
    explicit CanvasSizeDialog(Size current, QWidget* parent = nullptr);
    [[nodiscard]] Size newSize() const;
    [[nodiscard]] Point contentOffset() const;

private:
    Size m_current;
    QSpinBox* m_width;
    QSpinBox* m_height;
    QButtonGroup* m_anchor; ///< ids 0..8, row by row
    QLabel* m_warning;
};

class GridSettingsDialog final : public QDialog {
    Q_OBJECT

public:
    explicit GridSettingsDialog(const ViewStyle& style, QWidget* parent = nullptr);
    [[nodiscard]] ViewStyle style() const;

private:
    ViewStyle m_style;
    QCheckBox* m_pixelVisible;
    QCheckBox* m_majorVisible;
    QSpinBox* m_spacingX;
    QSpinBox* m_spacingY;
};

} // namespace loom::ui
