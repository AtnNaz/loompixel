#include "ui/features/EdgeStripes.h"

#include "textile/ThreadSelection.h"
#include "ui/CanvasView.h"
#include "ui/ColorPanel.h"
#include "ui/FeatureHost.h"
#include "ui/features/TextileWorkspace.h"
#include "ui/features/ThreadSystemsEdit.h"

#include <QEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QToolTip>

#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

namespace loom::ui {
namespace {

constexpr int kLane = 12;

} // namespace

EdgeStripes::EdgeStripes(TextileWorkspace& workspace, CanvasViewport& viewport, bool warp)
    : QWidget(&viewport), m_workspace(workspace), m_viewport(viewport), m_warp(warp)
{
    setObjectName(warp ? QStringLiteral("warpStripes") : QStringLiteral("weftStripes"));
    setMouseTracking(true);
    setCursor(warp ? Qt::SplitHCursor : Qt::SplitVCursor);
    setAttribute(Qt::WA_OpaquePaintEvent);
    viewport.installEventFilter(this);
    connect(&viewport, &CanvasViewport::viewChanged, this, qOverload<>(&QWidget::update));
    connect(&viewport, &CanvasViewport::backendChanged, this, &QWidget::raise); // the new surface would cover it
    connect(&workspace, &TextileWorkspace::dataChanged, this, [this] {
        place(); // the number of lanes may have changed
        update();
    });
    place();
    show();
    raise();
}

int EdgeStripes::systems() const { return m_warp ? m_workspace.data().warpSystems() : m_workspace.data().weftSystems(); }

int EdgeStripes::lines() const
{
    if (!m_workspace.session())
        return 0;
    const Size size = m_workspace.session()->document().size();
    return m_warp ? size.width : size.height;
}

void EdgeStripes::place()
{
    const int width = kLane * systems() + 1;
    if (m_warp)
        setGeometry(0, 0, m_viewport.width(), width);
    else
        setGeometry(0, 0, width, m_viewport.height());
}

double EdgeStripes::positionOf(double line) const
{
    const PointF device = m_viewport.view().toDevice(m_warp ? PointF{line, 0.0} : PointF{0.0, line});
    return (m_warp ? device.x : device.y) / devicePixelRatioF();
}

std::optional<EdgeStripes::Place> EdgeStripes::placeAt(QPointF position, bool clamped) const
{
    const double scale = devicePixelRatioF();
    const PointF design = m_viewport.view().toCanvas({position.x() * scale, position.y() * scale});
    int line = static_cast<int>(std::floor(m_warp ? design.x : design.y));
    const int lane = static_cast<int>((m_warp ? position.y() : position.x()) / kLane);
    if (clamped)
        line = std::clamp(line, 0, lines() - 1);
    if (line < 0 || line >= lines())
        return std::nullopt;
    return Place{std::clamp(lane, 0, systems() - 1), line};
}

void EdgeStripes::paintEvent(QPaintEvent*)
{
    QPainter painter(this);
    painter.fillRect(rect(), palette().color(QPalette::Dark));
    if (!m_workspace.isUsable() || lines() == 0)
        return;
    const TextileData& data = m_workspace.data();
    const int length = m_warp ? width() : height();
    const double perLine = positionOf(1.0) - positionOf(0.0);
    const int first = std::clamp(static_cast<int>(std::floor(-positionOf(0.0) / perLine)), 0, lines() - 1);
    const int last = std::clamp(static_cast<int>(std::ceil((length - positionOf(0.0)) / perLine)), first, lines() - 1);
    for (int system = 0; system < systems(); ++system) {
        const int own = (m_warp ? data.endsPerPixel : data.picksPerPixel) * threadsOfSystem(m_warp ? data.warpOrder : data.weftOrder, system);
        const std::vector<Rgba8> colors
            = threadColors((m_warp ? data.warpSystem(system) : data.weftSystem(system)).colors, own * lines());
        // Neighbouring threads of one colour are one rectangle.
        for (int thread = first * own; thread < (last + 1) * own;) {
            int end = thread + 1;
            while (end < (last + 1) * own && colors[static_cast<std::size_t>(end)] == colors[static_cast<std::size_t>(thread)])
                ++end;
            const double from = positionOf(static_cast<double>(thread) / own);
            const double to = positionOf(static_cast<double>(end) / own);
            const QRectF part = m_warp ? QRectF(from, system * kLane, to - from, kLane - 1) : QRectF(system * kLane, from, kLane - 1, to - from);
            painter.fillRect(part, toQColor(colors[static_cast<std::size_t>(thread)]));
            thread = end;
        }
    }
    if (m_from && m_to) {
        const double from = positionOf(std::min(m_from->line, m_to->line));
        const double to = positionOf(std::max(m_from->line, m_to->line) + 1);
        const int lane = m_from->system * kLane;
        painter.setPen(QPen(palette().color(QPalette::Highlight), 2));
        painter.drawRect(m_warp ? QRectF(from, lane + 1, to - from, kLane - 3) : QRectF(lane + 1, from, kLane - 3, to - from));
    }
}

void EdgeStripes::mousePressEvent(QMouseEvent* event)
{
    const std::optional<Place> place = placeAt(event->position(), false);
    if (!place || !m_workspace.isUsable())
        return;
    if (event->button() == Qt::RightButton) {
        const TextileData& data = m_workspace.data();
        const int own = (m_warp ? data.endsPerPixel : data.picksPerPixel)
            * threadsOfSystem(m_warp ? data.warpOrder : data.weftOrder, place->system);
        const std::vector<Rgba8> colors
            = threadColors((m_warp ? data.warpSystem(place->system) : data.weftSystem(place->system)).colors, own * (place->line + 1));
        m_workspace.host().editor().setColor(colors[static_cast<std::size_t>(place->line * own)]);
    } else if (event->button() == Qt::LeftButton) {
        m_from = m_to = place;
        update();
    }
}

void EdgeStripes::mouseMoveEvent(QMouseEvent* event)
{
    if (m_from) {
        m_to = placeAt(event->position(), true);
        update();
    }
    const std::optional<Place> place = placeAt(event->position(), false);
    if (!place)
        return;
    const QString lanes = systemLabel(m_workspace.data(), m_warp, place->system);
    QToolTip::showText(event->globalPosition().toPoint(),
                       (m_warp ? tr("%1, column %2. Drag to give ends the drawing colour; right-click to take their colour.")
                               : tr("%1, row %2. Drag to give picks the drawing colour; right-click to take their colour."))
                           .arg(lanes)
                           .arg(place->line + 1),
                       this);
}

void EdgeStripes::mouseReleaseEvent(QMouseEvent* event)
{
    if (event->button() != Qt::LeftButton || !m_from)
        return;
    const Place from = *std::exchange(m_from, std::nullopt);
    const Place to = std::exchange(m_to, std::nullopt).value_or(from);
    update();
    if (!m_workspace.session())
        return;
    Rgba8 color = m_workspace.host().editor().color();
    color.a = 255; // yarn is not transparent
    const Size design = m_workspace.session()->document().size();
    m_workspace.change(m_warp ? "Change Warp Colours" : "Change Weft Colours", [&](TextileData& data) {
        setThreadColor(data, m_warp, from.system, std::min(from.line, to.line), std::max(from.line, to.line), color, design);
    });
}

void EdgeStripes::leaveEvent(QEvent*) { QToolTip::hideText(); }

bool EdgeStripes::eventFilter(QObject* watched, QEvent* event)
{
    if (event->type() == QEvent::Resize)
        place();
    return QWidget::eventFilter(watched, event);
}

} // namespace loom::ui
