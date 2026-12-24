#pragma once

#include "curves/Curve.h"
#include "curves/SpanRegion.h"

#include <vector>

namespace loom::drawing {

enum class FillRule {
    NonZero, ///< everything the outline goes round
    EvenOdd, ///< areas enclosed twice are holes
};

/// Adds the pixels whose centres lie inside the closed contours. A centre
/// exactly on an edge belongs to the area on its right or below it, so areas
/// that share an edge neither overlap nor leave a gap.
void fillPolygon(SpanRegion& region, const std::vector<std::vector<PointF>>& contours, FillRule rule);

/// Moves a round, hard-edged tip of the given width along the pixels.
void strokePixels(SpanRegion& region, const std::vector<Point>& pixels, int width);

/// An outline of `width` pixels inside the edges of `box`; 0 fills it.
void addRectangle(SpanRegion& region, const Rect& box, int width);

/// The same for the ellipse that touches all four sides of `box`. Mirror
/// symmetric to the pixel in both directions.
void addEllipse(SpanRegion& region, const Rect& box, int width);

/// Corners of a regular polygon stretched to `box`, the first one at the top
/// before turning by `rotation` degrees. They lie on the ellipse through the
/// centres of the outermost pixels.
[[nodiscard]] std::vector<PointF> polygonCorners(const Rect& box, int sides, double rotation);
/// The same for a star; `inner` is the inner radius as a fraction of the outer.
[[nodiscard]] std::vector<PointF> starCorners(const Rect& box, int points, double inner, double rotation);

/// Draws straight edges between corners, `width` pixels wide and centred on
/// the edges, and fills the inside if asked to.
void addPolygon(SpanRegion& region, const std::vector<PointF>& corners, int width, bool filled);

/// The end point moved so that the line runs at a multiple of 45 degrees.
[[nodiscard]] Point constrainedTo45(Point from, Point to);

/// The box a drag spans, both pixels included.
[[nodiscard]] Rect dragBox(Point from, Point to, bool square, bool fromCenter);

} // namespace loom::drawing
