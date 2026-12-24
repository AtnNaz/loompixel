#include "ui/features/MotifModel.h"

#include "ui/CanvasView.h"

#include <QGuiApplication>
#include <QMimeData>
#include <QPainter>
#include <QTimer>

#include <algorithm>
#include <cmath>
#include <utility>

namespace loom::ui {
namespace {

constexpr int kCachedPixmaps = 1000;

QPixmap emptyIcon()
{
    const double scale = qGuiApp->devicePixelRatio();
    const int side = static_cast<int>(std::lround(MotifModel::kIconSide * scale));
    QPixmap pixmap(side, side);
    pixmap.setDevicePixelRatio(scale);
    pixmap.fill(Qt::transparent);
    return pixmap;
}

/// The motif in the middle of a square, on a chequered ground. Small motifs are
/// enlarged by a whole number, which keeps their pixels sharp.
QPixmap iconFor(const QImage& thumbnail)
{
    QPixmap pixmap = emptyIcon();
    if (thumbnail.isNull())
        return pixmap;
    const int side = pixmap.width();
    const int longest = std::max(thumbnail.width(), thumbnail.height());
    const QImage shown = longest <= side
        ? thumbnail.scaled(thumbnail.size() * (side / longest), Qt::IgnoreAspectRatio, Qt::FastTransformation)
        : thumbnail.scaled(side, side, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    pixmap.setDevicePixelRatio(1.0);
    {
        QPainter painter(&pixmap);
        const QRect target(QPoint((side - shown.width()) / 2, (side - shown.height()) / 2), shown.size());
        const int cell = std::max(4, side / 12);
        painter.setClipRect(target);
        for (int y = target.top(); y <= target.bottom(); y += cell) {
            for (int x = target.left(); x <= target.right(); x += cell) {
                const bool dark = ((x - target.left()) / cell + (y - target.top()) / cell) % 2 != 0;
                painter.fillRect(x, y, cell, cell, dark ? QColor(0xD8, 0xD8, 0xD8) : QColor(Qt::white));
            }
        }
        painter.drawImage(target, shown);
    }
    pixmap.setDevicePixelRatio(qGuiApp->devicePixelRatio());
    return pixmap;
}

} // namespace

MotifModel::MotifModel(QObject* parent) : QAbstractListModel(parent), m_empty(emptyIcon()), m_pixmaps(kCachedPixmaps) {}

void MotifModel::setMotifs(const QList<MotifInfo>& motifs)
{
    beginResetModel();
    m_motifs = motifs;
    m_rows.clear();
    for (int row = 0; row < static_cast<int>(m_motifs.size()); ++row)
        m_rows.insert(m_motifs[row].id, row);
    endResetModel();
}

QModelIndex MotifModel::indexOf(const QString& id) const
{
    const auto row = m_rows.constFind(id);
    return row == m_rows.constEnd() ? QModelIndex() : index(*row);
}

void MotifModel::setThumbnails(const QMap<QString, QImage>& thumbnails)
{
    for (auto it = thumbnails.cbegin(); it != thumbnails.cend(); ++it) {
        m_requested.remove(it.key());
        m_pixmaps.insert(it.key(), new QPixmap(iconFor(it.value())));
        if (const QModelIndex changed = indexOf(it.key()); changed.isValid())
            Q_EMIT dataChanged(changed, changed, {Qt::DecorationRole});
    }
}

void MotifModel::forgetThumbnail(const QString& id)
{
    m_pixmaps.remove(id);
    m_requested.remove(id);
    if (const QModelIndex changed = indexOf(id); changed.isValid())
        Q_EMIT dataChanged(changed, changed, {Qt::DecorationRole});
}

int MotifModel::rowCount(const QModelIndex& parent) const
{
    return parent.isValid() ? 0 : static_cast<int>(m_motifs.size());
}

void MotifModel::request(const QString& id) const
{
    if (m_requested.contains(id))
        return;
    m_requested.insert(id);
    m_wanted << id;
    if (m_wanted.size() > 1)
        return;
    // Everything that is drawn in one go becomes one request.
    auto* self = const_cast<MotifModel*>(this);
    QTimer::singleShot(0, self, [self] { Q_EMIT self->thumbnailsNeeded(std::exchange(self->m_wanted, {})); });
}

QVariant MotifModel::data(const QModelIndex& index, int role) const
{
    if (!index.isValid() || index.row() >= m_motifs.size())
        return {};
    const MotifInfo& motif = m_motifs[index.row()];
    switch (role) {
    case Qt::DisplayRole: return motif.details.name;
    case IdRole: return motif.id;
    case Qt::DecorationRole:
        if (const QPixmap* pixmap = m_pixmaps.object(motif.id))
            return *pixmap;
        request(motif.id);
        return m_empty;
    case Qt::ToolTipRole: {
        QStringList lines{motif.details.name, tr("%1 × %2 px").arg(motif.size.width).arg(motif.size.height)};
        if (!motif.details.category.isEmpty())
            lines << tr("Category: %1").arg(motif.details.category);
        if (!motif.details.tags.isEmpty())
            lines << tr("Tags: %1").arg(motif.details.tags.join(QStringLiteral(", ")));
        if (!motif.details.notes.isEmpty())
            lines << motif.details.notes.left(200);
        // As rich text, a name could smuggle in markup.
        return QStringLiteral("<p style='white-space:pre-wrap'>%1</p>").arg(lines.join(u'\n').toHtmlEscaped());
    }
    default: return {};
    }
}

Qt::ItemFlags MotifModel::flags(const QModelIndex& index) const
{
    return index.isValid() ? Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsDragEnabled | Qt::ItemNeverHasChildren
                           : Qt::NoItemFlags;
}

QStringList MotifModel::mimeTypes() const { return {QString::fromLatin1(kMotifMimeType)}; }

QMimeData* MotifModel::mimeData(const QModelIndexList& indexes) const
{
    if (indexes.isEmpty())
        return nullptr;
    auto* data = new QMimeData;
    // One motif can be placed at a time.
    data->setData(QString::fromLatin1(kMotifMimeType), indexes.constFirst().data(IdRole).toString().toLatin1());
    return data;
}

} // namespace loom::ui
