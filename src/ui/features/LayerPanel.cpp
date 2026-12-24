#include "ui/features/LayerPanel.h"

#include "ui/CanvasView.h"
#include "ui/EngineText.h"
#include "ui/GeneratedNames.h"
#include "ui/features/LayerMetadataDialog.h"
#include "ui/features/LayerThumbnails.h"
#include "ui/features/LayerTreeModel.h"
#include "ui/features/LayerTreeView.h"

#include <QAction>
#include <QEvent>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QItemSelectionModel>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMouseEvent>
#include <QScopedValueRollback>
#include <QSignalBlocker>
#include <QSlider>
#include <QSpinBox>
#include <QStyle>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <functional>
#include <initializer_list>
#include <utility>

namespace loom::ui {
namespace {

using namespace Qt::StringLiterals;

constexpr int kToggleWidth = 26;

int toPercent(float opacity) { return static_cast<int>(std::lround(opacity * 100.0F)); }

} // namespace

LayerPanel::LayerPanel(FeatureHost& host, QWidget* parent)
    : QWidget(parent)
    , m_host(host)
    , m_model(new LayerTreeModel(this))
    , m_view(new LayerTreeView)
    , m_thumbnails(new LayerThumbnails(this))
    , m_slider(new QSlider(Qt::Horizontal))
    , m_opacity(new QSpinBox)
    , m_buttons(new QHBoxLayout)
{
    m_view->setObjectName(u"layers.list"_s);
    m_view->setModel(m_model);
    QHeaderView* header = m_view->header();
    header->setStretchLastSection(false);
    header->setMinimumSectionSize(kToggleWidth);
    header->setSectionResizeMode(LayerTreeModel::NameColumn, QHeaderView::Stretch);
    for (const int column : {LayerTreeModel::VisibleColumn, LayerTreeModel::LockColumn}) {
        header->setSectionResizeMode(column, QHeaderView::Fixed);
        header->resizeSection(column, kToggleWidth);
    }
    header->moveSection(header->visualIndex(LayerTreeModel::VisibleColumn), 0);

    m_slider->setObjectName(u"layers.opacitySlider"_s);
    m_slider->setRange(0, 100);
    m_slider->setPageStep(10);
    m_opacity->setObjectName(u"layers.opacity"_s);
    m_opacity->setRange(0, 100);
    m_opacity->setSuffix(tr(" %"));
    m_opacity->setKeyboardTracking(false); // one undo step per entered value
    auto* opacityLabel = new QLabel(tr("&Opacity:"));
    opacityLabel->setBuddy(m_opacity);
    for (QWidget* widget : std::initializer_list<QWidget*>{m_slider, m_opacity}) {
        widget->setToolTip(tr("Opacity of the selected layer or group"));
        widget->installEventFilter(this);
    }

    auto* opacityRow = new QHBoxLayout;
    opacityRow->addWidget(opacityLabel);
    opacityRow->addWidget(m_slider, 1);
    opacityRow->addWidget(m_opacity);
    m_buttons->setSpacing(2);
    auto* layout = new QVBoxLayout(this);
    layout->addLayout(opacityRow);
    layout->addWidget(m_view, 1);
    layout->addLayout(m_buttons);

    connect(m_view->selectionModel(), &QItemSelectionModel::currentChanged, this, &LayerPanel::onCurrentChanged);
    connect(m_view->selectionModel(), &QItemSelectionModel::selectionChanged, this, [this] {
        if (!m_refreshing)
            updateActions();
    });
    connect(m_view, &LayerTreeView::toggleRequested, this, [this](const QModelIndex& index) {
        if (const std::optional<StackItem> item = m_model->itemAt(index))
            toggle(*item, index.column() == LayerTreeModel::VisibleColumn);
    });
    connect(m_view, &LayerTreeView::deleteRequested, this, &LayerPanel::remove);
    const auto rememberFolding = [this](const QModelIndex& index, bool folded) {
        const std::optional<StackItem> item = m_model->itemAt(index);
        if (m_refreshing || !item)
            return;
        if (folded)
            m_collapsed.insert(item->group);
        else
            m_collapsed.erase(item->group);
    };
    connect(m_view, &QTreeView::collapsed, this, [=](const QModelIndex& index) { rememberFolding(index, true); });
    connect(m_view, &QTreeView::expanded, this, [=](const QModelIndex& index) { rememberFolding(index, false); });
    connect(m_model, &LayerTreeModel::renameRequested, this, &LayerPanel::rename);
    connect(m_model, &LayerTreeModel::moveRequested, this,
            [this](const std::vector<StackItem>& items, GroupId into, const std::optional<StackItem>& below) {
                if (prepare())
                    apply(moveItems(m_session->document().snapshot(), items, into, below), "Move Layers");
            });
    connect(m_thumbnails, &LayerThumbnails::ready, m_model, &LayerTreeModel::setThumbnail);

    connect(m_slider, &QSlider::sliderPressed, this, [this] {
        if (prepare())
            previewOpacity(m_slider->value());
    });
    connect(m_slider, &QSlider::valueChanged, this, [this](int percent) {
        if (m_slider->isSliderDown())
            previewOpacity(percent);
        else
            commitOpacity(percent);
    });
    connect(m_slider, &QSlider::sliderReleased, this, [this] { commitOpacity(m_slider->value()); });
    connect(m_opacity, &QSpinBox::valueChanged, this, &LayerPanel::commitOpacity);
}

void LayerPanel::addCommands()
{
    const auto add = [this](const char* id, const QString& text, std::function<void()> handler,
                            const QList<QKeySequence>& shortcuts = {}, const QString& icon = {}) {
        // Not left to the host: when a command is possible depends on the layers.
        QAction* action = m_host.addAction(MenuId::Layers, QLatin1StringView(id), text, std::move(handler), shortcuts,
                                           icon, false);
        m_actions[id] = action;
        return action;
    };
    const auto separate = [this] { m_host.menu(MenuId::Layers)->addSeparator(); };
    const auto operation = [this](const char* id) {
        return [this, id] { m_host.askAndRunOperation(id); };
    };
    const auto key = [](QKeyCombination combination) { return QList<QKeySequence>{QKeySequence(combination)}; };

    add("layer.new", tr("&New Layer"), [this] { runNow("layer.new"); }, key(Qt::CTRL | Qt::SHIFT | Qt::Key_N),
        u"layer-new"_s);
    add("layer.duplicate", tr("&Duplicate Layer"), [this] { duplicate(); }, key(Qt::CTRL | Qt::Key_J),
        u"layer-duplicate"_s);
    add("layer.delete", tr("D&elete Layer"), [this] { remove(); }, {}, u"layer-delete"_s);
    add("layer.rename", tr("&Rename Layer…"), [this] { startRename(); }, key(Qt::Key_F2));
    add("layer.metadata", tr("Layer Met&adata…"), [this] { editMetadata(); });
    separate();
    add("layer.visible", tr("S&how or Hide Layer"), [this] {
        if (m_session)
            toggle(target(), true);
    });
    add("layer.locked", tr("Loc&k or Unlock Layer"), [this] {
        if (m_session)
            toggle(target(), false);
    });
    separate();
    add("layer.up", tr("Move Layer &Up"), [this] { move(StackMove::Up); }, key(Qt::CTRL | Qt::SHIFT | Qt::Key_PageUp),
        u"layer-up"_s);
    add("layer.down", tr("Move Layer Do&wn"), [this] { move(StackMove::Down); },
        key(Qt::CTRL | Qt::SHIFT | Qt::Key_PageDown), u"layer-down"_s);
    add("layer.top", tr("Move Layer to &Top"), [this] { move(StackMove::Top); });
    add("layer.bottom", tr("Move Layer to &Bottom"), [this] { move(StackMove::Bottom); });
    separate();
    add("layer.group", tr("&Group Layers"), [this] { group(); }, key(Qt::CTRL | Qt::ALT | Qt::Key_G), u"layer-group"_s);
    add("layer.ungroup", tr("Ungr&oup Layers"), [this] { ungroupTarget(); },
        key(Qt::CTRL | Qt::ALT | Qt::SHIFT | Qt::Key_G));
    separate();
    add("layer.copySelection", tr("&Copy Selection to New Layer"), operation("layer.copySelection"),
        key(Qt::CTRL | Qt::ALT | Qt::Key_J));
    add("layer.cutSelection", tr("Cut &Selection to New Layer"), operation("layer.cutSelection"),
        key(Qt::CTRL | Qt::SHIFT | Qt::Key_J));
    separate();
    add("layer.mergeDown", tr("&Merge Down"), operation("layer.mergeDown"), key(Qt::CTRL | Qt::SHIFT | Qt::Key_M),
        u"layer-merge"_s);
    add("layer.mergeVisible", tr("Merge &Visible Layers"), operation("layer.mergeVisible"),
        key(Qt::CTRL | Qt::SHIFT | Qt::Key_E));
    add("layer.flatten", tr("&Flatten Design"), operation("layer.flatten"));

    for (const char* id : {"layer.new", "layer.group", "layer.duplicate", "layer.up", "layer.down", "layer.mergeDown",
                           "layer.delete"}) {
        auto* button = new QToolButton;
        button->setDefaultAction(m_actions.at(id));
        button->setAutoRaise(true);
        button->setIconSize({18, 18});
        m_buttons->addWidget(button);
    }
    m_buttons->addStretch();

    m_view->setContextMenuPolicy(Qt::ActionsContextMenu);
    const auto offer = [this](std::initializer_list<const char*> ids) {
        if (!m_view->actions().isEmpty()) {
            auto* separator = new QAction(m_view);
            separator->setSeparator(true);
            m_view->addAction(separator);
        }
        for (const char* id : ids)
            m_view->addAction(m_actions.at(id));
    };
    offer({"layer.new", "layer.duplicate", "layer.delete", "layer.rename", "layer.metadata"});
    offer({"layer.group", "layer.ungroup"});
    offer({"layer.up", "layer.down", "layer.top", "layer.bottom"});
    offer({"layer.mergeDown", "layer.mergeVisible", "layer.flatten"});

    m_host.onSessionChanged(this, [this](DocumentSession* session) { setSession(session); });
    m_host.onDocumentChanged(this, [this](DocumentSession&, const DocumentChange& change) {
        if (change.layers || change.canvasSize || change.selection)
            refresh();
        // A preview is not what the document contains.
        if (!change.display && (!change.pixels.isEmpty() || change.layers || change.canvasSize))
            m_thumbnails->schedule();
    });
}

// ------------------------------------------------------------------ display

void LayerPanel::setSession(DocumentSession* session)
{
    if (session == m_session && session)
        return;
    if (m_session && m_slider->isSliderDown())
        m_session->document().clearPreview();
    m_session = session;
    m_collapsed.clear();
    m_shownActive = 0;
    {
        const QScopedValueRollback guard(m_refreshing, true);
        m_model->clear();
    }
    m_thumbnails->setSession(isVisible() ? session : nullptr);
    refresh();
}

void LayerPanel::refresh()
{
    if (m_session) {
        const QScopedValueRollback guard(m_refreshing, true);
        const std::optional<StackItem> current = m_model->itemAt(m_view->currentIndex());
        const std::vector<StackItem> selected = selectedItems();
        const bool isNew = m_model->setState(state());
        if (isNew) {
            for (const QModelIndex& group : m_model->groups())
                m_view->setExpanded(group, !m_collapsed.contains(m_model->itemAt(group)->group));
        }
        const QModelIndex previous = current ? m_model->indexOf(*current) : QModelIndex();
        if (state().activeLayer != m_shownActive || !previous.isValid()) {
            m_shownActive = state().activeLayer;
            select(StackItem::ofLayer(m_shownActive));
        } else if (isNew) {
            QItemSelectionModel* selection = m_view->selectionModel();
            selection->setCurrentIndex(previous, QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
            for (const StackItem& item : selected) {
                if (const QModelIndex index = m_model->indexOf(item); index.isValid())
                    selection->select(index, QItemSelectionModel::Select | QItemSelectionModel::Rows);
            }
            m_view->scrollTo(previous);
        }
    }
    updateOpacity();
    updateActions();
}

void LayerPanel::updateOpacity()
{
    int percent = 100;
    bool isEditable = false;
    if (m_session) {
        const StackItem item = target();
        if (const LayerGroup* group = state().findGroup(item.group)) {
            percent = toPercent(group->opacity);
            isEditable = !group->locked;
        } else if (const Layer* layer = state().findLayer(item.layer)) {
            percent = toPercent(layer->opacity);
            isEditable = !state().isLocked(*layer);
        }
    }
    if (m_slider->isSliderDown())
        return; // the user holds it
    const QSignalBlocker blockSlider(m_slider);
    const QSignalBlocker blockBox(m_opacity);
    m_slider->setValue(percent);
    m_opacity->setValue(percent);
    m_slider->setEnabled(isEditable);
    m_opacity->setEnabled(isEditable);
}

void LayerPanel::updateActions()
{
    if (m_actions.empty())
        return;
    if (!m_session) {
        for (const auto& [id, action] : m_actions)
            action->setEnabled(false);
        return;
    }
    const auto enable = [this](const char* id, bool enabled) { m_actions.at(id)->setEnabled(enabled); };
    const StackItem item = target();
    const std::vector<StackItem> selected = selectedItems();
    const auto isSelected = [&](const Layer& layer) {
        return std::any_of(selected.begin(), selected.end(), [&](const StackItem& s) {
            return s.isGroup() ? s.group == layer.group : s.layer == layer.id;
        });
    };
    const std::vector<Layer>& layers = state().layers;
    const Layer* layer = state().findLayer(item.layer);

    for (const char* id : {"layer.new", "layer.duplicate", "layer.rename", "layer.visible", "layer.locked"})
        enable(id, true);
    enable("layer.delete", !std::all_of(layers.begin(), layers.end(), isSelected));
    enable("layer.metadata", !item.isGroup());
    enable("layer.up", canMoveItem(state(), item, StackMove::Up));
    enable("layer.down", canMoveItem(state(), item, StackMove::Down));
    enable("layer.top", canMoveItem(state(), item, StackMove::Top));
    enable("layer.bottom", canMoveItem(state(), item, StackMove::Bottom));
    enable("layer.group",
           std::none_of(selected.begin(), selected.end(), [](const StackItem& s) { return s.isGroup(); }));
    enable("layer.ungroup", item.isGroup() || (layer && layer->group != 0));
    for (const char* id : {"layer.copySelection", "layer.cutSelection", "layer.mergeDown", "layer.mergeVisible",
                           "layer.flatten"})
        enable(id, !m_host.operations().registry().find(id)->unavailable(state()));
}

void LayerPanel::showEvent(QShowEvent* event)
{
    QWidget::showEvent(event);
    m_thumbnails->setSession(m_session);
    refresh();
}

void LayerPanel::hideEvent(QHideEvent* event)
{
    QWidget::hideEvent(event);
    m_thumbnails->setSession(nullptr);
    refresh(); // the commands go back to the current layer
}

void LayerPanel::changeEvent(QEvent* event)
{
    if (event->type() == QEvent::PaletteChange) {
        m_model->loadIcons();
        refresh();
    }
    QWidget::changeEvent(event);
}

bool LayerPanel::eventFilter(QObject* watched, QEvent* event)
{
    if (event->type() == QEvent::Wheel) {
        event->ignore(); // scrolling past must not change the design
        return true;
    }
    if (watched == m_slider && event->type() == QEvent::MouseButtonPress) {
        const auto* press = static_cast<QMouseEvent*>(event);
        if (press->button() == Qt::LeftButton && m_slider->isEnabled())
            jumpTo(press->position().toPoint().x());
    }
    return QWidget::eventFilter(watched, event);
}

/// Puts the handle under the pointer, so that a press anywhere on the slider
/// starts a drag. Paging would make an undo step for every page.
void LayerPanel::jumpTo(int x)
{
    const int handle = m_slider->style()->pixelMetric(QStyle::PM_SliderLength, nullptr, m_slider);
    const int span = m_slider->width() - handle;
    const int left = QStyle::sliderPositionFromValue(0, 100, m_slider->value(), span);
    if (x >= left && x < left + handle)
        return;
    const QSignalBlocker blocker(m_slider);
    m_slider->setValue(QStyle::sliderValueFromPosition(0, 100, x - handle / 2, span));
}

// ---------------------------------------------------------------- selection

StackItem LayerPanel::target() const
{
    if (isVisible()) {
        if (const std::optional<StackItem> item = m_model->itemAt(m_view->currentIndex()))
            return *item;
    }
    return StackItem::ofLayer(state().activeLayer);
}

std::vector<StackItem> LayerPanel::selectedItems() const
{
    std::vector<StackItem> items;
    if (isVisible()) {
        for (const QModelIndex& index : m_view->selectionModel()->selectedRows(LayerTreeModel::NameColumn)) {
            if (const std::optional<StackItem> item = m_model->itemAt(index))
                items.push_back(*item);
        }
    }
    if (items.empty())
        items.push_back(target());
    return items;
}

bool LayerPanel::isActive(const StackItem& item) const { return item == StackItem::ofLayer(state().activeLayer); }

void LayerPanel::select(const StackItem& item)
{
    const QModelIndex index = m_model->indexOf(item);
    m_view->selectionModel()->setCurrentIndex(index, QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
    m_view->scrollTo(index);
}

void LayerPanel::onCurrentChanged(const QModelIndex& current)
{
    const std::optional<StackItem> item = m_model->itemAt(current);
    if (m_refreshing || !m_session || !item)
        return;
    if (!item->isGroup() && !isActive(*item)) {
        if (!prepare()) {
            // Back to the active layer, once the view has finished its own work.
            m_shownActive = 0;
            QMetaObject::invokeMethod(this, &LayerPanel::refresh, Qt::QueuedConnection);
            return;
        }
        m_shownActive = item->layer; // the selection may hold more than this layer
        m_session->document().setActiveLayer(item->layer);
        if (m_model->itemAt(m_view->currentIndex()) != item)
            select(*item); // finishing a stroke changed the list meanwhile
    }
    updateOpacity();
    updateActions();
}

// ----------------------------------------------------------------- commands

bool LayerPanel::prepare()
{
    if (!m_session)
        return false;
    if (m_session->isBusy()) {
        m_host.showStatus(tr("Wait until the running operation has finished."));
        return false;
    }
    if (CanvasViewport* viewport = m_host.currentViewport())
        viewport->finishInteraction();
    return !m_session->document().isEditing();
}

bool LayerPanel::apply(NextState next, const std::string& undoName)
{
    if (!next) {
        m_host.showStatus(engineText(next.error().message));
        return false;
    }
    return m_session->document().apply(std::move(next).value(), undoName);
}

bool LayerPanel::runNow(const std::string& id, const ParamSet& parameters)
{
    if (!prepare())
        return false;
    const OperationRegistry& registry = m_host.operations().registry();
    if (!apply(registry.run(id, m_session->document().snapshot(), parameters), registry.find(id)->label))
        return false;
    Q_EMIT m_host.operations().operationApplied(id, parameters);
    return true;
}

void LayerPanel::toggle(const StackItem& item, bool visibility)
{
    if (!prepare())
        return;
    if (const LayerGroup* group = state().findGroup(item.group)) {
        if (visibility)
            apply(setItemVisible(m_session->document().snapshot(), item, !group->visible), "Group Visibility");
        else
            apply(setItemLocked(m_session->document().snapshot(), item, !group->locked), "Group Lock");
        return;
    }
    const Layer* layer = state().findLayer(item.layer);
    if (!layer)
        return;
    if (isActive(item)) {
        if (visibility)
            runNow("layer.visible", {{"visible", !layer->visible}});
        else
            runNow("layer.locked", {{"locked", !layer->locked}});
    } else if (visibility) {
        apply(setItemVisible(m_session->document().snapshot(), item, !layer->visible), "Layer Visibility");
    } else {
        apply(setItemLocked(m_session->document().snapshot(), item, !layer->locked), "Layer Lock");
    }
}

void LayerPanel::rename(const StackItem& item, const QString& name)
{
    if (!m_session)
        return;
    if (isActive(item))
        runNow("layer.rename", {{"name", name.toStdString()}});
    else if (prepare())
        apply(renameItem(m_session->document().snapshot(), item, name.toStdString()),
              item.isGroup() ? "Rename Group" : "Rename Layer");
}

void LayerPanel::startRename()
{
    if (!m_session)
        return;
    const StackItem item = target();
    if (m_view->isVisible()) {
        const QModelIndex index = m_model->indexOf(item);
        m_view->scrollTo(index);
        m_view->setFocus();
        m_view->edit(index);
        return;
    }
    const QPointer<DocumentSession> session = m_session;
    bool accepted = false;
    const QString name = QInputDialog::getText(m_host.window(), tr("Rename Layer"), tr("Name:"), QLineEdit::Normal,
                                               QString::fromStdString(state().findLayer(item.layer)->name), &accepted);
    if (accepted && session && session == m_session)
        rename(item, name);
}

void LayerPanel::duplicate()
{
    if (!prepare())
        return;
    const StackItem item = target();
    if (!item.isGroup()) {
        runNow("layer.duplicate");
        return;
    }
    const StackItem copy = StackItem::ofGroup(state().nextGroupId());
    if (apply(duplicateItem(m_session->document().snapshot(), item), "Duplicate Group"))
        select(copy);
}

void LayerPanel::remove()
{
    if (!prepare())
        return;
    const std::vector<StackItem> items = selectedItems();
    if (items.size() == 1 && isActive(items.front()))
        runNow("layer.delete");
    else
        apply(removeItems(m_session->document().snapshot(), items),
              items.size() > 1 ? "Delete Layers" : "Delete Group");
}

void LayerPanel::move(StackMove direction)
{
    if (!prepare())
        return;
    const StackItem item = target();
    if (item.isGroup()) {
        apply(moveItem(m_session->document().snapshot(), item, direction), "Move Group");
        return;
    }
    switch (direction) {
    case StackMove::Up: runNow("layer.up"); break;
    case StackMove::Down: runNow("layer.down"); break;
    case StackMove::Top: runNow("layer.top"); break;
    case StackMove::Bottom: runNow("layer.bottom"); break;
    }
}

void LayerPanel::group()
{
    if (!prepare())
        return;
    std::vector<LayerId> layers;
    for (const StackItem& item : selectedItems()) {
        if (item.isGroup())
            return; // groups do not nest; the command is disabled
        layers.push_back(item.layer);
    }
    const StackItem created = StackItem::ofGroup(state().nextGroupId());
    const bool done = layers.size() == 1 && isActive(StackItem::ofLayer(layers.front()))
        ? runNow("layer.group")
        : apply(groupLayers(m_session->document().snapshot(), layers), "Group Layers");
    if (done && isVisible())
        select(created);
}

void LayerPanel::ungroupTarget()
{
    if (!prepare())
        return;
    const StackItem item = target();
    if (item.isGroup())
        apply(ungroup(m_session->document().snapshot(), item.group), "Ungroup Layers");
    else
        runNow("layer.ungroup");
}

void LayerPanel::editMetadata()
{
    if (!prepare())
        return;
    const Layer* layer = state().findLayer(target().layer);
    if (!layer)
        return;
    const LayerId id = layer->id;
    const QPointer<DocumentSession> session = m_session;
    LayerMetadataDialog dialog(shownName(layer->name), layer->metadata, m_host.window());
    if (dialog.exec() == QDialog::Accepted && session && session == m_session && prepare())
        apply(setLayerMetadata(m_session->document().snapshot(), id, dialog.metadata()), "Layer Metadata");
}

void LayerPanel::previewOpacity(int percent)
{
    if (!m_session || m_session->isBusy())
        return;
    {
        const QSignalBlocker blocker(m_opacity);
        m_opacity->setValue(percent);
    }
    NextState next
        = setItemOpacity(m_session->document().snapshot(), target(), static_cast<float>(percent) / 100.0F);
    if (next)
        m_session->document().setPreview(std::move(next).value());
}

void LayerPanel::commitOpacity(int percent)
{
    if (!m_session)
        return;
    if (prepare()) {
        m_session->document().clearPreview();
        const StackItem item = target();
        const LayerGroup* group = state().findGroup(item.group);
        const float before = group ? group->opacity : state().findLayer(item.layer)->opacity;
        if (toPercent(before) != percent) {
            if (group)
                apply(setItemOpacity(m_session->document().snapshot(), item, static_cast<float>(percent) / 100.0F),
                      "Group Opacity");
            else
                runNow("layer.opacity", {{"opacity", static_cast<double>(percent)}});
        }
    }
    updateOpacity();
}

} // namespace loom::ui
