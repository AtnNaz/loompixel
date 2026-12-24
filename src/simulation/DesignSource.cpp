#include "simulation/DesignSource.h"

#include "core/Parallel.h"
#include "core/Units.h"
#include "rendering/Compositor.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <utility>

namespace loom::simulation {
namespace {

constexpr int kFirstReduction = 8;
constexpr int kBandRows = 64; ///< design rows flattened at once

/// Pixels per inch may be any positive number. Beyond these limits a pixel is no
/// tuft or yarn, and picture coordinates would overflow.
double pitchFrom(double pixelsPerInch) { return std::clamp(pixelsToLength(1.0, pixelsPerInch, LengthUnit::Millimeter), 0.01, 100.0); }

/// The pixels a grid cell covers in one direction.
struct Span {
    int first = 0;
    int last = -1;
    float weight = 1.0F; ///< of the pixels between the first and the last
    float firstWeight = 1.0F;
    float lastWeight = 1.0F;
    float coverage = 0.0F; ///< part of the cell inside the extent

    [[nodiscard]] float at(int pixel) const
    {
        return pixel == first ? firstWeight : pixel == last ? lastWeight : weight;
    }
};

/// The weights add up to 1 unless the cell lies outside.
Span spanOf(int cell, double step, int begin, int end)
{
    const double from = std::max(cell * step, static_cast<double>(begin));
    const double to = std::min((cell + 1.0) * step, static_cast<double>(end));
    Span span;
    if (to <= from)
        return span;
    const double length = to - from;
    span.first = std::clamp(static_cast<int>(std::floor(from)), begin, end - 1);
    span.last = std::clamp(static_cast<int>(std::ceil(to)) - 1, span.first, end - 1);
    span.weight = static_cast<float>(1.0 / length);
    if (span.first == span.last) {
        span.firstWeight = 1.0F;
    } else {
        span.firstWeight = static_cast<float>((span.first + 1.0 - from) / length);
        span.lastWeight = static_cast<float>((to - span.last) / length);
    }
    span.coverage = static_cast<float>(std::min(1.0, length / step));
    return span;
}

} // namespace

DesignSource::DesignSource(DocumentState design, bool withRepeats)
    : m_design(std::move(design))
    , m_layout(withRepeats ? RapportLayout(m_design.rapport, m_design.size) : RapportLayout::single(m_design.size))
    , m_pitchX(pitchFrom(m_design.properties.pixelsPerInchX))
    , m_pitchY(pitchFrom(m_design.properties.pixelsPerInchY))
{
}

void DesignSource::read(const Rect& world, Rgba8* dst) const
{
    std::fill_n(dst, world.size().area(), kTransparent);
    const Rect wanted = world.intersected(extent());
    if (wanted.isEmpty())
        return;
    const Size size = m_design.size;
    std::vector<Rgba8> part;
    for (const RapportInstance& instance : m_layout.instancesIn(wanted)) {
        const Rect target = Rect{instance.origin.x, instance.origin.y, size.width, size.height}.intersected(wanted);
        if (target.isEmpty())
            continue;
        Rect source = target.translated(-instance.origin.x, -instance.origin.y);
        if (instance.mirrorX)
            source.x = size.width - source.right();
        if (instance.mirrorY)
            source.y = size.height - source.bottom();
        part.resize(static_cast<std::size_t>(source.size().area()));
        compositeStraight(m_design, source, part.data(), source.width);
        for (int y = 0; y < target.height; ++y) {
            const Rgba8* from = part.data() + static_cast<std::ptrdiff_t>(instance.mirrorY ? target.height - 1 - y : y) * source.width;
            Rgba8* to = dst + static_cast<std::ptrdiff_t>(target.y - world.y + y) * world.width + (target.x - world.x);
            if (instance.mirrorX)
                std::reverse_copy(from, from + target.width, to);
            else
                std::copy_n(from, target.width, to);
        }
    }
}

bool DesignSource::isCoarse(PointF step) { return std::min(step.x, step.y) >= kFirstReduction; }

void DesignSource::averages(const Rect& cells, PointF step, LinearColor ground, Average* dst) const
{
    std::fill_n(dst, cells.size().area(), Average{});
    if (cells.isEmpty() || extent().isEmpty())
        return;
    if (isCoarse(step) && prepareAverages(step))
        averagesOfReduced(cells, step, ground, dst);
    else
        averagesOfPixels(cells, step, ground, dst);
}

void DesignSource::averagesOfPixels(const Rect& cells, PointF step, LinearColor ground, Average* dst) const
{
    const Rect all = extent();
    std::vector<Span> columns;
    columns.reserve(static_cast<std::size_t>(cells.width));
    int left = all.right();
    int right = all.left();
    for (int i = 0; i < cells.width; ++i) {
        columns.push_back(spanOf(cells.x + i, step.x, all.left(), all.right()));
        if (columns.back().coverage > 0.0F) {
            left = std::min(left, columns.back().first);
            right = std::max(right, columns.back().last + 1);
        }
    }
    if (left >= right)
        return;
    const int rowsAtOnce = std::max(1, static_cast<int>(kBandRows / step.y));
    std::vector<Rgba8> pixels;
    for (int top = 0; top < cells.height; top += rowsAtOnce) {
        const int bottom = std::min(cells.height, top + rowsAtOnce);
        std::vector<Span> rows;
        Rect area{left, 0, right - left, 0};
        for (int j = top; j < bottom; ++j) {
            rows.push_back(spanOf(cells.y + j, step.y, all.top(), all.bottom()));
            if (rows.back().coverage > 0.0F)
                area = area.united({left, rows.back().first, right - left, rows.back().last + 1 - rows.back().first});
        }
        if (area.isEmpty())
            continue;
        pixels.resize(static_cast<std::size_t>(area.size().area()));
        read(area, pixels.data());
        for (int j = top; j < bottom; ++j) {
            const Span& row = rows[static_cast<std::size_t>(j - top)];
            if (row.coverage <= 0.0F)
                continue;
            Average* out = dst + static_cast<std::ptrdiff_t>(j) * cells.width;
            for (int i = 0; i < cells.width; ++i) {
                const Span& column = columns[static_cast<std::size_t>(i)];
                if (column.coverage <= 0.0F)
                    continue;
                LinearColor sum;
                for (int y = row.first; y <= row.last; ++y) {
                    const Rgba8* line = pixels.data() + static_cast<std::ptrdiff_t>(y - area.y) * area.width;
                    LinearColor lineSum;
                    for (int x = column.first; x <= column.last; ++x) {
                        const LinearColor c = over(line[x - area.x], ground);
                        const float weight = column.at(x);
                        lineSum.r += c.r * weight;
                        lineSum.g += c.g * weight;
                        lineSum.b += c.b * weight;
                    }
                    const float weight = row.at(y);
                    sum.r += lineSum.r * weight;
                    sum.g += lineSum.g * weight;
                    sum.b += lineSum.b * weight;
                }
                const float coverage = row.coverage * column.coverage;
                out[i] = {{sum.r * coverage, sum.g * coverage, sum.b * coverage}, coverage};
            }
        }
    }
}

bool DesignSource::prepareAverages(PointF step, const CancelCheck& cancelled) const
{
    if (!isCoarse(step))
        return true;
    const std::lock_guard lock(m_mutex);
    if (!m_levels.empty())
        return true;
    std::vector<Level> levels;
    const Size design = m_design.size;
    const auto addLevel = [&levels, design](int cell) -> Level& {
        Level level;
        level.cell = cell;
        level.size = {(design.width + cell - 1) / cell, (design.height + cell - 1) / cell};
        level.data.resize(static_cast<std::size_t>(level.size.area()) * 4);
        return levels.emplace_back(std::move(level));
    };
    const auto store = [](std::uint16_t* to, const std::array<double, 4>& sum, double weight) {
        for (std::size_t c = 0; c < 4; ++c)
            to[c] = static_cast<std::uint16_t>(std::min(65535.0, sum[c] / weight + 0.5));
    };

    std::atomic<bool> stopped{false};
    Level& first = addLevel(kFirstReduction);
    parallelFor(static_cast<std::size_t>(first.size.height), [&](std::size_t index) {
        if (stopped || (cancelled && cancelled())) {
            stopped = true;
            return;
        }
        const int row = static_cast<int>(index);
        const Rect strip = Rect{0, row * kFirstReduction, design.width, kFirstReduction}.intersected(Rect::fromSize(design));
        std::vector<Rgba8> pixels(static_cast<std::size_t>(strip.size().area()));
        compositeStraight(m_design, strip, pixels.data(), strip.width);
        std::uint16_t* out = first.data.data() + static_cast<std::ptrdiff_t>(row) * first.size.width * 4;
        for (int x0 = 0; x0 < design.width; x0 += kFirstReduction, out += 4) {
            const int x1 = std::min(design.width, x0 + kFirstReduction);
            std::array<double, 4> sum{};
            for (int y = 0; y < strip.height; ++y) {
                const Rgba8* line = pixels.data() + static_cast<std::ptrdiff_t>(y) * strip.width;
                for (int x = x0; x < x1; ++x) {
                    if (line[x].a == 0)
                        continue;
                    const LinearColor c = toLinear(line[x]);
                    const double alpha = line[x].a * (65535.0 / 255.0);
                    sum[0] += c.r * alpha;
                    sum[1] += c.g * alpha;
                    sum[2] += c.b * alpha;
                    sum[3] += alpha;
                }
            }
            store(out, sum, static_cast<double>(strip.height) * (x1 - x0));
        }
    });
    if (stopped)
        return false;
    while (levels.back().size.width > 1 || levels.back().size.height > 1) {
        const int cell = levels.back().cell * 2;
        Level& next = addLevel(cell);
        const Level& fine = levels[levels.size() - 2];
        for (int y = 0; y < next.size.height; ++y) {
            for (int x = 0; x < next.size.width; ++x) {
                std::array<double, 4> sum{};
                double total = 0.0;
                for (int fy = 2 * y; fy < std::min(2 * y + 2, fine.size.height); ++fy) {
                    for (int fx = 2 * x; fx < std::min(2 * x + 2, fine.size.width); ++fx) {
                        // Cells at the right and lower edge are smaller.
                        const double weight = static_cast<double>(std::min(fine.cell, design.width - fx * fine.cell))
                            * std::min(fine.cell, design.height - fy * fine.cell);
                        const std::uint16_t* from = fine.data.data() + (static_cast<std::ptrdiff_t>(fy) * fine.size.width + fx) * 4;
                        for (std::size_t c = 0; c < 4; ++c)
                            sum[c] += from[c] * weight;
                        total += weight;
                    }
                }
                store(next.data.data() + (static_cast<std::ptrdiff_t>(y) * next.size.width + x) * 4, sum, total);
            }
        }
    }
    m_levels = std::move(levels);
    return true;
}

void DesignSource::averagesOfReduced(const Rect& cells, PointF step, LinearColor ground, Average* dst) const
{
    // Constant once it exists, and prepareAverages() has just made sure of that.
    const Level* level = &m_levels.front();
    for (const Level& candidate : m_levels) {
        if (candidate.cell * 2 <= std::min(step.x, step.y))
            level = &candidate;
    }
    struct Sum {
        std::array<double, 4> color{};
        double area = 0.0;
    };
    std::vector<Sum> sums(static_cast<std::size_t>(cells.size().area()));
    const Size design = m_design.size;
    const Rect all = extent();
    const Rect world = Rect::fromEdges(static_cast<int>(std::floor(cells.left() * step.x)),
                                       static_cast<int>(std::floor(cells.top() * step.y)),
                                       static_cast<int>(std::ceil(cells.right() * step.x)),
                                       static_cast<int>(std::ceil(cells.bottom() * step.y)))
                           .intersected(all);
    if (world.isEmpty())
        return;
    for (const RapportInstance& instance : m_layout.instancesIn(world)) {
        const Rect shown = Rect{instance.origin.x, instance.origin.y, design.width, design.height}.intersected(all);
        const int firstColumn = std::max(cells.left(), static_cast<int>(std::floor(shown.left() / step.x)));
        const int lastColumn = std::min(cells.right() - 1, static_cast<int>(std::floor((shown.right() - 1) / step.x)) + 1);
        const int firstRow = std::max(cells.top(), static_cast<int>(std::floor(shown.top() / step.y)));
        const int lastRow = std::min(cells.bottom() - 1, static_cast<int>(std::floor((shown.bottom() - 1) / step.y)) + 1);
        for (int row = firstRow; row <= lastRow; ++row) {
            double top = std::max(row * step.y, static_cast<double>(shown.top())) - instance.origin.y;
            double bottom = std::min((row + 1.0) * step.y, static_cast<double>(shown.bottom())) - instance.origin.y;
            if (bottom <= top)
                continue;
            if (instance.mirrorY) {
                std::swap(top, bottom);
                top = design.height - top;
                bottom = design.height - bottom;
            }
            for (int column = firstColumn; column <= lastColumn; ++column) {
                double left = std::max(column * step.x, static_cast<double>(shown.left())) - instance.origin.x;
                double right = std::min((column + 1.0) * step.x, static_cast<double>(shown.right())) - instance.origin.x;
                if (right <= left)
                    continue;
                if (instance.mirrorX) {
                    std::swap(left, right);
                    left = design.width - left;
                    right = design.width - right;
                }
                Sum& sum = sums[static_cast<std::size_t>(row - cells.y) * static_cast<std::size_t>(cells.width)
                                + static_cast<std::size_t>(column - cells.x)];
                const int side = level->cell;
                for (int y = std::max(0, static_cast<int>(top) / side); y < level->size.height && y * side < bottom; ++y) {
                    const double high = std::min({(y + 1.0) * side, static_cast<double>(design.height), bottom})
                        - std::max(static_cast<double>(y) * side, top);
                    if (high <= 0.0)
                        continue;
                    for (int x = std::max(0, static_cast<int>(left) / side); x < level->size.width && x * side < right; ++x) {
                        const double wide = std::min({(x + 1.0) * side, static_cast<double>(design.width), right})
                            - std::max(static_cast<double>(x) * side, left);
                        if (wide <= 0.0)
                            continue;
                        const std::uint16_t* from = level->data.data() + (static_cast<std::ptrdiff_t>(y) * level->size.width + x) * 4;
                        const double area = high * wide;
                        for (std::size_t c = 0; c < 4; ++c)
                            sum.color[c] += from[c] * area;
                        sum.area += area;
                    }
                }
            }
        }
    }
    const double cellArea = step.x * step.y;
    for (std::size_t i = 0; i < sums.size(); ++i) {
        const Sum& sum = sums[i];
        if (sum.area <= 0.0)
            continue;
        const double coverage = std::min(1.0, sum.area / cellArea);
        const double scale = coverage / (sum.area * 65535.0);
        const double rest = std::max(0.0, coverage - sum.color[3] * scale);
        dst[i].color = {static_cast<float>(sum.color[0] * scale + ground.r * rest),
                        static_cast<float>(sum.color[1] * scale + ground.g * rest),
                        static_cast<float>(sum.color[2] * scale + ground.b * rest)};
        dst[i].coverage = static_cast<float>(coverage);
    }
}

} // namespace loom::simulation
