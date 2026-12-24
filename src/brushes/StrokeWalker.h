#pragma once

#include "curves/Curve.h"

#include <algorithm>
#include <cmath>

namespace loom::drawing {

/// Finds positions at even distances along a stroke, however the pointer events
/// divide it. The start itself is not visited.
class StrokeWalker {
public:
    StrokeWalker(PointF start, double pressure, double step) : m_position(start), m_pressure(pressure), m_left(step) {}

    [[nodiscard]] PointF position() const { return m_position; }

    /// Goes straight on to `to`. visit(position, pressure) returns the distance
    /// from there to the next position.
    template <typename Visit>
    void walk(PointF to, double pressure, const Visit& visit)
    {
        const double length = distance(m_position, to);
        double at = 0.0;
        // The margin keeps rounding from pushing a dab to the next event.
        while (length > 0.0 && at + m_left <= length + 1e-9) {
            at += m_left;
            const double t = std::min(at / length, 1.0);
            const PointF p{m_position.x + (to.x - m_position.x) * t, m_position.y + (to.y - m_position.y) * t};
            m_left = std::max(visit(p, m_pressure + (pressure - m_pressure) * t), 0.25);
        }
        m_left = std::max(m_left - (length - at), 0.0);
        m_position = to;
        m_pressure = pressure;
    }

private:
    PointF m_position;
    double m_pressure;
    double m_left; ///< distance to the next position
};

} // namespace loom::drawing
