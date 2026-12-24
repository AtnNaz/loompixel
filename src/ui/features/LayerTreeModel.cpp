#include "ui/features/LayerTreeModel.h"

#include "ui/GeneratedNames.h"

#include "ui/Icons.h"
#include "ui/features/LayerThumbnails.h"

#include <QDataStream>
#include <QFont>
#include <QIODevice>
#include <QMimeData>
#include <QPainter>
#include <QPixmap>

#include <algorithm>
#include <cmath>
#include <utility>

namespace loom::ui {
namespace {

using namespace Qt::StringLiterals;

constexpr qreal kPixelRatio = 2.0; // sharp on high-density screens

QString mimeType() { return u"application/x-loompixel-layers"_s; }

QPixmap framed(const QImage& image)
{
    QPixmap pixmap(LayerThumbnails::kSize, LayerThumbnails::kSize);
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    const QRect area(QPoint((pixmap.width() - image.width()) / 2, (pixmap.height() - image.height()) / 2),
                     image.size());
    constexpr int kSquare = 8;
    painter.setClipRect(area);
    for (int y = 0; y < pixmap.height(); y += kSquare) {
        for (int x = 0; x < pixmap.width(); x += kSquare) {
            painter.fillRect(x, y, kSquare, kSquare,
                             (x / kSquare + y / kSquare) % 2 == 0 ? Qt::white : QColor(0xD0, 0xD0, 0xD0));
        }
    }
    painter.drawImage(area.topLeft(), image);
    painter.end();
    pixmap.setDevicePixelRatio(kPixelRatio);
    return pixmap;
}

} // namespace

LayerTreeModel::LayerTreeModel(QObject* parent) : QAbstractItemModel(parent) { loadIcons(); }

void LayerTreeModel::loadIcons()
{
    m_folder = themedIcon(u"layer-folder"_s);
    m_visible[0] = themedIcon(u"layer-hidden"_s);
    m_visible[1] = themedIcon(u"layer-visible"_s);
    m_locked[0] = themedIcon(u"layer-unlocked"_s);
    m_locked[1] = themedIcon(u"layer-locked"_s);
}

// --------------------------------------------------------------------- rows

std::vector<LayerTreeModel::Row> LayerTreeModel::rowsOf(const DocumentState& state)
{
    const auto percent = [](float opacity) { return static_cast<int>(std::lround(opacity * 100.0F)); };
    std::vector<Row> rows;
    for (auto it = state.layers.rbegin(); it != state.layers.rend(); ++it) {
        const Layer& layer = *it;
        const LayerGroup* group = state.findGroup(layer.group);
        Row row;
        row.item = StackItem::ofLayer(layer.id);
        row.name = shownName(layer.name);
        row.visible = layer.visible;
        row.locked = layer.locked;
        row.active = layer.id == state.activeLayer;
        row.opacity = percent(layer.opacity);
        if (!group) {
            rows.push_back(std::move(row));
            continue;
        }
        row.inHiddenGroup = !group->visible;
        row.inLockedGroup = group->locked;
        if (rows.empty() || rows.back().item != StackItem::ofGroup(group->id)) {
            Row head;
            head.item = StackItem::ofGroup(group->id);
            head.name = shownName(group->name);
            head.visible = group->visible;
            head.locked = group->locked;
            head.opacity = percent(group->opacity);
            rows.push_back(std::move(head));
        }
        rows.back().members.push_back(std::move(row));
    }
    return rows;
}

bool LayerTreeModel::sameStructure(const std::vector<Row>& a, const std::vector<Row>& b)
{
    return std::equal(a.begin(), a.end(), b.begin(), b.end(), [](const Row& x, const Row& y) {
        return x.item == y.item && sameStructure(x.members, y.members);
    });
}

bool LayerTreeModel::setState(const DocumentState& state)
{
    std::vector<Row> rows = rowsOf(state);
    if (!sameStructure(rows, m_rows)) {
        beginResetModel();
        m_rows = std::move(rows);
        endResetModel();
        return true;
    }
    m_rows = std::move(rows);
    if (m_rows.empty())
        return false;
    Q_EMIT dataChanged(index(0, 0), index(rowCount() - 1, ColumnCount - 1));
    for (const QModelIndex& group : groups())
        Q_EMIT dataChanged(index(0, 0, group), index(rowCount(group) - 1, ColumnCount - 1, group));
    return false;
}

void LayerTreeModel::clear()
{
    beginResetModel();
    m_rows.clear();
    m_thumbnails.clear();
    endResetModel();
}

void LayerTreeModel::setThumbnail(LayerId layer, const QImage& image)
{
    // Kept even for a layer that is gone: undo may bring it back.
    m_thumbnails[layer] = QIcon(framed(image));
    if (const QModelIndex index = indexOf(StackItem::ofLayer(layer)); index.isValid())
        Q_EMIT dataChanged(index, index, {Qt::DecorationRole});
}

// A top-level index has the internal id 0, a member the row of its group + 1.

const LayerTreeModel::Row* LayerTreeModel::rowAt(const QModelIndex& index) const
{
    if (!index.isValid())
        return nullptr;
    const std::vector<Row>* rows = &m_rows;
    if (index.internalId() != 0) {
        const auto group = static_cast<std::size_t>(index.internalId() - 1);
        if (group >= m_rows.size())
            return nullptr;
        rows = &m_rows[group].members;
    }
    const auto row = static_cast<std::size_t>(index.row());
    return row < rows->size() ? &(*rows)[row] : nullptr;
}

std::optional<StackItem> LayerTreeModel::itemAt(const QModelIndex& index) const
{
    const Row* row = rowAt(index);
    return row ? std::optional(row->item) : std::nullopt;
}

QModelIndex LayerTreeModel::indexOf(const StackItem& item) const
{
    for (std::size_t i = 0; i < m_rows.size(); ++i) {
        if (m_rows[i].item == item)
            return createIndex(static_cast<int>(i), 0, quintptr{0});
        for (std::size_t j = 0; j < m_rows[i].members.size(); ++j) {
            if (m_rows[i].members[j].item == item)
                return createIndex(static_cast<int>(j), 0, static_cast<quintptr>(i + 1));
        }
    }
    return {};
}

QList<QModelIndex> LayerTreeModel::groups() const
{
    QList<QModelIndex> list;
    for (std::size_t i = 0; i < m_rows.size(); ++i) {
        if (m_rows[i].item.isGroup())
            list << createIndex(static_cast<int>(i), 0, quintptr{0});
    }
    return list;
}

QModelIndex LayerTreeModel::index(int row, int column, const QModelIndex& parent) const
{
    if (!hasIndex(row, column, parent))
        return {};
    return createIndex(row, column, parent.isValid() ? static_cast<quintptr>(parent.row()) + 1 : quintptr{0});
}

QModelIndex LayerTreeModel::parent(const QModelIndex& index) const
{
    if (!index.isValid() || index.internalId() == 0)
        return {};
    return createIndex(static_cast<int>(index.internalId() - 1), 0, quintptr{0});
}

int LayerTreeModel::rowCount(const QModelIndex& parent) const
{
    if (!parent.isValid())
        return static_cast<int>(m_rows.size());
    const Row* row = parent.column() == 0 ? rowAt(parent) : nullptr;
    return row ? static_cast<int>(row->members.size()) : 0;
}

int LayerTreeModel::columnCount(const QModelIndex&) const { return ColumnCount; }

// --------------------------------------------------------------------- data

QVariant LayerTreeModel::nameData(const Row& row, int role) const
{
    switch (role) {
    case Qt::DisplayRole:
    case Qt::EditRole: return row.name;
    case Qt::DecorationRole: {
        if (row.item.isGroup())
            return m_folder;
        const auto thumbnail = m_thumbnails.find(row.item.layer);
        return thumbnail == m_thumbnails.end() ? QVariant() : thumbnail->second;
    }
    case Qt::FontRole: {
        QFont font;
        font.setBold(row.active);
        return font;
    }
    case Qt::ToolTipRole: {
        const QString opacity = tr("%1\nOpacity %2 %").arg(row.name, QString::number(row.opacity));
        return row.active ? opacity + u'\n' + tr("Tools work on this layer.") : opacity;
    }
    default: return {};
    }
}

QVariant LayerTreeModel::data(const QModelIndex& index, int role) const
{
    const Row* row = rowAt(index);
    if (!row)
        return {};
    if (index.column() == NameColumn)
        return nameData(*row, role);

    const bool isVisibility = index.column() == VisibleColumn;
    switch (role) {
    case Qt::DecorationRole:
        return isVisibility ? m_visible[row->visible ? 1 : 0] : m_locked[row->locked ? 1 : 0];
    case DimmedRole: return isVisibility ? !row->visible || row->inHiddenGroup : !row->locked || row->inLockedGroup;
    case Qt::ToolTipRole:
    case Qt::AccessibleTextRole:
        if (isVisibility)
            return row->visible ? tr("Visible. Click to hide.") : tr("Hidden. Click to show.");
        return row->locked ? tr("Locked. Click to unlock.") : tr("Not locked. Click to lock.");
    default: return {};
    }
}

bool LayerTreeModel::setData(const QModelIndex& index, const QVariant& value, int role)
{
    const std::optional<StackItem> item = itemAt(index);
    if (!item || role != Qt::EditRole || index.column() != NameColumn
        || value.toString() == data(index, role).toString())
        return false;
    Q_EMIT renameRequested(*item, value.toString());
    return true;
}

Qt::ItemFlags LayerTreeModel::flags(const QModelIndex& index) const
{
    const Row* row = rowAt(index);
    if (!row)
        return Qt::ItemIsDropEnabled; // the free area below the rows
    Qt::ItemFlags flags = Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsDragEnabled;
    if (index.column() == NameColumn)
        flags |= Qt::ItemIsEditable;
    flags |= row->item.isGroup() ? Qt::ItemIsDropEnabled : Qt::ItemNeverHasChildren;
    return flags;
}

// ------------------------------------------------------------ drag and drop

QStringList LayerTreeModel::mimeTypes() const { return {mimeType()}; }

QMimeData* LayerTreeModel::mimeData(const QModelIndexList& indexes) const
{
    QByteArray bytes;
    QDataStream stream(&bytes, QIODevice::WriteOnly);
    for (const QModelIndex& index : indexes) {
        const std::optional<StackItem> item = itemAt(index);
        if (item && index.column() == NameColumn)
            stream << static_cast<quint64>(item->layer) << static_cast<quint64>(item->group);
    }
    auto* data = new QMimeData;
    data->setData(mimeType(), bytes);
    return data;
}

std::vector<StackItem> LayerTreeModel::itemsFrom(const QMimeData* data) const
{
    std::vector<StackItem> items;
    QDataStream stream(data->data(mimeType()));
    while (!stream.atEnd()) {
        quint64 layer = 0;
        quint64 group = 0;
        stream >> layer >> group;
        if (stream.status() != QDataStream::Ok)
            break;
        items.push_back({layer, group});
    }
    return items;
}

bool LayerTreeModel::canDropMimeData(const QMimeData* data, Qt::DropAction action, int, int,
                                     const QModelIndex& parent) const
{
    if (!data || action != Qt::MoveAction || !data->hasFormat(mimeType()))
        return false;
    const std::vector<StackItem> items = itemsFrom(data);
    if (items.empty())
        return false;
    if (!parent.isValid())
        return true;
    const Row* group = rowAt(parent);
    return group && group->item.isGroup()
        && std::none_of(items.begin(), items.end(), [](const StackItem& item) { return item.isGroup(); });
}

bool LayerTreeModel::dropMimeData(const QMimeData* data, Qt::DropAction action, int row, int column,
                                  const QModelIndex& parent)
{
    if (!canDropMimeData(data, action, row, column, parent))
        return false;
    const Row* group = rowAt(parent);
    const std::vector<Row>& siblings = group ? group->members : m_rows;
    // Rows run from top to bottom: what lies at `row` comes to lie below. A drop
    // onto a group goes to its top, one onto the free area to the bottom.
    const std::size_t position = row >= 0 ? static_cast<std::size_t>(row) : group ? 0 : siblings.size();
    std::optional<StackItem> below;
    if (position < siblings.size())
        below = siblings[position].item;
    Q_EMIT moveRequested(itemsFrom(data), group ? group->item.group : 0, below);
    return true;
}

} // namespace loom::ui
