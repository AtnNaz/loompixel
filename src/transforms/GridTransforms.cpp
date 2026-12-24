#include "transforms/GridTransforms.h"

#include "core/Parallel.h"
#include "transforms/TileBuilder.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <vector>

namespace loom {
namespace {

using detail::Progress;
using detail::SolidTiles;
using detail::TileRange;
using detail::TileReader;

/// Calls fill(area, tile) for every tile that touches `area`. `area` is the part
/// of the tile inside the grid. The tile is stored if fill returns true.
template <typename Pixel, typename Fill>
void buildTiles(BasicTileGrid<Pixel>& grid, const Rect& area, const OperationContext& context, const Fill& fill)
{
    const TileRange range(area.intersected(grid.bounds()));
    Progress progress(context, range.count());
    SolidTiles<Pixel> solids;
    parallelFor(range.count(), [&](std::size_t index) {
        if (progress.isCancelled())
            return;
        const TileCoord coord = range.at(index);
        const Rect part = detail::tileRect(coord).intersected(grid.bounds());
        auto tile = std::make_shared<BasicTile<Pixel>>();
        if (fill(part, *tile))
            grid.setTile(coord, solids.share(std::move(tile), part.size()));
        progress.step();
    });
}

/// The single colour of all pixels in a rectangle inside the grid, if that can be
/// told from the tiles: grounds are large, and need no computation.
template <typename Pixel>
std::optional<Pixel> knownColor(const BasicTileGrid<Pixel>& grid, const Rect& area)
{
    const TileRange range(area);
    const BasicTile<Pixel>* const first = grid.tileData(range.first);
    for (std::size_t i = 1; i < range.count(); ++i) {
        if (grid.tileData(range.at(i)) != first)
            return std::nullopt;
    }
    return first ? detail::solidColor(*first) : Pixel{};
}

// ------------------------------------------------------------------ filters

/// For each new pixel, the old pixels that contribute to it along one axis.
struct Axis {
    struct Entry {
        int first = 0;
        int count = 0;
        std::size_t weights = 0; ///< index into weights
    };
    std::vector<Entry> entries;
    std::vector<float> weights;
    int longest = 0;

    /// All old pixels, from first to one past the last, that new ones need.
    [[nodiscard]] std::pair<int, int> sources(int begin, int end) const
    {
        std::pair<int, int> range{entries[static_cast<std::size_t>(begin)].first, 0};
        for (int x = begin; x < end; ++x) {
            const Entry& entry = entries[static_cast<std::size_t>(x)];
            range = {std::min(range.first, entry.first), std::max(range.second, entry.first + entry.count)};
        }
        return range;
    }
};

double kernel(Sampling sampling, double x)
{
    x = std::abs(x);
    if (sampling == Sampling::Bilinear || sampling == Sampling::Majority)
        return std::max(0.0, 1.0 - x);
    if (x < 1.0) // Catmull-Rom
        return (1.5 * x - 2.5) * x * x + 1.0;
    return x < 2.0 ? ((-0.5 * x + 2.5) * x - 4.0) * x + 2.0 : 0.0;
}

Axis makeAxis(int from, int to, Sampling sampling)
{
    Axis axis;
    axis.entries.reserve(static_cast<std::size_t>(to));
    const double ratio = static_cast<double>(from) / to;
    std::vector<double> weights;
    for (int x = 0; x < to; ++x) {
        Axis::Entry entry;
        entry.weights = axis.weights.size();
        weights.clear();
        if (sampling == Sampling::Nearest) {
            entry.first = static_cast<int>((2 * std::int64_t{x} + 1) * from / (2 * std::int64_t{to}));
            weights.push_back(1.0);
        } else if (sampling == Sampling::Area) {
            const double begin = static_cast<double>(std::int64_t{x} * from) / to;
            const double end = static_cast<double>((std::int64_t{x} + 1) * from) / to;
            entry.first = std::min(static_cast<int>(begin), from - 1);
            const int last = std::min(static_cast<int>(std::ceil(end)), from);
            for (int i = entry.first; i < std::max(last, entry.first + 1); ++i)
                weights.push_back(std::max(0.0, std::min(end, i + 1.0) - std::max(begin, static_cast<double>(i))));
        } else {
            const double scale = std::max(1.0, ratio);
            const double reach = scale * (sampling == Sampling::Bicubic ? 2.0 : 1.0);
            const double center = static_cast<double>((2 * std::int64_t{x} + 1) * from) / (2.0 * to) - 0.5;
            entry.first = std::max(0, static_cast<int>(std::floor(center - reach)));
            const int last = std::min(from - 1, static_cast<int>(std::ceil(center + reach)));
            for (int i = entry.first; i <= last; ++i)
                weights.push_back(kernel(sampling, (i - center) / scale));
        }
        while (weights.size() > 1 && weights.back() == 0.0)
            weights.pop_back();
        while (weights.size() > 1 && weights.front() == 0.0) {
            weights.erase(weights.begin());
            ++entry.first;
        }
        double sum = 0.0;
        for (const double w : weights)
            sum += w;
        for (const double w : weights)
            axis.weights.push_back(static_cast<float>(w / sum));
        entry.count = static_cast<int>(weights.size());
        axis.longest = std::max(axis.longest, entry.count);
        axis.entries.push_back(entry);
    }
    return axis;
}

/// Colour times alpha, and alpha, both from 0 to 255 (times 255).
struct Sum {
    float r = 0.0F;
    float g = 0.0F;
    float b = 0.0F;
    float a = 0.0F;

    void add(Rgba8 p, float weight)
    {
        const float alpha = weight * p.a;
        r += alpha * p.r;
        g += alpha * p.g;
        b += alpha * p.b;
        a += alpha;
    }
    void add(std::uint8_t p, float weight) { a += weight * p; }
    void add(const Sum& s, float weight)
    {
        r += weight * s.r;
        g += weight * s.g;
        b += weight * s.b;
        a += weight * s.a;
    }
    void store(std::uint8_t& out) const { out = toByte(a); }
    void store(Rgba8& out) const
    {
        const std::uint8_t alpha = toByte(a);
        out = alpha == 0 ? kTransparent : Rgba8{toByte(r / a), toByte(g / a), toByte(b / a), alpha};
    }
    static std::uint8_t toByte(float v) { return static_cast<std::uint8_t>(std::clamp(v, 0.0F, 255.0F) + 0.5F); }
};

template <typename Pixel>
void filterTile(const BasicTileGrid<Pixel>& source, const Axis& columns, const Axis& rows, const Rect& part,
                BasicTile<Pixel>& tile)
{
    const Axis::Entry* const across = columns.entries.data() + part.x;
    const std::pair<int, int> span = columns.sources(part.left(), part.right());
    const int left = span.first;
    const int right = span.second;

    // Source rows, already filtered horizontally. Neighbouring new rows need
    // mostly the same ones; a slot is free again once the window has moved on.
    struct FilteredRow {
        int y = -1;
        std::vector<Sum> values;
    };
    std::vector<FilteredRow> cache(static_cast<std::size_t>(rows.longest));
    std::vector<Pixel> pixels(static_cast<std::size_t>(right - left));
    const auto filteredRow = [&](int y) -> const std::vector<Sum>& {
        FilteredRow& slot = cache[static_cast<std::size_t>(y) % cache.size()];
        if (slot.y != y) {
            slot.y = y;
            slot.values.assign(static_cast<std::size_t>(part.width), Sum{});
            source.readRect({left, y, right - left, 1}, pixels.data(), right - left);
            for (int x = 0; x < part.width; ++x) {
                const Pixel* in = pixels.data() + (across[x].first - left);
                const float* weights = columns.weights.data() + across[x].weights;
                Sum& sum = slot.values[static_cast<std::size_t>(x)];
                for (int i = 0; i < across[x].count; ++i)
                    sum.add(in[i], weights[i]);
            }
        }
        return slot.values;
    };

    std::vector<Sum> line(static_cast<std::size_t>(part.width));
    for (int y = 0; y < part.height; ++y) {
        const Axis::Entry& down = rows.entries[static_cast<std::size_t>(part.y + y)];
        std::fill(line.begin(), line.end(), Sum{});
        for (int i = 0; i < down.count; ++i) {
            const std::vector<Sum>& values = filteredRow(down.first + i);
            const float weight = rows.weights[down.weights + static_cast<std::size_t>(i)];
            for (std::size_t x = 0; x < line.size(); ++x)
                line[x].add(values[x], weight);
        }
        Pixel* out = tile.row(y);
        for (std::size_t x = 0; x < line.size(); ++x)
            line[x].store(out[x]);
    }
}

std::uint32_t keyOf(Rgba8 c) { return std::uint32_t{c.r} << 24 | std::uint32_t{c.g} << 16 | std::uint32_t{c.b} << 8 | c.a; }
std::uint32_t keyOf(std::uint8_t value) { return value; }

/// Gives every pixel the colour that has the largest share of its surroundings. Of
/// equal ones the nearest pixel's wins, so that patterns of single pixels survive.
template <typename Pixel>
void chooseTile(const BasicTileGrid<Pixel>& source, const Axis& columns, const Axis& rows, const Rect& part, BasicTile<Pixel>& tile,
                const OperationContext& context)
{
    const auto [left, right] = columns.sources(part.left(), part.right());
    const int width = right - left;
    struct Share {
        Pixel pixel{};
        float weight = 0.0F;
        float nearest = 0.0F; ///< the largest weight of one of its pixels
    };
    std::vector<Pixel> pixels;
    std::vector<Share> shares;
    std::unordered_map<std::uint32_t, std::size_t> places; // for many colours, when reducing a lot
    constexpr std::size_t kFew = 16;
    for (int y = 0; y < part.height && !context.isCancelled(); ++y) {
        const Axis::Entry& row = rows.entries[static_cast<std::size_t>(part.y + y)];
        // Only the rows this one needs: a strong reduction covers huge areas.
        pixels.resize(static_cast<std::size_t>(width) * static_cast<std::size_t>(row.count));
        source.readRect(Rect{left, row.first, width, row.count}, pixels.data(), width);
        Pixel* out = tile.row(y);
        for (int x = 0; x < part.width; ++x) {
            const Axis::Entry& column = columns.entries[static_cast<std::size_t>(part.x + x)];
            shares.clear();
            places.clear();
            for (int j = 0; j < row.count; ++j) {
                const float high = rows.weights[row.weights + static_cast<std::size_t>(j)];
                const Pixel* line = pixels.data() + static_cast<std::ptrdiff_t>(j) * width + (column.first - left);
                for (int i = 0; i < column.count; ++i) {
                    const float weight = high * columns.weights[column.weights + static_cast<std::size_t>(i)];
                    std::size_t place = 0;
                    if (places.empty()) {
                        while (place < shares.size() && !(shares[place].pixel == line[i]))
                            ++place;
                    } else {
                        const auto found = places.find(keyOf(line[i]));
                        place = found == places.end() ? shares.size() : found->second;
                    }
                    if (place == shares.size()) {
                        shares.push_back(Share{line[i], 0.0F, 0.0F});
                        if (!places.empty()) {
                            places.emplace(keyOf(line[i]), place);
                        } else if (shares.size() > kFew) {
                            for (std::size_t k = 0; k < shares.size(); ++k)
                                places.emplace(keyOf(shares[k].pixel), k);
                        }
                    }
                    shares[place].weight += weight;
                    shares[place].nearest = std::max(shares[place].nearest, weight);
                }
            }
            constexpr float kEqual = 1.0e-5F;
            const Share* best = &shares.front();
            for (const Share& share : shares) {
                if (share.weight > best->weight + kEqual || (share.weight > best->weight - kEqual && share.nearest > best->nearest))
                    best = &share;
            }
            out[x] = best->pixel;
        }
    }
}

} // namespace

// ---------------------------------------------------------------- operations

template <typename Pixel>
BasicTileGrid<Pixel> oriented(const BasicTileGrid<Pixel>& source, Orientation orientation,
                              const OperationContext& context)
{
    const int w = source.size().width;
    const int h = source.size().height;
    BasicTileGrid<Pixel> result(swapsSides(orientation) ? Size{h, w} : Size{w, h});
    const auto origin = [=](int x, int y) -> Point {
        switch (orientation) {
        case Orientation::FlipHorizontal: return {w - 1 - x, y};
        case Orientation::FlipVertical: return {x, h - 1 - y};
        case Orientation::Rotate90: return {y, h - 1 - x};
        case Orientation::Rotate180: return {w - 1 - x, h - 1 - y};
        case Orientation::Rotate270: return {w - 1 - y, x};
        }
        return {x, y};
    };
    buildTiles(result, result.bounds(), context, [&](const Rect& part, BasicTile<Pixel>& tile) {
        const Point a = origin(part.left(), part.top());
        const Point b = origin(part.right() - 1, part.bottom() - 1);
        const Rect from = Rect::fromEdges(std::min(a.x, b.x), std::min(a.y, b.y), std::max(a.x, b.x) + 1,
                                          std::max(a.y, b.y) + 1);
        if (const std::optional<Pixel> color = knownColor(source, from)) {
            tile.pixels.fill(*color);
            return true;
        }
        std::vector<Pixel> pixels(static_cast<std::size_t>(from.size().area()));
        source.readRect(from, pixels.data(), from.width);
        for (int y = 0; y < part.height; ++y) {
            Pixel* out = tile.row(y);
            for (int x = 0; x < part.width; ++x) {
                const Point p = origin(part.x + x, part.y + y);
                out[x] = pixels[static_cast<std::size_t>(p.y - from.y) * static_cast<std::size_t>(from.width)
                                + static_cast<std::size_t>(p.x - from.x)];
            }
        }
        return true;
    });
    return result;
}

template <typename Pixel>
BasicTileGrid<Pixel> rescaled(const BasicTileGrid<Pixel>& source, Size size, Sampling sampling,
                              const OperationContext& context)
{
    BasicTileGrid<Pixel> result(size);
    if (source.size().isEmpty() || size.isEmpty())
        return result;
    const Axis columns = makeAxis(source.size().width, size.width, sampling);
    const Axis rows = makeAxis(source.size().height, size.height, sampling);
    buildTiles(result, result.bounds(), context, [&](const Rect& part, BasicTile<Pixel>& tile) {
        const auto [left, right] = columns.sources(part.left(), part.right());
        const auto [top, bottom] = rows.sources(part.top(), part.bottom());
        if (const std::optional<Pixel> color = knownColor(source, Rect::fromEdges(left, top, right, bottom))) {
            tile.pixels.fill(*color);
            return true;
        }
        if (sampling == Sampling::Majority) {
            chooseTile(source, columns, rows, part, tile, context);
            return true;
        }
        if (sampling != Sampling::Nearest) {
            filterTile(source, columns, rows, part, tile);
            return true;
        }
        TileReader<Pixel> reader(source);
        for (int y = 0; y < part.height; ++y) {
            const int from = rows.entries[static_cast<std::size_t>(part.y + y)].first;
            Pixel* out = tile.row(y);
            for (int x = 0; x < part.width; ++x)
                out[x] = reader.at(columns.entries[static_cast<std::size_t>(part.x + x)].first, from);
        }
        return true;
    });
    return result;
}

template <typename Pixel>
BasicTileGrid<Pixel> remapped(const BasicTileGrid<Pixel>& source, const std::vector<int>& columns, const std::vector<int>& rows,
                              const OperationContext& context)
{
    BasicTileGrid<Pixel> result(Size{static_cast<int>(columns.size()), static_cast<int>(rows.size())});
    buildTiles(result, result.bounds(), context, [&](const Rect& part, BasicTile<Pixel>& tile) {
        TileReader<Pixel> reader(source);
        for (int y = 0; y < part.height; ++y) {
            const int from = rows[static_cast<std::size_t>(part.y + y)];
            Pixel* out = tile.row(y);
            for (int x = 0; x < part.width; ++x)
                out[x] = reader.at(columns[static_cast<std::size_t>(part.x + x)], from);
        }
        return true;
    });
    return result;
}

template <typename Pixel>
BasicTileGrid<Pixel> wrapped(const BasicTileGrid<Pixel>& source, const Rect& area, const RapportLayout& repeat,
                             Point offset, const MaskGrid* mask, const OperationContext& context)
{
    BasicTileGrid<Pixel> result = source;
    buildTiles(result, area, context, [&](const Rect& whole, BasicTile<Pixel>& tile) {
        source.readRect(whole, tile.pixels.data(), kTileSize);
        const Rect part = whole.intersected(area);
        std::vector<Pixel> line(static_cast<std::size_t>(part.width));
        std::vector<std::uint8_t> coverage(line.size());
        for (int y = part.top(); y < part.bottom(); ++y) {
            for (int x = part.left(); x < part.right();) {
                const Point from = repeat.locate({x - area.x - offset.x, y - area.y - offset.y}).pixel;
                const int run = std::min(part.right() - x, area.width - from.x);
                source.readRect({area.x + from.x, area.y + from.y, run, 1}, line.data() + (x - part.x), run);
                x += run;
            }
            Pixel* out = tile.row(y - whole.y) + (part.x - whole.x);
            if constexpr (std::is_same_v<Pixel, Rgba8>) {
                if (mask) {
                    mask->readRect({part.x, y, part.width, 1}, coverage.data(), part.width);
                    for (std::size_t i = 0; i < line.size(); ++i)
                        line[i] = mixColors(out[i], line[i], coverage[i]);
                }
            }
            std::copy(line.begin(), line.end(), out);
        }
        return true;
    });
    return result;
}

template TileGrid oriented(const TileGrid&, Orientation, const OperationContext&);
template MaskGrid oriented(const MaskGrid&, Orientation, const OperationContext&);
template TileGrid rescaled(const TileGrid&, Size, Sampling, const OperationContext&);
template MaskGrid rescaled(const MaskGrid&, Size, Sampling, const OperationContext&);
template TileGrid remapped(const TileGrid&, const std::vector<int>&, const std::vector<int>&, const OperationContext&);
template MaskGrid remapped(const MaskGrid&, const std::vector<int>&, const std::vector<int>&, const OperationContext&);
template TileGrid wrapped(const TileGrid&, const Rect&, const RapportLayout&, Point, const MaskGrid*,
                          const OperationContext&);
template MaskGrid wrapped(const MaskGrid&, const Rect&, const RapportLayout&, Point, const MaskGrid*,
                          const OperationContext&);

} // namespace loom
