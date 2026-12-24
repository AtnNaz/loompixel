#include "ui/CanvasView.h"

#include "rendering/SelectionOutline.h"

#include <QDragEnterEvent>
#include <QDropEvent>
#include <QGridLayout>
#include <QImage>
#include <QKeyEvent>
#include <QMimeData>
#include <QMouseEvent>
#include <QNativeGestureEvent>
#include <QPainter>
#include <QPainterPath>
#include <QScrollBar>
#include <QTabletEvent>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>

namespace loom::ui {

// ------------------------------------------------------------ CanvasOverlay

class CanvasOverlay final : public QWidget {
public:
    explicit CanvasOverlay(QWidget* parent) : QWidget(parent)
    {
        setAttribute(Qt::WA_TransparentForMouseEvents);
        setAttribute(Qt::WA_NoSystemBackground);
        setFocusPolicy(Qt::NoFocus);
    }

    /// Paths are in logical widget coordinates; an empty one hides the outline.
    void setBrush(const QPainterPath& path)
    {
        if (path == m_brush)
            return;
        const auto dirty = [](const QPainterPath& p) {
            return p.isEmpty() ? QRect() : p.boundingRect().toAlignedRect().adjusted(-2, -2, 2, 2);
        };
        update(dirty(m_brush));
        m_brush = path;
        update(dirty(m_brush));
    }
    void setGuides(const QPainterPath& solid, const QPainterPath& dashed, const QList<QPointF>& handles)
    {
        if (solid == m_solid && dashed == m_dashed && handles == m_handles)
            return;
        m_solid = solid;
        m_dashed = dashed;
        m_handles = handles;
        update();
    }
    void setBoundaries(const QPainterPath& path)
    {
        if (path == m_boundaries)
            return;
        m_boundaries = path;
        update();
    }
    void setSelection(const QImage& outline)
    {
        if (outline.isNull() && m_selection.isNull())
            return;
        m_selection = outline;
        update();
    }

protected:
    void paintEvent(QPaintEvent* event) override
    {
        QPainter painter(this);
        painter.setClipRegion(event->region());
        if (!m_boundaries.isEmpty()) {
            painter.setPen(QPen(QColor(0x1E, 0x88, 0xE5, 190), 0));
            painter.drawPath(m_boundaries);
        }
        if (!m_selection.isNull())
            painter.drawImage(QPointF(0, 0), m_selection);
        drawTwoTone(painter, m_solid, false);
        drawTwoTone(painter, m_dashed, true);
        painter.setPen(QPen(Qt::black, 0));
        painter.setBrush(Qt::white);
        for (const QPointF& handle : std::as_const(m_handles))
            painter.drawRect(QRectF(handle.x() - 3.5, handle.y() - 3.5, 7, 7));
        painter.setBrush(Qt::NoBrush);
        drawTwoTone(painter, m_brush, true);
    }

private:
    /// Two tones stay visible on every design colour.
    static void drawTwoTone(QPainter& painter, const QPainterPath& path, bool dashed)
    {
        if (path.isEmpty())
            return;
        painter.setPen(QPen(QColor(0, 0, 0, 200), dashed ? 0 : 3));
        painter.drawPath(path);
        QPen light(QColor(255, 255, 255, 235), dashed ? 0 : 1);
        if (dashed)
            light.setDashPattern({3, 3});
        painter.setPen(light);
        painter.drawPath(path);
    }

    QPainterPath m_brush;
    QPainterPath m_solid;
    QPainterPath m_dashed;
    QPainterPath m_boundaries;
    QList<QPointF> m_handles;
    QImage m_selection;
};

// ----------------------------------------------------------- CanvasViewport

CanvasViewport::CanvasViewport(DocumentSession& session, EditorState& editor, QWidget* parent)
    : QWidget(parent), m_session(session), m_editor(editor), m_overlay(new CanvasOverlay(this))
{
    setMouseTracking(true);
    setFocusPolicy(Qt::StrongFocus);
    setAttribute(Qt::WA_OpaquePaintEvent);
    setMinimumSize(64, 64);
    setAcceptDrops(true);

    m_scene.pyramid.setSource(&session.document().displayState());
    updateWorld();
    applyViewStyle();
    createSurface();
    updateCursor();

    connect(&session, &DocumentSession::changed, this, &CanvasViewport::onDocumentChanged);
    connect(&session, &DocumentSession::editAboutToStart, this, &CanvasViewport::finishInteraction);
    connect(&editor, &EditorState::colorChanged, this, [this](Rgba8 color) {
        if (m_interaction) {
            m_interaction->colorChanged(color);
            updateGuides();
        }
    });
    connect(&editor, &EditorState::viewStyleChanged, this, [this] {
        applyViewStyle();
        m_surface->refresh();
    });
    connect(&editor, &EditorState::toolChanged, this, [this] {
        finishInteraction();
        updateCursor();
        activateTool();
    });
    connect(&session, &DocumentSession::busyChanged, this, [this](bool busy) {
        if (busy)
            finishInteraction();
        updateCursor();
    });
    connect(&editor, &EditorState::toolOptionsChanged, this, [this] {
        if (m_interaction) {
            m_interaction->optionsChanged(m_editor.toolOptions(m_editor.tool().id));
            updateGuides();
        }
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
    m_overlay->raise();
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
    m_overlay->setGeometry(rect());
    applyViewStyle();
    onViewChanged();
}

void CanvasViewport::onViewChanged()
{
    m_surface->refresh();
    if (m_cursor)
        updateHover(*m_cursor);
    updateOutline();
    tellViewToInteraction();
    updateGuides();
    updateSelectionOutline();
    Q_EMIT viewChanged();
}

void CanvasViewport::updateWorld()
{
    const DocumentState& state = m_session.document().displayState();
    m_scene.layout = RapportLayout(state.rapport, state.size);
    m_scene.view.setCanvas(state.size);
    m_scene.view.setWorld(m_scene.layout.extent());
}

void CanvasViewport::onDocumentChanged(const DocumentChange& change)
{
    if (change.display)
        m_scene.pyramid.replaceSource(&m_session.document().displayState());
    if (change.canvasSize)
        m_scene.pyramid.invalidateAll();
    else if (!change.pixels.isEmpty())
        m_scene.pyramid.invalidate(change.pixels);

    if (change.canvasSize || change.rapport) {
        updateWorld();
        onViewChanged();
        return;
    }
    for (const Rect& shown : m_scene.layout.project(change.pixels))
        m_surface->refreshRegion(m_scene.view.deviceRegion(shown));
    if (change.selection)
        updateSelectionOutline();
    if (m_interaction)
        updateGuides();
}

void CanvasViewport::updateSelectionOutline()
{
    const std::shared_ptr<const MaskGrid> selection = m_session.document().displayState().selection;
    const Size size = m_scene.view.viewport();
    if (!selection || size.isEmpty()) {
        m_overlay->setSelection({});
        return;
    }
    QImage outline(size.width, size.height, QImage::Format_RGBA8888_Premultiplied);
    renderSelectionOutline(*selection, m_scene.view, reinterpret_cast<Rgba8*>(outline.bits()),
                           outline.bytesPerLine() / static_cast<qsizetype>(sizeof(Rgba8)));
    outline.setDevicePixelRatio(devicePixelRatioF());
    m_overlay->setSelection(outline);
}

void CanvasViewport::updateGuides()
{
    const double scale = devicePixelRatioF();
    const auto toLogical = [&](PointF design) {
        const PointF device = m_scene.view.toDevice(design);
        return QPointF(device.x / scale, device.y / scale);
    };
    QPainterPath solid;
    QPainterPath dashed;
    QList<QPointF> handles;
    if (m_interaction) {
        const ToolOverlay overlay = m_interaction->overlay();
        for (const ToolOverlay::Path& path : overlay.paths) {
            if (path.points.empty())
                continue;
            QPainterPath& target = path.dashed ? dashed : solid;
            target.moveTo(toLogical(path.points.front()));
            for (const PointF& point : path.points)
                target.lineTo(toLogical(point));
            if (path.closed)
                target.closeSubpath();
        }
        for (const PointF& handle : overlay.handles)
            handles.append(toLogical(handle));
    }
    m_overlay->setGuides(solid, dashed, handles);

    QPainterPath boundaries;
    const RapportSettings& rapport = m_session.document().displayState().rapport;
    if (rapport.preview && rapport.showBoundaries) {
        const Size design = m_scene.layout.design();
        const Rect extent = m_scene.layout.extent();
        for (const RapportInstance& copy : m_scene.layout.instancesIn(m_scene.view.visibleRect())) {
            const Rect box = Rect{copy.origin.x, copy.origin.y, design.width, design.height}.intersected(extent);
            boundaries.addRect(QRectF(toLogical({double(box.left()), double(box.top())}),
                                      toLogical({double(box.right()), double(box.bottom())})));
        }
    }
    m_overlay->setBoundaries(boundaries);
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

void CanvasViewport::centreOn(PointF design)
{
    const Size size = m_scene.view.viewport();
    const PointF now = m_scene.view.toDevice(design);
    m_scene.view.panBy(size.width / 2.0 - now.x, size.height / 2.0 - now.y);
    onViewChanged();
}

PointerSample CanvasViewport::sample(QPointF position, Qt::KeyboardModifiers modifiers, int clicks) const
{
    PointerSample result;
    result.position = m_scene.view.toCanvas(toDevice(position));
    result.pressure = m_pressure;
    result.shift = modifiers.testFlag(Qt::ShiftModifier);
    result.alt = modifiers.testFlag(Qt::AltModifier);
    result.control = modifiers.testFlag(Qt::ControlModifier);
    result.clicks = clicks;
    return result;
}

ToolContext CanvasViewport::toolContext()
{
    return {m_session.document(),
            m_editor.color(),
            m_editor.brushTip(),
            m_editor.toolOptions(m_editor.tool().id),
            m_editor.motif(),
            m_editor.pattern(),
            m_scene.view.zoom(),
            [this](Rgba8 color) { m_editor.setColor(color); },
            [this](ToolRefusal reason) { Q_EMIT toolRefused(reason); },
            [this] { updateGuides(); }};
}

void CanvasViewport::startInteraction(std::unique_ptr<ToolInteraction> interaction)
{
    m_interaction = std::move(interaction);
    tellViewToInteraction();
    updateGuides();
}

void CanvasViewport::tellViewToInteraction()
{
    if (!m_interaction)
        return;
    // Repeats around the design can show any part of it.
    const Rect design = Rect::fromSize(m_scene.layout.design());
    const bool repeats = m_scene.layout.extent() != design;
    m_interaction->viewChanged(m_scene.view.zoom(), repeats ? design : m_scene.view.visibleRect().intersected(design));
}

void CanvasViewport::activateTool()
{
    if (!m_interaction && isVisible() && !m_session.isBusy() && m_editor.tool().activate)
        startInteraction(m_editor.tool().activate(toolContext()));
    updateOutline();
}

void CanvasViewport::finishInteraction()
{
    m_buttonDown = false;
    if (const std::unique_ptr<ToolInteraction> interaction = std::move(m_interaction)) {
        interaction->finish();
        updateGuides();
    }
}

void CanvasViewport::cancelInteraction()
{
    m_buttonDown = false;
    if (const std::unique_ptr<ToolInteraction> interaction = std::move(m_interaction)) {
        interaction->cancel();
        updateGuides();
    }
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
        // While a tool runs, these keys belong to it and not to shortcuts.
        if (isInteracting()) {
            const int key = static_cast<QKeyEvent*>(event)->key();
            if (key == Qt::Key_Escape || key == Qt::Key_Return || key == Qt::Key_Enter || key == Qt::Key_Backspace) {
                event->accept();
                return true;
            }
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
    if (m_panAnchor || m_buttonDown)
        return;
    if (event->button() == Qt::MiddleButton || (event->button() == Qt::LeftButton && panRequested())) {
        m_panAnchor = event->position();
        m_panButton = event->button();
        updateCursor();
        return;
    }
    if (event->button() != Qt::LeftButton)
        return;
    if (m_session.isBusy()) {
        Q_EMIT busyRefused();
        return;
    }
    m_clicks = event->type() == QEvent::MouseButtonDblClick ? 2 : 1;
    m_dragPosition = event->position();
    const PointerSample start = sample(event->position(), event->modifiers(), m_clicks);
    if (m_interaction) {
        m_buttonDown = true;
        m_interaction->pressed(start);
        updateGuides();
    } else {
        startInteraction(m_editor.tool().begin(toolContext(), start));
        m_buttonDown = m_interaction != nullptr;
    }
}

void CanvasViewport::mouseMoveEvent(QMouseEvent* event)
{
    // The release is lost when a dialog opens while the button is down.
    if (m_panAnchor && !event->buttons().testFlag(m_panButton))
        endPan();
    if (m_buttonDown && !event->buttons().testFlag(Qt::LeftButton)) {
        m_buttonDown = false;
        if (m_interaction && m_interaction->released(sample(m_dragPosition, event->modifiers())))
            finishInteraction(); // where it was last seen, not where it reappears
    }
    if (m_buttonDown)
        m_dragPosition = event->position();

    if (m_panAnchor) {
        const PointF from = toDevice(*m_panAnchor);
        const PointF to = toDevice(event->position());
        m_panAnchor = event->position();
        m_cursor = event->position();
        m_scene.view.panBy(to.x - from.x, to.y - from.y);
        onViewChanged();
        return;
    }
    if (m_interaction) {
        const PointerSample now = sample(event->position(), event->modifiers());
        if (m_buttonDown)
            m_interaction->dragged(now);
        else
            m_interaction->hovered(now);
        updateGuides();
    }
    m_cursor = event->position();
    updateHover(event->position());
    updateOutline();
}

void CanvasViewport::mouseReleaseEvent(QMouseEvent* event)
{
    if (m_panAnchor && event->button() == m_panButton) {
        endPan();
    } else if (m_interaction && m_buttonDown && event->button() == Qt::LeftButton) {
        m_buttonDown = false;
        if (m_interaction->released(sample(event->position(), event->modifiers(), m_clicks)))
            finishInteraction();
        else
            updateGuides();
    }
    m_pressure = 1.0;
}

/// Leaves everything else to the main window, which opens dropped files.
void CanvasViewport::dragEnterEvent(QDragEnterEvent* event)
{
    if (event->mimeData()->hasFormat(QLatin1StringView(kMotifMimeType)))
        event->acceptProposedAction();
    else
        event->ignore();
}

void CanvasViewport::dropEvent(QDropEvent* event)
{
    if (!event->mimeData()->hasFormat(QLatin1StringView(kMotifMimeType))) {
        event->ignore();
        return;
    }
    event->acceptProposedAction();
    if (m_session.isBusy()) {
        Q_EMIT busyRefused();
        return;
    }
    Q_EMIT motifDropped(QString::fromLatin1(event->mimeData()->data(QLatin1StringView(kMotifMimeType))),
                        m_scene.view.toCanvas(toDevice(event->position())));
}

/// Takes the pressure and leaves the event to become a mouse event.
void CanvasViewport::tabletEvent(QTabletEvent* event)
{
    // The pressure at release is zero. The stroke ends with the last real one;
    // the mouse release that follows resets it.
    if (event->type() != QEvent::TabletRelease)
        m_pressure = event->pressure();
    event->ignore();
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
        // Some tools go on between clicks; the view can still be moved then.
        if (!event->isAutoRepeat() && !m_buttonDown) {
            m_spaceHeld = true;
            updateCursor();
        }
    } else if (event->key() == Qt::Key_Escape && m_interaction) {
        cancelInteraction();
    } else if ((event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) && m_interaction) {
        finishInteraction();
    } else if (event->key() == Qt::Key_Backspace && m_interaction && !m_buttonDown) {
        if (!m_interaction->removeLast())
            cancelInteraction();
        updateGuides();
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
    if (m_session.isBusy())
        setCursor(Qt::BusyCursor);
    else if (m_panAnchor)
        setCursor(Qt::ClosedHandCursor);
    else if (panRequested())
        setCursor(Qt::OpenHandCursor);
    else
        setCursor(Qt::CrossCursor);
    updateOutline();
}

void CanvasViewport::updateHover(QPointF position)
{
    // In the repeat preview, the pixel of the design that is shown there.
    std::optional<Point> pixel = m_scene.view.pixelAt(toDevice(position));
    if (m_scene.layout.extent().contains(*pixel))
        pixel = m_scene.layout.locate(*pixel).pixel;
    else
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
    const BrushTip tip = m_editor.brushTip();
    const double scale = devicePixelRatioF();
    const double shownSize = tip.size * m_scene.view.zoom() / scale;
    if (m_cursor && !m_panAnchor && !panRequested() && m_editor.tool().usesTip && shownSize >= 4.0) {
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
    m_overlay->setBrush(path);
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
    const auto update = [](QScrollBar* bar, int origin1D, double begin, double end, int viewport) {
        // Always covers the current position, which panning may move past the
        // edge of the canvas.
        const int value = -origin1D;
        const int slack = viewport / 2;
        bar->setRange(std::min(value, static_cast<int>(begin) - slack),
                      std::max(value, static_cast<int>(end) - viewport + slack));
        bar->setPageStep(viewport);
        bar->setSingleStep(std::max(1, viewport / 20));
        bar->setValue(value);
    };
    const Rect world = view.world();
    update(m_horizontal, origin.x, world.left() * view.zoom(), world.right() * view.zoom(), view.viewport().width);
    update(m_vertical, origin.y, world.top() * view.zoom(), world.bottom() * view.zoom(), view.viewport().height);
    m_updating = false;
}

} // namespace loom::ui
