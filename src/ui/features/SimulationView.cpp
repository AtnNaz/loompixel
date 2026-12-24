#include "ui/features/SimulationView.h"
#include "ui/EngineText.h"
#include "ui/ScreenFit.h"

#include "core/Parallel.h"

#include <QKeyEvent>
#include <QMetaObject>
#include <QMouseEvent>
#include <QPainter>
#include <QResizeEvent>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <exception>
#include <new>
#include <utility>

namespace loom::ui {
namespace {

constexpr int kTile = 256;
constexpr int kMargin = 16; ///< around a fitted picture, screen pixels
/// A changed setting lets a picture that is being drawn finish for so long. On a
/// fast computer the picture then follows the pointer; on a slow one it is not
/// held up by pictures that nobody needs any more.
constexpr int kPatience = 300; // ms

int tileOf(int position) { return floorDiv(position, kTile); }

} // namespace

/// Everything a worker needs, so that it never touches the widget.
struct SimulationView::Job {
    std::shared_ptr<const SimulationDesign> design;
    simulation::Settings settings;
    double scale = 1.0;
    std::uint64_t scaleId = 0;
    std::uint64_t version = 0;
    bool flat = false;
    std::vector<QPoint> rough; ///< to be shown quickly
    std::vector<QPoint> final;
    std::shared_ptr<std::atomic<bool>> cancelled;
};

SimulationView::SimulationView(QWidget* parent) : QWidget(parent)
{
    setObjectName(QStringLiteral("simulationView"));
    setFocusPolicy(Qt::StrongFocus);
    setCursor(Qt::OpenHandCursor);
    setMinimumSize(240, 180);
    m_pool.setMaxThreadCount(1); // each job uses the shared workers
    m_restart.setSingleShot(true);
    connect(&m_restart, &QTimer::timeout, this, [this] {
        if (m_cancelled)
            *m_cancelled = true;
    });
    onScreenScaleChange(*this, [this] { updateLayout(); });
}

SimulationView::~SimulationView()
{
    if (m_cancelled)
        *m_cancelled = true;
    m_pool.waitForDone();
}

void SimulationView::updateOutline()
{
    m_outline = m_design ? m_design->outline(m_settings) : nullptr;
}

void SimulationView::setDesign(std::shared_ptr<const SimulationDesign> design, const std::optional<Rect>& changed)
{
    const auto before = m_outline;
    m_design = std::move(design);
    updateOutline();
    ++m_version;
    m_failure.clear();
    const bool sameShape = before && m_outline && before->design().extent() == m_outline->design().extent()
        && before->pitch() == m_outline->pitch();
    if (sameShape && changed) {
        // Tiles out of reach of the change are as good as new.
        const double reach = m_outline->influence(m_scale);
        const simulation::DesignSource& source = m_outline->design();
        std::vector<QRectF> stale;
        for (const Rect& r : source.project(*changed)) {
            stale.emplace_back(QPointF((r.left() * source.pitchX() - reach) * m_scale, (r.top() * source.pitchY() - reach) * m_scale),
                               QPointF((r.right() * source.pitchX() + reach) * m_scale, (r.bottom() * source.pitchY() + reach) * m_scale));
        }
        for (Tiles& set : m_tiles) {
            for (auto tile = set.begin(); tile != set.end(); ++tile) {
                const QRectF area(tile.key() * kTile, QSizeF(kTile, kTile));
                const bool hit = std::any_of(stale.begin(), stale.end(), [&](const QRectF& r) { return r.intersects(area); });
                if (tile->version == m_version - 1 && !hit)
                    tile->version = m_version;
            }
        }
    }
    if (!sameShape)
        forgetPictures();
    if (m_fitted)
        fitToView();
    else
        constrain();
    requestTiles();
    update();
    Q_EMIT viewChanged();
}

void SimulationView::setSettings(const simulation::Settings& settings)
{
    if (settings == m_settings)
        return;
    m_settings = settings;
    updateOutline();
    ++m_version;
    m_failure.clear();
    if (m_outline && m_scale > m_outline->maximumScale())
        setScale(m_scale); // smaller tufts can be shown larger, and the reverse
    requestTiles();
    Q_EMIT viewChanged();
}

void SimulationView::setFlat(bool flat)
{
    if (flat == m_flat)
        return;
    m_flat = flat;
    m_previous = {}; // it would show the wrong one of the two
    m_failure.clear();
    requestTiles(true);
    update();
    Q_EMIT viewChanged();
}

// --------------------------------------------------------------------- view

Size SimulationView::deviceSize() const
{
    const QSize size = (QSizeF(this->size()) * devicePixelRatioF()).toSize();
    return {std::max(1, size.width()), std::max(1, size.height())};
}

double SimulationView::tuftPixels() const
{
    return m_outline ? m_scale * std::min(m_outline->pitch().x, m_outline->pitch().y) : 0.0;
}

bool SimulationView::showsTufts() const { return m_outline && m_outline->showsTufts(m_scale); }

Rect SimulationView::visiblePicture() const
{
    const Size size = deviceSize();
    return {-static_cast<int>(m_origin.x()), -static_cast<int>(m_origin.y()), size.width, size.height};
}

double SimulationView::fittingScale() const
{
    if (!m_outline)
        return 1.0;
    const simulation::DesignSource& source = m_outline->design();
    const Size size = deviceSize();
    const double width = source.extent().width * source.pitchX();
    const double height = source.extent().height * source.pitchY();
    return std::min(std::max(32.0, size.width - 2.0 * kMargin) / width, std::max(32.0, size.height - 2.0 * kMargin) / height);
}

void SimulationView::fitToView()
{
    if (!m_outline)
        return;
    const double scale = std::min(fittingScale(), m_outline->maximumScale());
    if (scale != m_scale) {
        keepPicture();
        m_scale = scale;
        ++m_scaleId;
        for (Tiles& set : m_tiles)
            set.clear();
    }
    m_fitted = true;
    constrain();
    requestTiles(true);
    update();
    Q_EMIT viewChanged();
}

void SimulationView::changeScale(double scale, QPointF anchor)
{
    if (!m_outline)
        return;
    // Half the fitted size is still useful to judge a carpet from a distance.
    scale = std::clamp(scale, std::min(0.5 * fittingScale(), m_outline->maximumScale()), m_outline->maximumScale());
    m_fitted = false;
    if (scale != m_scale) {
        keepPicture();
        m_origin = anchor - (anchor - m_origin) * (scale / m_scale);
        m_scale = scale;
        ++m_scaleId;
        for (Tiles& set : m_tiles)
            set.clear();
        constrain();
        requestTiles(true);
        update();
    }
    Q_EMIT viewChanged();
}

void SimulationView::setScale(double scale)
{
    const Size size = deviceSize();
    changeScale(scale, {size.width / 2.0, size.height / 2.0});
}

void SimulationView::zoomIn() { setScale(m_scale * 1.5); }
void SimulationView::zoomOut() { setScale(m_scale / 1.5); }

void SimulationView::zoomToTufts()
{
    if (m_outline)
        setScale(24.0 / std::min(m_outline->pitch().x, m_outline->pitch().y));
}

void SimulationView::moveTo(QPointF origin)
{
    m_origin = origin;
    m_fitted = false;
    constrain();
    requestTiles();
    update();
    Q_EMIT viewChanged();
}

void SimulationView::constrain()
{
    if (!m_outline)
        return;
    const Rect picture = m_outline->pictureArea(m_scale);
    const Size size = deviceSize();
    const auto place = [](double origin, int begin, int length, int available) {
        if (length + 2 * kMargin <= available)
            return std::floor((available - length) / 2.0) - begin; // centred
        return std::round(std::clamp(origin, static_cast<double>(available - kMargin - begin - length), static_cast<double>(kMargin - begin)));
    };
    m_origin = {place(m_origin.x(), picture.x, picture.width, size.width), place(m_origin.y(), picture.y, picture.height, size.height)};
}

void SimulationView::keepPicture()
{
    if (tiles().isEmpty())
        return;
    const Size size = deviceSize();
    QImage image(size.width, size.height, QImage::Format_RGBA8888_Premultiplied);
    if (image.isNull())
        return;
    image.fill(Qt::transparent);
    QPainter painter(&image);
    drawPrevious(painter);
    painter.setCompositionMode(QPainter::CompositionMode_Source);
    for (const QPoint tile : visibleTiles()) {
        if (const auto found = tiles().constFind(tile); found != tiles().constEnd())
            painter.drawImage(m_origin + QPointF(tile * kTile), found->image);
    }
    painter.end();
    m_previous = std::move(image);
    m_previousOrigin = m_origin;
    m_previousScale = m_scale;
}

void SimulationView::drawPrevious(QPainter& painter) const
{
    if (m_previous.isNull())
        return;
    const double grow = m_scale / m_previousScale;
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    painter.drawImage(QRectF(m_origin - m_previousOrigin * grow, QSizeF(m_previous.size()) * grow), m_previous);
}

void SimulationView::forgetPictures()
{
    m_previous = {};
    ++m_scaleId;
    for (Tiles& set : m_tiles)
        set.clear();
}

void SimulationView::showEvent(QShowEvent*) { requestTiles(); }

void SimulationView::resizeEvent(QResizeEvent*) { updateLayout(); }

void SimulationView::updateLayout()
{
    if (m_fitted) {
        fitToView();
        return;
    }
    constrain();
    requestTiles();
    Q_EMIT viewChanged();
}

// -------------------------------------------------------------------- tiles

std::vector<QPoint> SimulationView::visibleTiles() const
{
    std::vector<QPoint> result;
    if (!m_outline)
        return result;
    // One more pixel for the filter at the edge of the carpet.
    const Rect picture = m_outline->pictureArea(m_scale);
    const int reach = static_cast<int>(std::ceil(std::min(4096.0, m_outline->influence(m_scale) * m_scale)));
    const Rect area = visiblePicture().intersected({picture.x - reach, picture.y - reach, picture.width + 2 * reach, picture.height + 2 * reach});
    if (area.isEmpty())
        return result;
    for (int y = tileOf(area.top()); y <= tileOf(area.bottom() - 1); ++y) {
        for (int x = tileOf(area.left()); x <= tileOf(area.right() - 1); ++x)
            result.emplace_back(x, y);
    }
    // From the middle outwards, where one is looking.
    const Rect visible = visiblePicture();
    const QPointF centre = QPointF(visible.x + visible.width / 2.0, visible.y + visible.height / 2.0) / kTile - QPointF(0.5, 0.5);
    const auto distance = [centre](QPoint p) {
        const QPointF d = QPointF(p) - centre;
        return d.x() * d.x() + d.y() * d.y();
    };
    std::sort(result.begin(), result.end(), [&](QPoint a, QPoint b) {
        const double da = distance(a);
        const double db = distance(b);
        return da != db ? da < db : a.y() != b.y() ? a.y() < b.y() : a.x() < b.x();
    });
    return result;
}

bool SimulationView::isFinal(QPoint tile) const
{
    const auto found = tiles().constFind(tile);
    return found != tiles().constEnd() && found->quality == Quality::Final && found->version == m_version;
}

double SimulationView::completeness() const
{
    const std::vector<QPoint> visible = visibleTiles();
    if (visible.empty())
        return 1.0;
    const auto done = std::count_if(visible.begin(), visible.end(), [this](QPoint t) { return isFinal(t); });
    return static_cast<double>(done) / static_cast<double>(visible.size());
}

bool SimulationView::isComplete() const { return !m_cancelled && m_design && completeness() >= 1.0; }

void SimulationView::requestTiles(bool stopNow)
{
    if (!m_cancelled) {
        startJob();
        return;
    }
    m_again = true;
    const qint64 left = kPatience - m_jobTime.elapsed();
    if (stopNow || left <= 0)
        *m_cancelled = true;
    else if (!m_restart.isActive())
        m_restart.start(static_cast<int>(left));
}

void SimulationView::startJob()
{
    m_again = false;
    m_restart.stop();
    if (!m_design || !m_failure.isEmpty() || !isVisible())
        return;
    auto job = std::make_shared<Job>();
    const bool tufts = !m_flat && showsTufts();
    const std::vector<QPoint> visible = visibleTiles();
    for (const QPoint tile : visible) {
        if (isFinal(tile))
            continue;
        // An old picture of the tufts says more than a new rough one.
        if (tufts && !tiles().contains(tile))
            job->rough.push_back(tile);
        job->final.push_back(tile);
    }
    if (job->final.empty()) {
        Q_EMIT progressChanged();
        return;
    }
    // Moving back and forth should not draw anything twice, within limits.
    if (tiles().size() > static_cast<qsizetype>(visible.size()) * 4 + 64) {
        Tiles kept;
        for (const QPoint tile : visible) {
            if (const auto found = tiles().constFind(tile); found != tiles().constEnd())
                kept.insert(tile, *found);
        }
        tiles() = std::move(kept);
    }
    job->design = m_design;
    job->settings = m_outline->settings();
    job->scale = m_scale;
    job->scaleId = m_scaleId;
    job->version = m_version;
    job->flat = m_flat;
    job->cancelled = m_cancelled = std::make_shared<std::atomic<bool>>(false);
    m_jobTime.start();

    m_pool.start([this, job] {
        const auto cancelled = [job] { return job->cancelled->load(); };
        QString error;
        try {
            const auto drawing = job->design->simulation(job->settings, cancelled);
            if (!drawing && !cancelled()) {
                error = engineText(job->design->failure());
                if (error.isEmpty())
                    throw std::bad_alloc();
            }
            const auto draw = [&](const std::vector<QPoint>& wanted, simulation::Rendering rendering, bool final) {
                if (!drawing || cancelled() || !drawing->prepare(job->scale, rendering, cancelled))
                    return;
                // Groups of tiles, so that the canvas gets its turn on the workers.
                const std::size_t group = std::max<std::size_t>(4, parallelThreadCount());
                for (std::size_t start = 0; start < wanted.size() && !cancelled(); start += group) {
                    parallelFor(std::min(group, wanted.size() - start), [&](std::size_t i) {
                        const QPoint tile = wanted[start + i];
                        QImage image(kTile, kTile, QImage::Format_RGBA8888);
                        if (image.isNull())
                            throw std::bad_alloc();
                        const Rect area{tile.x() * kTile, tile.y() * kTile, kTile, kTile};
                        if (!drawing->render(area, job->scale, rendering, reinterpret_cast<Rgba8*>(image.bits()),
                                             static_cast<std::ptrdiff_t>(image.bytesPerLine() / 4), cancelled))
                            return;
                        image.convertTo(QImage::Format_RGBA8888_Premultiplied);
                        QMetaObject::invokeMethod(
                            this, [this, job, tile, image, final] { accept(job->scaleId, job->version, job->flat, tile, image, final); },
                            Qt::QueuedConnection);
                    });
                }
            };
            draw(job->rough, simulation::Rendering::Averaged, false);
            draw(job->final, job->flat ? simulation::Rendering::Flat : simulation::Rendering::Detailed, true);
        } catch (const std::bad_alloc&) {
            error = tr("There is not enough memory for this picture.");
        } catch (const std::exception& e) {
            error = QString::fromUtf8(e.what());
        }
        // The destructor waits for this function; what is queued then is dropped.
        QMetaObject::invokeMethod(this, [this, error] { finishJob(error); }, Qt::QueuedConnection);
    });
    Q_EMIT progressChanged();
}

void SimulationView::accept(std::uint64_t scaleId, std::uint64_t version, bool flat, QPoint tile, const QImage& image, bool final)
{
    if (scaleId != m_scaleId)
        return;
    Tile& target = m_tiles[flat ? 1 : 0][tile];
    if (target.quality != Quality::None && target.version > version)
        return;
    target = {image, final ? Quality::Final : Quality::Rough, version};
    if (flat != m_flat)
        return;
    const QRectF area(m_origin + QPointF(tile * kTile), QSizeF(kTile, kTile));
    const double ratio = devicePixelRatioF();
    update(QRectF(area.topLeft() / ratio, area.size() / ratio).toAlignedRect().adjusted(-1, -1, 1, 1));
    Q_EMIT progressChanged();
}

void SimulationView::finishJob(const QString& error)
{
    m_cancelled.reset();
    m_restart.stop();
    if (!error.isEmpty()) {
        m_failure = error;
        m_again = false;
    }
    if (m_again || completeness() < 1.0)
        startJob();
    if (!m_cancelled) {
        m_previous = {};
        update();
        Q_EMIT progressChanged();
    }
}

void SimulationView::paintEvent(QPaintEvent* event)
{
    QPainter painter(this);
    painter.fillRect(event->rect(), palette().color(QPalette::Dark));
    if (!m_outline)
        return;
    const double ratio = devicePixelRatioF();
    painter.save();
    painter.scale(1.0 / ratio, 1.0 / ratio);
    drawPrevious(painter);
    const Rect picture = m_outline->pictureArea(m_scale);
    for (const QPoint tile : visibleTiles()) {
        const auto found = tiles().constFind(tile);
        if (found == tiles().constEnd())
            continue;
        const QPointF corner = m_origin + QPointF(tile * kTile);
        // The stand-in must not shine through where the carpet ends.
        const Rect all{tile.x() * kTile, tile.y() * kTile, kTile, kTile};
        if (!m_previous.isNull() && !picture.contains(all))
            painter.fillRect(QRectF(corner, QSizeF(kTile, kTile)), palette().color(QPalette::Dark));
        painter.drawImage(corner, found->image);
    }
    painter.restore();

    // A scale bar of a round length, about a hundred points long.
    const double perPoint = m_scale / ratio;
    double length = std::pow(10.0, std::floor(std::log10(140.0 / perPoint)));
    for (const double factor : {5.0, 2.0}) {
        if (length * factor * perPoint <= 140.0) {
            length *= factor;
            break;
        }
    }
    const QString text = length >= 1000.0 ? tr("%L1 m").arg(length / 1000.0) : length >= 10.0 ? tr("%L1 cm").arg(length / 10.0) : tr("%L1 mm").arg(length);
    const double bar = length * perPoint;
    const int line = fontMetrics().height();
    const QRectF box(10.0, height() - line - 24.0, std::max(bar, static_cast<double>(fontMetrics().horizontalAdvance(text))) + 16.0, line + 14.0);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(Qt::NoPen);
    painter.setBrush(QColor(0, 0, 0, 150));
    painter.drawRoundedRect(box, 4.0, 4.0);
    painter.setPen(Qt::white);
    painter.drawText(QRectF(box.left(), box.top() + 2.0, box.width(), line), Qt::AlignCenter, text);
    painter.fillRect(QRectF(box.center().x() - bar / 2.0, box.bottom() - 7.0, bar, 2.0), Qt::white);
}

// -------------------------------------------------------------------- input

void SimulationView::wheelEvent(QWheelEvent* event)
{
    const double steps = event->angleDelta().y() / 120.0;
    event->accept();
    if (steps != 0.0)
        changeScale(m_scale * std::pow(1.25, steps), event->position() * devicePixelRatioF());
}

void SimulationView::mousePressEvent(QMouseEvent* event)
{
    if (event->button() != Qt::LeftButton && event->button() != Qt::MiddleButton)
        return;
    m_panAnchor = m_origin - event->position() * devicePixelRatioF();
    setCursor(Qt::ClosedHandCursor);
}

void SimulationView::mouseMoveEvent(QMouseEvent* event)
{
    if (m_panAnchor)
        moveTo(*m_panAnchor + event->position() * devicePixelRatioF());
}

void SimulationView::mouseReleaseEvent(QMouseEvent*)
{
    m_panAnchor.reset();
    setCursor(Qt::OpenHandCursor);
}

void SimulationView::keyPressEvent(QKeyEvent* event)
{
    const double step = 60.0 * devicePixelRatioF();
    switch (event->key()) {
    case Qt::Key_Plus:
    case Qt::Key_Equal: zoomIn(); break;
    case Qt::Key_Minus: zoomOut(); break;
    case Qt::Key_0: fitToView(); break;
    case Qt::Key_1: zoomToTufts(); break;
    case Qt::Key_Left: moveTo(m_origin + QPointF(step, 0)); break;
    case Qt::Key_Right: moveTo(m_origin - QPointF(step, 0)); break;
    case Qt::Key_Up: moveTo(m_origin + QPointF(0, step)); break;
    case Qt::Key_Down: moveTo(m_origin - QPointF(0, step)); break;
    default: QWidget::keyPressEvent(event);
    }
}

} // namespace loom::ui
