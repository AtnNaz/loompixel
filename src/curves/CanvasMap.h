#pragma once

#include "curves/SpanRegion.h"
#include "document/DocumentState.h"
#include "rapport/Rapport.h"

#include <algorithm>
#include <optional>

namespace loom::drawing {

/// Where strokes land on the canvas: clipped at its edges or, when drawing
/// across the repeat, continued on the opposite side. PixelEdit does the same
/// for plain writing. Tools that keep something per canvas pixel need it too.
class CanvasMap {
public:
    /// Part of a world span inside the canvas.
    struct Piece {
        int y = 0;
        int x = 0; ///< leftmost canvas pixel
        int count = 0;
        int worldX = 0;    ///< world position of canvas pixel x
        int worldStep = 1; ///< -1 in a mirrored repeat
    };

    explicit CanvasMap(const DocumentState& state);

    [[nodiscard]] bool wraps() const { return m_wraps; }
    /// The world area worth drawing in: the canvas, or far beyond it.
    [[nodiscard]] Rect clip() const;
    /// The canvas pixel at a world position; nothing outside an unwrapped canvas.
    [[nodiscard]] std::optional<Point> locate(Point world) const;
    /// A region of world pixels as canvas pixels, normalised.
    [[nodiscard]] SpanRegion toCanvas(const SpanRegion& world) const;

    template <typename Visit>
    void forSpan(int y, int x0, int x1, const Visit& visit) const
    {
        const Size size = m_layout.design();
        if (!m_wraps) {
            x0 = std::max(x0, 0);
            x1 = std::min(x1, size.width);
            if (y >= 0 && y < size.height && x0 < x1)
                visit(Piece{y, x0, x1 - x0, x0, 1});
            return;
        }
        for (int x = x0; x < x1;) {
            const RapportLayout::Hit hit = m_layout.locate({x, y});
            const int end = std::min(x1, hit.instance.origin.x + size.width);
            const int count = end - x;
            if (hit.instance.mirrorX)
                visit(Piece{hit.pixel.y, hit.pixel.x - count + 1, count, end - 1, -1});
            else
                visit(Piece{hit.pixel.y, hit.pixel.x, count, x, 1});
            x = end;
        }
    }

private:
    RapportLayout m_layout;
    bool m_wraps = false;
};

/// The pixel of a sample, kept in a range in which no calculation overflows.
[[nodiscard]] PointF limitedPosition(PointF position);
[[nodiscard]] Point limitedPixel(PointF position);

} // namespace loom::drawing
