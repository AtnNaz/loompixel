#pragma once

#include "application/DocumentSession.h"
#include "colorways/ColorIndexMap.h"
#include "rendering/ViewTransform.h"

#include <QImage>
#include <QPointer>
#include <QString>
#include <QTimer>
#include <QWidget>

#include <cstdint>
#include <optional>
#include <vector>

class QLabel;
class QListWidget;

namespace loom::ui {

/// Draws one design in several colourings next to each other. All pictures show
/// the same part: zooming or panning one moves all. The design is sampled once
/// per view at screen resolution, whatever its size, and each picture only
/// applies its own colour table.
class ColorwayCompareView final : public QWidget {
    Q_OBJECT

public:
    struct Picture {
        QString name;
        ColorMap map;
    };

    explicit ColorwayCompareView(QWidget* parent = nullptr);

    void setContent(DocumentState state, std::vector<Picture> pictures);
    [[nodiscard]] int pictureCount() const { return static_cast<int>(m_pictures.size()); }
    /// Where a picture is drawn, without its caption.
    [[nodiscard]] QRect pictureRect(int index) const;
    [[nodiscard]] const ViewTransform& view() const { return m_view; }

    void zoomIn();
    void zoomOut();
    void setZoom(double zoom);
    void fitToPicture();

    [[nodiscard]] QSize sizeHint() const override { return {900, 600}; }

Q_SIGNALS:
    void viewChanged();

protected:
    void paintEvent(QPaintEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;

private:
    void updateLayout();
    void onViewChanged();
    void updateImages();
    void zoomAt(double zoom, PointF anchor);
    [[nodiscard]] PointF centre() const;

    DocumentState m_state;
    std::vector<Picture> m_pictures;
    ViewTransform m_view; ///< within one picture, in device pixels
    int m_columns = 1;
    QSize m_cell; ///< a picture and its caption
    bool m_fitted = true;

    ColorIndexMap m_index;
    int m_perPixel = 1; ///< samples per device pixel and direction in m_index
    bool m_indexStale = true;
    bool m_imagesStale = true;
    std::vector<QImage> m_images;
    bool m_coarse = false; ///< fewer samples while the view moves
    QTimer m_refine;
    std::optional<QPointF> m_panAnchor;
};

/// The window around it, with a list to choose which colourways to show. Follows
/// changes of the design and closes together with it.
class ColorwayCompareWindow final : public QWidget {
    Q_OBJECT

public:
    ColorwayCompareWindow(DocumentSession& session, QWidget* parent);

    [[nodiscard]] ColorwayCompareView& view() { return *m_view; }
    [[nodiscard]] DocumentSession* session() const { return m_session; }

private:
    void refresh();
    void showChecked();

    QPointer<DocumentSession> m_session;
    ColorwayCompareView* m_view;
    QListWidget* m_list;
    QLabel* m_zoom;
    QTimer m_refresh;
};

} // namespace loom::ui
