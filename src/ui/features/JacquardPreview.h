#pragma once

#include "textile/ClothView.h"
#include "textile/JacquardJob.h"
#include "textile/PlanRenderer.h"

#include <QAbstractScrollArea>
#include <QTimer>
#include <QWidget>

#include <memory>
#include <optional>
#include <vector>

class QComboBox;
class QLabel;

namespace loom::ui {

class SectionView;
class TextileWorkspace;

/// Shows a lift plan or the cloth it makes at any scale. Drag to move, turn the
/// wheel to zoom. Computes only what is visible.
class PlanView final : public QAbstractScrollArea {
    Q_OBJECT

public:
    explicit PlanView(QWidget* parent = nullptr);

    /// The same scale and position stay if the plan keeps its size.
    void setJob(std::shared_ptr<const JacquardJob> job);
    void setLook(PlanLook look);
    [[nodiscard]] PlanScale scale() const { return m_scale; }
    void setScale(PlanScale scale); ///< about the middle of the view
    void fit();
    /// Frames some threads and moves them into the middle.
    void showPlace(const Rect& threads);
    /// Crossings that get a dot as soon as threads are large enough.
    void setMarks(std::vector<Point> threads);
    /// The thread crossing at a position of the viewport.
    [[nodiscard]] std::optional<Point> threadsAt(QPointF position) const;
    [[nodiscard]] QPointF positionOf(Point threads) const; ///< middle of the crossing

Q_SIGNALS:
    void scaleChanged();
    void hovered(std::optional<loom::Point> threads);
    void clicked(loom::Point threads);
    /// With the control key: the mark of this crossing is to change.
    void toggled(loom::Point threads);

protected:
    void paintEvent(QPaintEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void updateLayout();
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    bool viewportEvent(QEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;

private:
    // Everything here is in device pixels, so that threads stay sharp.
    [[nodiscard]] double pixelRatio() const { return devicePixelRatioF(); }
    [[nodiscard]] QSize room() const;
    /// Threads that a square of the picture stands for: single ones, or cells of a
    /// cloth with several systems. The back is seen mirrored.
    [[nodiscard]] Size units() const;
    [[nodiscard]] Rect unitsOf(const Rect& threads) const;
    [[nodiscard]] bool isLayered() const { return m_cloth && m_look != PlanLook::Lift; }
    [[nodiscard]] Size imageSize() const;
    [[nodiscard]] QPoint origin() const; ///< of the viewport within the picture
    void updateScrollBars();
    void scaleAbout(PlanScale scale, QPointF anchor);
    void moveTo(double x, double y);

    std::shared_ptr<const JacquardJob> m_job;
    std::unique_ptr<PlanRenderer> m_renderer;
    std::unique_ptr<ClothView> m_cloth; ///< only with several thread systems
    PlanLook m_look = PlanLook::Cloth;
    PlanScale m_scale;
    bool m_fitted = true;
    std::optional<Rect> m_place;
    std::vector<Point> m_marks;
    std::optional<QPointF> m_drag;
    QPointF m_press;
    int m_wheel = 0; ///< turned, but not yet a whole step
};

/// The window around it. Follows changes of the design while it is open.
class JacquardPreviewWindow final : public QWidget {
    Q_OBJECT

public:
    JacquardPreviewWindow(TextileWorkspace& workspace, QWidget* parent);

    [[nodiscard]] PlanView& view() { return *m_view; }

private:
    void refresh();
    void showHovered(std::optional<Point> threads);
    void showSection();

    TextileWorkspace& m_workspace;
    PlanView* m_view;
    QComboBox* m_cut;
    SectionView* m_section;
    Point m_place; ///< threads at which the cloth is cut
    QLabel* m_zoom;
    QLabel* m_status;
    QTimer m_delay;
};

} // namespace loom::ui
