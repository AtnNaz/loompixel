#include "ui/features/JacquardPreview.h"

#include "textile/FloatRepair.h"
#include "ui/ScreenFit.h"
#include "ui/features/SectionView.h"
#include "ui/features/TextileWorkspace.h"

#include <QComboBox>
#include <QEvent>
#include <QHBoxLayout>
#include <QImage>
#include <QKeyEvent>
#include <QKeySequence>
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

/// The name of the key that Qt::ControlModifier stands for: the command key on a Mac.
QString controlKey()
{
    QString key = QKeySequence(Qt::CTRL).toString(QKeySequence::NativeText);
    while (key.endsWith(u'+'))
        key.chop(1);
    return key;
}

} // namespace

// ------------------------------------------------------------------- PlanView

PlanView::PlanView(QWidget* parent) : QAbstractScrollArea(parent)
{
    setObjectName(u"planView"_s);
    viewport()->setMouseTracking(true);
    viewport()->setCursor(Qt::OpenHandCursor);
    viewport()->setAttribute(Qt::WA_OpaquePaintEvent);
    setMinimumSize(200, 160);
    onScreenScaleChange(*this, [this] { updateLayout(); });
}

QSize PlanView::room() const
{
    return {qRound(viewport()->width() * pixelRatio()), qRound(viewport()->height() * pixelRatio())};
}

Size PlanView::units() const
{
    if (!m_job)
        return {};
    return isLayered() ? m_cloth->cells() : Size{m_job->plan.ends(), m_job->plan.picks()};
}

Rect PlanView::unitsOf(const Rect& threads) const
{
    if (isLayered())
        return m_cloth->cellsOf(m_look == PlanLook::Back ? ClothSide::Back : ClothSide::Face, threads);
    if (m_look == PlanLook::Back)
        return {m_job->plan.ends() - threads.right(), threads.y, threads.width, threads.height};
    return threads;
}

Size PlanView::imageSize() const { return m_scale.imageSize(units().width, units().height); }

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
    m_cloth.reset();
    m_job = std::move(job);
    if (m_job)
        m_renderer = std::make_unique<PlanRenderer>(m_job->plan, m_job->data);
    if (m_job && m_job->data.isLayered())
        m_cloth = std::make_unique<ClothView>(m_job->plan, m_job->data, m_job->overviews);
    if (!sameSize) {
        m_place.reset();
        fit();
    }
    updateScrollBars();
}

void PlanView::setMarks(std::vector<Point> threads)
{
    m_marks = std::move(threads);
    viewport()->update();
}

void PlanView::setLook(PlanLook look)
{
    m_look = look;
    if (m_fitted)
        fit(); // cloth and lift plan may differ in size
    updateScrollBars();
}

void PlanView::setScale(PlanScale scale) { scaleAbout(scale, QPointF(viewport()->width() / 2.0, viewport()->height() / 2.0)); }

void PlanView::fit()
{
    if (m_job)
        m_scale = PlanScale::fitting(units().width, units().height, {room().width(), room().height()});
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
    const Rect place = unitsOf(threads);
    moveTo((place.x + place.width / 2.0) * side - room().width() / 2.0,
           (place.y + place.height / 2.0) * side - room().height() / 2.0);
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
    if (threads.x >= units().width || threads.y >= units().height)
        return std::nullopt;
    if (isLayered()) {
        const Rect found = m_cloth->threadsAt(m_look == PlanLook::Back ? ClothSide::Back : ClothSide::Face, threads);
        return Point{found.x, found.y};
    }
    return m_look == PlanLook::Back ? Point{m_job->plan.ends() - 1 - threads.x, threads.y} : threads;
}

QPointF PlanView::positionOf(Point threads) const
{
    const double perThread = static_cast<double>(m_scale.pixelsPerThread) / m_scale.threadsPerPixel;
    const Rect place = unitsOf({threads.x, threads.y, 1, 1});
    return (QPointF((place.x + 0.5) * perThread, (place.y + 0.5) * perThread) - QPointF(origin())) / pixelRatio();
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
    const Rect area{corner.x(), corner.y(), space.width(), space.height()};
    auto* pixels = reinterpret_cast<Rgba8*>(image.bits());
    if (isLayered())
        m_cloth->render(m_look == PlanLook::Back ? ClothSide::Back : ClothSide::Face, m_scale, area, pixels, image.bytesPerLine() / 4);
    else
        m_renderer->render(m_look, m_scale, area, pixels, image.bytesPerLine() / 4);
    image.setDevicePixelRatio(pixelRatio());
    painter.drawImage(QPointF(0, 0), image);
    constexpr int kDotFrom = 6; // pixels per thread
    if (!m_marks.empty() && m_scale.pixelsPerThread >= kDotFrom) {
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(QPen(Qt::white, 1));
        painter.setBrush(QColor(220, 40, 40));
        const double radius = std::max(2.0, m_scale.pixelsPerThread * 0.22 / pixelRatio());
        const QRectF visible = QRectF(viewport()->rect()).adjusted(-8, -8, 8, 8);
        for (const Point& mark : m_marks) {
            if (const QPointF position = positionOf(mark); visible.contains(position))
                painter.drawEllipse(position, radius, radius);
        }
        painter.setRenderHint(QPainter::Antialiasing, false);
        painter.setBrush(Qt::NoBrush);
    }
    if (m_place) {
        const double perThread = static_cast<double>(m_scale.pixelsPerThread) / m_scale.threadsPerPixel / pixelRatio();
        const QPointF from = QPointF(corner) / pixelRatio();
        const Rect place = unitsOf(*m_place);
        QRectF frame(place.x * perThread - from.x(), place.y * perThread - from.y(), place.width * perThread,
                     place.height * perThread);
        frame.adjust(-2, -2, 2, 2); // stays visible around a single thread
        painter.setPen(QPen(QColor(220, 40, 40), 2));
        painter.drawRect(frame.intersected(QRectF(viewport()->rect()).adjusted(-4, -4, 4, 4)));
    }
}

void PlanView::resizeEvent(QResizeEvent* event)
{
    QAbstractScrollArea::resizeEvent(event);
    updateLayout();
}

void PlanView::updateLayout()
{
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
    m_press = event->position();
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
    if ((event->position() - m_press).manhattanLength() > 3.0)
        return;
    if (const std::optional<Point> threads = threadsAt(event->position())) {
        if (event->modifiers().testFlag(Qt::ControlModifier))
            Q_EMIT toggled(*threads);
        else
            Q_EMIT clicked(*threads);
    }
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
    : QWidget(parent, Qt::Window), m_workspace(workspace), m_view(new PlanView), m_cut(new QComboBox),
      m_section(new SectionView), m_zoom(new QLabel), m_status(new QLabel)
{
    setObjectName(u"jacquardPreview"_s);
    setAttribute(Qt::WA_DeleteOnClose);
    setWindowTitle(tr("Cloth Preview"));
    auto* look = new QComboBox;
    look->setObjectName(u"previewLook"_s);
    look->addItem(tr("Face of the cloth"), static_cast<int>(PlanLook::Cloth));
    look->addItem(tr("Back of the cloth"), static_cast<int>(PlanLook::Back));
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
    m_cut->setObjectName(u"previewCut"_s);
    m_cut->addItem(tr("No section"));
    m_cut->addItem(tr("Cut along the weft"));
    m_cut->addItem(tr("Cut along the warp"));
    m_cut->setToolTip(tr("Shows the threads from the side, at the place you clicked last"));
    bar->addWidget(m_cut);
    bar->addStretch();
    auto* layout = new QVBoxLayout(this);
    layout->addLayout(bar);
    layout->addWidget(m_view, 3);
    layout->addWidget(m_section, 1);
    m_section->hide();
    layout->addWidget(m_status);
    resize(760, 640);

    connect(look, &QComboBox::currentIndexChanged, this,
            [this, look] { m_view->setLook(static_cast<PlanLook>(look->currentData().toInt())); });
    connect(m_view, &PlanView::scaleChanged, this, [this] {
        const PlanScale scale = m_view->scale();
        m_zoom->setText(scale.threadsPerPixel > 1 ? tr("%1 threads per pixel").arg(scale.threadsPerPixel)
                                                  : tr("%1 pixels per thread").arg(scale.pixelsPerThread));
    });
    connect(m_cut, &QComboBox::currentIndexChanged, this, &JacquardPreviewWindow::showSection);
    connect(m_view, &PlanView::clicked, this, [this](Point threads) {
        m_place = threads;
        showSection();
    });
    connect(m_view, &PlanView::toggled, this, [this](Point threads) {
        const TextileWorkspace::JobPtr job = m_workspace.job();
        if (!job || !m_workspace.isJobCurrent())
            return; // the plan that is shown is not the one of the design any more
        m_workspace.change("Change Lift Mark", [&](TextileData& data) {
            addBindings(data, {{threads.x, threads.y, !job->plan.isWarpUp(threads.x, threads.y)}}, {job->plan.ends(), job->plan.picks()});
        });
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
    showSection();
    if (m_workspace.canRefresh())
        m_delay.start(); // when there is a pause in drawing
}

void JacquardPreviewWindow::showSection()
{
    const TextileWorkspace::JobPtr job = m_workspace.job();
    const int choice = m_cut->currentIndex();
    m_section->setVisible(choice != 0);
    if (choice == 0 || !job)
        return;
    const bool alongWeft = choice == 1;
    const LiftPlan& plan = job->plan;
    const Point place{std::min(m_place.x, plan.ends() - 1), std::min(m_place.y, plan.picks() - 1)};
    const int round = static_cast<int>((alongWeft ? job->data.warpOrder : job->data.weftOrder).size());
    const int count = std::max(24, round * 12);
    // The place is in the middle, and the cut begins with a whole round.
    const int middle = alongWeft ? place.x : place.y;
    const int first = (middle - count / 2) / round * round;
    m_section->setSection(crossSection(plan, job->data, alongWeft, first, count, alongWeft ? place.y : place.x));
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
        m_status->setText(tr("%1 ends × %2 picks. Drag to move, turn the wheel to zoom. Hold %3 and click to change a single lift mark.")
                              .arg(locale.toString(job->plan.ends()), locale.toString(job->plan.picks()))
                              .arg(controlKey()));
    }
}

} // namespace loom::ui
