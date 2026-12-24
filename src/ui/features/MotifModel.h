#pragma once

#include "motifs/MotifLibrary.h"

#include <QAbstractListModel>
#include <QCache>
#include <QHash>
#include <QPixmap>
#include <QSet>
#include <QStringList>

namespace loom::ui {

/// The motifs shown in the panel. Asks for a thumbnail only when the view wants
/// to draw it, so thousands of motifs cost little.
class MotifModel final : public QAbstractListModel {
    Q_OBJECT

public:
    static constexpr int IdRole = Qt::UserRole;
    static constexpr int kIconSide = 64;

    explicit MotifModel(QObject* parent = nullptr);

    void setMotifs(const QList<MotifInfo>& motifs);
    [[nodiscard]] const QList<MotifInfo>& motifs() const { return m_motifs; }
    [[nodiscard]] QModelIndex indexOf(const QString& id) const;

    void setThumbnails(const QMap<QString, QImage>& thumbnails);
    /// Loads it again when it is next drawn.
    void forgetThumbnail(const QString& id);

    [[nodiscard]] int rowCount(const QModelIndex& parent = {}) const override;
    [[nodiscard]] QVariant data(const QModelIndex& index, int role) const override;
    [[nodiscard]] Qt::ItemFlags flags(const QModelIndex& index) const override;
    [[nodiscard]] QStringList mimeTypes() const override;
    [[nodiscard]] QMimeData* mimeData(const QModelIndexList& indexes) const override;
    [[nodiscard]] Qt::DropActions supportedDragActions() const override { return Qt::CopyAction; }

Q_SIGNALS:
    /// Answer with setThumbnails().
    void thumbnailsNeeded(const QStringList& ids);

private:
    void request(const QString& id) const;

    QList<MotifInfo> m_motifs;
    QHash<QString, int> m_rows;
    QPixmap m_empty;
    // data() is const, but drawing is what triggers loading.
    mutable QCache<QString, QPixmap> m_pixmaps;
    mutable QStringList m_wanted;
    mutable QSet<QString> m_requested;
};

} // namespace loom::ui
