#include "ui/features/WeaveGrid.h"

#include "textile/WeaveTools.h"
#include "ui/ColorPanel.h"

#include <QKeyEvent>
#include <QMouseEvent>
#include <QPaintEvent>
#include <QPainter>

#include <algorithm>
#include <cstddef>

namespace loom::ui {
namespace {

constexpr int kGridSide = 224; ///< the size aimed at
constexpr int kSmallestCell = 7;
constexpr int kLargestCell = 22;
constexpr int kGroup = 8;
constexpr int kThread = 4; ///< pixels per thread in the repeat view

} // namespace

// ------------------------------------------------------------------ WeaveGrid

WeaveGrid::WeaveGrid(QWidget* parent) : QWidget(parent)
{
    setFocusPolicy(Qt::StrongFocus);
    setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    setAccessibleName(tr("Weave draft"));
}

void WeaveGrid::setWeave(const Weave& weave)
{
    m_weave = weave;
    m_end = std::min(m_end, weave.ends() - 1);
    m_pick = std::min(m_pick, weave.picks() - 1);
    updateFloats();
    setFixedSize(sizeHint());
    update();
}

void WeaveGrid::setFloatLimit(int limit)
{
    m_limit = limit;
    updateFloats();
    update();
}

void WeaveGrid::updateFloats()
{
    m_floats = m_limit > 0 ? m_weave.floatsLongerThan(m_limit) : std::vector<Float>{};
}

int WeaveGrid::cellSize() const
{
    return std::clamp(kGridSide / std::max(m_weave.ends(), m_weave.picks()), kSmallestCell, kLargestCell);
}

QRect WeaveGrid::cellRect(int end, int pick) const
{
    const int cell = cellSize();
    return {end * cell, pick * cell, cell, cell};
}

QSize WeaveGrid::sizeHint() const { return {m_weave.ends() * cellSize() + 1, m_weave.picks() * cellSize() + 1}; }

void WeaveGrid::paintEvent(QPaintEvent* event)
{
    QPainter painter(this);
    const int cell = cellSize();
    const QRect area = event->rect();
    const int firstEnd = std::max(0, area.left() / cell);
    const int firstPick = std::max(0, area.top() / cell);
    const int lastEnd = std::min(m_weave.ends() - 1, area.right() / cell);
    const int lastPick = std::min(m_weave.picks() - 1, area.bottom() / cell);
    for (int pick = firstPick; pick <= lastPick; ++pick) {
        for (int end = firstEnd; end <= lastEnd; ++end)
            painter.fillRect(cellRect(end, pick), m_weave.isWarpUp(end, pick) ? Qt::black : Qt::white);
    }
    const auto lineColor = [](int index) { return index % kGroup == 0 ? QColor(90, 90, 90) : QColor(190, 190, 190); };
    for (int end = firstEnd; end <= lastEnd + 1; ++end) {
        painter.setPen(lineColor(end));
        painter.drawLine(end * cell, 0, end * cell, m_weave.picks() * cell);
    }
    for (int pick = firstPick; pick <= lastPick + 1; ++pick) {
        painter.setPen(lineColor(pick));
        painter.drawLine(0, pick * cell, m_weave.ends() * cell, pick * cell);
    }
    painter.setPen(QPen(QColor(220, 40, 40), std::max(2, cell / 5)));
    for (const Float& item : m_floats) {
        // Floats that cross the edge of the repeat go on at the opposite one.
        const QPoint along = item.warp ? QPoint(0, 1) : QPoint(1, 0);
        const QPoint from = cellRect(item.end, item.pick).center();
        const QPoint to = from + along * ((item.length - 1) * cell);
        const int repeat = (item.warp ? m_weave.picks() : m_weave.ends()) * cell;
        painter.drawLine(from, to);
        if ((item.warp ? to.y() : to.x()) >= repeat)
            painter.drawLine(from - along * repeat, to - along * repeat);
    }
    if (hasFocus()) {
        painter.setPen(QPen(palette().color(QPalette::Highlight), 2));
        painter.drawRect(cellRect(m_end, m_pick).adjusted(1, 1, -1, -1));
    }
}

bool WeaveGrid::cellAt(QPoint position, int& end, int& pick) const
{
    if (position.x() < 0 || position.y() < 0)
        return false;
    end = position.x() / cellSize();
    pick = position.y() / cellSize();
    return end < m_weave.ends() && pick < m_weave.picks();
}

void WeaveGrid::setCell(int end, int pick, bool up)
{
    if (m_weave.isWarpUp(end, pick) == up)
        return;
    m_weave = withMark(m_weave, end, pick, up);
    updateFloats();
    update();
    Q_EMIT edited();
}

void WeaveGrid::mousePressEvent(QMouseEvent* event)
{
    int end = 0;
    int pick = 0;
    if (event->button() != Qt::LeftButton || !cellAt(event->position().toPoint(), end, pick))
        return;
    m_end = end;
    m_pick = pick;
    m_drawing = true;
    m_drawUp = !m_weave.isWarpUp(end, pick);
    Q_EMIT aboutToEdit();
    setCell(end, pick, m_drawUp);
}

void WeaveGrid::mouseMoveEvent(QMouseEvent* event)
{
    int end = 0;
    int pick = 0;
    if (m_drawing && cellAt(event->position().toPoint(), end, pick))
        setCell(end, pick, m_drawUp);
}

void WeaveGrid::mouseReleaseEvent(QMouseEvent* event)
{
    if (event->button() == Qt::LeftButton)
        m_drawing = false;
}

void WeaveGrid::keyPressEvent(QKeyEvent* event)
{
    switch (event->key()) {
    case Qt::Key_Left: m_end = std::max(0, m_end - 1); break;
    case Qt::Key_Right: m_end = std::min(m_weave.ends() - 1, m_end + 1); break;
    case Qt::Key_Up: m_pick = std::max(0, m_pick - 1); break;
    case Qt::Key_Down: m_pick = std::min(m_weave.picks() - 1, m_pick + 1); break;
    case Qt::Key_Space:
        Q_EMIT aboutToEdit();
        setCell(m_end, m_pick, !m_weave.isWarpUp(m_end, m_pick));
        break;
    default: QWidget::keyPressEvent(event); return;
    }
    update();
}

void WeaveGrid::focusInEvent(QFocusEvent*) { update(); }
void WeaveGrid::focusOutEvent(QFocusEvent*)
{
    m_drawing = false;
    update();
}

// ------------------------------------------------------------ WeaveRepeatView

WeaveRepeatView::WeaveRepeatView(QWidget* parent) : QWidget(parent)
{
    setFixedHeight(96);
    setAccessibleName(tr("Repeated weave"));
}

void WeaveRepeatView::setWeave(const Weave& weave)
{
    m_weave = weave;
    update();
}

void WeaveRepeatView::setThreads(const TextileData* data)
{
    m_colored = data != nullptr;
    if (data) {
        m_warp = data->warp;
        m_weft = data->weft;
    }
    update();
}

void WeaveRepeatView::paintEvent(QPaintEvent*)
{
    QPainter painter(this);
    const int ends = width() / kThread + 1;
    const int picks = height() / kThread + 1;
    const std::vector<Rgba8> warp = m_colored ? threadColors(m_warp, ends) : threadColors({{kBlack, 1}}, ends);
    const std::vector<Rgba8> weft = m_colored ? threadColors(m_weft, picks) : threadColors({{kWhite, 1}}, picks);
    for (int pick = 0; pick < picks; ++pick) {
        for (int end = 0; end < ends; ++end) {
            const Rgba8 color = m_weave.isWarpUp(end, pick) ? warp[static_cast<std::size_t>(end)]
                                                            : weft[static_cast<std::size_t>(pick)];
            painter.fillRect(end * kThread, pick * kThread, kThread, kThread, toQColor(color));
        }
    }
    // Where one repeat ends.
    painter.setPen(QColor(220, 40, 40));
    if (m_weave.ends() < ends && m_weave.picks() < picks)
        painter.drawRect(0, 0, m_weave.ends() * kThread, m_weave.picks() * kThread);
    painter.setPen(palette().color(QPalette::Mid));
    painter.drawRect(rect().adjusted(0, 0, -1, -1));
}

} // namespace loom::ui
