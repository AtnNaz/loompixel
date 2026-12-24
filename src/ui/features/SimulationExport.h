#pragma once

#include "core/Result.h"
#include "operations/Operation.h"
#include "ui/features/SimulationDesign.h"

#include <QDialog>
#include <QString>

#include <memory>

class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QSpinBox;

namespace loom::ui {

struct SimulationExport {
    std::shared_ptr<const SimulationDesign> design;
    simulation::Settings settings;
    Rect area;          ///< of the endless picture at `scale`
    double scale = 1.0; ///< pixels per millimetre
    QString path;       ///< *.png, *.tif or *.tiff
};

/// Largest picture that can be exported, in pixels: about 1 GB while it is made.
inline constexpr std::int64_t kMaxSimulationPixels = std::int64_t{16384} * 16384;
inline constexpr int kMaxSimulationSide = 32768;

/// Draws and writes the picture; the file states the physical size. An existing
/// file survives a failure. Call it on a worker thread.
[[nodiscard]] Status exportSimulation(const SimulationExport& request, const OperationContext& context);

/// Asks what to export, how large, and where to.
class SimulationExportDialog final : public QDialog {
    Q_OBJECT

public:
    /// `visible` is the part on screen, at `scale`.
    SimulationExportDialog(std::shared_ptr<const simulation::SurfaceSimulation> outline, const Rect& visible, double scale,
                           const QString& path, QWidget* parent = nullptr);

    /// Complete but for the design and the settings.
    [[nodiscard]] SimulationExport request() const;
    void done(int result) override;

private:
    [[nodiscard]] Rect areaAt(double scale) const;
    void scaleEdited();
    void widthEdited();
    void updateSummary();

    std::shared_ptr<const simulation::SurfaceSimulation> m_outline;
    Rect m_visible;
    double m_visibleScale;
    QString m_confirmed; ///< a file the user has agreed to replace
    QComboBox* m_part;
    QDoubleSpinBox* m_scale;
    QSpinBox* m_width;
    QLabel* m_summary;
    QLineEdit* m_path;
    QPushButton* m_accept;
};

} // namespace loom::ui
