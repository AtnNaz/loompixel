#include "ui/CanvasView.h"

#include <QGridLayout>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QNativeGestureEvent>
#include <QPainter>
#include <QPainterPath>
#include <QScrollBar>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>

namespace loom::ui {

// ------------------------------------------------------------- BrushOutline

class BrushOutline final : public QWidget {
public:
    explicit BrushOutline(QWidget* parent) : QWidget(parent)
    {
        setAttribute(Qt::WA_TransparentForMouseEvents);
        setAttribute(Qt::WA_NoSystemBackground);
        setFocusPolicy(Qt::NoFocus);
    }

    /// `path` in logical widget coordinates; an empty path hides the outline.
    void setPath(const QPainterPath& path)
    {
        if (path == m_path)
            return;
        const auto dirty = [](const QPainterPath& p) {
            return p.isEmpty() ? QRect() : p.boundingRect().toAlignedRect().adjusted(-2, -2, 2, 2);
        };
        update(dirty(m_path));
        m_path = path;
        update(dirty(m_path));
    }

protected:
    void paintEvent(QPaintEvent*) override
    {
        if (m_path.isEmpty())
            return;
        QPainter painter(this);
        // Two tones stay visible on every design colour.
        QPen pen(QColor(0, 0, 0, 200));
        pen.setCosmetic(true);
        painter.setPen(pen);
        painter.drawPath(m_path);
        pen.setColor(QColor(255, 255, 255, 230));
        pen.setDashPattern({3, 3});
        painter.setPen(pen);
        painter.drawPath(m_path);
    }

private:
    QPainterPath m_path;
};

// ----------------------------------------------------------- CanvasViewport

CanvasViewport::CanvasViewport(DocumentSession& session, EditorState& editor, QWidget* parent)
    : QWidget(parent), m_session(session), m_editor(editor), m_outline(new BrushOutline(this))
{
    setMouseTracking(true);
    setFocusPolicy(Qt::StrongFocus);
    setAttribute(Qt::WA_OpaquePaintEvent);
    setMinimumSize(64, 64);

    m_scene.pyramid.setSource(&session.document().state());
    m_scene.view.setCanvas(session.document().size());
    applyViewStyle();
    createSurface();
    updateCursor();

    connect(&session, &DocumentSession::changed, this, &CanvasViewport::onDocumentChanged);
    connect(&editor, &EditorState::viewStyleChanged, this, [this] {
        applyViewStyle();
        m_surface->refresh();
    });
    connect(&editor, &EditorState::toolChanged, this, [this] {
        finishInteraction();
        updateCursor();
        updateOutline();
    });
    connect(&editor, &EditorState::brushTipChanged, this, &CanvasViewport::updateOutline);
    connect(&editor, &EditorState::gpuEnabledChanged, this, [this] {
        m_gpuFailed = false;
        createSurface();
    });
}

CanvasViewport::~CanvasViewport()
{
    // The surface uses m_scene, so it has to go before QWidget deletes children.
    m_interaction.reset();
    m_surface.reset();
}

void CanvasViewport::createSurface()
{
    m_surface.reset();
    if (m_editor.gpuEnabled() && !m_gpuFailed) {
        m_surface = createGpuSurface(m_scene, this, [this] {
            m_gpuFailed = true;
            createSurface();
        });
    } else {
        m_surface = createCpuSurface(m_scene, this);
    }
    m_surface->widget()->setGeometry(rect());
    m_surface->widget()->show();
    m_outline->raise();
    m_surface->refresh();
    Q_EMIT backendChanged();
}

void CanvasViewport::applyViewStyle()
{
    m_scene.style = m_editor.viewStyle();
    m_scene.style.checkerCell = std::max(1, static_cast<int>(std::lround(8.0 * devicePixelRatioF())));
}

PointF CanvasViewport::toDevice(QPointF logical) const
{
    const double scale = devicePixelRatioF();
    return {logical.x() * scale, logical.y() * scale};
}

void CanvasViewport::updateViewportSize()
{
    const double scale = devicePixelRatioF();
    // The size QRhiWidget and the backing store use for this widget.
    m_scene.view.setViewport({static_cast<int>(std::lround(width() * scale)),
                              static_cast<int>(std::lround(height() * scale))});
    m_surface->widget()->setGeometry(rect());
    m_outline->setGeometry(rect());
    applyViewStyle();
    onViewChanged();
}

void CanvasViewport::onViewChanged()
{
    m_surface->refresh();
    if (m_cursor)
        updateHover(*m_cursor);
    updateOutline();
    Q_EMIT viewChanged();
}

void CanvasViewport::onDocumentChanged(const DocumentChange& change)
{
    if (change.canvasSize) {
        m_scene.pyramid.invalidateAll();
        m_scene.view.setCanvas(m_session.document().size());
        onViewChanged();
    } else if (!change.pixels.isEmpty()) {
        m_scene.pyramid.invalidate(change.pixels);
        m_surface->refreshRegion(m_scene.view.deviceRegion(change.pixels));
    }
}

void CanvasViewport::setZoom(double zoom)
{
    const Size size = m_scene.view.viewport();
    m_scene.view.setZoom(zoom, {size.width / 2.0, size.height / 2.0});
    onViewChanged();
}

void CanvasViewport::zoomIn() { setZoom(ViewTransform::nextZoomStep(m_scene.view.zoom())); }
void CanvasViewport::zoomOut() { setZoom(ViewTransform::previousZoomStep(m_scene.view.zoom())); }

void CanvasViewport::fitToWindow()
{
    m_scene.view.fit(static_cast<int>(std::lround(24.0 * devicePixelRatioF())));
    onViewChanged();
}

void CanvasViewport::setOrigin(PointF deviceOrigin)
{
    m_scene.view.setOrigin(deviceOrigin);
    onViewChanged();
}

void CanvasViewport::finishInteraction()
{
    if (const std::unique_ptr<ToolInteraction> interaction = std::move(m_interaction))
        interaction->finish();
}

void CanvasViewport::cancelInteraction()
{
    if (const std::unique_ptr<ToolInteraction> interaction = std::move(m_interaction))
        interaction->cancel();
}

bool CanvasViewport::event(QEvent* event)
{
    switch (event->type()) {
    case QEvent::DevicePixelRatioChange: updateViewportSize(); break;
    case QEvent::NativeGesture:
        if (handleGesture(static_cast<QNativeGestureEvent*>(event)))
            return true;
        break;
    case QEvent::ShortcutOverride:
        // While drawing, Escape cancels the stroke instead of reaching a shortcut.
        if (static_cast<QKeyEvent*>(event)->key() == Qt::Key_Escape && isInteracting()) {
            event->accept();
            return true;
        }
        break;
    default: break;
    }
    return QWidget::event(event);
}

bool CanvasViewport::handleGesture(QNativeGestureEvent* event)
{
    if (event->gestureType() != Qt::ZoomNativeGesture)
        return false;
    m_scene.view.setZoom(m_scene.view.zoom() * (1.0 + event->value()), toDevice(event->position()));
    onViewChanged();
    return true;
}

void CanvasViewport::resizeEvent(QResizeEvent*) { updateViewportSize(); }

void CanvasViewport::showEvent(QShowEvent* event)
{
    QWidget::showEvent(event);
    updateViewportSize();
    if (!m_fitted) {
        m_fitted = true;
        fitToWindow();
    }
}

void CanvasViewport::hideEvent(QHideEvent* event)
{
    finishInteraction();
    endPan();
    QWidget::hideEvent(event);
}

void CanvasViewport::endPan()
{
    m_panAnchor.reset();
    m_panButton = Qt::NoButton;
    updateCursor();
}

void CanvasViewport::mousePressEvent(QMouseEvent* event)
{
    m_cursor = event->position();
    updateHover(event->position());
    if (m_interaction || m_panAnchor)
        return;
    if (event->button() == Qt::MiddleButton || (event->button() == Qt::LeftButton && panRequested())) {
        m_panAnchor = event->position();
        m_panButton = event->button();
        updateCursor();
        return;
    }
    if (event->button() != Qt::LeftButton)
        return;
    m_interaction = beginInteraction(m_editor.tool(),
                                     {m_session.document(), m_editor.toolSettings(),
                                      [this](Rgba8 color) { m_editor.setColor(color); },
                                      [this](ToolRefusal reason) { Q_EMIT toolRefused(reason); }},
                                     m_scene.view.pixelAt(toDevice(event->position())));
}

void CanvasViewport::mouseMoveEvent(QMouseEvent* event)
{
    // The release is lost when a dialog opens while the button is down.
    if (m_panAnchor && !event->buttons().testFlag(m_panButton))
        endPan();
    if (m_interaction && !event->buttons().testFlag(Qt::LeftButton))
        finishInteraction();

    if (m_panAnchor) {
        const PointF from = toDevice(*m_panAnchor);
        const PointF to = toDevice(event->position());
        m_panAnchor = event->position();
        m_cursor = event->position();
        m_scene.view.panBy(to.x - from.x, to.y - from.y);
        onViewChanged();
        return;
    }
    if (m_interaction)
        m_interaction->moveTo(m_scene.view.pixelAt(toDevice(event->position())));
    m_cursor = event->position();
    updateHover(event->position());
    updateOutline();
}

void CanvasViewport::mouseReleaseEvent(QMouseEvent* event)
{
    if (m_panAnchor && event->button() == m_panButton) {
        endPan();
    } else if (m_interaction && event->button() == Qt::LeftButton) {
        m_interaction->moveTo(m_scene.view.pixelAt(toDevice(event->position())));
        finishInteraction();
    }
}

void CanvasViewport::leaveEvent(QEvent*) { clearHover(); }

void CanvasViewport::wheelEvent(QWheelEvent* event)
{
    if ((event->modifiers() & Qt::ControlModifier) != 0) {
        const double degrees = event->angleDelta().y() / 8.0;
        m_scene.view.setZoom(m_scene.view.zoom() * std::pow(1.2, degrees / 15.0), toDevice(event->position()));
    } else {
        // Trackpads report pixels; wheels report angles (15 degrees a notch).
        QPointF delta = event->pixelDelta();
        if (delta.isNull())
            delta = QPointF(event->angleDelta()) / 120.0 * 60.0;
        const PointF device = toDevice(delta);
        m_scene.view.panBy(device.x, device.y);
    }
    m_cursor = event->position();
    onViewChanged();
    event->accept();
}

void CanvasViewport::keyPressEvent(QKeyEvent* event)
{
    if (event->key() == Qt::Key_Space) {
        if (!event->isAutoRepeat() && !m_interaction) {
            m_spaceHeld = true;
            updateCursor();
        }
    } else if (event->key() == Qt::Key_Escape && m_interaction) {
        cancelInteraction();
    } else {
        QWidget::keyPressEvent(event);
    }
}

void CanvasViewport::keyReleaseEvent(QKeyEvent* event)
{
    if (event->key() == Qt::Key_Space) {
        if (!event->isAutoRepeat()) {
            m_spaceHeld = false;
            updateCursor();
        }
    } else {
        QWidget::keyReleaseEvent(event);
    }
}

void CanvasViewport::focusOutEvent(QFocusEvent* event)
{
    // The matching key release goes to another window.
    m_spaceHeld = false;
    updateCursor();
    QWidget::focusOutEvent(event);
}

void CanvasViewport::updateCursor()
{
    if (m_panAnchor)
        setCursor(Qt::ClosedHandCursor);
    else if (panRequested())
        setCursor(Qt::OpenHandCursor);
    else
        setCursor(Qt::CrossCursor);
    updateOutline();
}

void CanvasViewport::updateHover(QPointF position)
{
    std::optional<Point> pixel = m_scene.view.pixelAt(toDevice(position));
    if (!Rect::fromSize(m_scene.view.canvas()).contains(*pixel))
        pixel.reset();
    if (pixel == m_hovered)
        return;
    m_hovered = pixel;
    Q_EMIT hoveredPixelChanged(pixel);
}

void CanvasViewport::clearHover()
{
    m_cursor.reset();
    if (m_hovered) {
        m_hovered.reset();
        Q_EMIT hoveredPixelChanged(std::nullopt);
    }
    updateOutline();
}

void CanvasViewport::updateOutline()
{
    QPainterPath path;
    const BrushTip tip = m_editor.toolSettings().tip;
    const double scale = devicePixelRatioF();
    const double shownSize = tip.size * m_scene.view.zoom() / scale;
    if (m_cursor && !m_panAnchor && !panRequested() && usesBrushTip(m_editor.tool()) && shownSize >= 4.0) {
        const BrushStamp stamp(tip);
        const Point pixel = m_scene.view.pixelAt(toDevice(*m_cursor));
        const auto toLogical = [&](int x, int y) {
            const PointF device = m_scene.view.toDevice({double(pixel.x + x), double(pixel.y + y)});
            return QPointF(device.x / scale, device.y / scale);
        };
        // Down the left ends of the runs, then back up the right ends.
        const auto& runs = stamp.runs();
        path.moveTo(toLogical(runs.front().x0, runs.front().y));
        for (const BrushStamp::Run& run : runs) {
            path.lineTo(toLogical(run.x0, run.y));
            path.lineTo(toLogical(run.x0, run.y + 1));
        }
        for (auto run = runs.rbegin(); run != runs.rend(); ++run) {
            path.lineTo(toLogical(run->x1, run->y + 1));
            path.lineTo(toLogical(run->x1, run->y));
        }
        path.closeSubpath();
    }
    m_outline->setPath(path);
}

// --------------------------------------------------------------- CanvasView

CanvasView::CanvasView(DocumentSession& session, EditorState& editor, QWidget* parent)
    : QWidget(parent)
    , m_viewport(new CanvasViewport(session, editor))
    , m_horizontal(new QScrollBar(Qt::Horizontal))
    , m_vertical(new QScrollBar(Qt::Vertical))
{
    auto* layout = new QGridLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addWidget(m_viewport, 0, 0);
    layout->addWidget(m_vertical, 0, 1);
    layout->addWidget(m_horizontal, 1, 0);
    setFocusProxy(m_viewport);

    connect(m_viewport, &CanvasViewport::viewChanged, this, &CanvasView::updateScrollBars);
    const auto scroll = [this] {
        if (!m_updating)
            m_viewport->setOrigin({double(-m_horizontal->value()), double(-m_vertical->value())});
    };
    connect(m_horizontal, &QScrollBar::valueChanged, this, scroll);
    connect(m_vertical, &QScrollBar::valueChanged, this, scroll);
}

void CanvasView::updateScrollBars()
{
    const ViewTransform& view = m_viewport->view();
    const Point origin = view.origin();
    m_updating = true;
    const auto update = [](QScrollBar* bar, int origin1D, double extent, int viewport) {
        // Always covers the current position, which panning may move past the
        // edge of the canvas.
        const int value = -origin1D;
        const int slack = viewport / 2;
        bar->setRange(std::min(value, -slack), std::max(value, static_cast<int>(extent) - viewport + slack));
        bar->setPageStep(viewport);
        bar->setSingleStep(std::max(1, viewport / 20));
        bar->setValue(value);
    };
    update(m_horizontal, origin.x, view.canvas().width * view.zoom(), view.viewport().width);
    update(m_vertical, origin.y, view.canvas().height * view.zoom(), view.viewport().height);
    m_updating = false;
}

} // namespace loom::ui
