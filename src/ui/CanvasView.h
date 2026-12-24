#pragma once

#include "application/DocumentSession.h"
#include "application/EditorState.h"
#include "tools/Tool.h"
#include "ui/CanvasSurface.h"

#include <QPointer>
#include <QWidget>

#include <memory>
#include <optional>

class QNativeGestureEvent;
class QScrollBar;

namespace loom::ui {

/// Draws the brush outline above the surface, repainting only around it.
class BrushOutline;

/// The area that shows the design and receives pointer input.
class CanvasViewport final : public QWidget {
    Q_OBJECT

public:
    CanvasViewport(DocumentSession& session, EditorState& editor, QWidget* parent = nullptr);
    ~CanvasViewport() override;

    [[nodiscard]] const ViewTransform& view() const { return m_scene.view; }
    [[nodiscard]] QString backendName() const { return m_surface->backendName(); }

    void zoomIn();
    void zoomOut();
    void setZoom(double zoom); ///< about the centre of the viewport
    void fitToWindow();
    void setOrigin(PointF deviceOrigin);

    [[nodiscard]] bool isInteracting() const { return m_interaction != nullptr; }
    /// Ends a running stroke and keeps it. Call before saving or closing.
    void finishInteraction();
    void cancelInteraction();

Q_SIGNALS:
    void viewChanged();
    /// The design pixel under the cursor, or nothing when outside the canvas.
    void hoveredPixelChanged(std::optional<loom::Point> pixel);
    void toolRefused(loom::ToolRefusal reason);
    void backendChanged();

protected:
    bool event(QEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void showEvent(QShowEvent* event) override;
    void hideEvent(QHideEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void leaveEvent(QEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void keyReleaseEvent(QKeyEvent* event) override;
    void focusOutEvent(QFocusEvent* event) override;

private:
    void createSurface();
    void updateViewportSize();
    void onDocumentChanged(const DocumentChange& change);
    void onViewChanged();
    void applyViewStyle();
    void updateCursor();
    void updateHover(QPointF position);
    void clearHover();
    void endPan();
    void updateOutline();
    bool handleGesture(QNativeGestureEvent* event);
    [[nodiscard]] PointF toDevice(QPointF logical) const;
    [[nodiscard]] bool panRequested() const { return m_spaceHeld || m_editor.tool() == ToolId::Hand; }

    DocumentSession& m_session;
    EditorState& m_editor;
    CanvasScene m_scene;
    std::unique_ptr<CanvasSurface> m_surface;
    BrushOutline* m_outline;
    std::unique_ptr<ToolInteraction> m_interaction;
    std::optional<QPointF> m_panAnchor; ///< last cursor position while panning
    Qt::MouseButton m_panButton = Qt::NoButton;
    std::optional<QPointF> m_cursor;
    std::optional<Point> m_hovered;
    bool m_spaceHeld = false;
    bool m_gpuFailed = false;
    bool m_fitted = false;
};

/// A viewport with scroll bars: the content of one document tab.
class CanvasView final : public QWidget {
    Q_OBJECT

public:
    CanvasView(DocumentSession& session, EditorState& editor, QWidget* parent = nullptr);

    [[nodiscard]] CanvasViewport& viewport() { return *m_viewport; }

private:
    void updateScrollBars();

    CanvasViewport* m_viewport;
    QScrollBar* m_horizontal;
    QScrollBar* m_vertical;
    bool m_updating = false;
};

} // namespace loom::ui
