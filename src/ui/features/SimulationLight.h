#pragma once

#include <QWidget>

namespace loom::ui {

/// Sets where the light comes from by dragging the sun over a disc: the middle
/// is straight above, the rim is just above the surface.
class LightDial final : public QWidget {
    Q_OBJECT

public:
    static constexpr double kLowest = 10.0; ///< degrees; matches the range of simulation::Light

    explicit LightDial(QWidget* parent = nullptr);

    [[nodiscard]] double azimuth() const { return m_azimuth; }
    [[nodiscard]] double elevation() const { return m_elevation; }
    /// Does not emit changed().
    void setDirection(double azimuth, double elevation);
    /// Where the sun is drawn.
    [[nodiscard]] QPointF sunPosition() const;

    [[nodiscard]] QSize sizeHint() const override { return {116, 116}; }

Q_SIGNALS:
    /// The user moved the sun.
    void changed();

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;

private:
    [[nodiscard]] double radius() const;
    void moveSun(QPointF position);
    void change(double azimuth, double elevation);

    double m_azimuth = 315.0;
    double m_elevation = 50.0;
};

} // namespace loom::ui
