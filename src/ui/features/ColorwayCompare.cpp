#include "ui/features/ColorwayCompare.h"

#include "ui/ScreenFit.h"

#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QListWidget>
#include <QMouseEvent>
#include <QPainter>
#include <QSet>
#include <QSignalBlocker>
#include <QSplitter>
#include <QToolButton>
#include <QVBoxLayout>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>
#include <utility>

namespace loom::ui {
namespace {

constexpr int kGap = 8;
constexpr int kShownAtFirst = 8; ///< colourways checked when the window opens
constexpr qulonglong kOriginal = 0;

} // namespace

// ------------------------------------------------------ ColorwayCompareView

ColorwayCompareView::ColorwayCompareView(QWidget* parent) : QWidget(parent)
{
    setFocusPolicy(Qt::StrongFocus);
    setCursor(Qt::OpenHandCursor);
    setMinimumSize(160, 120);
    m_refine.setSingleShot(true);
    m_refine.setInterval(150);
    connect(&m_refine, &QTimer::timeout, this, [this] {
        m_coarse = false;
        if (m_view.zoom() < 1.0)
            m_indexStale = true;
        update();
    });
    onScreenScaleChange(*this, [this] { updateLayout(); });
}

void ColorwayCompareView::setContent(DocumentState state, std::vector<Picture> pictures)
{
    const bool resized = state.size != m_state.size;
    m_state = std::move(state);
    m_pictures = std::move(pictures);
    if (resized) {
        m_view.setCanvas(m_state.size);
        m_fitted = true;
    }
    m_indexStale = true;
    updateLayout();
    update();
}

void ColorwayCompareView::updateLayout()
{
    const int count = std::max(1, pictureCount());
    const int caption = fontMetrics().height() + 4;
    // The number of columns that shows the design largest.
    double best = -1.0;
    for (int columns = 1; columns <= count; ++columns) {
        const int rows = (count + columns - 1) / columns;
        const QSize cell((width() - kGap) / columns - kGap, (height() - kGap) / rows - kGap);
        const double scale = std::min(static_cast<double>(cell.width()) / std::max(1, m_state.size.width),
                                      static_cast<double>(cell.height() - caption) / std::max(1, m_state.size.height));
        if (scale > best || columns == 1) {
            best = scale;
            m_columns = columns;
            m_cell = cell;
        }
    }
    const QSize picture = pictureRect(0).size() * devicePixelRatioF();
    m_view.setViewport({std::max(0, picture.width()), std::max(0, picture.height())});
    if (m_fitted)
        m_view.fit();
    m_indexStale = true;
    Q_EMIT viewChanged();
}

QRect ColorwayCompareView::pictureRect(int index) const
{
    const int caption = fontMetrics().height() + 4;
    return {kGap + index % m_columns * (m_cell.width() + kGap), kGap + index / m_columns * (m_cell.height() + kGap) + caption,
            std::max(1, m_cell.width()), std::max(1, m_cell.height() - caption)};
}

void ColorwayCompareView::updateImages()
{
    const Size size = m_view.viewport();
    if (m_indexStale) {
        // Reduced designs are averaged, so that fine structures do not turn into
        // random dots. The limit keeps drawing fluent on large screens.
        m_perPixel = 1;
        if (m_view.zoom() < 1.0 && !m_coarse) {
            m_perPixel = std::min(4, static_cast<int>(std::ceil(1.0 / m_view.zoom())));
            while (m_perPixel > 1 && size.area() * m_perPixel * m_perPixel > 6'000'000)
                --m_perPixel;
        }
        const auto samples = [this](int length, int origin) {
            std::vector<int> positions;
            positions.reserve(static_cast<std::size_t>(length) * static_cast<std::size_t>(m_perPixel));
            for (int i = 0; i < length * m_perPixel; ++i)
                positions.push_back(static_cast<int>(std::floor(((i + 0.5) / m_perPixel - origin) / m_view.zoom())));
            return positions;
        };
        const Point origin = m_view.origin();
        m_index = ColorIndexMap(m_state, samples(size.width, origin.x), samples(size.height, origin.y));
        m_indexStale = false;
        m_imagesStale = true;
    }
    if (!m_imagesStale)
        return;
    m_imagesStale = false;
    m_images.assign(m_pictures.size(), {});
    for (std::size_t i = 0; i < m_pictures.size(); ++i) {
        QImage image(size.width, size.height, QImage::Format_RGBA8888_Premultiplied);
        if (image.isNull())
            continue;
        paintIndexMap(m_index, m_index.colors(m_pictures[i].map), m_perPixel, reinterpret_cast<Rgba8*>(image.bits()),
                      static_cast<std::ptrdiff_t>(image.bytesPerLine() / 4));
        image.setDevicePixelRatio(devicePixelRatioF());
        m_images[i] = std::move(image);
    }
}

void ColorwayCompareView::paintEvent(QPaintEvent*)
{
    QPainter painter(this);
    painter.fillRect(rect(), palette().color(QPalette::Dark));
    if (m_pictures.empty() || m_state.layers.empty()) {
        painter.setPen(palette().color(QPalette::BrightText));
        painter.drawText(rect(), Qt::AlignCenter, tr("Choose what to compare in the list."));
        return;
    }
    updateImages();
    const double scale = devicePixelRatioF();
    const PointF topLeft = m_view.toDevice({0.0, 0.0});
    const PointF bottomRight = m_view.toDevice({double(m_state.size.width), double(m_state.size.height)});
    const QRectF canvas(QPointF(topLeft.x, topLeft.y) / scale, QPointF(bottomRight.x, bottomRight.y) / scale);
    for (int i = 0; i < pictureCount(); ++i) {
        const QRect area = pictureRect(i);
        const QRectF visible = canvas.translated(area.topLeft()).intersected(QRectF(area));
        const int top = visible.isEmpty() ? area.y() : static_cast<int>(visible.top());
        const QRect title(area.x(), top - fontMetrics().height() - 4, area.width(), fontMetrics().height() + 2);
        painter.setPen(palette().color(QPalette::BrightText));
        painter.drawText(title, Qt::AlignLeft | Qt::AlignVCenter | Qt::TextSingleLine,
                         fontMetrics().elidedText(m_pictures[static_cast<std::size_t>(i)].name.simplified(), Qt::ElideRight,
                                                  title.width()));
        painter.fillRect(visible, Qt::white);
        painter.fillRect(visible, QBrush(QColor(0xD8, 0xD8, 0xD8), Qt::Dense4Pattern));
        painter.drawImage(area.topLeft(), m_images[static_cast<std::size_t>(i)]);
    }
}

void ColorwayCompareView::resizeEvent(QResizeEvent*) { updateLayout(); }

void ColorwayCompareView::onViewChanged()
{
    m_indexStale = true;
    m_coarse = true;
    m_refine.start();
    update();
    Q_EMIT viewChanged();
}

PointF ColorwayCompareView::centre() const { return {m_view.viewport().width / 2.0, m_view.viewport().height / 2.0}; }

void ColorwayCompareView::zoomAt(double zoom, PointF anchor)
{
    m_view.setZoom(zoom, anchor);
    m_fitted = false;
    onViewChanged();
}

void ColorwayCompareView::zoomIn() { zoomAt(ViewTransform::nextZoomStep(m_view.zoom()), centre()); }
void ColorwayCompareView::zoomOut() { zoomAt(ViewTransform::previousZoomStep(m_view.zoom()), centre()); }
void ColorwayCompareView::setZoom(double zoom) { zoomAt(zoom, centre()); }

void ColorwayCompareView::fitToPicture()
{
    m_view.fit();
    m_fitted = true;
    onViewChanged();
}

void ColorwayCompareView::wheelEvent(QWheelEvent* event)
{
    const double steps = event->angleDelta().y() / 120.0;
    event->accept();
    if (steps == 0.0)
        return;
    PointF anchor = centre();
    for (int i = 0; i < pictureCount(); ++i) {
        if (const QRect area = pictureRect(i); area.contains(event->position().toPoint())) {
            const QPointF inside = (event->position() - area.topLeft()) * devicePixelRatioF();
            anchor = {inside.x(), inside.y()};
        }
    }
    zoomAt(m_view.zoom() * std::pow(1.25, steps), anchor);
}

void ColorwayCompareView::mousePressEvent(QMouseEvent* event)
{
    if (event->button() != Qt::LeftButton && event->button() != Qt::MiddleButton)
        return;
    m_panAnchor = event->position();
    setCursor(Qt::ClosedHandCursor);
}

void ColorwayCompareView::mouseMoveEvent(QMouseEvent* event)
{
    if (!m_panAnchor)
        return;
    const QPointF moved = (event->position() - *m_panAnchor) * devicePixelRatioF();
    m_panAnchor = event->position();
    m_view.panBy(moved.x(), moved.y());
    m_fitted = false;
    onViewChanged();
}

void ColorwayCompareView::mouseReleaseEvent(QMouseEvent*)
{
    m_panAnchor.reset();
    setCursor(Qt::OpenHandCursor);
}

void ColorwayCompareView::keyPressEvent(QKeyEvent* event)
{
    const double step = 40.0 * devicePixelRatioF();
    const auto pan = [this](double x, double y) {
        m_view.panBy(x, y);
        m_fitted = false;
        onViewChanged();
    };
    switch (event->key()) {
    case Qt::Key_Plus:
    case Qt::Key_Equal: zoomIn(); break;
    case Qt::Key_Minus: zoomOut(); break;
    case Qt::Key_0: fitToPicture(); break;
    case Qt::Key_1: setZoom(1.0); break;
    case Qt::Key_Left: pan(step, 0); break;
    case Qt::Key_Right: pan(-step, 0); break;
    case Qt::Key_Up: pan(0, step); break;
    case Qt::Key_Down: pan(0, -step); break;
    default: QWidget::keyPressEvent(event);
    }
}

// ---------------------------------------------------- ColorwayCompareWindow

ColorwayCompareWindow::ColorwayCompareWindow(DocumentSession& session, QWidget* parent)
    : QWidget(parent, Qt::Window)
    , m_session(&session)
    , m_view(new ColorwayCompareView)
    , m_list(new QListWidget)
    , m_zoom(new QLabel)
{
    setObjectName(QStringLiteral("colorwayCompare"));
    setAttribute(Qt::WA_DeleteOnClose);
    setWindowTitle(tr("Compare Colourways – %1").arg(session.displayName()));

    const auto button = [this](const QString& text, const QString& hint, void (ColorwayCompareView::*action)()) {
        auto* result = new QToolButton;
        result->setText(text);
        result->setToolTip(hint);
        connect(result, &QToolButton::clicked, m_view, action);
        return result;
    };
    auto* bar = new QHBoxLayout;
    bar->addWidget(button(QStringLiteral("−"), tr("Zoom out"), &ColorwayCompareView::zoomOut));
    bar->addWidget(m_zoom);
    bar->addWidget(button(QStringLiteral("+"), tr("Zoom in"), &ColorwayCompareView::zoomIn));
    bar->addWidget(button(tr("Fit"), tr("Show the whole design"), &ColorwayCompareView::fitToPicture));
    bar->addStretch();
    bar->addWidget(new QLabel(tr("Drag to move, turn the wheel to zoom. All pictures move together.")));
    auto* splitter = new QSplitter;
    splitter->addWidget(m_list);
    splitter->addWidget(m_view);
    splitter->setStretchFactor(1, 1);
    splitter->setSizes({180, 900});
    auto* layout = new QVBoxLayout(this);
    layout->addLayout(bar);
    layout->addWidget(splitter, 1);
    resize(1100, 700);

    connect(m_view, &ColorwayCompareView::viewChanged, this, [this] {
        m_zoom->setText(tr("%1%").arg(m_view->view().zoom() * 100.0, 0, 'f', m_view->view().zoom() < 0.1 ? 1 : 0));
    });
    connect(m_list, &QListWidget::itemChanged, this, &ColorwayCompareWindow::showChecked);
    m_refresh.setSingleShot(true);
    m_refresh.setInterval(0); // several changes in a row are drawn once
    connect(&m_refresh, &QTimer::timeout, this, &ColorwayCompareWindow::refresh);
    connect(&session, &DocumentSession::changed, this, [this](const DocumentChange& change) {
        if (change.colorways || change.layers || change.canvasSize || !change.pixels.isEmpty())
            m_refresh.start();
    });
    connect(&session, &QObject::destroyed, this, &QWidget::close);
    refresh();
}

void ColorwayCompareWindow::refresh()
{
    if (!m_session)
        return;
    const DocumentState& state = m_session->document().state();
    const bool first = m_list->count() == 0;
    QSet<qulonglong> unchecked;
    for (int i = 0; i < m_list->count(); ++i) {
        const qulonglong id = m_list->item(i)->data(Qt::UserRole).toULongLong();
        if (m_list->item(i)->checkState() != Qt::Checked)
            unchecked << id;
    }
    {
        const QSignalBlocker blocker(m_list);
        m_list->clear();
        const auto add = [&](const QString& name, qulonglong id) {
            auto* item = new QListWidgetItem(name, m_list);
            item->setData(Qt::UserRole, id);
            item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsUserCheckable);
            const bool show = first ? m_list->count() <= kShownAtFirst + 1 : !unchecked.contains(id);
            item->setCheckState(show ? Qt::Checked : Qt::Unchecked);
        };
        add(tr("Original"), kOriginal);
        for (const Colorway& colorway : state.colorways)
            add(QString::fromStdString(colorway.name), colorway.id);
    }
    showChecked();
}

void ColorwayCompareWindow::showChecked()
{
    if (!m_session)
        return;
    const DocumentState& state = m_session->document().state();
    std::vector<ColorwayCompareView::Picture> pictures;
    for (int i = 0; i < m_list->count(); ++i) {
        const QListWidgetItem* item = m_list->item(i);
        if (item->checkState() != Qt::Checked)
            continue;
        const qulonglong id = item->data(Qt::UserRole).toULongLong();
        if (i == 0)
            pictures.push_back({item->text(), {}});
        else if (const Colorway* colorway = findColorway(state, id))
            pictures.push_back({item->text(), ColorMap(colorway->mappings)});
    }
    m_view->setContent(state, std::move(pictures));
}

} // namespace loom::ui
