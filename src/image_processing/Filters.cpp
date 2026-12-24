// Noise reduction, clean-up of scanned designs, smoothing and sharpening.
//
// Colours of transparent pixels are meaningless, so they must not leak into
// their neighbours: averages weigh every colour by its alpha.

#include "image_processing/BlockFilter.h"
#include "image_processing/Groups.h"
#include "image_processing/OpenCv.h"

#include <opencv2/imgproc.hpp>
#include <opencv2/photo.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdlib>
#include <unordered_map>
#include <utility>
#include <vector>

namespace loom::image {
namespace {

// -------------------------------------------------------------------- median

/// Median per channel over the pixels that are not transparent. For opaque
/// surroundings the result equals cv::medianBlur.
void maskedMedian(PixelImage& image, int radius)
{
    struct Counter {
        std::array<int, 256> fine{};
        std::array<int, 16> coarse{};
        void add(std::uint8_t v, int n)
        {
            fine[v] += n;
            coarse[v >> 4U] += n;
        }
        [[nodiscard]] std::uint8_t at(int rank) const
        {
            std::size_t block = 0;
            while (rank >= coarse[block])
                rank -= coarse[block++];
            std::size_t value = block * 16;
            while (rank >= fine[value])
                rank -= fine[value++];
            return static_cast<std::uint8_t>(value);
        }
    };
    const PixelImage source = image;
    const int width = image.size.width;
    const int height = image.size.height;
    for (int y = radius; y < height - radius; ++y) {
        std::array<Counter, 3> channels;
        int count = 0;
        const auto addColumn = [&](int x, int n) {
            for (int v = y - radius; v <= y + radius; ++v) {
                const Rgba8 c = source.row(v)[x];
                if (c.a == 0)
                    continue;
                channels[0].add(c.r, n);
                channels[1].add(c.g, n);
                channels[2].add(c.b, n);
                count += n;
            }
        };
        for (int x = 0; x < 2 * radius; ++x)
            addColumn(x, 1);
        for (int x = radius; x < width - radius; ++x) {
            addColumn(x + radius, 1);
            Rgba8& c = image.row(y)[x];
            if (c.a != 0) {
                const int rank = (count - 1) / 2;
                c = {channels[0].at(rank), channels[1].at(rank), channels[2].at(rank), c.a};
            }
            addColumn(x - radius, -1);
        }
    }
}

Result<DocumentState> median(DocumentState state, const ParamSet& values, const OperationContext& context)
{
    const int radius = values.integer("radius");
    return filterLayer(
        std::move(state), radius,
        [radius](PixelImage& image, const Block&) {
            if (std::any_of(image.pixels.begin(), image.pixels.end(), [](Rgba8 c) { return c.a == 0; })) {
                maskedMedian(image, radius);
                return;
            }
            PixelImage result(image.size);
            cv::Mat out = matOf(result);
            cv::medianBlur(matOf(image), out, 2 * radius + 1);
            for (std::size_t i = 0; i < image.pixels.size(); ++i)
                result.pixels[i].a = image.pixels[i].a;
            image = std::move(result);
        },
        context);
}

// ----------------------------------------------------------------- bilateral

/// Not cv::bilateralFilter: that knows no transparency, and its vectorised
/// float sums may round differently depending on the position in the buffer.
Result<DocumentState> bilateral(DocumentState state, const ParamSet& values, const OperationContext& context)
{
    const int radius = values.integer("radius");
    const double tolerance = values.real("tolerance");
    if (tolerance == 0.0)
        return state;
    // Whole-number weights make the sums exact.
    std::vector<std::uint32_t> range(3 * 255 + 1);
    for (std::size_t i = 0; i < range.size(); ++i) {
        const double difference = static_cast<double>(i) / 3.0;
        range[i] = static_cast<std::uint32_t>(
            std::lround(4096.0 * std::exp(-difference * difference / (2.0 * tolerance * tolerance))));
    }
    struct Neighbour {
        int dx;
        int dy;
        std::uint32_t weight;
    };
    std::vector<Neighbour> window;
    const double sigma = std::max(radius / 2.0, 0.5);
    for (int dy = -radius; dy <= radius; ++dy) {
        for (int dx = -radius; dx <= radius; ++dx) {
            if (dx * dx + dy * dy <= radius * radius)
                window.push_back({dx, dy,
                                  static_cast<std::uint32_t>(std::lround(
                                      1024.0 * std::exp(-(dx * dx + dy * dy) / (2.0 * sigma * sigma))))});
        }
    }
    return filterLayer(
        std::move(state), radius,
        [&, radius](PixelImage& image, const Block&) {
            const PixelImage source = image;
            const std::ptrdiff_t stride = source.size.width;
            for (int y = radius; y < image.size.height - radius; ++y) {
                for (int x = radius; x < image.size.width - radius; ++x) {
                    const Rgba8* centre = source.row(y) + x;
                    if (centre->a == 0)
                        continue;
                    std::uint64_t r = 0;
                    std::uint64_t g = 0;
                    std::uint64_t b = 0;
                    std::uint64_t total = 0;
                    for (const Neighbour& n : window) {
                        const Rgba8 c = centre[n.dy * stride + n.dx];
                        const int difference
                            = std::abs(c.r - centre->r) + std::abs(c.g - centre->g) + std::abs(c.b - centre->b);
                        const std::uint64_t weight
                            = std::uint64_t{n.weight} * range[static_cast<std::size_t>(difference)] * c.a;
                        r += weight * c.r;
                        g += weight * c.g;
                        b += weight * c.b;
                        total += weight;
                    }
                    const auto mean = [total](std::uint64_t sum) {
                        return static_cast<std::uint8_t>((sum + total / 2) / total);
                    };
                    image.row(y)[x] = {mean(r), mean(g), mean(b), centre->a};
                }
            }
        },
        context);
}

// ----------------------------------------------------------- non-local means

Result<DocumentState> nonLocalMeans(DocumentState state, const ParamSet& values, const OperationContext& context)
{
    constexpr int kPatchRadius = 3;
    const int search = values.integer("search");
    const auto strength = static_cast<float>(values.real("strength"));
    if (strength == 0.0F)
        return state;
    return filterLayer(
        std::move(state), search + kPatchRadius,
        [=](PixelImage& image, const Block&) {
            // Premultiplied with alpha as the fourth channel: the averages of
            // all four have the same weights, so colour / alpha is the average
            // colour of what is visible.
            PixelImage input(image.size);
            std::transform(image.pixels.begin(), image.pixels.end(), input.pixels.begin(), premultiplied);
            PixelImage mean(image.size);
            cv::Mat out = matOf(mean);
            cv::fastNlMeansDenoising(matOf(input), out, strength, 2 * kPatchRadius + 1, 2 * search + 1);
            for (std::size_t i = 0; i < image.pixels.size(); ++i) {
                Rgba8& c = image.pixels[i];
                const Rgba8 before = input.pixels[i];
                const Rgba8 after = mean.pixels[i];
                if (c.a == 0 || after.a == 0)
                    continue;
                // Adding the difference hides that premultiplied 8-bit values
                // are coarse where the alpha is low.
                const auto corrected = [&](std::uint8_t v, std::uint8_t from, std::uint8_t to) {
                    return toByte(v + 255.0 * to / after.a - 255.0 * from / before.a);
                };
                c = {corrected(c.r, before.r, after.r), corrected(c.g, before.g, after.g),
                     corrected(c.b, before.b, after.b), c.a};
            }
        },
        context);
}

// ------------------------------------------------------- smooth and sharpen

/// Weighted sums of colour x alpha and of alpha around each pixel, up to a
/// common factor. Whole numbers throughout, so nothing depends on the position
/// of a pixel in its block.
template <typename Use>
void forEachAverage(PixelImage& image, int radius, bool gaussian, const Use& use)
{
    const int width = image.size.width;
    const int height = image.size.height;
    cv::Mat weighted(height, width, CV_16UC4);
    for (int y = 0; y < height; ++y) {
        const Rgba8* from = image.row(y);
        auto* to = weighted.ptr<cv::Vec4w>(y);
        for (int x = 0; x < width; ++x) {
            const Rgba8 c = from[x];
            to[x] = {static_cast<ushort>(c.r * c.a), static_cast<ushort>(c.g * c.a), static_cast<ushort>(c.b * c.a),
                     static_cast<ushort>(255 * c.a)};
        }
    }
    const cv::Size window(2 * radius + 1, 2 * radius + 1);
    cv::Mat sums;
    double factor = 1.0;
    if (gaussian) {
        cv::Mat blurred; // OpenCV computes 16-bit input in fixed point
        cv::GaussianBlur(weighted, blurred, window, radius / 3.0, radius / 3.0, cv::BORDER_REPLICATE,
                         cv::ALGO_HINT_ACCURATE);
        blurred.convertTo(sums, CV_32S);
    } else {
        cv::boxFilter(weighted, sums, CV_32S, window, cv::Point(-1, -1), false, cv::BORDER_REPLICATE);
        factor = static_cast<double>(window.area());
    }
    for (int y = radius; y < height - radius; ++y) {
        const auto* from = sums.ptr<cv::Vec4i>(y);
        Rgba8* to = image.row(y);
        for (int x = radius; x < width - radius; ++x)
            use(to[x], from[x], factor);
    }
}

Result<DocumentState> smooth(DocumentState state, const ParamSet& values, const OperationContext& context)
{
    const int radius = values.integer("radius");
    if (radius == 0)
        return state;
    const bool gaussian = values.text("method") == "gaussian";
    return filterLayer(
        std::move(state), radius,
        [=](PixelImage& image, const Block&) {
            forEachAverage(image, radius, gaussian, [](Rgba8& c, const cv::Vec4i& sum, double factor) {
                const double alpha = sum[3];
                const std::uint8_t a = toByte(alpha / (255.0 * factor));
                if (a == 0) {
                    c = kTransparent;
                    return;
                }
                c = {toByte(sum[0] * 255.0 / alpha), toByte(sum[1] * 255.0 / alpha), toByte(sum[2] * 255.0 / alpha), a};
            });
        },
        context);
}

Result<DocumentState> sharpen(DocumentState state, const ParamSet& values, const OperationContext& context)
{
    const int radius = values.integer("radius");
    const double amount = values.integer("amount") / 100.0;
    // Differences below one level are rounding, not detail.
    const double threshold = std::max(1.0, static_cast<double>(values.integer("threshold")));
    if (amount == 0.0)
        return state;
    return filterLayer(
        std::move(state), radius,
        [=](PixelImage& image, const Block&) {
            forEachAverage(image, radius, true, [=](Rgba8& c, const cv::Vec4i& sum, double) {
                if (c.a == 0 || sum[3] == 0)
                    return;
                const auto channel = [&](std::uint8_t v, int weighted) {
                    const double difference = v - weighted * 255.0 / sum[3];
                    return std::abs(difference) < threshold ? v : toByte(v + amount * difference);
                };
                c = {channel(c.r, sum[0]), channel(c.g, sum[1]), channel(c.b, sum[2]), c.a};
            });
        },
        context);
}

// ------------------------------------------ clean-up without new colours

Result<DocumentState> majority(DocumentState state, const ParamSet& values, const OperationContext& context)
{
    const int radius = values.integer("radius");
    return repeatLayerFilter(
        std::move(state), radius,
        [radius](PixelImage& image, const Block& block) {
            const int width = image.size.width;
            const int height = image.size.height;
            // Colours as small numbers, so that counting is an array access.
            std::unordered_map<std::uint32_t, int> numbers;
            std::vector<std::uint32_t> colors;
            std::vector<int> index(image.pixels.size());
            for (std::size_t i = 0; i < index.size(); ++i) {
                const std::uint32_t color = packed(image.pixels[i]);
                if (i > 0 && color == colors[static_cast<std::size_t>(index[i - 1])]) {
                    index[i] = index[i - 1];
                    continue;
                }
                const auto [entry, isNew] = numbers.try_emplace(color, static_cast<int>(colors.size()));
                if (isNew)
                    colors.push_back(color);
                index[i] = entry->second;
            }
            const auto at = [&](int x, int y) {
                return static_cast<std::size_t>(
                    index[static_cast<std::size_t>(y) * static_cast<std::size_t>(width) + static_cast<std::size_t>(x)]);
            };
            std::vector<int> counts(colors.size(), 0);
            for (int y = radius; y < height - radius; ++y) {
                // Only real pixels vote, not the repeated ones beyond the canvas.
                const int top = std::max(y - radius, block.inside.top());
                const int bottom = std::min(y + radius + 1, block.inside.bottom());
                std::fill(counts.begin(), counts.end(), 0);
                const auto addColumn = [&](int x, int n) {
                    if (x < block.inside.left() || x >= block.inside.right())
                        return;
                    for (int v = top; v < bottom; ++v)
                        counts[at(x, v)] += n;
                };
                for (int x = 0; x < 2 * radius; ++x)
                    addColumn(x, 1);
                for (int x = radius; x < width - radius; ++x) {
                    addColumn(x + radius, 1);
                    const int left = std::max(x - radius, block.inside.left());
                    const int right = std::min(x + radius + 1, block.inside.right());
                    const std::size_t own = at(x, y);
                    std::size_t best = own; // keeps its colour in a tie
                    if (2 * counts[own] < (right - left) * (bottom - top)) {
                        for (int v = top; v < bottom; ++v) {
                            for (int u = left; u < right; ++u) {
                                const std::size_t c = at(u, v);
                                if (counts[c] > counts[best]
                                    || (counts[c] == counts[best] && best != own && colors[c] < colors[best]))
                                    best = c;
                            }
                        }
                    }
                    if (best != own)
                        image.row(y)[x] = unpacked(colors[best]);
                    addColumn(x - radius, -1);
                }
            }
        },
        values.integer("passes"), {}, context);
}

/// Gives connected areas of one colour with fewer than `size` pixels the colour
/// that touches them most. Returns whether an area is left that touches only
/// other small areas; those need another pass.
///
/// The margin is 2 x size: a small area that touches a wanted pixel, and every
/// small area next to it, then lie in the buffer as a whole. Areas cut by the
/// buffer (but not by the canvas) are therefore large ones.
bool replaceSpecks(PixelImage& image, const Block& block, int size, int margin)
{
    const int width = image.size.width;
    const Rect& inside = block.inside;
    const auto offset = [width](int x, int y) {
        return static_cast<std::size_t>(y) * static_cast<std::size_t>(width) + static_cast<std::size_t>(x);
    };
    struct Area {
        std::size_t first; ///< in `order`
        std::size_t count;
        bool small;
    };
    std::vector<Area> areas;
    std::vector<int> areaOf(image.pixels.size(), -1);
    std::vector<int> order; // pixels, area by area
    order.reserve(image.pixels.size());

    const auto forEachNeighbour = [&](int pixel, const auto& visit) {
        const int x = pixel % width;
        const int y = pixel / width;
        for (int v = std::max(y - 1, inside.top()); v <= std::min(y + 1, inside.bottom() - 1); ++v) {
            for (int u = std::max(x - 1, inside.left()); u <= std::min(x + 1, inside.right() - 1); ++u)
                visit(offset(u, v));
        }
    };
    const auto cutOff = [&](int pixel) {
        const int x = pixel % width;
        const int y = pixel / width;
        return (x == 0 && inside.left() == 0) || (y == 0 && inside.top() == 0)
            || (x == width - 1 && inside.right() == width)
            || (y == image.size.height - 1 && inside.bottom() == image.size.height);
    };
    for (int y = inside.top(); y < inside.bottom(); ++y) {
        for (int x = inside.left(); x < inside.right(); ++x) {
            if (areaOf[offset(x, y)] >= 0)
                continue;
            const int id = static_cast<int>(areas.size());
            const std::size_t first = order.size();
            const std::uint32_t color = packed(image.pixels[offset(x, y)]);
            areaOf[offset(x, y)] = id;
            order.push_back(static_cast<int>(offset(x, y)));
            bool cut = false;
            for (std::size_t next = first; next < order.size(); ++next) {
                const int pixel = order[next];
                cut = cut || cutOff(pixel);
                // Diagonal contact counts, or thin slanting lines would be specks.
                forEachNeighbour(pixel, [&](std::size_t n) {
                    if (areaOf[n] < 0 && packed(image.pixels[n]) == color) {
                        areaOf[n] = id;
                        order.push_back(static_cast<int>(n));
                    }
                });
            }
            const std::size_t count = order.size() - first;
            areas.push_back({first, count, !cut && count < static_cast<std::size_t>(size)});
        }
    }

    const Rect wanted{margin, margin, image.size.width - 2 * margin, image.size.height - 2 * margin};
    bool unfinished = false;
    std::vector<std::pair<std::uint32_t, int>> votes;
    std::vector<std::pair<std::size_t, Rgba8>> changes;
    for (const Area& area : areas) {
        if (!area.small)
            continue;
        votes.clear();
        bool visible = false;
        for (std::size_t i = area.first; i < area.first + area.count; ++i) {
            visible = visible || wanted.contains(Point{order[i] % width, order[i] / width});
            forEachNeighbour(order[i], [&](std::size_t n) {
                if (areas[static_cast<std::size_t>(areaOf[n])].small)
                    return;
                const std::uint32_t color = packed(image.pixels[n]);
                const auto known
                    = std::find_if(votes.begin(), votes.end(), [color](const auto& v) { return v.first == color; });
                if (known == votes.end())
                    votes.emplace_back(color, 1);
                else
                    ++known->second;
            });
        }
        if (votes.empty()) {
            unfinished = unfinished || visible;
            continue;
        }
        const auto best = std::max_element(votes.begin(), votes.end(), [](const auto& a, const auto& b) {
            return a.second != b.second ? a.second < b.second : a.first > b.first;
        });
        for (std::size_t i = area.first; i < area.first + area.count; ++i)
            changes.emplace_back(static_cast<std::size_t>(order[i]), unpacked(best->first));
    }
    for (const auto& [pixel, color] : changes)
        image.pixels[pixel] = color;
    return unfinished;
}

Result<DocumentState> removeSpecks(DocumentState state, const ParamSet& values, const OperationContext& context)
{
    constexpr int kMaximumPasses = 8;
    const int size = values.integer("size");
    if (size <= 1)
        return state;
    const int margin = 2 * size;
    std::atomic<bool> unfinished{false};
    return repeatLayerFilter(
        std::move(state), margin,
        [&](PixelImage& image, const Block& block) {
            if (replaceSpecks(image, block, size, margin))
                unfinished = true;
        },
        kMaximumPasses, [&] { return !unfinished.exchange(false); }, context);
}

} // namespace

void addFilters(OperationRegistry& registry)
{
    addLayerOperation(registry, "image.median", "Reduce Noise (Median)",
                      {ParamSpec::integer("radius", "Radius", 1, 1, 20, " px")
                           .withHelp("Removes single stray pixels and keeps edges. May mix new colours.")},
                      median);
    addLayerOperation(registry, "image.bilateral", "Reduce Noise (Bilateral)",
                      {ParamSpec::integer("radius", "Radius", 4, 1, 20, " px"),
                       ParamSpec::real("tolerance", "Colour difference", 20.0, 0.0, 255.0, 1)
                           .withHelp("Differences well below this are smoothed, larger ones are kept as edges.")},
                      bilateral);
    addLayerOperation(
        registry, "image.nonLocalMeans", "Reduce Noise (Non-local Means)",
        {ParamSpec::real("strength", "Strength", 10.0, 0.0, 100.0, 1)
             .withHelp("Best about as high as the noise. Averages similar places, so fine texture survives."),
         ParamSpec::integer("search", "Search radius", 10, 3, 15, " px").withHelp("Larger values are much slower.")},
        nonLocalMeans);
    addLayerOperation(registry, "image.removeSpecks", "Remove Specks",
                      {ParamSpec::integer("size", "Smaller than", 6, 1, 200, " px")
                           .withHelp("Connected areas of one colour with fewer pixels get the colour around them. "
                                     "Creates no new colours; for designs with few colours.")},
                      removeSpecks);
    addLayerOperation(registry, "image.majority", "Majority Filter",
                      {ParamSpec::integer("radius", "Radius", 1, 1, 5, " px")
                           .withHelp("Each pixel gets the most frequent colour around it. Creates no new colours."),
                       ParamSpec::integer("passes", "Passes", 1, 1, 10)},
                      majority);
    addLayerOperation(registry, "image.smooth", "Smooth",
                      {ParamSpec::choice("method", "Method", "gaussian", {{"gaussian", "Gaussian"}, {"box", "Box"}}),
                       ParamSpec::integer("radius", "Radius", 3, 0, 64, " px")},
                      smooth);
    addLayerOperation(registry, "image.sharpen", "Sharpen",
                      {ParamSpec::integer("amount", "Amount", 100, 0, 500, " %"),
                       ParamSpec::integer("radius", "Radius", 3, 1, 64, " px"),
                       ParamSpec::integer("threshold", "Threshold", 0, 0, 255)
                           .withHelp("Smaller differences stay as they are, so that noise is not sharpened.")},
                      sharpen);
}

} // namespace loom::image
