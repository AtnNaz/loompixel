#pragma once

#include "application/DocumentSession.h"

#include <QPointer>
#include <QWidget>

class QComboBox;
class QDoubleSpinBox;
class QLabel;

namespace loom::ui {

/// Pixel size, density and resulting physical size of the current design.
class DesignPanel final : public QWidget {
    Q_OBJECT

public:
    explicit DesignPanel(QWidget* parent = nullptr);
    void setSession(DocumentSession* session);
    /// Applies a density that was typed but not confirmed with Enter yet.
    void commitPendingEdits();

private:
    void refresh();
    void applyDensityX();
    void applyDensityY();
    void applyUnit();

    QPointer<DocumentSession> m_session;
    QLabel* m_pixels;
    QDoubleSpinBox* m_densityX;
    QDoubleSpinBox* m_densityY;
    QComboBox* m_unit;
    QLabel* m_physicalWidth;
    QLabel* m_physicalHeight;
    QLabel* m_layers;
};

/// Fills a combo box with every length unit; each item's data is the LengthUnit.
void addLengthUnits(QComboBox& combo);
/// Densities are shown per inch for inches and per centimetre for metric units.
[[nodiscard]] double densityFactor(LengthUnit unit); ///< multiply px/inch by this
[[nodiscard]] QString densitySuffix(LengthUnit unit);
[[nodiscard]] QString formatLength(double value, LengthUnit unit);

} // namespace loom::ui
