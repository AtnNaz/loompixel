#include "ui/features/ColorwaySwatches.h"

#include "ui/ColorPanel.h"

#include <QPainter>
#include <QPixmap>
#include <QWidget>

#include <algorithm>

namespace loom::ui {

QIcon colorStrip(const std::vector<Rgba8>& colors, QSize size, const QWidget& widget)
{
    const double scale = widget.devicePixelRatioF();
    QPixmap pixmap(size * scale);
    pixmap.setDevicePixelRatio(scale);
    pixmap.fill(Qt::transparent);
    if (colors.empty() || size.isEmpty())
        return pixmap;
    QPainter painter(&pixmap);
    const int count = std::min(static_cast<int>(std::min<std::size_t>(colors.size(), 256)), std::max(1, size.width() / 2));
    for (int i = 0; i < count; ++i) {
        const int left = i * size.width() / count;
        const QRect cell(left, 0, (i + 1) * size.width() / count - left, size.height());
        const QColor color = toQColor(colors[static_cast<std::size_t>(i)]);
        if (color.alpha() != 255) {
            painter.fillRect(cell, Qt::white);
            painter.fillRect(cell, QBrush(QColor(0xC0, 0xC0, 0xC0), Qt::Dense4Pattern));
        }
        painter.fillRect(cell, color);
    }
    painter.setPen(widget.palette().color(QPalette::Mid));
    painter.drawRect(QRect(QPoint(0, 0), size).adjusted(0, 0, -1, -1));
    painter.end();
    QIcon icon;
    for (const QIcon::Mode mode : {QIcon::Normal, QIcon::Selected, QIcon::Active, QIcon::Disabled})
        icon.addPixmap(pixmap, mode);
    return icon;
}

QIcon colorIcon(Rgba8 color, const QWidget& widget) { return colorStrip({color}, {28, 16}, widget); }

} // namespace loom::ui
