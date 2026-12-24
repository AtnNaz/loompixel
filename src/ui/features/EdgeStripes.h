#pragma once

#include "core/Geometry.h"

#include <QPointer>
#include <QWidget>

#include <optional>

namespace loom::ui {

class CanvasViewport;
class TextileWorkspace;

/// A strip at the left or the upper edge of the canvas that shows the colours of the
/// picks or ends beside the design. With several systems each has a lane of its own.
/// Dragging along the strip gives threads the drawing colour; the right button takes
/// the colour of a thread as drawing colour.
class EdgeStripes final : public QWidget {
    Q_OBJECT

public:
    /// `warp` tells which threads: ends are shown at the upper edge.
    EdgeStripes(TextileWorkspace& workspace, CanvasViewport& viewport, bool warp);

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void leaveEvent(QEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    struct Place {
        int system = 0;
        int line = 0;
    };
    void place();
    [[nodiscard]] int systems() const;
    [[nodiscard]] int lines() const;
    [[nodiscard]] std::optional<Place> placeAt(QPointF position, bool clamped) const;
    /// Position of a line of the design along the strip.
    [[nodiscard]] double positionOf(double line) const;

    TextileWorkspace& m_workspace;
    CanvasViewport& m_viewport;
    bool m_warp;
    std::optional<Place> m_from;
    std::optional<Place> m_to;
};

} // namespace loom::ui
