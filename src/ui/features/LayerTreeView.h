#pragma once

#include <QList>
#include <QTreeView>

namespace loom::ui {

/// The list in the Layers panel. A click on an icon column switches it without
/// changing which layer is selected.
class LayerTreeView final : public QTreeView {
    Q_OBJECT

public:
    explicit LayerTreeView(QWidget* parent = nullptr);

    [[nodiscard]] QSize sizeHint() const override;
    void dataChanged(const QModelIndex& topLeft, const QModelIndex& bottomRight,
                     const QList<int>& roles = QList<int>()) override;

Q_SIGNALS:
    void toggleRequested(const QModelIndex& index);
    void deleteRequested();

protected:
    bool event(QEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void dropEvent(QDropEvent* event) override;

private:
    bool toggle(const QMouseEvent* event);

    bool m_toggling = false; ///< the button was pressed on an icon
};

} // namespace loom::ui
