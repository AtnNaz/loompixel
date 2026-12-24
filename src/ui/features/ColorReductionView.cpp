#include "ui/features/ColorReductionView.h"

#include "ui/ScreenFit.h"

#include <QMouseEvent>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>
#include <utility>

namespace loom::ui {

ColorReductionView::ColorReductionView(const ViewStyle& style, QWidget* parent) : QWidget(parent)
{
    setMinimumSize(200, 200);
    setCursor(Qt::OpenHandCursor);
    m_scene.style = style;
    m_scene.style.pixelGrid.visible = false;
    m_scene.style.majorGrid.visible = false;
    m_surface = createCpuSurface(m_scene, this);
    onScreenScaleChange(*this, [this] { updateLayout(); });
}

ColorReductionView::~ColorReductionView()
{
    m_surface.reset(); // uses m_scene
}

void ColorReductionView::setState(std::shared_ptr<const DocumentState> state)
{
    const bool sameSize = m_state && state && m_state->size == state->size;
    // The previous image stays visible until the new one has been drawn.
    if (sameSize) {
        m_scene.pyramid.replaceSource(state.get());
        m_scene.pyramid.invalidate(Rect::fromSize(state->size));
    } else {
        m_scene.pyramid.setSource(state.get());
        m_scene.view.setCanvas(state ? state->size : Size{});
        m_scene.layout = RapportLayout::single(m_scene.view.canvas());
    }
    m_state = std::move(state);
    if (!sameSize)
        fit();
    else
        m_surface->refresh();
}

void ColorReductionView::fit()
{
    m_scene.view.fit(static_cast<int>(std::lround(8.0 * devicePixelRatioF())));
    m_fitted = true;
    m_surface->refresh();
    Q_EMIT viewMoved();
}

void ColorReductionView::setZoom(double zoom)
{
    const Size size = m_scene.view.viewport();
    m_scene.view.setZoom(zoom, {size.width / 2.0, size.height / 2.0});
    changed();
}

void ColorReductionView::follow(const ColorReductionView& other)
{
    m_fitted = other.m_fitted;
    const ViewTransform& view = other.view();
    if (m_scene.view.zoom() == view.zoom() && m_scene.view.origin() == view.origin())
        return;
    m_scene.view.setZoom(view.zoom(), {0.0, 0.0});
    m_scene.view.setOrigin({double(view.origin().x), double(view.origin().y)});
    m_surface->refresh();
}

void ColorReductionView::changed()
{
    m_fitted = false;
    m_surface->refresh();
    Q_EMIT viewMoved();
}

void ColorReductionView::resizeEvent(QResizeEvent*) { updateLayout(); }

void ColorReductionView::updateLayout()
{
    const double scale = devicePixelRatioF();
    m_scene.style.checkerCell = std::max(1, static_cast<int>(std::lround(8.0 * scale)));
    m_scene.view.setViewport({static_cast<int>(std::lround(width() * scale)),
                              static_cast<int>(std::lround(height() * scale))});
    m_surface->widget()->setGeometry(rect());
    if (m_fitted)
        fit();
    m_surface->refresh();
}

void ColorReductionView::wheelEvent(QWheelEvent* event)
{
    const double degrees = event->angleDelta().y() / 8.0;
    const double scale = devicePixelRatioF();
    m_scene.view.setZoom(m_scene.view.zoom() * std::pow(1.2, degrees / 15.0),
                         {event->position().x() * scale, event->position().y() * scale});
    changed();
    event->accept();
}

void ColorReductionView::mousePressEvent(QMouseEvent* event)
{
    if (event->button() != Qt::LeftButton && event->button() != Qt::MiddleButton)
        return;
    m_dragged = event->position();
    setCursor(Qt::ClosedHandCursor);
}

void ColorReductionView::mouseMoveEvent(QMouseEvent* event)
{
    if (!m_dragged)
        return;
    const QPointF moved = (event->position() - *m_dragged) * devicePixelRatioF();
    m_dragged = event->position();
    m_scene.view.panBy(moved.x(), moved.y());
    changed();
}

void ColorReductionView::mouseReleaseEvent(QMouseEvent*)
{
    m_dragged.reset();
    setCursor(Qt::OpenHandCursor);
}

} // namespace loom::ui
