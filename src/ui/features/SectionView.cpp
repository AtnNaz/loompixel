#include "ui/features/SectionView.h"

#include "ui/ColorPanel.h"

#include <QPainter>
#include <QPainterPath>

#include <algorithm>
#include <utility>

namespace loom::ui {

using namespace Qt::StringLiterals;

SectionView::SectionView(QWidget* parent) : QWidget(parent)
{
    setObjectName(u"sectionView"_s);
    setMinimumHeight(90);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
}

void SectionView::setSection(CrossSection section)
{
    m_section = std::move(section);
    update();
}

void SectionView::paintEvent(QPaintEvent*)
{
    QPainter painter(this);
    painter.fillRect(rect(), palette().color(QPalette::Base));
    if (m_section.cuts.empty())
        return;
    painter.setRenderHint(QPainter::Antialiasing);
    const int margin = fontMetrics().height() + 4;
    const double count = static_cast<double>(m_section.cuts.size());
    const double unit = std::min((width() - 8.0) / count, (height() - 2.0 * margin) / (m_section.highest - m_section.lowest + 1.5));
    const double left = (width() - unit * count) / 2.0;
    const double middle = (m_section.highest + m_section.lowest) / 2.0;
    const auto at = [&](double x, double y) { return QPointF(left + x * unit, height() / 2.0 - (y - middle) * unit); };

    for (const CrossSection::Run& run : m_section.runs) {
        QPainterPath path(at(0.0, run.heights.front()));
        double x = 0.5;
        path.lineTo(at(x, run.heights.front()));
        for (std::size_t i = 1; i < run.heights.size(); ++i, x += 1.0)
            path.cubicTo(at(x + 0.5, run.heights[i - 1]), at(x + 0.5, run.heights[i]), at(x + 1.0, run.heights[i]));
        path.lineTo(at(count, run.heights.back()));
        painter.setBrush(Qt::NoBrush);
        painter.setPen(QPen(palette().color(QPalette::Text), unit * 0.36 + 2.0, Qt::SolidLine, Qt::FlatCap, Qt::RoundJoin));
        painter.drawPath(path);
        painter.setPen(QPen(toQColor(run.color), unit * 0.36, Qt::SolidLine, Qt::FlatCap, Qt::RoundJoin));
        painter.drawPath(path);
    }
    painter.setPen(QPen(palette().color(QPalette::Text), 1.0));
    for (const CrossSection::Cut& cut : m_section.cuts) {
        painter.setBrush(toQColor(cut.color));
        painter.drawEllipse(at(cut.center.x, cut.center.y), unit * 0.42, unit * 0.42);
    }
    painter.setPen(palette().color(QPalette::PlaceholderText));
    painter.drawText(rect().adjusted(4, 1, -4, 0), Qt::AlignTop | Qt::AlignLeft, tr("Face"));
    painter.drawText(rect().adjusted(4, 0, -4, -1), Qt::AlignBottom | Qt::AlignLeft, tr("Back"));
    painter.drawText(rect().adjusted(4, 1, -4, 0), Qt::AlignTop | Qt::AlignRight,
                     m_section.alongWeft ? tr("Cut along the weft") : tr("Cut along the warp"));
}

} // namespace loom::ui
