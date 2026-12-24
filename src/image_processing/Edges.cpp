// Threshold, edge detection and outlines. Lines and areas get exactly the
// chosen colours; only "Edge Strength" makes shades.

#include "core/Parallel.h"
#include "image_processing/BlockFilter.h"
#include "image_processing/Groups.h"
#include "image_processing/OpenCv.h"

#include <opencv2/imgproc.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>
#include <vector>

namespace loom::image {
namespace {

/// Brightness as it looks on white paper, so that transparent areas are white.
std::uint8_t greyOnWhite(Rgba8 c)
{
    return static_cast<std::uint8_t>(255 - mul255(255U - static_cast<unsigned>(greyOf(c)), c.a));
}

// ----------------------------------------------------------------- threshold

/// The level that separates two groups of values best (Otsu's method): values
/// below it are dark.
int otsuLevel(const Histograms::Channel& histogram, std::uint64_t pixels)
{
    double sum = 0.0;
    for (std::size_t i = 0; i < 256; ++i)
        sum += static_cast<double>(i) * static_cast<double>(histogram[i]);
    const auto total = static_cast<double>(pixels);
    double darkCount = 0.0;
    double darkSum = 0.0;
    double best = 0.0;
    int first = 128;
    int last = 128;
    for (int level = 1; level < 256; ++level) {
        const auto below = static_cast<std::size_t>(level - 1);
        darkCount += static_cast<double>(histogram[below]);
        darkSum += static_cast<double>(below) * static_cast<double>(histogram[below]);
        const double lightCount = total - darkCount;
        if (darkCount == 0.0 || lightCount == 0.0)
            continue;
        const double distance = darkSum / darkCount - (sum - darkSum) / lightCount;
        const double separation = darkCount * lightCount * distance * distance;
        if (separation > best) {
            best = separation;
            first = level;
            last = level;
        } else if (separation == best && last == level - 1) {
            last = level; // a gap in the histogram: use its middle
        }
    }
    return (first + last + 1) / 2;
}

struct TwoColors {
    Rgba8 dark;
    Rgba8 light;
    /// Soft edges become hard: a pixel is there or it is not.
    [[nodiscard]] Rgba8 pick(Rgba8 original, bool isDark) const
    {
        return original.a < 128 ? kTransparent : isDark ? dark : light;
    }
};

Result<DocumentState> threshold(DocumentState state, const ParamSet& values, const OperationContext& context)
{
    const TwoColors colors{values.color("dark"), values.color("light")};
    const std::string method = values.text("method");
    if (method == "adaptive") {
        const int radius = values.integer("radius");
        const int offset = values.integer("offset");
        return filterLayer(
            std::move(state), radius,
            [=](PixelImage& image, const Block&) {
                const int width = image.size.width;
                const int height = image.size.height;
                cv::Mat grey(height, width, CV_8U);
                cv::Mat opaque(height, width, CV_8U);
                for (int y = 0; y < height; ++y) {
                    for (int x = 0; x < width; ++x) {
                        const Rgba8 c = image.row(y)[x];
                        const bool counts = c.a >= 128;
                        opaque.at<uchar>(y, x) = counts ? 1 : 0;
                        grey.at<uchar>(y, x) = counts ? static_cast<uchar>(greyOf(c)) : uchar{0};
                    }
                }
                const cv::Size window(2 * radius + 1, 2 * radius + 1);
                cv::Mat sums;
                cv::Mat counts;
                cv::boxFilter(grey, sums, CV_32S, window, cv::Point(-1, -1), false, cv::BORDER_REPLICATE);
                cv::boxFilter(opaque, counts, CV_32S, window, cv::Point(-1, -1), false, cv::BORDER_REPLICATE);
                for (int y = radius; y < height - radius; ++y) {
                    for (int x = radius; x < width - radius; ++x) {
                        Rgba8& c = image.row(y)[x];
                        // grey < mean - offset, without dividing
                        c = colors.pick(c, (grey.at<uchar>(y, x) + offset) * counts.at<int>(y, x) < sums.at<int>(y, x));
                    }
                }
            },
            context);
    }
    int level = values.integer("level");
    if (method == "otsu") {
        const Result<Histograms> histograms = layerHistograms(state, context, 0.5);
        if (!histograms)
            return histograms.error();
        level = otsuLevel(histograms.value().grey, histograms.value().pixels);
    }
    return mapLayerColors(
        std::move(state), [=](Rgba8 c) { return colors.pick(c, greyOf(c) < level); }, context);
}

// --------------------------------------------------------------------- edges

/// Tracing weak edges from strong ones can cross the whole image, so this
/// cannot be done in blocks.
Result<DocumentState> cannyEdges(DocumentState state, const ParamSet& values, const OperationContext& context)
{
    // Grey, blurred grey, edges, two gradients, OpenCV's map and stack.
    constexpr std::int64_t kBytesPerPixel = 16;
    const int smoothing = values.integer("smoothing");
    const int margin = smoothing + 2;
    const Rect target = selectionBounds(state);
    if (target.isEmpty())
        return state;
    const Rect area = Rect{target.x - margin, target.y - margin, target.width + 2 * margin, target.height + 2 * margin}
                          .intersected(Rect::fromSize(state.size));
    if (Status fits = checkNonLocalMemory(area.size(), kBytesPerPixel); !fits)
        return fits.error();

    cv::Mat edges;
    {
        const TileGrid& grid = state.findLayer(state.activeLayer)->pixels;
        cv::Mat grey(area.height, area.width, CV_8U);
        parallelFor(static_cast<std::size_t>(area.height), [&](std::size_t index) {
            const int y = static_cast<int>(index);
            std::vector<Rgba8> row(static_cast<std::size_t>(area.width));
            grid.readRect({area.x, area.y + y, area.width, 1}, row.data(), area.width);
            std::transform(row.begin(), row.end(), grey.ptr<uchar>(y), greyOnWhite);
        });
        if (smoothing > 0) {
            const int window = 2 * smoothing + 1;
            cv::Mat blurred;
            cv::GaussianBlur(grey, blurred, cv::Size(window, window), smoothing / 3.0, smoothing / 3.0,
                             cv::BORDER_REPLICATE, cv::ALGO_HINT_ACCURATE);
            grey = blurred;
        }
        context.report(0.2);
        if (context.isCancelled())
            return cancelledError();
        cv::Canny(grey, edges, values.integer("low"), values.integer("high"), 3, true);
    }
    context.report(0.7);

    const Rgba8 line = values.color("line");
    const Rgba8 background = values.color("background");
    return filterLayer(
        std::move(state), 0,
        [&](PixelImage& image, const Block& block) {
            for (int y = 0; y < image.size.height; ++y) {
                const uchar* edge = edges.ptr<uchar>(block.source.y - area.y + y) + (block.source.x - area.x);
                std::transform(edge, edge + image.size.width, image.row(y),
                               [&](uchar e) { return e ? line : background; });
            }
        },
        context);
}

Result<DocumentState> edgeStrength(DocumentState state, const ParamSet& values, const OperationContext& context)
{
    const Rgba8 line = values.color("line");
    const Rgba8 background = values.color("background");
    // A full step from black to white gives 4 x 255.
    const double factor = values.integer("strength") / 100.0 / 4.0;
    return filterLayer(
        std::move(state), 1,
        [=](PixelImage& image, const Block&) {
            cv::Mat grey(image.size.height, image.size.width, CV_8U);
            for (int y = 0; y < image.size.height; ++y)
                std::transform(image.row(y), image.row(y) + image.size.width, grey.ptr<uchar>(y), greyOnWhite);
            cv::Mat dx;
            cv::Mat dy;
            cv::Sobel(grey, dx, CV_16S, 1, 0, 3, 1, 0, cv::BORDER_REPLICATE);
            cv::Sobel(grey, dy, CV_16S, 0, 1, 3, 1, 0, cv::BORDER_REPLICATE);
            for (int y = 0; y < image.size.height; ++y) {
                for (int x = 0; x < image.size.width; ++x) {
                    const double gx = dx.at<short>(y, x);
                    const double gy = dy.at<short>(y, x);
                    image.row(y)[x] = mixColors(background, line, toByte(factor * std::sqrt(gx * gx + gy * gy)));
                }
            }
        },
        context);
}

// ------------------------------------------------------------------ outlines

/// Draws the borders between colours, or around everything dark.
///
/// At a border between two colours exactly one side gets the line: the darker
/// colour's. Taking both would draw every line twice as wide.
Result<DocumentState> outlines(DocumentState state, const ParamSet& values, const OperationContext& context)
{
    const bool byThreshold = values.text("source") == "threshold";
    const int level = values.integer("level");
    const int width = values.integer("width");
    const Rgba8 line = values.color("line");
    // Larger numbers win the line. Transparent pixels are below everything.
    const auto rank = [=](Rgba8 c) -> std::uint64_t {
        if (byThreshold)
            return c.a >= 128 && greyOf(c) < level ? 1 : 0;
        return c.a == 0 ? 0 : (static_cast<std::uint64_t>(256 - greyOf(c)) << 32U) | packed(c);
    };
    const TileGrid& source = state.findLayer(state.activeLayer)->pixels;
    Result<TileGrid> drawn = filterGrid(
        TileGrid(state.size), source, state.selection.get(), selectionBounds(state), width + 1,
        [&](PixelImage& image, const Block&) {
            const int columns = image.size.width;
            const int rows = image.size.height;
            std::vector<std::uint64_t> ranks(image.pixels.size());
            std::transform(image.pixels.begin(), image.pixels.end(), ranks.begin(), rank);
            cv::Mat marks = cv::Mat::zeros(rows, columns, CV_8U);
            for (int y = 1; y < rows - 1; ++y) {
                const std::uint64_t* r
                    = ranks.data() + static_cast<std::ptrdiff_t>(y) * static_cast<std::ptrdiff_t>(columns);
                for (int x = 1; x < columns - 1; ++x) {
                    if (r[x] > r[x - 1] || r[x] > r[x + 1] || r[x] > r[x - columns] || r[x] > r[x + columns])
                        marks.at<uchar>(y, x) = 1;
                }
            }
            if (width > 1) {
                // A square pen; with an even width it reaches further right and down.
                const cv::Mat pen = cv::Mat::ones(width, width, CV_8U);
                cv::Mat wide;
                cv::dilate(marks, wide, pen, cv::Point(width / 2, width / 2), 1, cv::BORDER_CONSTANT, cv::Scalar(0));
                marks = wide;
            }
            for (int y = 0; y < rows; ++y)
                std::transform(marks.ptr<uchar>(y), marks.ptr<uchar>(y) + columns, image.row(y),
                               [line](uchar m) { return m ? line : kTransparent; });
        },
        context);
    if (!drawn)
        return drawn.error();
    return withNewLayer(std::move(state), "Outlines", std::move(drawn).value());
}

} // namespace

void addEdgeOperations(OperationRegistry& registry)
{
    addLayerOperation(
        registry, "image.threshold", "Threshold",
        {ParamSpec::choice("method", "Method", "otsu",
                           {{"fixed", "Fixed level"}, {"otsu", "Automatic level (Otsu)"}, {"adaptive", "Adaptive"}})
             .withHelp("Adaptive compares each pixel with its surroundings; good for unevenly lit scans."),
         ParamSpec::integer("level", "Level", 128, 1, 255).withHelp("For the fixed level: darker pixels become dark."),
         ParamSpec::integer("radius", "Surroundings", 15, 1, 100, " px").withHelp("For the adaptive method."),
         ParamSpec::integer("offset", "Offset", 10, -100, 100)
             .withHelp("For the adaptive method: how much darker than its surroundings a dark pixel is."),
         ParamSpec::color("dark", "Dark colour", kBlack), ParamSpec::color("light", "Light colour", kWhite)},
        threshold);
    addLayerOperation(
        registry, "image.edges", "Find Edges (Canny)",
        {ParamSpec::integer("smoothing", "Smoothing", 3, 0, 20, " px").withHelp("Suppresses noise and fine texture."),
         ParamSpec::integer("low", "Weak edges from", 50, 1, 1500)
             .withHelp("Weak edges are kept only where they continue strong ones."),
         ParamSpec::integer("high", "Strong edges from", 120, 1, 1500), ParamSpec::color("line", "Edges", kBlack),
         ParamSpec::color("background", "Background", kWhite)},
        cannyEdges);
    addLayerOperation(registry, "image.edgeStrength", "Edge Strength (Sobel)",
                      {ParamSpec::integer("strength", "Strength", 100, 1, 1000, " %"),
                       ParamSpec::color("line", "Edges", kBlack),
                       ParamSpec::color("background", "Background", kWhite)},
                      edgeStrength);

    addLayerOperation(
        registry, "image.outlines", "Outlines on a New Layer",
        {ParamSpec::choice("source", "Around", "colors", {{"colors", "Areas of one colour"}, {"threshold", "Dark areas"}})
             .withHelp("Areas of one colour need a design with few colours: in a photo every pixel is an area."),
         ParamSpec::integer("level", "Level", 128, 1, 255).withHelp("For dark areas: darker pixels belong to them."),
         ParamSpec::integer("width", "Line width", 1, 1, 50, " px"), ParamSpec::color("line", "Line colour", kBlack)},
        outlines, newLayerProblem);
}

} // namespace loom::image
