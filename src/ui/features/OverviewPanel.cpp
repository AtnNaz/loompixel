#include "ui/features/OverviewPanel.h"

#include "rendering/SmallPicture.h"
#include "ui/CanvasView.h"
#include "ui/FeatureHost.h"
#include "ui/ScreenFit.h"
#include "ui/features/Features.h"

#include <QCoreApplication>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>

namespace loom::ui {

using namespace Qt::StringLiterals;

OverviewPanel::OverviewPanel(QWidget* parent) : QWidget(parent), m_task(this)
{
    setObjectName(u"overview"_s);
    setMinimumSize(120, 90);
    setCursor(Qt::PointingHandCursor);
    setToolTip(tr("Click or drag to move the view there. Turn the wheel to zoom."));
    m_delay.setSingleShot(true);
    m_delay.setInterval(250);
    connect(&m_delay, &QTimer::timeout, this, &OverviewPanel::calculate);
    onScreenScaleChange(*this, [this] { calculate(); });
}

void OverviewPanel::setView(DocumentSession* session, CanvasViewport* viewport)
{
    if (m_viewport)
        disconnect(m_viewport, nullptr, this, nullptr);
    m_task.cancel();
    m_session = session;
    m_viewport = viewport;
    m_picture = {};
    if (viewport)
        connect(viewport, &CanvasViewport::viewChanged, this, qOverload<>(&QWidget::update));
    calculate();
    update();
}

void OverviewPanel::designChanged(const DocumentChange& change)
{
    if (!change.canvasSize && !change.display && change.pixels.isEmpty())
        return;
    m_isStale = true;
    m_task.cancel(); // it would take the processors from the canvas
    if (isVisible())
        m_delay.start(); // again while somebody draws
    if (change.canvasSize)
        update();
}

void OverviewPanel::calculate()
{
    m_delay.stop();
    m_isStale = true;
    if (!m_session || !isVisible())
        return; // when it is shown
    m_isStale = false;
    const Document& document = m_session->document();
    const QSize room = (QSizeF(size()) * devicePixelRatioF()).toSize();
    m_task.start<QImage>(
        [state = document.isPreviewPartial() ? document.state() : document.displayState(), room](const OperationContext& context) -> Result<QImage> {
            const Result<PixelImage> small = smallPicture(state, {std::max(1, room.width()), std::max(1, room.height())}, context);
            if (!small)
                return small.error();
            const Size size = small.value().size;
            return QImage(reinterpret_cast<const uchar*>(small.value().row(0)), size.width, size.height,
                          static_cast<qsizetype>(size.width) * 4, QImage::Format_RGBA8888)
                .convertToFormat(QImage::Format_ARGB32_Premultiplied);
        },
        [this](Result<QImage> picture) {
            if (picture)
                m_picture = std::move(picture).value();
            update();
        });
}

QRectF OverviewPanel::designRect() const
{
    if (!m_viewport)
        return {};
    const Size design = m_viewport->view().canvas();
    if (design.isEmpty())
        return {};
    // Of a very long design one still has to see something.
    const QSizeF size = QSizeF(design.width, design.height).scaled(QSizeF(this->size()) - QSizeF(8.0, 8.0), Qt::KeepAspectRatio).expandedTo(QSizeF(6.0, 6.0));
    return {QPointF((width() - size.width()) / 2.0, (height() - size.height()) / 2.0), size};
}

QRectF OverviewPanel::frame() const
{
    const QRectF whole = designRect();
    if (whole.isEmpty())
        return {};
    const ViewTransform& view = m_viewport->view();
    const PointF first = view.toCanvas({0.0, 0.0});
    const PointF last = view.toCanvas({static_cast<double>(view.viewport().width), static_cast<double>(view.viewport().height)});
    const double scaleX = whole.width() / view.canvas().width;
    const double scaleY = whole.height() / view.canvas().height;
    return QRectF(whole.topLeft() + QPointF(first.x * scaleX, first.y * scaleY), whole.topLeft() + QPointF(last.x * scaleX, last.y * scaleY)).intersected(whole);
}

void OverviewPanel::paintEvent(QPaintEvent*)
{
    QPainter painter(this);
    painter.fillRect(rect(), palette().color(QPalette::Dark));
    const QRectF whole = designRect();
    if (whole.isEmpty())
        return;
    painter.fillRect(whole, Qt::white);
    // Of small designs the pixels are shown as such.
    painter.setRenderHint(QPainter::SmoothPixmapTransform, m_picture.width() > whole.width());
    painter.drawImage(whole, m_picture);
    const QRectF seen = frame();
    QPainterPath outside;
    outside.addRect(whole);
    QPainterPath inside;
    inside.addRect(seen);
    painter.fillPath(outside.subtracted(inside), QColor(0, 0, 0, 90));
    painter.setPen(QPen(palette().color(QPalette::Highlight), 2.0));
    painter.drawRect(seen);
}

void OverviewPanel::resizeEvent(QResizeEvent*) { designChanged({.canvasSize = true}); }

void OverviewPanel::showEvent(QShowEvent*)
{
    if (m_isStale)
        calculate();
}

void OverviewPanel::goTo(QPointF position)
{
    const QRectF whole = designRect();
    if (whole.isEmpty())
        return;
    const Size design = m_viewport->view().canvas();
    m_viewport->centreOn({(position.x() - whole.x()) * design.width / whole.width(), (position.y() - whole.y()) * design.height / whole.height()});
}

void OverviewPanel::mousePressEvent(QMouseEvent* event)
{
    if (event->button() == Qt::LeftButton)
        goTo(event->position());
}

void OverviewPanel::mouseMoveEvent(QMouseEvent* event)
{
    if (event->buttons().testFlag(Qt::LeftButton))
        goTo(event->position());
}

void OverviewPanel::wheelEvent(QWheelEvent* event)
{
    // As on the canvas; touchpads send many small turns.
    if (m_viewport && event->angleDelta().y() != 0)
        m_viewport->setZoom(m_viewport->view().zoom() * std::pow(1.2, event->angleDelta().y() / 120.0));
    event->accept();
}

void installOverviewFeature(FeatureHost& host)
{
    auto* panel = new OverviewPanel;
    host.onSessionChanged(panel, [panel, &host](DocumentSession* session) { panel->setView(session, session ? host.currentViewport() : nullptr); });
    host.onDocumentChanged(panel, [panel](DocumentSession&, const DocumentChange& change) { panel->designChanged(change); });
    host.addPanel(u"panel.overview"_s, QCoreApplication::translate("Overview", "Overview"), panel, false, u"design"_s);
}

} // namespace loom::ui
