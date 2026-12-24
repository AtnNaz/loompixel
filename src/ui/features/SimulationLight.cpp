#include "ui/features/SimulationLight.h"

#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QRadialGradient>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace loom::ui {
namespace {

constexpr double kRadians = std::numbers::pi / 180.0;

} // namespace

LightDial::LightDial(QWidget* parent) : QWidget(parent)
{
    setObjectName(QStringLiteral("lightDial"));
    setFocusPolicy(Qt::StrongFocus);
    setMinimumSize(90, 90);
    setAccessibleName(tr("Direction of the light"));
    setToolTip(tr("Drag the sun. In the middle the light comes from above, at the rim it falls flat over the surface.\n"
                  "Arrow keys turn, raise and lower it."));
}

double LightDial::radius() const { return std::min(width(), height()) / 2.0 - 9.0; }

QPointF LightDial::sunPosition() const
{
    const double distance = radius() * (90.0 - m_elevation) / (90.0 - kLowest);
    const double angle = m_azimuth * kRadians;
    return QRectF(rect()).center() + QPointF(std::sin(angle), -std::cos(angle)) * distance;
}

void LightDial::setDirection(double azimuth, double elevation)
{
    m_azimuth = azimuth;
    m_elevation = std::clamp(elevation, kLowest, 90.0);
    update();
}

void LightDial::change(double azimuth, double elevation)
{
    azimuth = std::fmod(azimuth + 720.0, 360.0);
    elevation = std::clamp(elevation, kLowest, 90.0);
    if (azimuth == m_azimuth && elevation == m_elevation)
        return;
    setDirection(azimuth, elevation);
    Q_EMIT changed();
}

void LightDial::moveSun(QPointF position)
{
    const QPointF d = position - QRectF(rect()).center();
    const double distance = std::min(1.0, std::hypot(d.x(), d.y()) / radius());
    // Straight above there is no direction; the last one is kept.
    const double azimuth = distance < 0.02 ? m_azimuth : std::round(std::atan2(d.x(), -d.y()) / kRadians);
    change(azimuth, std::round(90.0 - distance * (90.0 - kLowest)));
}

void LightDial::paintEvent(QPaintEvent*)
{
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    if (!isEnabled())
        painter.setOpacity(0.4);
    const QPointF centre = QRectF(rect()).center();
    const QPointF sun = sunPosition();
    QRadialGradient surface(sun, radius() * 1.9);
    surface.setColorAt(0.0, QColor(250, 240, 215));
    surface.setColorAt(1.0, QColor(70, 72, 84));
    painter.setBrush(surface);
    painter.setPen(hasFocus() ? QPen(palette().color(QPalette::Highlight), 2.0) : QPen(palette().color(QPalette::Mid), 1.0));
    painter.drawEllipse(centre, radius(), radius());
    painter.setPen(QPen(QColor(0, 0, 0, 90), 1.0));
    painter.setBrush(Qt::NoBrush);
    painter.drawEllipse(centre, radius() / 2.0, radius() / 2.0);
    painter.drawLine(centre, sun);
    painter.setPen(QPen(QColor(120, 80, 0), 1.2));
    painter.setBrush(QColor(255, 205, 60));
    painter.drawEllipse(sun, 7.0, 7.0);
}

void LightDial::mousePressEvent(QMouseEvent* event)
{
    if (event->button() == Qt::LeftButton)
        moveSun(event->position());
}

void LightDial::mouseMoveEvent(QMouseEvent* event)
{
    if (event->buttons() & Qt::LeftButton)
        moveSun(event->position());
}

void LightDial::keyPressEvent(QKeyEvent* event)
{
    switch (event->key()) {
    case Qt::Key_Left: change(m_azimuth - 5.0, m_elevation); break;
    case Qt::Key_Right: change(m_azimuth + 5.0, m_elevation); break;
    case Qt::Key_Up: change(m_azimuth, m_elevation + 5.0); break;
    case Qt::Key_Down: change(m_azimuth, m_elevation - 5.0); break;
    default: QWidget::keyPressEvent(event);
    }
}

} // namespace loom::ui
