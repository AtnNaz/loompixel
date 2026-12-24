// Removing the background, cutting out an object, cropping to the content.

#include "core/Parallel.h"
#include "image_processing/BlockFilter.h"
#include "image_processing/Groups.h"
#include "image_processing/OpenCv.h"

#include <opencv2/imgproc.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <functional>
#include <memory>
#include <mutex>
#include <numeric>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace loom::image {
namespace {

/// Largest difference of a channel, 0..255.
int difference(Rgba8 a, Rgba8 b)
{
    return std::max({std::abs(a.r - b.r), std::abs(a.g - b.g), std::abs(a.b - b.b), std::abs(a.a - b.a)});
}

/// Counts colours and finds the typical one, also when noise varies it.
class ColorCount {
public:
    void add(Rgba8 c) { ++m_counts[packed(c)]; }
    void add(const ColorCount& other)
    {
        for (const auto& [color, count] : other.m_counts)
            m_counts[color] += count;
    }
    /// The most frequent colour of the most frequent group of similar colours.
    /// Always one that occurs, so a flat background is matched exactly.
    [[nodiscard]] Rgba8 typical() const
    {
        constexpr std::uint32_t kGroup = 0xF0F0F0F0U;
        std::unordered_map<std::uint32_t, std::uint64_t> groups;
        for (const auto& [color, count] : m_counts)
            groups[color & kGroup] += count;
        const auto group = mostFrequent(groups, [](std::uint32_t) { return true; });
        return unpacked(mostFrequent(m_counts, [&](std::uint32_t c) { return (c & kGroup) == group; }));
    }

private:
    template <typename Filter>
    static std::uint32_t mostFrequent(const std::unordered_map<std::uint32_t, std::uint64_t>& counts,
                                      const Filter& filter)
    {
        std::uint32_t best = 0;
        std::uint64_t most = 0;
        for (const auto& [color, count] : counts) { // the order must not matter
            if (filter(color) && (count > most || (count == most && color < best))) {
                best = color;
                most = count;
            }
        }
        return best;
    }

    std::unordered_map<std::uint32_t, std::uint64_t> m_counts;
};

// --------------------------------------------------------- background by colour

/// Which pixels of one tile can be worked on, with a border of one pixel.
class TileDomain {
public:
    TileDomain(const DocumentState& state, TileCoord coord)
        : m_mask(static_cast<std::size_t>(kSide) * kSide, 0)
    {
        const Rect rect{coord.x * kTileSize - 1, coord.y * kTileSize - 1, kSide, kSide};
        if (state.selection) {
            state.selection->readRect(rect, m_mask.data(), kSide);
            return;
        }
        const Rect canvas = rect.intersected(Rect::fromSize(state.size)).translated(-rect.x, -rect.y);
        for (int y = canvas.top(); y < canvas.bottom(); ++y)
            std::fill_n(m_mask.begin() + static_cast<std::ptrdiff_t>(y) * kSide + canvas.x, canvas.width,
                        std::uint8_t{255});
    }
    [[nodiscard]] bool contains(int x, int y) const { return m_mask[index(x, y)] != 0; }
    /// Whether the pixel touches the outside of the area.
    [[nodiscard]] bool isEdge(int x, int y) const
    {
        return contains(x, y)
            && !(contains(x - 1, y) && contains(x + 1, y) && contains(x, y - 1) && contains(x, y + 1));
    }

private:
    static constexpr int kSide = kTileSize + 2;
    static std::size_t index(int x, int y) { return static_cast<std::size_t>((y + 1) * kSide + x + 1); }
    std::vector<std::uint8_t> m_mask;
};

struct BackgroundRule {
    Rgba8 color;
    int tolerance = 0;
    [[nodiscard]] bool matches(Rgba8 c) const { return c.a == 0 || difference(c, color) <= tolerance; }
};

/// Connected background areas (by edges, not corners) within one tile, numbered
/// from 1 in reading order; 0 is not background.
struct TileAreas {
    std::vector<std::uint16_t> label;
    std::vector<bool> touchesEdge; ///< per area; element 0 is unused

    [[nodiscard]] std::uint16_t at(int x, int y) const { return label[static_cast<std::size_t>(y * kTileSize + x)]; }

    TileAreas(const DocumentState& state, const TileGrid& grid, TileCoord coord, const BackgroundRule& rule)
        : label(static_cast<std::size_t>(kTileSize) * kTileSize, 0), touchesEdge(1, false)
    {
        const TileDomain domain(state, coord);
        const Tile* tile = grid.tileData(coord);
        const auto isBackground = [&](int x, int y) {
            return domain.contains(x, y) && (!tile || rule.matches(tile->row(y)[x]));
        };
        std::vector<int> open;
        for (int start = 0; start < kTileSize * kTileSize; ++start) {
            if (label[static_cast<std::size_t>(start)] != 0 || !isBackground(start % kTileSize, start / kTileSize))
                continue;
            const auto id = static_cast<std::uint16_t>(touchesEdge.size());
            bool edge = false;
            label[static_cast<std::size_t>(start)] = id;
            open.push_back(start);
            while (!open.empty()) {
                const int pixel = open.back();
                open.pop_back();
                const int x = pixel % kTileSize;
                const int y = pixel / kTileSize;
                edge = edge || domain.isEdge(x, y);
                const auto visit = [&](int u, int v) {
                    if (u < 0 || v < 0 || u >= kTileSize || v >= kTileSize || at(u, v) != 0 || !isBackground(u, v))
                        return;
                    label[static_cast<std::size_t>(v * kTileSize + u)] = id;
                    open.push_back(v * kTileSize + u);
                };
                visit(x - 1, y);
                visit(x + 1, y);
                visit(x, y - 1);
                visit(x, y + 1);
            }
            touchesEdge.push_back(edge);
        }
    }
};

/// Which background areas are connected with the edge of the selection or
/// canvas. Keeps only the areas along tile borders, so even the largest canvas
/// needs little memory: areas are labelled per tile and then joined.
class ConnectedBackground {
public:
    ConnectedBackground(const DocumentState& state, const TileGrid& grid, const Rect& target,
                        const BackgroundRule& rule, const OperationContext& context)
        : m_first(Rect::fromEdges(target.left() / kTileSize, target.top() / kTileSize,
                                  (target.right() - 1) / kTileSize + 1, (target.bottom() - 1) / kTileSize + 1))
    {
        struct Borders {
            std::array<std::uint16_t, kTileSize> left{}, right{}, top{}, bottom{};
            std::vector<bool> touchesEdge;
        };
        const auto count = static_cast<std::size_t>(m_first.size().area());
        std::vector<Borders> borders(count);
        Progress progress(context, count, 0.0, 0.5);
        parallelFor(count, [&](std::size_t i) {
            if (!progress.goOn())
                return;
            TileAreas areas(state, grid, coordOf(i), rule);
            for (int k = 0; k < kTileSize; ++k) {
                const auto at = static_cast<std::size_t>(k);
                borders[i].left[at] = areas.at(0, k);
                borders[i].right[at] = areas.at(kTileSize - 1, k);
                borders[i].top[at] = areas.at(k, 0);
                borders[i].bottom[at] = areas.at(k, kTileSize - 1);
            }
            borders[i].touchesEdge = std::move(areas.touchesEdge);
            progress.step();
        });
        if (context.isCancelled())
            return;

        m_offsets.resize(count);
        std::size_t total = 0;
        for (std::size_t i = 0; i < count; ++i) {
            m_offsets[i] = total;
            total += borders[i].touchesEdge.size();
        }
        m_parent.resize(total);
        std::iota(m_parent.begin(), m_parent.end(), std::size_t{0});
        const auto columns = static_cast<std::size_t>(m_first.width);
        for (std::size_t i = 0; i < count; ++i) {
            for (std::size_t k = 0; k < kTileSize; ++k) {
                if ((i + 1) % columns != 0 && borders[i].right[k] != 0 && borders[i + 1].left[k] != 0)
                    join(m_offsets[i] + borders[i].right[k], m_offsets[i + 1] + borders[i + 1].left[k]);
                if (i + columns < count && borders[i].bottom[k] != 0 && borders[i + columns].top[k] != 0)
                    join(m_offsets[i] + borders[i].bottom[k], m_offsets[i + columns] + borders[i + columns].top[k]);
            }
        }
        std::vector<bool> outside(total, false);
        for (std::size_t i = 0; i < count; ++i) {
            for (std::size_t area = 1; area < borders[i].touchesEdge.size(); ++area) {
                if (borders[i].touchesEdge[area])
                    outside[root(m_offsets[i] + area)] = true;
            }
        }
        m_outside.resize(total);
        for (std::size_t area = 0; area < total; ++area)
            m_outside[area] = outside[root(area)];
    }

    [[nodiscard]] bool isOutside(TileCoord coord, std::uint16_t label) const
    {
        const auto i = static_cast<std::size_t>(coord.y - m_first.y) * static_cast<std::size_t>(m_first.width)
            + static_cast<std::size_t>(coord.x - m_first.x);
        return label != 0 && m_outside[m_offsets[i] + label];
    }

private:
    [[nodiscard]] TileCoord coordOf(std::size_t i) const
    {
        const int index = static_cast<int>(i);
        return {m_first.x + index % m_first.width, m_first.y + index / m_first.width};
    }
    std::size_t root(std::size_t area)
    {
        while (m_parent[area] != area)
            area = m_parent[area] = m_parent[m_parent[area]];
        return area;
    }
    void join(std::size_t a, std::size_t b) { m_parent[root(a)] = root(b); }

    Rect m_first; ///< the tiles that are looked at
    std::vector<std::size_t> m_offsets;
    std::vector<std::size_t> m_parent;
    std::vector<bool> m_outside;
};

/// Colours along the edge of the selection, or of the canvas.
ColorCount edgeColors(const DocumentState& state, const TileGrid& grid, const Rect& target)
{
    const Rect tiles = Rect::fromEdges(target.left() / kTileSize, target.top() / kTileSize,
                                       (target.right() - 1) / kTileSize + 1, (target.bottom() - 1) / kTileSize + 1);
    ColorCount total;
    std::mutex mutex;
    parallelFor(static_cast<std::size_t>(tiles.size().area()), [&](std::size_t i) {
        const int index = static_cast<int>(i);
        const TileCoord coord{tiles.x + index % tiles.width, tiles.y + index / tiles.width};
        if (state.selection ? !state.selection->tileData(coord)
                            : coord.x > 0 && coord.y > 0 && coord.x < grid.columns() - 1 && coord.y < grid.rows() - 1)
            return;
        const TileDomain domain(state, coord);
        const Tile* tile = grid.tileData(coord);
        ColorCount part;
        for (int y = 0; y < kTileSize; ++y) {
            for (int x = 0; x < kTileSize; ++x) {
                if (domain.isEdge(x, y))
                    part.add(tile ? tile->row(y)[x] : kTransparent);
            }
        }
        const std::lock_guard lock(mutex);
        total.add(part);
    });
    return total;
}

Result<DocumentState> removeBackground(DocumentState state, const ParamSet& values, const OperationContext& context)
{
    const Rect target = selectionBounds(state);
    if (target.isEmpty())
        return state;
    const TileGrid grid = state.findLayer(state.activeLayer)->pixels;
    BackgroundRule rule{values.color("color"), values.integer("tolerance")};
    if (values.text("background") == "edge") {
        rule.color = edgeColors(state, grid, target).typical();
        if (rule.color.a == 0)
            return Error{ErrorCode::InvalidArgument, "The edge of the area is transparent already."};
    }
    const Rgba8 replacement = values.color("replacement");
    if (!values.boolean("contiguous")) {
        return filterLayer(
            std::move(state), 0,
            [&](PixelImage& image, const Block&) {
                for (Rgba8& c : image.pixels) {
                    if (rule.matches(c))
                        c = replacement;
                }
            },
            context);
    }
    const ConnectedBackground background(state, grid, target, rule, context);
    if (context.isCancelled())
        return cancelledError();
    TileGrid& pixels = state.findLayer(state.activeLayer)->pixels;
    Result<TileGrid> result = filterGrid(
        grid, grid, state.selection.get(), target, 0,
        [&](PixelImage& image, const Block& block) {
            const Rect& r = block.source;
            for (int ty = r.top() / kTileSize; ty <= (r.bottom() - 1) / kTileSize; ++ty) {
                for (int tx = r.left() / kTileSize; tx <= (r.right() - 1) / kTileSize; ++tx) {
                    const TileAreas areas(state, grid, {tx, ty}, rule);
                    const Rect part = r.intersected({tx * kTileSize, ty * kTileSize, kTileSize, kTileSize});
                    for (int y = part.top(); y < part.bottom(); ++y) {
                        for (int x = part.left(); x < part.right(); ++x) {
                            if (background.isOutside({tx, ty}, areas.at(x % kTileSize, y % kTileSize)))
                                image.row(y - r.y)[x - r.x] = replacement;
                        }
                    }
                }
            }
        },
        context, Coverage::Mix, 0.5, 1.0);
    if (!result)
        return result.error();
    pixels = std::move(result).value();
    return state;
}

// ------------------------------------------------------------------ cut out

std::optional<std::string> cutOutProblem(const DocumentState& state)
{
    if (!state.selection)
        return "Select a rectangle around the object first.";
    return newLayerProblem(state);
}

constexpr int kMinimumSamples = 5; // GrabCut models each side with five colour groups

bool isObject(uchar label) { return label == cv::GC_FGD || label == cv::GC_PR_FGD; }

/// Runs GrabCut on `mask`, which starts as certain background and probable
/// object. Returns false when cancelled.
///
/// Its time grows out of proportion with the number of open pixels, so a large
/// area is first separated at reduced size. In full size only a band along the
/// border found there is still open.
bool separateObject(const cv::Mat& colors, cv::Mat& mask, int rounds, const OperationContext& context)
{
    constexpr double kDirectPixels = 200'000.0;
    int step = static_cast<int>(std::ceil(std::sqrt(static_cast<double>(colors.total()) / kDirectPixels)));
    cv::Mat smallColors = colors;
    cv::Mat smallMask = mask;
    if (step > 1) {
        const cv::Size reduced((colors.cols + step - 1) / step, (colors.rows + step - 1) / step);
        cv::resize(colors, smallColors, reduced, 0, 0, cv::INTER_AREA);
        cv::resize(mask, smallMask, reduced, 0, 0, cv::INTER_NEAREST);
        // A narrow strip outside the selection, or a narrow selection, can
        // vanish between the samples.
        const int candidates = cv::countNonZero(smallMask != cv::GC_BGD);
        if (candidates < kMinimumSamples || static_cast<int>(smallMask.total()) - candidates < kMinimumSamples) {
            step = 1;
            smallColors = colors;
            smallMask = mask;
        }
    }

    // The colour groups start from random samples: always the same ones, or a
    // macro would give a different result every time.
    cv::theRNG().state = 0x4C6F6F6DU;
    cv::Mat backgroundModel;
    cv::Mat objectModel;
    for (int i = 0; i < rounds; ++i) {
        if (context.isCancelled())
            return false;
        cv::grabCut(smallColors, smallMask, cv::Rect(), backgroundModel, objectModel, 1,
                    i == 0 ? cv::GC_INIT_WITH_MASK : cv::GC_EVAL);
        context.report((step > 1 ? 0.7 : 0.95) * (i + 1) / rounds);
    }
    if (step == 1)
        return true; // smallMask is mask
    if (context.isCancelled())
        return false;

    cv::Mat object(mask.size(), CV_8U);
    cv::resize(smallMask, object, mask.size(), 0, 0, cv::INTER_NEAREST);
    std::transform(object.datastart, object.dataend, object.data,
                   [](uchar m) { return static_cast<uchar>(isObject(m) ? 1 : 0); });
    const int reach = 2 * step + 1;
    const cv::Mat band = cv::Mat::ones(2 * reach + 1, 2 * reach + 1, CV_8U);
    cv::Mat certain;
    cv::Mat possible;
    cv::erode(object, certain, band);
    cv::dilate(object, possible, band);
    for (std::size_t i = 0; i < mask.total(); ++i) {
        if (mask.data[i] == cv::GC_BGD)
            continue;
        mask.data[i] = static_cast<uchar>(certain.data[i]        ? cv::GC_FGD
                                              : !possible.data[i] ? cv::GC_BGD
                                              : object.data[i]    ? cv::GC_PR_FGD
                                                                  : cv::GC_PR_BGD);
    }
    if (std::none_of(mask.datastart, mask.dataend, isObject))
        return true;
    cv::grabCut(colors, mask, cv::Rect(), backgroundModel, objectModel, 1, cv::GC_EVAL);
    context.report(0.95);
    return true;
}

/// GrabCut: what lies outside the selection is background for certain, and the
/// object is separated from similar colours inside it.
Result<DocumentState> cutOut(DocumentState state, const ParamSet& values, const OperationContext& context)
{
    // OpenCV builds a graph with eight edges per pixel in double precision.
    constexpr std::int64_t kBytesPerPixel = 256;
    const bool newLayer = values.text("result") == "layer";
    if (!newLayer) {
        if (const std::optional<std::string> problem = activeLayerProblem(state))
            return Error{ErrorCode::InvalidArgument, *problem};
    }
    const Rect target = selectionBounds(state);
    if (target.isEmpty())
        return Error{ErrorCode::InvalidArgument, "Select a rectangle around the object first."};
    const int margin = std::clamp(std::max(target.width, target.height) / 10, 8, 100);
    const Rect area = Rect{target.x - margin, target.y - margin, target.width + 2 * margin, target.height + 2 * margin}
                          .intersected(Rect::fromSize(state.size));
    if (Status fits = checkNonLocalMemory(area.size(), kBytesPerPixel); !fits)
        return fits.error();

    const TileGrid grid = state.findLayer(state.activeLayer)->pixels;
    PixelImage image(area.size());
    grid.readRect(area, image.pixels.data(), area.width);
    std::vector<std::uint8_t> coverage(image.pixels.size());
    state.selection->readRect(area, coverage.data(), area.width);
    cv::Mat colors;
    cv::cvtColor(matOf(image), colors, cv::COLOR_RGBA2RGB);
    cv::Mat mask(area.height, area.width, CV_8U);
    std::int64_t inside = 0;
    for (std::size_t i = 0; i < coverage.size(); ++i) {
        const bool candidate = coverage[i] != 0 && image.pixels[i].a != 0;
        mask.data[i] = static_cast<uchar>(candidate ? cv::GC_PR_FGD : cv::GC_BGD);
        inside += candidate ? 1 : 0;
    }
    if (inside < kMinimumSamples || area.size().area() - inside < kMinimumSamples)
        return Error{ErrorCode::InvalidArgument,
                     "Select a rectangle around the object that leaves some of the background outside."};

    if (!separateObject(colors, mask, values.integer("rounds"), context))
        return cancelledError();
    if (std::none_of(mask.data, mask.data + coverage.size(), isObject))
        return Error{ErrorCode::InvalidArgument, "No object was found that differs from its surroundings."};

    Result<TileGrid> result = filterGrid(
        newLayer ? TileGrid(state.size) : grid, grid, state.selection.get(), target, 0,
        [&](PixelImage& pixels, const Block& block) {
            for (int y = 0; y < pixels.size.height; ++y) {
                const uchar* m = mask.ptr<uchar>(block.source.y - area.y + y) + (block.source.x - area.x);
                Rgba8* row = pixels.row(y);
                for (int x = 0; x < pixels.size.width; ++x) {
                    if (!isObject(m[x]))
                        row[x] = kTransparent;
                }
            }
        },
        context, Coverage::Mix, 0.95, 1.0);
    if (!result)
        return result.error();
    if (newLayer)
        return withNewLayer(std::move(state), "Cut-out", std::move(result).value());
    state.findLayer(state.activeLayer)->pixels = std::move(result).value();
    return state;
}

// ------------------------------------------------------------- crop to content

/// Smallest rectangle outside of which every row and column has fewer than
/// `least` pixels that differ from the background.
Rect contentBounds(const DocumentState& state, const TileGrid& grid, const Rect& target, const BackgroundRule& rule,
                   int least, const OperationContext& context)
{
    std::vector<std::int64_t> perColumn(static_cast<std::size_t>(state.size.width), 0);
    std::vector<std::int64_t> perRow(static_cast<std::size_t>(state.size.height), 0);
    std::mutex mutex;
    const auto rows = static_cast<std::size_t>(grid.rows());
    parallelFor(rows, [&](std::size_t index) {
        if (context.isCancelled())
            return;
        const int ty = static_cast<int>(index);
        std::vector<std::int64_t> columns(perColumn.size(), 0);
        for (int tx = 0; tx < grid.columns(); ++tx) {
            const Tile* tile = grid.tileData({tx, ty});
            const MaskGrid::Tile* mask = state.selection ? state.selection->tileData({tx, ty}) : nullptr;
            const Rect part = target.intersected({tx * kTileSize, ty * kTileSize, kTileSize, kTileSize});
            if (!tile || (state.selection && !mask))
                continue;
            for (int y = part.top(); y < part.bottom(); ++y) {
                const Rgba8* row = tile->row(y % kTileSize);
                const std::uint8_t* cover = mask ? mask->row(y % kTileSize) : nullptr;
                for (int x = part.left(); x < part.right(); ++x) {
                    const int u = x % kTileSize;
                    if ((!cover || cover[u] != 0) && !rule.matches(row[u])) {
                        ++columns[static_cast<std::size_t>(x)];
                        ++perRow[static_cast<std::size_t>(y)]; // no other worker has this row
                    }
                }
            }
        }
        const std::lock_guard lock(mutex);
        std::transform(columns.begin(), columns.end(), perColumn.begin(), perColumn.begin(), std::plus<>());
    });
    const auto range = [least](const std::vector<std::int64_t>& counts) {
        const auto enough = [least](std::int64_t n) { return n >= least; };
        const auto first = std::find_if(counts.begin(), counts.end(), enough);
        const auto last = std::find_if(counts.rbegin(), counts.rend(), enough);
        return std::pair{static_cast<int>(first - counts.begin()), static_cast<int>(counts.rend() - last)};
    };
    const auto [left, right] = range(perColumn);
    const auto [top, bottom] = range(perRow);
    return left < right && top < bottom ? Rect::fromEdges(left, top, right, bottom) : Rect{};
}

Result<DocumentState> cropToContent(DocumentState state, const ParamSet& values, const OperationContext& context)
{
    const Rect target = selectionBounds(state);
    if (target.isEmpty())
        return state;
    Rect content;
    double done = 0.0;
    for (const Layer& layer : state.layers) {
        if (context.isCancelled())
            return cancelledError();
        if (state.isVisible(layer)) {
            const BackgroundRule rule{edgeColors(state, layer.pixels, target).typical(), values.integer("tolerance")};
            content = content.united(
                contentBounds(state, layer.pixels, target, rule, values.integer("least"), context));
        }
        context.report(++done / static_cast<double>(state.layers.size()));
    }
    if (context.isCancelled())
        return cancelledError();
    if (content.isEmpty())
        return Error{ErrorCode::InvalidArgument, "There is nothing but background to crop to."};
    const int border = values.integer("border");
    content = Rect{content.x - border, content.y - border, content.width + 2 * border, content.height + 2 * border}
                  .intersected(Rect::fromSize(state.size));
    if (content == Rect::fromSize(state.size))
        return state;

    state.size = content.size();
    for (Layer& layer : state.layers)
        layer.pixels = layer.pixels.resized(state.size, {-content.x, -content.y});
    if (state.selection)
        state.selection
            = std::make_shared<const MaskGrid>(state.selection->resized(state.size, {-content.x, -content.y}));
    return state;
}

} // namespace

void addBackgroundOperations(OperationRegistry& registry)
{
    addLayerOperation(
        registry, "image.removeBackground", "Remove Background",
        {ParamSpec::choice("background", "Background", "edge",
                           {{"edge", "Colour along the edge"}, {"color", "Chosen colour"}}),
         ParamSpec::color("color", "Chosen colour", kWhite),
         ParamSpec::integer("tolerance", "Tolerance", 20, 0, 255)
             .withHelp("Largest difference of red, green or blue that still counts as background."),
         ParamSpec::boolean("contiguous", "Only where connected with the edge", true),
         ParamSpec::color("replacement", "Replace with", kTransparent)},
        removeBackground);
    addLayerOperation(
        registry, "image.cutOut", "Cut Out Object",
        {ParamSpec::choice("result", "Result", "layer",
                           {{"layer", "Object on a new layer"}, {"clear", "Clear the background in the selection"}})
             .withHelp("Select a rectangle around the object first (GrabCut)."),
         ParamSpec::integer("rounds", "Rounds", 5, 1, 20).withHelp("More rounds follow the object more closely.")},
        cutOut, cutOutProblem);

    Operation crop;
    crop.id = "image.cropToContent";
    crop.label = "Crop to Content";
    crop.parameters = {ParamSpec::integer("tolerance", "Tolerance", 20, 0, 255)
                           .withHelp("Largest difference from the colour along the edge that is still background. "
                                     "All visible layers count."),
                       ParamSpec::integer("least", "Ignore lines below", 1, 1, 1000, " px")
                           .withHelp("Rows and columns with fewer other pixels are cut off. Raise it for dusty scans."),
                       ParamSpec::integer("border", "Leave a border of", 0, 0, 1000, " px")};
    crop.destructive = true;
    crop.run = [](DocumentState state, const ParamSet& values, const OperationContext& context) {
        return guarded([&] { return cropToContent(std::move(state), values, context); });
    };
    registry.add(std::move(crop));
}

} // namespace loom::image
