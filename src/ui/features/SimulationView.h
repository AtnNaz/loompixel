#pragma once

#include "simulation/SurfaceSimulation.h"
#include "ui/features/SimulationDesign.h"

#include <QElapsedTimer>
#include <QHash>
#include <QImage>
#include <QPoint>
#include <QPointF>
#include <QString>
#include <QThreadPool>
#include <QTimer>
#include <QWidget>

#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

class QPainter;

namespace loom::ui {

/// Shows a simulation at screen resolution. Only what can be seen is drawn, in
/// tiles on a worker thread, first roughly and then with every tuft. Finished
/// tiles are kept while the view moves.
class SimulationView final : public QWidget {
    Q_OBJECT

public:
    explicit SimulationView(QWidget* parent = nullptr);
    ~SimulationView() override;

    /// `changed` is the part of the design that differs from the one before, if
    /// nothing else does; the rest of the picture then stays.
    void setDesign(std::shared_ptr<const SimulationDesign> design, const std::optional<Rect>& changed = std::nullopt);
    [[nodiscard]] const std::shared_ptr<const SimulationDesign>& design() const { return m_design; }
    void setSettings(const simulation::Settings& settings);
    [[nodiscard]] const simulation::Settings& settings() const { return m_settings; }
    /// Shows the plain design instead, at the same place and size.
    void setFlat(bool flat);
    [[nodiscard]] bool isFlat() const { return m_flat; }

    /// Screen pixels per millimetre.
    [[nodiscard]] double scale() const { return m_scale; }
    /// Screen pixels per tuft or yarn.
    [[nodiscard]] double tuftPixels() const;
    [[nodiscard]] bool showsTufts() const;
    void setScale(double scale);
    void zoomIn();
    void zoomOut();
    void fitToView();
    /// Large enough to see how single tufts are made.
    void zoomToTufts();

    /// The part of the endless picture that is on screen, in screen pixels.
    [[nodiscard]] Rect visiblePicture() const;
    [[nodiscard]] const std::shared_ptr<const simulation::SurfaceSimulation>& outline() const { return m_outline; }

    [[nodiscard]] bool isDrawing() const { return m_cancelled != nullptr; }
    /// Why the last picture could not be drawn; empty if it could.
    [[nodiscard]] const QString& failure() const { return m_failure; }
    /// Nothing is missing any more, neither tufts nor recent changes.
    [[nodiscard]] bool isComplete() const;
    /// Part of the visible picture that is complete, 0..1.
    [[nodiscard]] double completeness() const;

    [[nodiscard]] QSize sizeHint() const override { return {820, 620}; }

Q_SIGNALS:
    void viewChanged();
    /// A tile was finished, or drawing began or ended.
    void progressChanged();

protected:
    void paintEvent(QPaintEvent* event) override;
    void showEvent(QShowEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void updateLayout();
    void wheelEvent(QWheelEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;

private:
    enum class Quality { None, Rough, Final };
    struct Tile {
        QImage image;
        Quality quality = Quality::None;
        std::uint64_t version = 0; ///< of the design and settings it shows
    };
    using Tiles = QHash<QPoint, Tile>;
    struct Job;

    [[nodiscard]] Size deviceSize() const;
    [[nodiscard]] Tiles& tiles() { return m_tiles[m_flat ? 1 : 0]; }
    [[nodiscard]] const Tiles& tiles() const { return m_tiles[m_flat ? 1 : 0]; }
    [[nodiscard]] std::vector<QPoint> visibleTiles() const;
    [[nodiscard]] bool isFinal(QPoint tile) const;
    [[nodiscard]] double fittingScale() const; ///< shows everything
    void changeScale(double scale, QPointF anchor);
    void moveTo(QPointF origin);
    void constrain();
    /// Keeps what is on screen as a stand-in until new tiles arrive.
    void keepPicture();
    void drawPrevious(QPainter& painter) const;
    void updateOutline();
    void forgetPictures();

    /// Something is missing: draws it now, or after the running job.
    void requestTiles(bool stopNow = false);
    void startJob();
    void accept(std::uint64_t scaleId, std::uint64_t version, bool flat, QPoint tile, const QImage& image, bool final);
    void finishJob(const QString& error);

    std::shared_ptr<const SimulationDesign> m_design;
    std::shared_ptr<const simulation::SurfaceSimulation> m_outline;
    simulation::Settings m_settings;
    std::uint64_t m_version = 1;
    std::uint64_t m_scaleId = 1;
    std::array<Tiles, 2> m_tiles; ///< simulated and flat
    bool m_flat = false;

    double m_scale = 1.0;
    QPointF m_origin; ///< whole screen pixels: where the design's corner is
    bool m_fitted = true;
    std::optional<QPointF> m_panAnchor;

    QImage m_previous; ///< the screen before the last change of scale
    QPointF m_previousOrigin;
    double m_previousScale = 1.0;

    std::shared_ptr<std::atomic<bool>> m_cancelled; ///< set while a job runs
    QElapsedTimer m_jobTime;
    QTimer m_restart;
    bool m_again = false;
    QString m_failure; ///< nothing is drawn until something changes
    QThreadPool m_pool; ///< last, so that it is destroyed first
};

} // namespace loom::ui
