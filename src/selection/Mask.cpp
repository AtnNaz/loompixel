#include "selection/Mask.h"

#include "core/Parallel.h"
#include "selection/MaskTiles.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <functional>
#include <limits>
#include <utility>

namespace loom::selection {
namespace {

// ------------------------------------------------------------------- shapes

struct Span {
    double x0 = 0.0;
    double x1 = 0.0;
};
struct Run {
    int x0 = 0;
    int x1 = 0;
    std::uint8_t coverage = 255;
};

/// Appends the parts of the horizontal line at `y` that are inside the shape,
/// sorted and without overlaps.
using ScanLine = std::function<void(double y, std::vector<Span>& spans)>;
/// Prepares the lines between `top` and `bottom`, so that a long outline is not
/// searched again for every line.
using Shape = std::function<ScanLine(double top, double bottom)>;

/// Pixels whose centre is in [x0, x1).
void hardRuns(const std::vector<Span>& spans, int width, std::vector<Run>& runs)
{
    const auto toColumn = [width](double x) {
        return static_cast<int>(std::ceil(std::clamp(x - 0.5, 0.0, static_cast<double>(width))));
    };
    for (const Span& span : spans) {
        const int x0 = toColumn(span.x0);
        const int x1 = toColumn(span.x1);
        if (x0 < x1)
            runs.push_back({x0, x1, 255});
    }
}

/// Covered area per pixel: exact along the line, sampled down the pixel.
class SoftRow {
public:
    static constexpr int kLines = 16;
    static constexpr int kSteps = 256; ///< positions inside a pixel

    void add(const std::vector<Span>& spans, int width)
    {
        for (const Span& span : spans) {
            const int x0 = toSteps(span.x0, width);
            const int x1 = toSteps(span.x1, width);
            if (x0 < x1) {
                addEdge(x0, 1);
                addEdge(x1, -1);
            }
        }
    }
    void finish(int width, std::vector<Run>& runs)
    {
        std::sort(m_events.begin(), m_events.end(), [](const Event& a, const Event& b) { return a.x < b.x; });
        int sum = 0;
        for (std::size_t i = 0; i < m_events.size();) {
            const int x = m_events[i].x;
            for (; i < m_events.size() && m_events[i].x == x; ++i)
                sum += m_events[i].change;
            const int end = i < m_events.size() ? std::min(m_events[i].x, width) : width;
            const int coverage = (sum * 255 + kLines * kSteps / 2) / (kLines * kSteps);
            if (coverage > 0 && x < end)
                runs.push_back({x, end, static_cast<std::uint8_t>(coverage)});
        }
        m_events.clear();
    }

private:
    struct Event {
        int x;
        int change;
    };
    static int toSteps(double x, int width)
    {
        return static_cast<int>(std::lround(std::clamp(x, 0.0, static_cast<double>(width)) * kSteps));
    }
    /// From here on, `sign` more of each pixel is covered.
    void addEdge(int position, int sign)
    {
        const int column = position / kSteps;
        const int inside = position % kSteps;
        m_events.push_back({column, sign * (kSteps - inside)});
        m_events.push_back({column + 1, sign * inside});
    }

    std::vector<Event> m_events;
};

/// Turns one row of tiles into mask tiles. rows[y] belongs to line y of them.
bool writeTiles(MaskGrid& mask, int tileY, int firstColumn, int lastColumn,
                const std::array<std::vector<Run>, kTileSize>& rows)
{
    bool any = false;
    std::array<std::size_t, kTileSize> cursor{};
    for (int tx = firstColumn; tx <= lastColumn; ++tx) {
        const Rect area = tileArea(mask.size(), {tx, tileY});
        bool empty = true;
        bool full = true;
        for (int y = 0; y < area.height; ++y) {
            const auto line = static_cast<std::size_t>(y);
            const std::vector<Run>& runs = rows[line];
            std::size_t& at = cursor[line];
            while (at < runs.size() && runs[at].x1 <= area.left())
                ++at;
            const bool touched = at < runs.size() && runs[at].x0 < area.right();
            empty = empty && !touched;
            full = full && touched && runs[at].coverage == 255 && runs[at].x0 <= area.left()
                && runs[at].x1 >= area.right();
        }
        if (empty)
            continue;
        if (full) {
            mask.setTile({tx, tileY}, fullTile());
            any = true;
            continue;
        }
        auto tile = std::make_shared<MaskTile>();
        for (int y = 0; y < area.height; ++y) {
            const auto line = static_cast<std::size_t>(y);
            for (std::size_t i = cursor[line]; i < rows[line].size() && rows[line][i].x0 < area.right(); ++i) {
                const Run& run = rows[line][i];
                std::fill(tile->row(y) + (std::max(run.x0, area.left()) - area.left()),
                          tile->row(y) + (std::min(run.x1, area.right()) - area.left()), run.coverage);
            }
        }
        if (MaskTilePtr done = sealed(std::move(tile), area)) {
            mask.setTile({tx, tileY}, std::move(done));
            any = true;
        }
    }
    return any;
}

MaskPtr rasterized(Size canvas, const Rect& bounds, const Shape& shape, bool antialias)
{
    const Rect area = bounds.intersected(Rect::fromSize(canvas));
    if (area.isEmpty())
        return nullptr;
    auto mask = std::make_shared<MaskGrid>(canvas);
    const int firstRow = area.top() / kTileSize;
    const int lastRow = (area.bottom() - 1) / kTileSize;
    std::atomic<bool> any = false;
    parallelFor(static_cast<std::size_t>(lastRow - firstRow + 1), [&](std::size_t task) {
        const int ty = firstRow + static_cast<int>(task);
        const int top = std::max(area.top(), ty * kTileSize);
        const int bottom = std::min(area.bottom(), (ty + 1) * kTileSize);
        const ScanLine scan = shape(top, bottom);
        std::array<std::vector<Run>, kTileSize> rows;
        std::vector<Span> spans;
        SoftRow soft;
        for (int y = top; y < bottom; ++y) {
            std::vector<Run>& runs = rows[static_cast<std::size_t>(y % kTileSize)];
            if (!antialias) {
                spans.clear();
                scan(y + 0.5, spans);
                hardRuns(spans, canvas.width, runs);
                continue;
            }
            for (int line = 0; line < SoftRow::kLines; ++line) {
                spans.clear();
                scan(y + (line + 0.5) / SoftRow::kLines, spans);
                soft.add(spans, canvas.width);
            }
            soft.finish(canvas.width, runs);
        }
        if (writeTiles(*mask, ty, area.left() / kTileSize, (area.right() - 1) / kTileSize, rows))
            any = true;
    });
    return any ? mask : nullptr;
}

struct Edge {
    PointF top;
    PointF bottom;
    int winding = 1;
};

} // namespace

ParamSpec maskModeParameter()
{
    return ParamSpec::choice("mode", "Mode", "replace",
                             {{"replace", "New selection"},
                              {"add", "Add to selection"},
                              {"subtract", "Subtract from selection"},
                              {"intersect", "Intersect with selection"}});
}

MaskMode maskModeFromId(const std::string& id)
{
    if (id == "add")
        return MaskMode::Add;
    if (id == "subtract")
        return MaskMode::Subtract;
    return id == "intersect" ? MaskMode::Intersect : MaskMode::Replace;
}

MaskPtr everything(Size canvas) { return rectangle(canvas, Rect::fromSize(canvas)); }

MaskPtr rectangle(Size canvas, const Rect& rect)
{
    const Rect inside = rect.intersected(Rect::fromSize(canvas));
    return buildMask(canvas, inside, [&](TileCoord coord) -> MaskTilePtr {
        const Rect area = tileArea(canvas, coord);
        const Rect part = area.intersected(inside);
        if (part == area)
            return fullTile();
        auto tile = std::make_shared<MaskTile>();
        for (int y = part.top() - area.top(); y < part.bottom() - area.top(); ++y)
            std::fill_n(tile->row(y) + (part.left() - area.left()), part.width, std::uint8_t{255});
        return tile;
    });
}

MaskPtr ellipse(Size canvas, const Rect& box, bool antialias)
{
    if (box.isEmpty())
        return nullptr;
    const double height = box.height;
    const double middle = box.x + box.width / 2.0;
    const ScanLine scan = [box, height, middle](double y, std::vector<Span>& spans) {
        const double distance = 2.0 * (y - box.y) - height; // twice, from the centre
        const double inside = (height - distance) * (height + distance);
        if (inside <= 0.0)
            return;
        const double half = box.width * std::sqrt(inside) / height / 2.0;
        // A centre exactly on the outline counts on both sides.
        spans.push_back({middle - half, std::nextafter(middle + half, std::numeric_limits<double>::infinity())});
    };
    return rasterized(canvas, box, [&scan](double, double) { return scan; }, antialias);
}

MaskPtr polygon(Size canvas, const std::vector<PointF>& points, bool antialias)
{
    constexpr double kFar = 1e6;
    std::vector<PointF> corners;
    for (const PointF& p : points) {
        if (std::isfinite(p.x) && std::isfinite(p.y))
            corners.push_back({std::clamp(p.x, -kFar, kFar), std::clamp(p.y, -kFar, kFar)});
    }
    if (corners.size() < 3)
        return nullptr;

    std::vector<Edge> edges;
    PointF low = corners.front();
    PointF high = corners.front();
    for (std::size_t i = 0; i < corners.size(); ++i) {
        const PointF from = corners[i];
        const PointF to = corners[(i + 1) % corners.size()];
        low = {std::min(low.x, from.x), std::min(low.y, from.y)};
        high = {std::max(high.x, from.x), std::max(high.y, from.y)};
        // Always from top to bottom, so both sides of a shared edge round alike.
        if (from.y < to.y)
            edges.push_back({from, to, 1});
        else if (to.y < from.y)
            edges.push_back({to, from, -1});
    }
    const Rect bounds = Rect::fromEdges(static_cast<int>(std::floor(low.x)), static_cast<int>(std::floor(low.y)),
                                        static_cast<int>(std::ceil(high.x)), static_cast<int>(std::ceil(high.y)));
    const Shape shape = [&edges](double top, double bottom) -> ScanLine {
        std::vector<Edge> relevant;
        for (const Edge& edge : edges) {
            if (edge.top.y < bottom && edge.bottom.y > top)
                relevant.push_back(edge);
        }
        struct Crossing {
            double x;
            int winding;
        };
        return [active = std::move(relevant), crossings = std::vector<Crossing>()](double y,
                                                                                   std::vector<Span>& spans) mutable {
            crossings.clear();
            for (const Edge& edge : active) {
                if (y >= edge.top.y && y < edge.bottom.y) {
                    const double along = (y - edge.top.y) / (edge.bottom.y - edge.top.y);
                    crossings.push_back({edge.top.x + along * (edge.bottom.x - edge.top.x), edge.winding});
                }
            }
            std::sort(crossings.begin(), crossings.end(), [](const Crossing& a, const Crossing& b) { return a.x < b.x; });
            int winding = 0;
            double start = 0.0;
            for (const Crossing& crossing : crossings) {
                const int before = winding;
                winding += crossing.winding;
                if (before == 0)
                    start = crossing.x;
                else if (winding == 0)
                    spans.push_back({start, crossing.x});
            }
        };
    };
    return rasterized(canvas, bounds, shape, antialias);
}

// -------------------------------------------------------------- combinations

MaskPtr combine(const MaskPtr& base, const MaskPtr& shape, MaskMode mode)
{
    if (mode == MaskMode::Replace)
        return shape;
    if (!base || !shape) {
        if (mode == MaskMode::Intersect)
            return nullptr;
        return base ? base : mode == MaskMode::Add ? shape : nullptr;
    }
    const Size canvas = base->size();
    return buildMask(canvas, base->bounds(), [&](TileCoord coord) -> MaskTilePtr {
        const MaskTilePtr a = base->tile(coord);
        const MaskTilePtr b = shape->tile(coord);
        switch (mode) {
        case MaskMode::Add:
            if (!a || b == fullTile())
                return b;
            if (!b || a == fullTile())
                return a;
            break;
        case MaskMode::Subtract:
            if (!a || b == fullTile())
                return nullptr;
            if (!b)
                return a;
            break;
        default:
            if (!a || !b)
                return nullptr;
            if (a == fullTile())
                return b;
            if (b == fullTile())
                return a;
            break;
        }
        auto tile = std::make_shared<MaskTile>();
        for (std::size_t i = 0; i < tile->pixels.size(); ++i) {
            const std::uint8_t x = a->pixels[i];
            const std::uint8_t y = b->pixels[i];
            tile->pixels[i] = mode == MaskMode::Add ? std::max(x, y)
                : mode == MaskMode::Subtract       ? std::min(x, static_cast<std::uint8_t>(255 - y))
                                                   : std::min(x, y);
        }
        if (tile->pixels == a->pixels)
            return a;
        return sealed(std::move(tile), tileArea(canvas, coord));
    });
}

MaskPtr inverted(Size canvas, const MaskPtr& mask)
{
    if (!mask)
        return everything(canvas);
    return buildMask(canvas, Rect::fromSize(canvas), [&](TileCoord coord) -> MaskTilePtr {
        const MaskTile* source = mask->tileData(coord);
        if (!source)
            return fullTile();
        if (source == fullTile().get())
            return nullptr;
        auto tile = std::make_shared<MaskTile>();
        std::transform(source->pixels.begin(), source->pixels.end(), tile->pixels.begin(),
                       [](std::uint8_t c) { return static_cast<std::uint8_t>(255 - c); });
        return sealed(std::move(tile), tileArea(canvas, coord));
    });
}

MaskPtr moved(const MaskPtr& mask, Point offset) { return mask ? moved(mask, mask->size(), offset) : nullptr; }

MaskPtr moved(const MaskPtr& mask, Size canvas, Point offset)
{
    if (!mask || (offset == Point{} && canvas == mask->size()))
        return mask;
    // Far enough to be outside, but without overflow.
    constexpr int kFar = 1 << 28;
    offset = {std::clamp(offset.x, -kFar, kFar), std::clamp(offset.y, -kFar, kFar)};
    return buildMask(canvas, mask->bounds().translated(offset.x, offset.y), [&](TileCoord coord) -> MaskTilePtr {
        const Rect area = tileArea(canvas, coord);
        const Rect source = area.translated(-offset.x, -offset.y);
        switch (coverageOf(*mask, source, Outside::Unselected)) {
        case Coverage::None: return nullptr;
        case Coverage::Full: return fullTile();
        case Coverage::Mixed: break;
        }
        auto tile = std::make_shared<MaskTile>();
        mask->readRect(source, tile->pixels.data(), kTileSize);
        return sealed(std::move(tile), area);
    });
}

bool sameMask(const MaskPtr& a, const MaskPtr& b)
{
    if (a == b)
        return true;
    if (!a || !b || a->size() != b->size())
        return false;
    const MaskTile blank{};
    for (int ty = 0; ty < a->rows(); ++ty) {
        for (int tx = 0; tx < a->columns(); ++tx) {
            const MaskTile* first = a->tileData({tx, ty});
            const MaskTile* second = b->tileData({tx, ty});
            if (first == second)
                continue;
            const Rect area = tileArea(a->size(), {tx, ty});
            for (int y = 0; y < area.height; ++y) {
                if (!std::equal((first ? first : &blank)->row(y), (first ? first : &blank)->row(y) + area.width,
                                (second ? second : &blank)->row(y)))
                    return false;
            }
        }
    }
    return true;
}

} // namespace loom::selection
