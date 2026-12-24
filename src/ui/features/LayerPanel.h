#pragma once

#include "layers/LayerStack.h"
#include "ui/FeatureHost.h"

#include <QPointer>
#include <QWidget>

#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

class QAction;
class QHBoxLayout;
class QSlider;
class QSpinBox;

namespace loom::ui {

class LayerThumbnails;
class LayerTreeModel;
class LayerTreeView;

/// The Layers panel and the commands of the Layers menu. The commands work on
/// what is selected in the panel, or on the current layer while the panel is
/// closed. Selecting a layer makes it the current one.
class LayerPanel final : public QWidget {
    Q_OBJECT

public:
    explicit LayerPanel(FeatureHost& host, QWidget* parent = nullptr);

    /// Fills the menu, the button row and the context menu.
    void addCommands();

protected:
    void showEvent(QShowEvent* event) override;
    void hideEvent(QHideEvent* event) override;
    void changeEvent(QEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    using NextState = Result<DocumentState>;

    void setSession(DocumentSession* session);
    void refresh();
    void updateOpacity();
    void updateActions();

    [[nodiscard]] const DocumentState& state() const { return m_session->document().state(); }
    [[nodiscard]] StackItem target() const;
    [[nodiscard]] std::vector<StackItem> selectedItems() const;
    [[nodiscard]] bool isActive(const StackItem& item) const;
    void select(const StackItem& item);

    /// Ends a running stroke and says whether the design may be changed now.
    bool prepare();
    /// Applies a result as one undo step or tells the user why there is none.
    bool apply(NextState next, const std::string& undoName);
    /// Runs a layer operation at once, without a worker thread: for commands
    /// that touch no pixels. Macros record it like any other operation.
    bool runNow(const std::string& operation, const ParamSet& parameters = {});

    void onCurrentChanged(const QModelIndex& current);
    void toggle(const StackItem& item, bool visibility);
    void rename(const StackItem& item, const QString& name);
    void startRename();
    void duplicate();
    void remove();
    void move(StackMove move);
    void group();
    void ungroupTarget();
    void editMetadata();
    void previewOpacity(int percent);
    void commitOpacity(int percent);
    void jumpTo(int x);

    FeatureHost& m_host;
    QPointer<DocumentSession> m_session;
    LayerTreeModel* m_model;
    LayerTreeView* m_view;
    LayerThumbnails* m_thumbnails;
    QSlider* m_slider;
    QSpinBox* m_opacity;
    QHBoxLayout* m_buttons;
    std::map<std::string, QAction*> m_actions;
    std::set<GroupId> m_collapsed;
    LayerId m_shownActive = 0; ///< the active layer the selection last followed
    bool m_refreshing = false;
};

} // namespace loom::ui
