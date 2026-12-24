#include "transforms/Placement.h"

#include "core/Parallel.h"
#include "transforms/TileBuilder.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <mutex>
#include <utility>
#include <vector>

namespace loom {
namespace {

using detail::Progress;
using detail::SolidTiles;
using detail::TileRange;
using detail::TileReader;

/// Rounding errors must not decide which pixel a position on a border belongs
/// to: halving an image puts every sample there.
constexpr double kTie = 1e-6;

/// The position in the source that a new pixel shows, and how it changes from
/// one new pixel to the next.
struct Located {
    double u = 0.0;
    double v = 0.0;
    float ux = 0.0F; ///< change of u with x
    float uy = 0.0F;
    float vx = 0.0F;
    float vy = 0.0F;
    bool valid = false;
};

int toPixel(double v) { return static_cast<int>(std::clamp(v, -1e9, 1e9)); }

/// Pixels whose middle may lie in the box around some points, plus one.
struct Extent {
    double left = std::numeric_limits<double>::max();
    double top = std::numeric_limits<double>::max();
    double right = std::numeric_limits<double>::lowest();
    double bottom = std::numeric_limits<double>::lowest();

    void add(PointF p)
    {
        left = std::min(left, p.x);
        top = std::min(top, p.y);
        right = std::max(right, p.x);
        bottom = std::max(bottom, p.y);
    }
    [[nodiscard]] Rect pixels() const
    {
        if (!(left <= right) || !(top <= bottom))
            return {};
        return Rect::fromEdges(toPixel(std::floor(left)) - 1, toPixel(std::floor(top)) - 1,
                               toPixel(std::ceil(right)) + 1, toPixel(std::ceil(bottom)) + 1);
    }
};

/// Finds source positions for the samples of a tile. A sample stands for `step`
/// x `step` pixels.
class Locator {
public:
    Locator() = default;
    virtual ~Locator() = default;
    Locator(const Locator&) = delete;
    Locator& operator=(const Locator&) = delete;
    [[nodiscard]] virtual Rect bounds() const = 0;
    /// `out` has (kTileSize / step) squared entries. Returns false if none is valid.
    virtual bool locate(TileCoord tile, int step, std::vector<Located>& out) const = 0;
};

class MatrixLocator final : public Locator {
public:
    MatrixLocator(const Matrix3& matrix, const Rect& box) : m_inverse(matrix.inverted())
    {
        Extent extent;
        for (const PointF corner : cornersOf(box))
            extent.add(matrix.map(corner));
        m_bounds = extent.pixels();
    }
    [[nodiscard]] Rect bounds() const override { return m_bounds; }

    bool locate(TileCoord tile, int step, std::vector<Located>& out) const override
    {
        const int count = kTileSize / step;
        const Matrix3& m = m_inverse;
        const bool affine = m.isAffine();
        for (int j = 0; j < count; ++j) {
            Located* const row = out.data() + static_cast<std::ptrdiff_t>(j) * count;
            const double y = tile.y * kTileSize + (j + 0.5) * step;
            for (int i = 0; i < count; ++i) {
                const double x = tile.x * kTileSize + (i + 0.5) * step;
                const double w = affine ? 1.0 : m.divisor({x, y});
                Located& at = row[i];
                at.valid = w > 1e-12;
                if (!at.valid)
                    continue;
                at.u = (m.a * x + m.b * y + m.c) / w;
                at.v = (m.d * x + m.e * y + m.f) / w;
                at.ux = static_cast<float>((m.a - at.u * m.g) / w * step);
                at.uy = static_cast<float>((m.b - at.u * m.h) / w * step);
                at.vx = static_cast<float>((m.d - at.v * m.g) / w * step);
                at.vy = static_cast<float>((m.e - at.v * m.h) / w * step);
            }
        }
        return true;
    }

private:
    Matrix3 m_inverse;
    Rect m_bounds;
};

/// Draws the bent surface as a mesh of triangles that is fine enough not to
/// differ visibly from it. Where the surface folds over itself, the part further
/// to the lower right of the source is on top.
class MeshLocator final : public Locator {
public:
    MeshLocator(const Placement& placement, const Rect& box, const Rect& canvas, int step)
    {
        const auto surface = [&](double u, double v) { return map(placement, u, v); };
        const int cells = cellsFor(surface, box, step);

        // One more cell on every side, so that soft edges have room to fade.
        m_columns = cells + 2;
        m_vertices.reserve(static_cast<std::size_t>(m_columns + 1) * static_cast<std::size_t>(m_columns + 1));
        for (int j = -1; j <= cells + 1; ++j) {
            for (int i = -1; i <= cells + 1; ++i) {
                const double u = static_cast<double>(i) / cells;
                const double v = static_cast<double>(j) / cells;
                m_vertices.push_back({surface(u, v), {box.x + u * box.width, box.y + v * box.height}});
            }
        }

        Extent extent;
        for (const Vertex& vertex : m_vertices) {
            if (std::isfinite(vertex.position.x))
                extent.add(vertex.position);
        }
        m_bounds = extent.pixels().intersected(canvas);
        m_range = TileRange(m_bounds);
        m_bins.resize(m_range.count());
        // The outer cells first: they must not cover the surface itself.
        for (const bool outer : {true, false}) {
            for (int j = 0; j < m_columns; ++j) {
                for (int i = 0; i < m_columns; ++i) {
                    if ((i == 0 || j == 0 || i == m_columns - 1 || j == m_columns - 1) == outer)
                        addCell(j * (m_columns + 1) + i);
                }
            }
        }
    }
    [[nodiscard]] Rect bounds() const override { return m_bounds; }

    bool locate(TileCoord tile, int step, std::vector<Located>& out) const override
    {
        const int column = tile.x - m_range.first.x;
        const int row = tile.y - m_range.first.y;
        if (column < 0 || row < 0 || column >= m_range.columns || row >= m_range.rows)
            return false;
        const std::vector<int>& bin
            = m_bins[static_cast<std::size_t>(row) * static_cast<std::size_t>(m_range.columns) + static_cast<std::size_t>(column)];
        if (bin.empty())
            return false;
        for (Located& at : out)
            at.valid = false;
        for (const int first : bin) {
            const std::array<int, 4> cell = corners(first);
            drawTriangle({&vertex(cell[0]), &vertex(cell[1]), &vertex(cell[2])}, tile, step, out);
            drawTriangle({&vertex(cell[0]), &vertex(cell[2]), &vertex(cell[3])}, tile, step, out);
        }
        return true;
    }

private:
    struct Vertex {
        PointF position;
        PointF source;
    };

    static PointF map(const Placement& placement, double u, double v)
    {
        const PointF bent = placement.warp->at(u, v);
        if (placement.matrix.divisor(bent) <= 1e-9) { // beyond the horizon
            constexpr double kNone = std::numeric_limits<double>::quiet_NaN();
            return {kNone, kNone};
        }
        return placement.matrix.map(bent);
    }

    /// Enough cells to stay within a tenth of a sample of the true surface.
    template <typename Surface>
    static int cellsFor(const Surface& surface, const Rect& box, int step)
    {
        constexpr int kProbes = 16;
        const auto at = [&](int i, int j) { return surface(static_cast<double>(i) / kProbes, static_cast<double>(j) / kProbes); };
        double bend = 0.0; // largest second differences between the probes
        for (int j = 0; j <= kProbes; ++j) {
            for (int i = 0; i <= kProbes; ++i) {
                const auto difference = [&](PointF p, PointF q, PointF r, PointF s) {
                    const double length = std::hypot(p.x - q.x - r.x + s.x, p.y - q.y - r.y + s.y);
                    return std::isfinite(length) ? length : 0.0;
                };
                double here = 0.0;
                if (i > 0 && i < kProbes)
                    here += difference(at(i - 1, j), at(i, j), at(i, j), at(i + 1, j));
                if (j > 0 && j < kProbes)
                    here += difference(at(i, j - 1), at(i, j), at(i, j), at(i, j + 1));
                if (i < kProbes && j < kProbes)
                    here += 2.0 * difference(at(i, j), at(i + 1, j), at(i, j + 1), at(i + 1, j + 1));
                bend = std::max(bend, here);
            }
        }
        const int needed = static_cast<int>(std::ceil(kProbes * std::sqrt(bend / (8.0 * 0.1 * step))));
        const int sensible = std::max(4, std::max(box.width, box.height) / 2);
        return std::clamp(needed, 4, std::min(sensible, 1024));
    }

    [[nodiscard]] const Vertex& vertex(int index) const { return m_vertices[static_cast<std::size_t>(index)]; }
    [[nodiscard]] std::array<int, 4> corners(int first) const
    {
        const int below = first + m_columns + 1;
        return {first, first + 1, below + 1, below};
    }

    void addCell(int first)
    {
        Extent extent;
        for (const int corner : corners(first)) {
            const PointF p = vertex(corner).position;
            if (!std::isfinite(p.x))
                return;
            extent.add(p);
        }
        const TileRange tiles(extent.pixels().intersected(m_bounds));
        for (std::size_t i = 0; i < tiles.count(); ++i) {
            const TileCoord tile = tiles.at(i);
            m_bins[static_cast<std::size_t>(tile.y - m_range.first.y) * static_cast<std::size_t>(m_range.columns)
                   + static_cast<std::size_t>(tile.x - m_range.first.x)]
                .push_back(first);
        }
    }

    /// Twice the area to the left of the line from a to b. Neighbouring triangles
    /// get exactly opposite values, so no pixel falls between them.
    static double side(PointF a, PointF b, PointF p)
    {
        const bool swap = b.x < a.x || (b.x == a.x && b.y < a.y);
        if (swap)
            std::swap(a, b);
        const double value = (b.x - a.x) * (p.y - a.y) - (b.y - a.y) * (p.x - a.x);
        return swap ? -value : value;
    }

    static void drawTriangle(std::array<const Vertex*, 3> corner, TileCoord tile, int step, std::vector<Located>& out)
    {
        std::array<PointF, 3> p;
        Extent extent;
        for (std::size_t k = 0; k < 3; ++k) {
            p[k] = {(corner[k]->position.x - tile.x * kTileSize) / step, (corner[k]->position.y - tile.y * kTileSize) / step};
            extent.add(p[k]);
        }
        double area = side(p[0], p[1], p[2]);
        if (std::abs(area) < 1e-12)
            return;
        if (area < 0.0) {
            std::swap(p[1], p[2]);
            std::swap(corner[1], corner[2]);
            area = -area;
        }
        // An edge of its own pixels: a middle exactly on it belongs to one side.
        std::array<bool, 3> owned{};
        for (std::size_t k = 0; k < 3; ++k) {
            const PointF a = p[k];
            const PointF b = p[(k + 1) % 3];
            owned[k] = b.y < a.y || (b.y == a.y && b.x > a.x);
        }
        const auto gradient = [&](double PointF::*axis) {
            const double d1 = corner[1]->source.*axis - corner[0]->source.*axis;
            const double d2 = corner[2]->source.*axis - corner[0]->source.*axis;
            return PointF{(d1 * (p[2].y - p[0].y) - d2 * (p[1].y - p[0].y)) / area,
                          (d2 * (p[1].x - p[0].x) - d1 * (p[2].x - p[0].x)) / area};
        };
        const PointF du = gradient(&PointF::x);
        const PointF dv = gradient(&PointF::y);

        const int count = kTileSize / step;
        const Rect part = extent.pixels().intersected({0, 0, count, count});
        for (int y = part.top(); y < part.bottom(); ++y) {
            for (int x = part.left(); x < part.right(); ++x) {
                const PointF middle{x + 0.5, y + 0.5};
                bool inside = true;
                for (std::size_t k = 0; k < 3 && inside; ++k) {
                    const double s = side(p[k], p[(k + 1) % 3], middle);
                    inside = s > 0.0 || (s == 0.0 && owned[k]);
                }
                if (!inside)
                    continue;
                const double dx = middle.x - p[0].x;
                const double dy = middle.y - p[0].y;
                out[static_cast<std::size_t>(y) * static_cast<std::size_t>(count) + static_cast<std::size_t>(x)]
                    = {corner[0]->source.x + du.x * dx + du.y * dy, corner[0]->source.y + dv.x * dx + dv.y * dy,
                       static_cast<float>(du.x), static_cast<float>(du.y), static_cast<float>(dv.x),
                       static_cast<float>(dv.y), true};
            }
        }
    }

    int m_columns = 0;
    std::vector<Vertex> m_vertices;
    Rect m_bounds;
    TileRange m_range{Rect{}};
    std::vector<std::vector<int>> m_bins; ///< first vertex of each cell, per tile
};

// ----------------------------------------------------------------- sampling

struct Sampled {
    Rgba8 color;               ///< with the selection's coverage in its alpha
    std::uint8_t coverage = 0; ///< of the selection
};

/// The part of a pixel that a soft selection takes.
Rgba8 withCoverage(Rgba8 color, std::uint8_t coverage)
{
    color.a = mul255(color.a, coverage);
    return color.a == 0 ? kTransparent : color;
}

class Sampler {
public:
    explicit Sampler(const LiftedPixels& lifted) : m_box(lifted.box), m_pixels(lifted.pixels)
    {
        if (lifted.mask)
            m_mask.emplace(*lifted.mask);
    }

    Sampled nearest(const Located& at)
    {
        const double u = std::floor(at.u + kTie);
        const double v = std::floor(at.v + kTie);
        if (u < m_box.left() || v < m_box.top() || u >= m_box.right() || v >= m_box.bottom())
            return {};
        return read(static_cast<int>(u), static_cast<int>(v));
    }

    Sampled smooth(const Located& at, bool cubic)
    {
        // Source pixels per new pixel, along both axes of the source. Where the
        // image shrinks it takes several samples, or it would flicker.
        const double widthU = std::max(std::hypot(double{at.ux}, double{at.uy}), 1e-9);
        const double widthV = std::max(std::hypot(double{at.vx}, double{at.vy}), 1e-9);
        const int n = static_cast<int>(std::clamp(std::ceil(std::max(widthU, widthV) - 0.01), 1.0, 8.0));
        if (outside(at.u, m_box.left(), m_box.right(), widthU)
            || outside(at.v, m_box.top(), m_box.bottom(), widthV))
            return {};
        m_sum = {};
        for (int j = 0; j < n; ++j) {
            for (int i = 0; i < n; ++i) {
                const double dx = (i + 0.5) / n - 0.5;
                const double dy = (j + 0.5) / n - 0.5;
                const double u = at.u + at.ux * dx + at.uy * dy;
                const double v = at.v + at.vx * dx + at.vy * dy;
                // How much of the sample lies inside the box: this makes edges of
                // enlarged pixels sharp, and slanted ones smooth.
                const double edge = inside(u, m_box.left(), m_box.right(), widthU / n)
                    * inside(v, m_box.top(), m_box.bottom(), widthV / n);
                if (edge > 0.0)
                    filter(u - 0.5, v - 0.5, cubic, edge / (n * n));
            }
        }
        const auto toByte = [](double value) { return static_cast<std::uint8_t>(std::clamp(value, 0.0, 255.0) + 0.5); };
        Sampled result;
        result.coverage = toByte(m_sum.coverage);
        if (const std::uint8_t alpha = toByte(m_sum.a); alpha != 0)
            result.color = {toByte(m_sum.r / m_sum.a), toByte(m_sum.g / m_sum.a), toByte(m_sum.b / m_sum.a), alpha};
        return result;
    }

private:
    static bool outside(double at, int begin, int end, double width) { return at < begin - width || at > end + width; }
    static double inside(double at, int begin, int end, double width)
    {
        return std::clamp(std::min(at - begin, end - at) / width + 0.5, 0.0, 1.0);
    }

    Sampled read(int x, int y)
    {
        Sampled result{m_pixels.at(x, y), 255};
        if (m_mask) {
            result.coverage = m_mask->at(x, y);
            result.color = withCoverage(result.color, result.coverage);
        }
        return result;
    }

    void filter(double x, double y, bool cubic, double weight)
    {
        const double left = std::floor(x);
        const double top = std::floor(y);
        const std::array<double, 4> across = weights(x - left, cubic);
        const std::array<double, 4> down = weights(y - top, cubic);
        for (int j = 0; j < 4; ++j) {
            const double rowWeight = weight * down[static_cast<std::size_t>(j)];
            if (rowWeight == 0.0)
                continue;
            const int sy = std::clamp(static_cast<int>(top) - 1 + j, m_box.top(), m_box.bottom() - 1);
            for (int i = 0; i < 4; ++i) {
                const double w = rowWeight * across[static_cast<std::size_t>(i)];
                if (w == 0.0)
                    continue;
                const int sx = std::clamp(static_cast<int>(left) - 1 + i, m_box.left(), m_box.right() - 1);
                const Sampled s = read(sx, sy);
                const double alpha = w * s.color.a;
                m_sum.r += alpha * s.color.r;
                m_sum.g += alpha * s.color.g;
                m_sum.b += alpha * s.color.b;
                m_sum.a += alpha;
                m_sum.coverage += w * s.coverage;
            }
        }
    }

    /// For the pixels at -1, 0, 1 and 2 when sampling at t.
    static std::array<double, 4> weights(double t, bool cubic)
    {
        if (!cubic)
            return {0.0, 1.0 - t, t, 0.0};
        return {((-0.5 * t + 1.0) * t - 0.5) * t, (1.5 * t - 2.5) * t * t + 1.0, ((-1.5 * t + 2.0) * t + 0.5) * t,
                (0.5 * t - 0.5) * t * t};
    }

    struct Sum {
        double r = 0.0;
        double g = 0.0;
        double b = 0.0;
        double a = 0.0;
        double coverage = 0.0;
    };

    Rect m_box;
    TileReader<Rgba8> m_pixels;
    std::optional<TileReader<std::uint8_t>> m_mask;
    Sum m_sum;
};

Rgba8 over(Rgba8 top, Rgba8 below)
{
    if (top.a == 255 || below.a == 0)
        return top;
    if (top.a == 0)
        return below;
    const unsigned topWeight = unsigned{top.a} * 255u;
    const unsigned belowWeight = unsigned{below.a} * (255u - top.a);
    const unsigned total = topWeight + belowWeight; // alpha times 255
    const auto mix = [&](unsigned a, unsigned b) {
        return static_cast<std::uint8_t>((a * topWeight + b * belowWeight + total / 2) / total);
    };
    return {mix(top.r, below.r), mix(top.g, below.g), mix(top.b, below.b), static_cast<std::uint8_t>((total + 127) / 255)};
}

/// What one tile shows of the lifted pixels.
struct TileSamples {
    std::vector<Located> located;
    std::vector<Rgba8> colors;
    std::vector<std::uint8_t> coverage;

    void reset(std::size_t count)
    {
        colors.assign(count, kTransparent);
        coverage.assign(count, 0);
    }
};

void applyCoverage(TileSamples& samples)
{
    for (std::size_t i = 0; i < samples.colors.size(); ++i)
        samples.colors[i] = withCoverage(samples.colors[i], samples.coverage[i]);
}

/// The offset, if that is all the placement does. Moving can then copy rows.
std::optional<Point> wholePixelShift(const Placement& placement)
{
    const Matrix3& m = placement.matrix;
    if (placement.warp || m != Matrix3::translation(m.c, m.f) || m.c != std::floor(m.c) || m.f != std::floor(m.f)
        || std::abs(m.c) > 1e6 || std::abs(m.f) > 1e6)
        return std::nullopt;
    return Point{static_cast<int>(m.c), static_cast<int>(m.f)};
}

// ------------------------------------------------------------------ lifting

Rect drawnPart(const Tile& tile)
{
    const auto drawn = [](Rgba8 p) { return p.a != 0; };
    if (drawn(tile.pixels.front()) && drawn(tile.pixels.back()))
        return {0, 0, kTileSize, kTileSize}; // all that matters for the bounding box
    Rect part;
    for (int y = 0; y < kTileSize; ++y) {
        const Rgba8* row = tile.row(y);
        const Rgba8* first = std::find_if(row, row + kTileSize, drawn);
        if (first == row + kTileSize)
            continue;
        const Rgba8* last = row + kTileSize - 1;
        while (!drawn(*last))
            --last;
        part = part.united({static_cast<int>(first - row), y, static_cast<int>(last - first) + 1, 1});
    }
    return part;
}

/// Around all pixels that are not transparent.
Rect drawnBounds(const TileGrid& grid)
{
    const TileRange range(grid.bounds());
    std::mutex mutex;
    Rect bounds;
    parallelFor(range.count(), [&](std::size_t i) {
        const TileCoord coord = range.at(i);
        const Tile* tile = grid.tileData(coord);
        if (!tile)
            return;
        Rect part;
        const Rect used = detail::tileRect(coord).intersected(grid.bounds());
        if (used.size() == Size{kTileSize, kTileSize}) {
            part = drawnPart(*tile);
        } else { // pixels beyond the canvas are unspecified
            Tile clean;
            grid.readRect(used, clean.pixels.data(), kTileSize);
            part = drawnPart(clean);
        }
        const std::lock_guard lock(mutex);
        bounds = bounds.united(part.isEmpty() ? Rect{} : part.translated(coord.x * kTileSize, coord.y * kTileSize));
    });
    return bounds;
}

/// Takes the masked pixels out of the grid. Returns false if all of them are
/// transparent.
bool erase(TileGrid& grid, const MaskGrid& mask, const Rect& box)
{
    const TileGrid source = grid;
    const TileRange range(box);
    std::atomic<bool> found{false};
    SolidTiles<Rgba8> solids;
    parallelFor(range.count(), [&](std::size_t i) {
        const TileCoord coord = range.at(i);
        const MaskGrid::Tile* covered = mask.tileData(coord);
        const Tile* before = source.tileData(coord);
        if (!covered || !before)
            return;
        const Rect used = detail::tileRect(coord).intersected(source.bounds());
        auto after = std::make_shared<Tile>(*before);
        bool any = false;
        for (int y = 0; y < used.height; ++y) {
            Rgba8* row = after->row(y);
            const std::uint8_t* coverage = covered->row(y);
            for (int x = 0; x < used.width; ++x) {
                if (coverage[x] == 0 || row[x].a == 0)
                    continue;
                any = true;
                row[x] = withCoverage(row[x], static_cast<std::uint8_t>(255 - coverage[x]));
            }
        }
        if (any) {
            found = true;
            grid.setTile(coord, solids.share(std::move(after), used.size()));
        }
    });
    return found;
}

} // namespace

// ------------------------------------------------------------ BezierSurface

BezierSurface BezierSurface::flat(const Rect& box)
{
    BezierSurface surface;
    for (int j = 0; j < 4; ++j) {
        for (int i = 0; i < 4; ++i)
            surface.points[static_cast<std::size_t>(j * 4 + i)] = {box.x + box.width * i / 3.0, box.y + box.height * j / 3.0};
    }
    return surface;
}

PointF BezierSurface::at(double u, double v) const
{
    const auto bernstein = [](double t) {
        const double s = 1.0 - t;
        return std::array<double, 4>{s * s * s, 3.0 * s * s * t, 3.0 * s * t * t, t * t * t};
    };
    const std::array<double, 4> across = bernstein(u);
    const std::array<double, 4> down = bernstein(v);
    PointF p;
    for (std::size_t j = 0; j < 4; ++j) {
        for (std::size_t i = 0; i < 4; ++i) {
            const double weight = across[i] * down[j];
            p.x += weight * points[j * 4 + i].x;
            p.y += weight * points[j * 4 + i].y;
        }
    }
    return p;
}

// ---------------------------------------------------------- lift and place

std::optional<LiftedPixels> liftPixels(const DocumentState& state, bool copy)
{
    const Layer* layer = state.findLayer(state.activeLayer);
    if (!layer)
        return std::nullopt;
    LiftedPixels lifted;
    lifted.layer = layer->id;
    lifted.pixels = layer->pixels;
    lifted.mask = state.selection;
    lifted.box = lifted.mask ? selectionBounds(state) : drawnBounds(layer->pixels);
    if (lifted.box.isEmpty())
        return std::nullopt;

    lifted.rest = state;
    lifted.rest.selection.reset();
    TileGrid remaining = lifted.mask ? layer->pixels : TileGrid(state.size);
    if (lifted.mask && !erase(remaining, *lifted.mask, lifted.box))
        return std::nullopt;
    if (!copy)
        lifted.rest.findLayer(layer->id)->pixels = std::move(remaining);
    return lifted;
}

Rect placedBounds(const LiftedPixels& lifted, const Placement& placement)
{
    const Rect canvas = Rect::fromSize(lifted.rest.size);
    if (!placement.warp)
        return MatrixLocator(placement.matrix, lifted.box).bounds().intersected(canvas);
    // A Bézier surface stays within the hull of its control points.
    Extent extent;
    for (const PointF& p : placement.warp->points) {
        if (placement.matrix.divisor(p) <= 1e-9)
            return canvas;
        extent.add(placement.matrix.map(p));
    }
    return extent.pixels().intersected(canvas);
}

DocumentState place(const LiftedPixels& lifted, const Placement& placement, const PlaceOptions& options,
                    const OperationContext& context)
{
    DocumentState next = lifted.rest;
    const Rect canvas = Rect::fromSize(next.size);
    std::unique_ptr<const Locator> locator;
    if (placement.warp)
        locator = std::make_unique<MeshLocator>(placement, lifted.box, canvas, options.step);
    else
        locator = std::make_unique<MatrixLocator>(placement.matrix, lifted.box);

    TileGrid& pixels = next.findLayer(lifted.layer)->pixels;
    MaskGrid selection(lifted.mask ? next.size : Size{});
    const TileRange range(locator->bounds().intersected(canvas).intersected(options.area.value_or(canvas)));
    const int step = options.step;
    const int count = kTileSize / step;
    Progress progress(context, range.count());
    SolidTiles<Rgba8> solidPixels;
    SolidTiles<std::uint8_t> solidMasks;
    std::atomic<bool> selected{false};

    const std::optional<Point> shift
        = options.sampling == Sampling::Nearest && step == 1 ? wholePixelShift(placement) : std::nullopt;

    parallelFor(range.count(), [&](std::size_t index) {
        if (progress.isCancelled())
            return;
        thread_local TileSamples samples; // too large to allocate anew for every tile
        samples.reset(static_cast<std::size_t>(count) * static_cast<std::size_t>(count));
        const TileCoord coord = range.at(index);
        if (shift) {
            const Rect target = detail::tileRect(coord);
            const Rect from = target.translated(-shift->x, -shift->y).intersected(lifted.box);
            const std::ptrdiff_t start = static_cast<std::ptrdiff_t>(from.y + shift->y - target.y) * kTileSize
                + (from.x + shift->x - target.x);
            if (!from.isEmpty()) {
                lifted.pixels.readRect(from, samples.colors.data() + start, kTileSize);
                if (lifted.mask)
                    lifted.mask->readRect(from, samples.coverage.data() + start, kTileSize);
            }
            if (lifted.mask)
                applyCoverage(samples);
        } else {
            samples.located.resize(samples.colors.size());
            if (locator->locate(coord, step, samples.located)) {
                Sampler sampler(lifted);
                for (std::size_t i = 0; i < samples.located.size(); ++i) {
                    const Located& at = samples.located[i];
                    if (!at.valid)
                        continue;
                    const Sampled sample = options.sampling == Sampling::Nearest
                        ? sampler.nearest(at)
                        : sampler.smooth(at, options.sampling == Sampling::Bicubic);
                    samples.colors[i] = sample.color;
                    samples.coverage[i] = sample.coverage;
                }
            }
        }

        const Size used = detail::tileRect(coord).intersected(canvas).size();
        const auto block = [&](std::size_t i) {
            return Point{static_cast<int>(i % static_cast<std::size_t>(count)) * step,
                         static_cast<int>(i / static_cast<std::size_t>(count)) * step};
        };
        if (std::any_of(samples.colors.begin(), samples.colors.end(), [](Rgba8 c) { return c.a != 0; })) {
            const Tile* below = pixels.tileData(coord);
            auto tile = below ? std::make_shared<Tile>(*below) : std::make_shared<Tile>();
            for (std::size_t i = 0; i < samples.colors.size(); ++i) {
                if (samples.colors[i].a == 0)
                    continue;
                const Point at = block(i);
                for (int y = at.y; y < at.y + step; ++y) {
                    Rgba8* row = tile->row(y);
                    for (int x = at.x; x < at.x + step; ++x)
                        row[x] = over(samples.colors[i], row[x]);
                }
            }
            pixels.setTile(coord, solidPixels.share(std::move(tile), used));
        }
        if (lifted.mask && std::any_of(samples.coverage.begin(), samples.coverage.end(), [](std::uint8_t c) { return c != 0; })) {
            auto tile = std::make_shared<MaskGrid::Tile>();
            for (std::size_t i = 0; i < samples.coverage.size(); ++i) {
                const Point at = block(i);
                for (int y = at.y; y < at.y + step; ++y)
                    std::fill_n(tile->row(y) + at.x, step, samples.coverage[i]);
            }
            selected = true;
            selection.setTile(coord, solidMasks.share(std::move(tile), used));
        }
        progress.step();
    });

    // With everything moved off the canvas nothing is left to select, and an
    // empty mask would silently block all further drawing.
    if (lifted.mask && (selected || options.area))
        next.selection = std::make_shared<const MaskGrid>(std::move(selection));
    return next;
}

} // namespace loom
