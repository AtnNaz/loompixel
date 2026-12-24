#pragma once

#include "document/DocumentState.h"
#include "layers/LayerStack.h"

#include <QAbstractItemModel>
#include <QIcon>
#include <QImage>
#include <QList>
#include <QString>

#include <map>
#include <optional>
#include <vector>

namespace loom::ui {

/// The layer stack as a list with the top layer first; groups hold their
/// members. The model never changes a document. It asks for that by signals.
class LayerTreeModel final : public QAbstractItemModel {
    Q_OBJECT

public:
    enum Column { NameColumn, VisibleColumn, LockColumn, ColumnCount };
    /// For the icon columns: draw it faintly, because it is off or because the
    /// group decides.
    static constexpr int DimmedRole = Qt::UserRole;

    explicit LayerTreeModel(QObject* parent = nullptr);

    /// Returns whether layers or groups were added, removed or moved. That resets
    /// the model, and views lose their selection.
    bool setState(const DocumentState& state);
    void clear();
    void setThumbnail(LayerId layer, const QImage& image);
    /// Call when the theme changes, before setState().
    void loadIcons();

    [[nodiscard]] std::optional<StackItem> itemAt(const QModelIndex& index) const;
    [[nodiscard]] QModelIndex indexOf(const StackItem& item) const;
    [[nodiscard]] QList<QModelIndex> groups() const;

    [[nodiscard]] QModelIndex index(int row, int column, const QModelIndex& parent = {}) const override;
    [[nodiscard]] QModelIndex parent(const QModelIndex& index) const override;
    using QObject::parent;
    [[nodiscard]] int rowCount(const QModelIndex& parent = {}) const override;
    [[nodiscard]] int columnCount(const QModelIndex& parent = {}) const override;
    [[nodiscard]] QVariant data(const QModelIndex& index, int role) const override;
    bool setData(const QModelIndex& index, const QVariant& value, int role) override;
    [[nodiscard]] Qt::ItemFlags flags(const QModelIndex& index) const override;

    [[nodiscard]] Qt::DropActions supportedDropActions() const override { return Qt::MoveAction; }
    [[nodiscard]] QStringList mimeTypes() const override;
    [[nodiscard]] QMimeData* mimeData(const QModelIndexList& indexes) const override;
    [[nodiscard]] bool canDropMimeData(const QMimeData* data, Qt::DropAction action, int row, int column,
                                       const QModelIndex& parent) const override;
    bool dropMimeData(const QMimeData* data, Qt::DropAction action, int row, int column,
                      const QModelIndex& parent) override;

Q_SIGNALS:
    void renameRequested(const loom::StackItem& item, const QString& name);
    /// See moveItems().
    void moveRequested(const std::vector<loom::StackItem>& items, loom::GroupId into,
                       const std::optional<loom::StackItem>& below);

private:
    struct Row {
        StackItem item;
        QString name;
        bool visible = true;
        bool locked = false;
        bool inHiddenGroup = false;
        bool inLockedGroup = false;
        bool active = false; ///< the layer that tools work on
        int opacity = 100;   ///< percent
        std::vector<Row> members;
    };
    [[nodiscard]] static std::vector<Row> rowsOf(const DocumentState& state);
    [[nodiscard]] static bool sameStructure(const std::vector<Row>& a, const std::vector<Row>& b);
    [[nodiscard]] const Row* rowAt(const QModelIndex& index) const;
    [[nodiscard]] QVariant nameData(const Row& row, int role) const;
    [[nodiscard]] std::vector<StackItem> itemsFrom(const QMimeData* data) const;

    std::vector<Row> m_rows;
    std::map<LayerId, QIcon> m_thumbnails;
    QIcon m_folder;
    QIcon m_visible[2]; ///< off, on
    QIcon m_locked[2];
};

} // namespace loom::ui
