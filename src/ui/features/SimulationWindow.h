#pragma once

#include "application/DocumentSession.h"
#include "simulation/Material.h"
#include "ui/features/SimulationMaterials.h"

#include <QPointer>
#include <QString>
#include <QTimer>
#include <QWidget>

#include <atomic>
#include <cstdint>
#include <memory>
#include <optional>

class QCheckBox;
class QComboBox;
class QLabel;
class QProgressBar;
class QPushButton;
class QToolButton;

namespace loom::ui {

class FeatureHost;
class LightDial;
class ParamForm;
enum class SimulatedAs;
class SimulationDesign;
class SimulationView;

/// Shows one open design as carpet or cloth. The design itself is never changed.
class SimulationWindow final : public QWidget {
    Q_OBJECT

public:
    SimulationWindow(FeatureHost& host, DocumentSession& session);
    ~SimulationWindow() override;

    [[nodiscard]] const DocumentSession* session() const { return m_session; }
    [[nodiscard]] SimulationView& view() { return *m_view; }
    [[nodiscard]] bool isExporting() const { return m_export != nullptr; }

protected:
    void closeEvent(QCloseEvent* event) override;

private:
    [[nodiscard]] QWidget* createBar();
    [[nodiscard]] QWidget* createControls();
    [[nodiscard]] QWidget* createStatus();

    void onDesignChanged(const DocumentChange& change);
    /// Hands the present design to the view.
    void showDesign();
    void listColorways();
    /// Offers what the design has data for.
    /// Returns true if what was shown is not possible any more.
    bool listStructures();
    [[nodiscard]] SimulatedAs chosenStructure() const;
    void listMaterials(const std::string& current);
    void chooseMaterial();
    void saveMaterial(bool asNew);
    void deleteMaterial();
    void applyForms();
    void updateControls();
    void updateZoom();
    void updateProgress();
    void exportPicture();
    void loadSettings();
    void storeSettings() const;

    FeatureHost& m_host;
    QPointer<DocumentSession> m_session;
    SimulationMaterials m_materials;
    simulation::Settings m_settings;

    SimulationView* m_view;
    QLabel* m_zoom = nullptr;
    QToolButton* m_flat = nullptr;
    QComboBox* m_colors = nullptr;
    QComboBox* m_structure = nullptr;
    QLabel* m_structureNote = nullptr;
    QCheckBox* m_repeats = nullptr;
    QCheckBox* m_live = nullptr;
    QPushButton* m_refreshNow = nullptr;
    ParamForm* m_construction = nullptr;
    QComboBox* m_material = nullptr;
    QToolButton* m_saveMaterial = nullptr;
    QToolButton* m_deleteMaterial = nullptr;
    QToolButton* m_resetMaterial = nullptr;
    ParamForm* m_materialForm = nullptr;
    LightDial* m_dial = nullptr;
    ParamForm* m_light = nullptr;
    QLabel* m_message = nullptr;
    QProgressBar* m_progress = nullptr;
    QPushButton* m_exportButton = nullptr;
    QPushButton* m_stopExport = nullptr;

    QTimer m_refresh;
    bool m_outdated = false;
    /// What has changed since the view got the design; null if more than pixels.
    std::optional<Rect> m_changed;

    /// Shared with the worker, which may outlive this window.
    struct ExportState {
        std::atomic<bool> cancelled{false};
        std::atomic<int> permille{0};
    };
    std::shared_ptr<ExportState> m_export; ///< set while an export runs
    QTimer m_exportTimer;
    QString m_exportResult; ///< of the last one, for the status line
};

} // namespace loom::ui
