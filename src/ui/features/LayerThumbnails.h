#pragma once

#include "application/DocumentSession.h"
#include "raster/TileGrid.h"

#include <QImage>
#include <QObject>
#include <QPointer>
#include <QTimer>

#include <map>
#include <memory>

namespace loom::ui {

/// Small pictures of the layers of one document. They are made on a worker
/// thread shortly after a change, and only for layers whose pixels differ.
class LayerThumbnails final : public QObject {
    Q_OBJECT

public:
    /// Longer side in image pixels.
    static constexpr int kSize = 60;

    explicit LayerThumbnails(QObject* parent = nullptr);

    /// Null stops the work and frees the memory.
    void setSession(DocumentSession* session);
    /// Call after a change that may affect pixels or the list of layers.
    void schedule();

Q_SIGNALS:
    void ready(loom::LayerId layer, const QImage& image);

private:
    /// What the pictures show. Tiles are compared by identity, so holding on to
    /// the grids is what makes the comparison reliable.
    using Shown = std::map<LayerId, TileGrid>;

    void update();

    QPointer<DocumentSession> m_session;
    QTimer m_delay;
    std::shared_ptr<const Shown> m_shown;
    quint64 m_generation = 0; ///< tells results for an earlier session apart
    bool m_running = false;
};

} // namespace loom::ui
