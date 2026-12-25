#pragma once

#include "application/DocumentSession.h"
#include "ui/features/ColorTask.h"

#include <QImage>
#include <QPointer>
#include <QTimer>
#include <QWidget>

namespace loom::ui {

class CanvasViewport;

/// The whole design in small, with a frame around the part that the canvas shows. A
/// press or a drag moves the canvas there, the wheel zooms it.
class OverviewPanel final : public QWidget {
    Q_OBJECT

public:
    explicit OverviewPanel(QWidget* parent = nullptr);

    /// Both are null when no document is open.
    void setView(DocumentSession* session, CanvasViewport* viewport);
    void designChanged(const DocumentChange& change);

    /// Where the design is drawn, and the frame, in the coordinates of this widget.
    [[nodiscard]] QRectF designRect() const;
    [[nodiscard]] QRectF frame() const;
    [[nodiscard]] const QImage& picture() const { return m_picture; }

    QSize sizeHint() const override { return {240, 200}; }

protected:
    void paintEvent(QPaintEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void showEvent(QShowEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;

private:
    void calculate();
    void goTo(QPointF position);

    QPointer<DocumentSession> m_session;
    QPointer<CanvasViewport> m_viewport;
    QImage m_picture; ///< of the current document; null until it has been calculated
    bool m_isStale = true;
    QTimer m_delay;
    ColorTask m_task;
};

} // namespace loom::ui
