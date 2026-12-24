#include "ui/features/LayerTreeView.h"

#include "ui/features/LayerTreeModel.h"

#include <QDropEvent>
#include <QIcon>
#include <QKeyEvent>
#include <QMimeData>
#include <QMouseEvent>
#include <QPainter>
#include <QPixmap>
#include <QStyle>
#include <QStyledItemDelegate>

#include <utility>

namespace loom::ui {
namespace {

constexpr int kThumbnailSize = 30;
constexpr int kIconSize = 18;

bool isDeleteKey(const QEvent* event)
{
    const auto* key = static_cast<const QKeyEvent*>(event);
    return key->modifiers() == Qt::NoModifier && (key->key() == Qt::Key_Delete || key->key() == Qt::Key_Backspace);
}

/// Small icons in the middle of their cells, and pictures of layers next to the
/// name, all in their own colours: the style would tint those of selected rows.
class LayerDelegate final : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;

    void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override
    {
        QStyleOptionViewItem cell(option);
        initStyleOption(&cell, index);
        cell.state &= ~QStyle::State_HasFocus; // Fusion fills the focus frame, also over the picture
        const QStyle* style = option.widget->style();
        const bool isName = index.column() == LayerTreeModel::NameColumn;
        const QIcon icon = std::exchange(cell.icon, isName ? emptyIcon() : QIcon());
        const QRect place = isName
            ? style->subElementRect(QStyle::SE_ItemViewItemDecoration, &cell, option.widget)
            : QStyle::alignedRect(option.direction, Qt::AlignCenter, QSize(kIconSize, kIconSize), option.rect);
        style->drawControl(QStyle::CE_ItemViewItem, &cell, painter, option.widget);
        const bool dimmed = index.data(LayerTreeModel::DimmedRole).toBool();
        icon.paint(painter, place, Qt::AlignCenter, dimmed ? QIcon::Disabled : QIcon::Normal);
    }

private:
    /// Keeps the space that the style would give to an icon.
    static QIcon emptyIcon()
    {
        QPixmap pixmap(1, 1);
        pixmap.fill(Qt::transparent);
        return QIcon(pixmap);
    }
};

} // namespace

LayerTreeView::LayerTreeView(QWidget* parent) : QTreeView(parent)
{
    setHeaderHidden(true);
    setIndentation(14);
    setIconSize({kThumbnailSize, kThumbnailSize});
    setItemDelegate(new LayerDelegate(this));
    setUniformRowHeights(true);
    setExpandsOnDoubleClick(false); // a double click edits the name
    setSelectionMode(ExtendedSelection);
    setEditTriggers(DoubleClicked | EditKeyPressed);
    setDragDropMode(InternalMove);
    setMinimumHeight(70);
}

QSize LayerTreeView::sizeHint() const { return {240, 140}; }

void LayerTreeView::dataChanged(const QModelIndex& topLeft, const QModelIndex& bottomRight, const QList<int>& roles)
{
    // The base class would reload an open name editor and drop what has been
    // typed, for example when a thumbnail arrives.
    if (state() == EditingState)
        viewport()->update();
    else
        QTreeView::dataChanged(topLeft, bottomRight, roles);
}

bool LayerTreeView::event(QEvent* event)
{
    // Delete means the layer here, whatever it does in the rest of the window.
    if (event->type() == QEvent::ShortcutOverride && isDeleteKey(event)) {
        event->accept();
        return true;
    }
    return QTreeView::event(event);
}

void LayerTreeView::keyPressEvent(QKeyEvent* event)
{
    if (isDeleteKey(event))
        Q_EMIT deleteRequested();
    else
        QTreeView::keyPressEvent(event);
}

bool LayerTreeView::toggle(const QMouseEvent* event)
{
    const QModelIndex index = indexAt(event->position().toPoint());
    m_toggling
        = event->button() == Qt::LeftButton && index.isValid() && index.column() != LayerTreeModel::NameColumn;
    if (m_toggling)
        Q_EMIT toggleRequested(index);
    return m_toggling;
}

void LayerTreeView::mousePressEvent(QMouseEvent* event)
{
    if (!toggle(event))
        QTreeView::mousePressEvent(event);
}

void LayerTreeView::mouseDoubleClickEvent(QMouseEvent* event)
{
    if (!toggle(event))
        QTreeView::mouseDoubleClickEvent(event);
}

void LayerTreeView::mouseMoveEvent(QMouseEvent* event)
{
    if (!m_toggling)
        QTreeView::mouseMoveEvent(event);
}

void LayerTreeView::dropEvent(QDropEvent* event)
{
    // Between the row of an open group and its first member is the top of the
    // group. The base class would drop below the whole group.
    const QModelIndex index = indexAt(event->position().toPoint()).siblingAtColumn(LayerTreeModel::NameColumn);
    if (event->source() == this && dropIndicatorPosition() == BelowItem && index.isValid() && isExpanded(index)
        && model()->hasChildren(index) && model()->dropMimeData(event->mimeData(), Qt::MoveAction, 0, 0, index)) {
        event->setDropAction(Qt::MoveAction);
        event->accept();
        stopAutoScroll();
        setState(NoState);
        viewport()->update();
        return;
    }
    QTreeView::dropEvent(event);
}

void LayerTreeView::mouseReleaseEvent(QMouseEvent* event)
{
    if (m_toggling)
        m_toggling = false;
    else
        QTreeView::mouseReleaseEvent(event);
}

} // namespace loom::ui
