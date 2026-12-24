#pragma once

#include "core/Geometry.h"
#include "tools/BrushStamp.h"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace loom::drawing {

/// A set of pixels as horizontal spans. Hard-edged tools collect what they
/// cover here first, so each pixel is written once however often a wide stroke
/// passes over it. Everything outside the clip rectangle is dropped.
class SpanRegion {
public:
    struct Span {
        int x0 = 0;
        int x1 = 0; ///< exclusive
        friend bool operator==(const Span&, const Span&) = default;
    };

    explicit SpanRegion(const Rect& clip) : m_clip(clip) {}

    [[nodiscard]] const Rect& clip() const { return m_clip; }
    void add(int y, int x0, int x1);
    void add(Point pixel) { add(pixel.y, pixel.x, pixel.x + 1); }
    void add(const BrushStamp& stamp, Point at);
    void clear();

    /// Sorts and merges the spans. Call it after adding and before reading.
    void normalize();

    // Reading; valid after normalize().
    [[nodiscard]] bool isEmpty() const { return m_rows.empty(); }
    [[nodiscard]] std::int64_t area() const;
    [[nodiscard]] Rect bounds() const;
    [[nodiscard]] bool contains(Point pixel) const;
    /// Sorted spans that neither overlap nor touch.
    [[nodiscard]] const std::vector<Span>& row(int y) const;
    /// Calls visit(y, x0, x1) for every span, from top to bottom.
    template <typename Visit>
    void forEach(const Visit& visit) const
    {
        for (std::size_t i = 0; i < m_rows.size(); ++i) {
            for (const Span& span : m_rows[i].spans)
                visit(m_top + static_cast<int>(i), span.x0, span.x1);
        }
    }

private:
    struct Row {
        std::vector<Span> spans;
        std::size_t limit = 32; ///< tidy when more spans than this pile up
    };
    static void tidy(Row& row);

    Rect m_clip;
    int m_top = 0; ///< y of m_rows[0]
    std::vector<Row> m_rows;
};

} // namespace loom::drawing
