#include "ui/features/JacquardPreview.h"

#include "ui/features/TextileWorkspace.h"

#include <QComboBox>
#include <QEvent>
#include <QHBoxLayout>
#include <QImage>
#include <QKeyEvent>
#include <QLabel>
#include <QLocale>
#include <QMouseEvent>
#include <QPainter>
#include <QScrollBar>
#include <QToolButton>
#include <QVBoxLayout>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>
#include <utility>

namespace loom::ui {
namespace {

using namespace Qt::StringLiterals;

constexpr int kWheelStep = 120;

} // namespace

// ------------------------------------------------------------------- PlanView

PlanView::PlanView(QWidget* parent) : QAbstractScrollArea(parent)
{
    setObjectName(u"planView"_s);
    viewport()->setMouseTracking(true);
    viewport()->setCursor(Qt::OpenHandCursor);
    viewport()->setAttribute(Qt::WA_OpaquePaintEvent);
    setMinimumSize(200, 160);
}

QSize PlanView::room() const
{
    return {qRound(viewport()->width() * pixelRatio()), qRound(viewport()->height() * pixelRatio())};
}

Size PlanView::imageSize() const { return m_job ? m_scale.imageSize(m_job->plan.ends(), m_job->plan.picks()) : Size{}; }

QPoint PlanView::origin() const
{
    // A picture smaller than the view is centred.
    const Size size = imageSize();
    const QSize space = room();
    return {size.width <= space.width() ? (size.width - space.width()) / 2 : horizontalScrollBar()->value(),
            size.height <= space.height() ? (size.height - space.height()) / 2 : verticalScrollBar()->value()};
}

void PlanView::updateScrollBars()
{
    const Size size = imageSize();
    const QSize space = room();
    horizontalScrollBar()->setRange(0, std::max(0, size.width - space.width()));
    horizontalScrollBar()->setPageStep(space.width());
    horizontalScrollBar()->setSingleStep(32);
    verticalScrollBar()->setRange(0, std::max(0, size.height - space.height()));
    verticalScrollBar()->setPageStep(space.height());
    verticalScrollBar()->setSingleStep(32);
    viewport()->update();
}

void PlanView::setJob(std::shared_ptr<const JacquardJob> job)
{
    const bool sameSize
        = m_job && job && m_job->plan.ends() == job->plan.ends() && m_job->plan.picks() == job->plan.picks();
    m_renderer.reset(); // refers to the old plan
    m_job = std::move(job);
    if (m_job)
        m_renderer = std::make_unique<PlanRenderer>(m_job->plan, m_job->data);
    if (!sameSize) {
        m_place.reset();
        fit();
    }
    updateScrollBars();
}

void PlanView::setLook(PlanLook look)
{
    m_look = look;
    viewport()->update();
}

void PlanView::setScale(PlanScale scale) { scaleAbout(scale, QPointF(viewport()->width() / 2.0, viewport()->height() / 2.0)); }

void PlanView::fit()
{
    if (m_job)
        m_scale = PlanScale::fitting(m_job->plan.ends(), m_job->plan.picks(), {room().width(), room().height()});
    m_fitted = true;
    updateScrollBars();
    Q_EMIT scaleChanged();
}

void PlanView::moveTo(double x, double y)
{
    horizontalScrollBar()->setValue(static_cast<int>(std::lround(x)));
    verticalScrollBar()->setValue(static_cast<int>(std::lround(y)));
    viewport()->update();
}

void PlanView::scaleAbout(PlanScale scale, QPointF anchor)
{
    if (scale == m_scale)
        return;
    const auto perThread = [](PlanScale s) { return static_cast<double>(s.pixelsPerThread) / s.threadsPerPixel; };
    const QPointF device = anchor * pixelRatio();
    const QPointF threads = (QPointF(origin()) + device) / perThread(m_scale);
    m_scale = scale;
    m_fitted = false;
    updateScrollBars();
    const QPointF moved = threads * perThread(scale) - device;
    moveTo(moved.x(), moved.y());
    Q_EMIT scaleChanged();
}

void PlanView::showPlace(const Rect& threads)
{
    if (!m_job)
        return;
    m_place = threads;
    // Close enough to see single threads.
    PlanScale scale = m_scale;
    while (scale.pixelsPerThread < 8)
        scale = scale.larger();
    setScale(scale);
    const double side = m_scale.pixelsPerThread;
    moveTo((threads.x + threads.width / 2.0) * side - room().width() / 2.0,
           (threads.y + threads.height / 2.0) * side - room().height() / 2.0);
}

std::optional<Point> PlanView::threadsAt(QPointF position) const
{
    if (!m_job)
        return std::nullopt;
    const QPoint corner = origin();
    const int x = static_cast<int>(std::floor(position.x() * pixelRatio())) + corner.x();
    const int y = static_cast<int>(std::floor(position.y() * pixelRatio())) + corner.y();
    if (x < 0 || y < 0)
        return std::nullopt;
    const Point threads{x * m_scale.threadsPerPixel / m_scale.pixelsPerThread,
                        y * m_scale.threadsPerPixel / m_scale.pixelsPerThread};
    if (threads.x >= m_job->plan.ends() || threads.y >= m_job->plan.picks())
        return std::nullopt;
    return threads;
}

QPointF PlanView::positionOf(Point threads) const
{
    const double perThread = static_cast<double>(m_scale.pixelsPerThread) / m_scale.threadsPerPixel;
    return (QPointF((threads.x + 0.5) * perThread, (threads.y + 0.5) * perThread) - QPointF(origin())) / pixelRatio();
}

void PlanView::paintEvent(QPaintEvent*)
{
    QPainter painter(viewport());
    painter.fillRect(viewport()->rect(), palette().color(QPalette::Dark));
    if (!m_renderer)
        return;
    const QSize space = room();
    const QPoint corner = origin();
    QImage image(space, QImage::Format_RGBA8888);
    if (image.isNull())
        return;
    m_renderer->render(m_look, m_scale, {corner.x(), corner.y(), space.width(), space.height()},
                       reinterpret_cast<Rgba8*>(image.bits()), image.bytesPerLine() / 4);
    image.setDevicePixelRatio(pixelRatio());
    painter.drawImage(QPointF(0, 0), image);
    if (m_place) {
        const double perThread = static_cast<double>(m_scale.pixelsPerThread) / m_scale.threadsPerPixel / pixelRatio();
        const QPointF from = QPointF(corner) / pixelRatio();
        QRectF frame(m_place->x * perThread - from.x(), m_place->y * perThread - from.y(), m_place->width * perThread,
                     m_place->height * perThread);
        frame.adjust(-2, -2, 2, 2); // stays visible around a single thread
        painter.setPen(QPen(QColor(220, 40, 40), 2));
        painter.drawRect(frame.intersected(QRectF(viewport()->rect()).adjusted(-4, -4, 4, 4)));
    }
}

void PlanView::resizeEvent(QResizeEvent* event)
{
    QAbstractScrollArea::resizeEvent(event);
    if (m_fitted)
        fit();
    else
        updateScrollBars();
}

void PlanView::mousePressEvent(QMouseEvent* event)
{
    if (event->button() != Qt::LeftButton)
        return;
    m_drag = event->position();
    viewport()->setCursor(Qt::ClosedHandCursor);
}

void PlanView::mouseMoveEvent(QMouseEvent* event)
{
    if (m_drag) {
        const QPointF moved = (event->position() - *m_drag) * pixelRatio();
        m_drag = event->position();
        moveTo(horizontalScrollBar()->value() - moved.x(), verticalScrollBar()->value() - moved.y());
    }
    Q_EMIT hovered(threadsAt(event->position()));
}

void PlanView::mouseReleaseEvent(QMouseEvent* event)
{
    if (event->button() != Qt::LeftButton)
        return;
    m_drag.reset();
    viewport()->setCursor(Qt::OpenHandCursor);
}

bool PlanView::viewportEvent(QEvent* event)
{
    if (event->type() == QEvent::Leave)
        Q_EMIT hovered(std::nullopt);
    return QAbstractScrollArea::viewportEvent(event);
}

void PlanView::wheelEvent(QWheelEvent* event)
{
    m_wheel += event->angleDelta().y();
    PlanScale scale = m_scale;
    for (; m_wheel >= kWheelStep; m_wheel -= kWheelStep)
        scale = scale.larger();
    for (; m_wheel <= -kWheelStep; m_wheel += kWheelStep)
        scale = scale.smaller();
    scaleAbout(scale, event->position());
    event->accept();
}

void PlanView::keyPressEvent(QKeyEvent* event)
{
    if (event->key() == Qt::Key_Plus || event->key() == Qt::Key_Equal)
        setScale(m_scale.larger());
    else if (event->key() == Qt::Key_Minus)
        setScale(m_scale.smaller());
    else if (event->key() == Qt::Key_0)
        fit();
    else
        QAbstractScrollArea::keyPressEvent(event);
}

// ------------------------------------------------------ JacquardPreviewWindow

JacquardPreviewWindow::JacquardPreviewWindow(TextileWorkspace& workspace, QWidget* parent)
    : QWidget(parent, Qt::Window), m_workspace(workspace), m_view(new PlanView), m_zoom(new QLabel), m_status(new QLabel)
{
    setObjectName(u"jacquardPreview"_s);
    setAttribute(Qt::WA_DeleteOnClose);
    setWindowTitle(tr("Cloth Preview"));
    auto* look = new QComboBox;
    look->setObjectName(u"previewLook"_s);
    look->addItem(tr("Face of the cloth"), static_cast<int>(PlanLook::Cloth));
    look->addItem(tr("Lift plan (black: warp up)"), static_cast<int>(PlanLook::Lift));
    m_zoom->setObjectName(u"previewZoom"_s);
    m_status->setObjectName(u"previewStatus"_s);
    const auto button = [this](const QString& text, const QString& help, auto handler) {
        auto* created = new QToolButton;
        created->setText(text);
        created->setToolTip(help);
        connect(created, &QToolButton::clicked, this, handler);
        return created;
    };
    auto* bar = new QHBoxLayout;
    bar->addWidget(look);
    bar->addWidget(button(u"−"_s, tr("Zoom out"), [this] { m_view->setScale(m_view->scale().smaller()); }));
    bar->addWidget(m_zoom);
    bar->addWidget(button(u"+"_s, tr("Zoom in"), [this] { m_view->setScale(m_view->scale().larger()); }));
    bar->addWidget(button(tr("Fit"), tr("Show the whole repeat"), [this] { m_view->fit(); }));
    bar->addStretch();
    auto* layout = new QVBoxLayout(this);
    layout->addLayout(bar);
    layout->addWidget(m_view, 1);
    layout->addWidget(m_status);
    resize(760, 640);

    connect(look, &QComboBox::currentIndexChanged, this,
            [this, look] { m_view->setLook(static_cast<PlanLook>(look->currentData().toInt())); });
    connect(m_view, &PlanView::scaleChanged, this, [this] {
        const PlanScale scale = m_view->scale();
        m_zoom->setText(scale.threadsPerPixel > 1 ? tr("%1 threads per pixel").arg(scale.threadsPerPixel)
                                                  : tr("%1 pixels per thread").arg(scale.pixelsPerThread));
    });
    connect(m_view, &PlanView::hovered, this, &JacquardPreviewWindow::showHovered);

    m_delay.setSingleShot(true);
    m_delay.setInterval(300);
    connect(&m_delay, &QTimer::timeout, this, [this] {
        if (const DocumentSession* session = m_workspace.session();
            session && !session->document().isEditing() && m_workspace.canRefresh())
            m_workspace.prepare();
    });
    connect(&workspace, &TextileWorkspace::jobChanged, this, &JacquardPreviewWindow::refresh);
    refresh();
    if (workspace.canRefresh())
        workspace.prepare();
}

void JacquardPreviewWindow::refresh()
{
    const TextileWorkspace::JobPtr job = m_workspace.job();
    m_view->setJob(job);
    showHovered(std::nullopt);
    if (m_workspace.canRefresh())
        m_delay.start(); // when there is a pause in drawing
}

void JacquardPreviewWindow::showHovered(std::optional<Point> threads)
{
    const TextileWorkspace::JobPtr job = m_workspace.job();
    if (m_workspace.isPreparing() && !job) {
        m_status->setText(tr("Calculating…"));
    } else if (!job) {
        m_status->setText(tr("There is no design to show."));
    } else if (threads) {
        const QString text = job->plan.isWarpUp(threads->x, threads->y) ? tr("End %1, pick %2: warp on the face")
                                                                        : tr("End %1, pick %2: weft on the face");
        m_status->setText(text.arg(threads->x + 1).arg(threads->y + 1));
    } else {
        const QLocale locale;
        m_status->setText(tr("%1 ends × %2 picks. Drag to move, turn the wheel to zoom.")
                              .arg(locale.toString(job->plan.ends()), locale.toString(job->plan.picks())));
    }
}

} // namespace loom::ui
