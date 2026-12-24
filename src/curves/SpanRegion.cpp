#include "curves/SpanRegion.h"

#include <algorithm>
#include <iterator>
#include <limits>

namespace loom::drawing {

void SpanRegion::add(int y, int x0, int x1)
{
    x0 = std::max(x0, m_clip.left());
    x1 = std::min(x1, m_clip.right());
    if (x0 >= x1 || y < m_clip.top() || y >= m_clip.bottom())
        return;
    if (m_rows.empty()) {
        m_top = y;
        m_rows.emplace_back();
    } else if (y < m_top) {
        // Grow upwards with some room, so that a rising stroke stays linear.
        const int room = std::max(m_top - y, static_cast<int>(m_rows.size() / 2));
        const int top = std::max(m_top - room, m_clip.top());
        std::vector<Row> rows(static_cast<std::size_t>(m_top - top));
        rows.insert(rows.end(), std::make_move_iterator(m_rows.begin()), std::make_move_iterator(m_rows.end()));
        m_rows = std::move(rows);
        m_top = top;
    } else if (y - m_top >= static_cast<int>(m_rows.size())) {
        m_rows.resize(static_cast<std::size_t>(y - m_top) + 1);
    }
    Row& row = m_rows[static_cast<std::size_t>(y - m_top)];
    if (!row.spans.empty()) {
        Span& last = row.spans.back();
        if (x0 <= last.x1 && x1 >= last.x0) {
            last.x0 = std::min(last.x0, x0);
            last.x1 = std::max(last.x1, x1);
            return;
        }
    }
    row.spans.push_back({x0, x1});
    if (row.spans.size() > row.limit) {
        tidy(row);
        row.limit = std::max<std::size_t>(32, row.spans.size() * 2);
    }
}

void SpanRegion::add(const BrushStamp& stamp, Point at)
{
    for (const BrushStamp::Run& run : stamp.runs())
        add(at.y + run.y, at.x + run.x0, at.x + run.x1);
}

void SpanRegion::clear()
{
    m_rows.clear();
    m_top = 0;
}

void SpanRegion::tidy(Row& row)
{
    std::vector<Span>& spans = row.spans;
    if (spans.size() < 2)
        return;
    std::sort(spans.begin(), spans.end(), [](const Span& a, const Span& b) { return a.x0 < b.x0; });
    std::size_t last = 0;
    for (std::size_t i = 1; i < spans.size(); ++i) {
        if (spans[i].x0 <= spans[last].x1)
            spans[last].x1 = std::max(spans[last].x1, spans[i].x1);
        else
            spans[++last] = spans[i];
    }
    spans.resize(last + 1);
}

void SpanRegion::normalize()
{
    const auto used = [](const Row& row) { return !row.spans.empty(); };
    const auto first = std::find_if(m_rows.begin(), m_rows.end(), used);
    m_top += static_cast<int>(first - m_rows.begin());
    m_rows.erase(m_rows.begin(), first);
    m_rows.erase(std::find_if(m_rows.rbegin(), m_rows.rend(), used).base(), m_rows.end());
    for (Row& row : m_rows)
        tidy(row);
}

std::int64_t SpanRegion::area() const
{
    std::int64_t pixels = 0;
    forEach([&](int, int x0, int x1) { pixels += x1 - x0; });
    return pixels;
}

Rect SpanRegion::bounds() const
{
    if (m_rows.empty())
        return {};
    int left = std::numeric_limits<int>::max();
    int right = std::numeric_limits<int>::min();
    for (const Row& row : m_rows) {
        if (!row.spans.empty()) {
            left = std::min(left, row.spans.front().x0);
            right = std::max(right, row.spans.back().x1);
        }
    }
    return Rect::fromEdges(left, m_top, right, m_top + static_cast<int>(m_rows.size()));
}

const std::vector<SpanRegion::Span>& SpanRegion::row(int y) const
{
    static const std::vector<Span> kNone;
    const std::int64_t index = std::int64_t{y} - m_top;
    return index < 0 || index >= static_cast<std::int64_t>(m_rows.size()) ? kNone
                                                                          : m_rows[static_cast<std::size_t>(index)].spans;
}

bool SpanRegion::contains(Point pixel) const
{
    const std::vector<Span>& spans = row(pixel.y);
    return std::any_of(spans.begin(), spans.end(),
                       [&](const Span& span) { return pixel.x >= span.x0 && pixel.x < span.x1; });
}

} // namespace loom::drawing
