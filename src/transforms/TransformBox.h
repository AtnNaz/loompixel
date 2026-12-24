#pragma once

#include "core/Geometry.h"
#include "transforms/Placement.h"

#include <array>
#include <optional>
#include <vector>

namespace loom {

/// The geometry of the free transform tool: a box that is dragged by its
/// handles. Knows nothing about pixels or documents. Positions are design
/// coordinates.
class TransformBox {
public:
    enum class Mode { Free, Skew, Perspective, Warp };
    enum class Grip { None, Inside, Outside, Handle };
    struct Hit {
        Grip grip = Grip::None;
        int handle = 0; ///< index into handles()
    };
    struct Modifiers {
        bool shift = false;   ///< keep proportions, 15 degree steps, one axis
        bool alt = false;     ///< scale about the centre
        bool control = false; ///< move a corner freely, skew with an edge
    };

    explicit TransformBox(const Rect& box);

    [[nodiscard]] Placement placement() const;
    [[nodiscard]] bool isUntouched() const { return placement().isIdentity(); }

    /// Four corners from the top left clockwise, then the middle of the top,
    /// right, bottom and left edge. In warp mode the 16 control points.
    [[nodiscard]] std::vector<PointF> handles(Mode mode) const;
    [[nodiscard]] const std::array<PointF, 4>& corners() const { return m_corners; }
    /// The edge of the transformed box; follows the curves of a warp.
    [[nodiscard]] std::vector<PointF> outline() const;
    /// Lines across the box that show how a warp bends it.
    [[nodiscard]] std::vector<std::vector<PointF>> meshLines() const;

    /// `reach` is how far from its middle a handle can be grabbed.
    [[nodiscard]] Hit hitTest(PointF position, double reach, Mode mode) const;

    /// The box after dragging what was hit from one position to another,
    /// starting from this box. Nothing when that would fold or flatten it.
    [[nodiscard]] std::optional<TransformBox> dragged(const Hit& hit, PointF from, PointF to, Mode mode,
                                                      Modifiers modifiers) const;

    friend bool operator==(const TransformBox&, const TransformBox&) = default;

private:
    [[nodiscard]] PointF center() const;
    [[nodiscard]] PointF handle(int index) const;
    /// Applies a matrix to all corners. The warp moves along by itself.
    [[nodiscard]] TransformBox moved(const Matrix3& matrix) const;
    [[nodiscard]] TransformBox scaled(int handle, PointF target, Modifiers modifiers) const;
    [[nodiscard]] TransformBox skewed(int handle, PointF delta) const;

    Rect m_box; ///< original position
    std::array<PointF, 4> m_corners;
    std::optional<BezierSurface> m_warp; ///< in the coordinates of m_box
};

} // namespace loom
