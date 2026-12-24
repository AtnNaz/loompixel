#pragma once

#include "textile/Yarns.h"
#include "ui/features/ColorTask.h"

#include <QDialog>
#include <QImage>
#include <QTimer>
#include <QWidget>

#include <memory>
#include <optional>

class QDoubleSpinBox;
class QLabel;
class QPushButton;
class QSlider;

namespace loom::ui {

/// Shows a scan and lets the user drag a rectangle on it. The wheel zooms, the right
/// button moves the picture.
class ScanView final : public QWidget {
    Q_OBJECT

public:
    explicit ScanView(QWidget* parent = nullptr);

    void setImage(const QImage& image);
    [[nodiscard]] Rect area() const { return m_area; }
    void setArea(const Rect& area); ///< emits areaChanged()
    [[nodiscard]] QSize sizeHint() const override { return {620, 360}; }
    /// Position in the widget of a place in the picture.
    [[nodiscard]] QPointF positionOf(QPointF pixel) const { return m_origin + pixel * m_scale; }

Q_SIGNALS:
    void areaChanged();

protected:
    void paintEvent(QPaintEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;

private:
    void fit();
    [[nodiscard]] QPointF pixelAt(QPointF position) const { return (position - m_origin) / m_scale; }

    QImage m_image;
    Rect m_area;
    double m_scale = 1.0;
    QPointF m_origin;
    bool m_fits = true;
    QPointF m_press; ///< in pixels of the picture
    QPointF m_last;  ///< in the widget
};

/// Turns part of a scanned picture into the texture, colour and diameter of a yarn.
class YarnScanDialog final : public QDialog {
    Q_OBJECT

public:
    explicit YarnScanDialog(const QString& directory, QWidget* parent = nullptr);

    /// Loads a picture; the dialog also offers it with a button.
    void openPicture(const QString& path);
    /// Set when the dialog was accepted.
    [[nodiscard]] const std::optional<ScannedYarn>& result() const { return m_result; }
    [[nodiscard]] QString directory() const { return m_directory; }

private:
    void choosePicture();
    void calculate();
    void showResult(const ScannedYarn& yarn);

    QString m_directory;
    std::shared_ptr<const YarnScan> m_scan;
    std::optional<ScannedYarn> m_result;

    ScanView* m_view;
    QDoubleSpinBox* m_resolution;
    QSlider* m_tolerance;
    QLabel* m_texture;
    QLabel* m_values;
    QPushButton* m_ok = nullptr;
    QTimer m_delay;
    ColorTask m_load;
    ColorTask m_task;
};

/// A texture repeated along a strip of the given size.
[[nodiscard]] QPixmap texturePicture(const YarnTexture& texture, QSize size);

} // namespace loom::ui
