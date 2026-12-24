#pragma once

#include <algorithm>
#include <cstdint>

namespace loom {

struct Point {
    int x = 0;
    int y = 0;
    friend constexpr bool operator==(const Point&, const Point&) = default;
};

struct PointF {
    double x = 0.0;
    double y = 0.0;
    friend constexpr bool operator==(const PointF&, const PointF&) = default;
};

struct Size {
    int width = 0;
    int height = 0;

    [[nodiscard]] constexpr bool isEmpty() const { return width <= 0 || height <= 0; }
    [[nodiscard]] constexpr std::int64_t area() const
    {
        return isEmpty() ? 0 : std::int64_t{width} * height;
    }
    friend constexpr bool operator==(const Size&, const Size&) = default;
};

/// Half-open integer rectangle: right() and bottom() are one past the last pixel.
struct Rect {
    int x = 0;
    int y = 0;
    int width = 0;
    int height = 0;

    [[nodiscard]] static constexpr Rect fromEdges(int left, int top, int right, int bottom)
    {
        return {left, top, right - left, bottom - top};
    }
    [[nodiscard]] static constexpr Rect fromSize(Size size) { return {0, 0, size.width, size.height}; }

    [[nodiscard]] constexpr int left() const { return x; }
    [[nodiscard]] constexpr int top() const { return y; }
    [[nodiscard]] constexpr int right() const { return x + width; }
    [[nodiscard]] constexpr int bottom() const { return y + height; }
    [[nodiscard]] constexpr Size size() const { return {width, height}; }
    [[nodiscard]] constexpr bool isEmpty() const { return width <= 0 || height <= 0; }

    [[nodiscard]] constexpr bool contains(Point p) const
    {
        return p.x >= x && p.y >= y && p.x < right() && p.y < bottom();
    }
    [[nodiscard]] constexpr bool contains(const Rect& other) const
    {
        return !other.isEmpty() && other.x >= x && other.y >= y && other.right() <= right()
            && other.bottom() <= bottom();
    }
    [[nodiscard]] constexpr Rect intersected(const Rect& other) const
    {
        const Rect r = fromEdges(std::max(x, other.x), std::max(y, other.y),
                                 std::min(right(), other.right()), std::min(bottom(), other.bottom()));
        return r.isEmpty() ? Rect{} : r;
    }
    /// Bounding box of both rectangles; an empty rectangle contributes nothing.
    [[nodiscard]] constexpr Rect united(const Rect& other) const
    {
        if (isEmpty())
            return other.isEmpty() ? Rect{} : other;
        if (other.isEmpty())
            return *this;
        return fromEdges(std::min(x, other.x), std::min(y, other.y),
                         std::max(right(), other.right()), std::max(bottom(), other.bottom()));
    }
    [[nodiscard]] constexpr Rect translated(int dx, int dy) const { return {x + dx, y + dy, width, height}; }

    friend constexpr bool operator==(const Rect&, const Rect&) = default;
};

/// Floor division for a positive divisor (C++ '/' truncates towards zero).
[[nodiscard]] constexpr int floorDiv(int value, int divisor)
{
    const int quotient = value / divisor;
    return (value % divisor != 0 && value < 0) ? quotient - 1 : quotient;
}

} // namespace loom
