#pragma once

#include "document/DocumentState.h"
#include "ui/CanvasSurface.h"

#include <QWidget>

#include <memory>
#include <optional>

namespace loom::ui {

/// Shows a design state without its document. The wheel zooms and dragging
/// pans; views linked by viewMoved() and follow() stay together.
class ColorReductionView final : public QWidget {
    Q_OBJECT

public:
    explicit ColorReductionView(const ViewStyle& style, QWidget* parent = nullptr);
    ~ColorReductionView() override;

    /// Keeps zoom and position if the canvas size is the same.
    void setState(std::shared_ptr<const DocumentState> state);
    [[nodiscard]] const DocumentState* state() const { return m_state.get(); }
    [[nodiscard]] const ViewTransform& view() const { return m_scene.view; }

    void fit();
    void setZoom(double zoom); ///< about the centre
    /// Takes over zoom and position without reporting it.
    void follow(const ColorReductionView& other);

Q_SIGNALS:
    void viewMoved();

protected:
    void resizeEvent(QResizeEvent* event) override;
    void updateLayout();
    void wheelEvent(QWheelEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;

private:
    void changed();

    std::shared_ptr<const DocumentState> m_state;
    CanvasScene m_scene;
    std::unique_ptr<CanvasSurface> m_surface;
    std::optional<QPointF> m_dragged;
    bool m_fitted = true; ///< until the user zooms or pans
};

} // namespace loom::ui
