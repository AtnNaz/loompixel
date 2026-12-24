// Turning crooked scans straight, by a given or an estimated angle.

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
#include <numbers>
#include <numeric>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace loom::image {
namespace {

constexpr double kLargestSkew = 15.0;

double radians(double degrees) { return degrees * std::numbers::pi / 180.0; }

/// `area` in shades of grey, reduced by averaging to at most `side` pixels.
cv::Mat reducedGrey(const TileGrid& grid, const Rect& area, int side)
{
    const int step = (std::max(area.width, area.height) + side - 1) / side;
    const int width = area.width / step;
    const int height = area.height / step;
    if (width == 0 || height == 0)
        return {};
    cv::Mat grey(height, width, CV_8U);
    parallelFor(static_cast<std::size_t>(height), [&](std::size_t index) {
        const int y = static_cast<int>(index);
        const int columns = width * step;
        std::vector<Rgba8> rows(static_cast<std::size_t>(columns) * static_cast<std::size_t>(step));
        grid.readRect({area.x, area.y + y * step, columns, step}, rows.data(), columns);
        std::vector<std::int64_t> sums(static_cast<std::size_t>(width), 0);
        for (std::size_t i = 0; i < rows.size(); ++i) {
            const auto x = i % static_cast<std::size_t>(columns) / static_cast<std::size_t>(step);
            sums[x] += 255 - mul255(255U - static_cast<unsigned>(greyOf(rows[i])), rows[i].a);
        }
        for (int x = 0; x < width; ++x)
            grey.at<uchar>(y, x) = static_cast<uchar>(sums[static_cast<std::size_t>(x)] / (std::int64_t{step} * step));
    });
    return grey;
}

/// The clockwise turn, in degrees, that makes lines and edges horizontal and
/// vertical, or nothing if there are none that agree.
///
/// Edge points are projected onto the axes for many angles. When the angle is
/// right, each line falls onto one spot, and the sum of squares is largest.
/// Only points whose own direction roughly suits the angle count: then round
/// shapes and noise give no angle more points than another.
std::optional<double> estimateTurn(const TileGrid& grid, const Rect& area)
{
    constexpr int kSide = 1600;
    constexpr double kLeastEvidence = 2.5; // best score against the average; a disc has 1.7
    constexpr double kDirectionTolerance = 7.5;
    const cv::Mat reduced = reducedGrey(grid, area, kSide);
    if (reduced.cols < 16 || reduced.rows < 16)
        return std::nullopt;
    cv::Mat grey; // smooth steps have a more precise direction
    cv::GaussianBlur(reduced, grey, cv::Size(7, 7), 1.5, 1.5, cv::BORDER_REPLICATE, cv::ALGO_HINT_ACCURATE);
    cv::Mat dx;
    cv::Mat dy;
    cv::Sobel(grey, dx, CV_16S, 1, 0, 3, 1, 0, cv::BORDER_REPLICATE);
    cv::Sobel(grey, dy, CV_16S, 0, 1, 3, 1, 0, cv::BORDER_REPLICATE);

    // The strongest tenth of the gradient directions that a small skew allows.
    struct EdgePoint {
        float x;
        float y;
        float turn;      ///< degrees that would make its line straight
        bool horizontal; ///< whether that line is roughly horizontal
    };
    std::vector<std::pair<int, EdgePoint>> found;
    const double limit = std::tan(radians(kLargestSkew + kDirectionTolerance));
    const int frame = std::max(2, std::min(grey.cols, grey.rows) / 50); // edge of the scanner's glass
    for (int y = frame; y < grey.rows - frame; ++y) {
        for (int x = frame; x < grey.cols - frame; ++x) {
            const int gx = dx.at<short>(y, x);
            const int gy = dy.at<short>(y, x);
            const int strength = std::max(std::abs(gx), std::abs(gy));
            const bool horizontal = std::abs(gx) <= limit * std::abs(gy);
            if (strength < 40 || (!horizontal && std::abs(gy) > limit * std::abs(gx)))
                continue;
            const double turn
                = horizontal ? std::atan(static_cast<double>(gx) / gy) : -std::atan(static_cast<double>(gy) / gx);
            found.push_back({strength,
                             {static_cast<float>(x), static_cast<float>(y),
                              static_cast<float>(turn * 180.0 / std::numbers::pi), horizontal}});
        }
    }
    const std::size_t most = std::max<std::size_t>(20'000, grey.total() / 10);
    if (found.size() > most) {
        std::nth_element(found.begin(), found.begin() + static_cast<std::ptrdiff_t>(most), found.end(),
                         [](const auto& a, const auto& b) { return a.first > b.first; });
        // Keep ties, so that the choice does not depend on the sorting.
        const int weakest = found[most].first;
        std::erase_if(found, [weakest](const auto& p) { return p.first < weakest; });
    }
    if (found.size() < 32)
        return std::nullopt;

    const double diagonal = std::hypot(grey.cols, grey.rows);
    const auto score = [&](double degrees, double bin) {
        const auto c = static_cast<float>(std::cos(radians(degrees)));
        const auto s = static_cast<float>(std::sin(radians(degrees)));
        const auto offset = static_cast<float>(diagonal);
        const auto scale = static_cast<float>(1.0 / bin);
        std::array<std::vector<std::uint32_t>, 2> bins;
        bins.fill(std::vector<std::uint32_t>(static_cast<std::size_t>(2.0 * diagonal / bin) + 2, 0));
        for (const auto& [strength, p] : found) {
            if (std::abs(p.turn - static_cast<float>(degrees)) > static_cast<float>(kDirectionTolerance))
                continue;
            const float position = p.horizontal ? s * p.x + c * p.y : c * p.x - s * p.y;
            ++bins[p.horizontal ? 1 : 0][static_cast<std::size_t>((position + offset) * scale)];
        }
        double sum = 0.0;
        for (const auto& axis : bins) {
            for (const std::uint32_t n : axis)
                sum += static_cast<double>(n) * n;
        }
        return sum;
    };
    // Best of the angles centre - reach ... centre + reach.
    double evidence = 0.0;
    const auto search = [&](double centre, double reach, double step) {
        const int count = 2 * static_cast<int>(std::lround(reach / step)) + 1;
        const double bin = std::max(1.0, std::max(grey.cols, grey.rows) * radians(step) / 2.0);
        std::vector<double> scores(static_cast<std::size_t>(count));
        parallelFor(scores.size(), [&](std::size_t i) {
            scores[i] = score(centre + step * (static_cast<double>(i) - count / 2), bin);
        });
        const auto best = std::max_element(scores.begin(), scores.end());
        // Equally good neighbours: the middle one.
        auto end = best;
        while (end + 1 != scores.end() && *(end + 1) == *best)
            ++end;
        evidence = *best * static_cast<double>(count) / std::accumulate(scores.begin(), scores.end(), 0.0);
        const double index = (static_cast<double>(best - scores.begin()) + static_cast<double>(end - scores.begin())) / 2.0;
        return centre + step * (index - count / 2);
    };
    double angle = search(0.0, kLargestSkew, 0.5);
    if (evidence < kLeastEvidence)
        return std::nullopt;
    angle = search(angle, 0.6, 0.1);
    angle = search(angle, 0.12, 0.02);
    return std::round(angle * 100.0) / 100.0;
}

/// Weights of a Catmull-Rom spline for the four samples around a position.
std::array<double, 4> cubicWeights(double t)
{
    return {((-0.5 * t + 1.0) * t - 0.5) * t, (1.5 * t - 2.5) * t * t + 1.0, ((-1.5 * t + 2.0) * t + 0.5) * t,
            (0.5 * t - 0.5) * t * t};
}

Result<DocumentState> straighten(DocumentState state, const ParamSet& values, const OperationContext& context)
{
    const Rect target = selectionBounds(state);
    if (target.isEmpty())
        return state;
    const TileGrid grid = state.findLayer(state.activeLayer)->pixels;
    double angle = values.real("angle");
    if (values.boolean("automatic")) {
        const std::optional<double> estimate = estimateTurn(grid, target);
        if (!estimate)
            return Error{ErrorCode::InvalidArgument,
                         "No straight lines or edges were found to estimate the angle from. Enter the angle instead."};
        angle = *estimate;
    }
    if (angle == 0.0)
        return state;

    const bool smoothing = values.text("sampling") == "smooth";
    const Rgba8 fill = values.color("fill");
    const double c = std::cos(radians(angle));
    const double s = std::sin(radians(angle));
    const double centreX = target.x + target.width / 2.0;
    const double centreY = target.y + target.height / 2.0;
    // Where the colour of the pixel with this centre comes from.
    const auto origin = [&](double x, double y) {
        const double dx = x - centreX;
        const double dy = y - centreY;
        return PointF{centreX + c * dx + s * dy, centreY - s * dx + c * dy};
    };
    const Rect canvas = Rect::fromSize(state.size);

    return filterLayer(
        std::move(state), 0,
        [&](PixelImage& image, const Block& block) {
            // The turned block covers another part of the source.
            const Rect& r = block.source;
            std::array<PointF, 4> corners{origin(r.left(), r.top()), origin(r.right(), r.top()),
                                          origin(r.left(), r.bottom()), origin(r.right(), r.bottom())};
            const auto [left, right] = std::minmax_element(corners.begin(), corners.end(),
                                                           [](PointF a, PointF b) { return a.x < b.x; });
            const auto [top, bottom] = std::minmax_element(corners.begin(), corners.end(),
                                                           [](PointF a, PointF b) { return a.y < b.y; });
            const Rect needed
                = Rect::fromEdges(static_cast<int>(std::floor(left->x)) - 3, static_cast<int>(std::floor(top->y)) - 3,
                                  static_cast<int>(std::ceil(right->x)) + 3, static_cast<int>(std::ceil(bottom->y)) + 3)
                      .intersected(canvas);
            if (needed.isEmpty()) {
                std::fill(image.pixels.begin(), image.pixels.end(), fill);
                return;
            }
            PixelImage source(needed.size());
            grid.readRect(needed, source.pixels.data(), needed.width);
            const auto at = [&](int x, int y) {
                return source.row(std::clamp(y, needed.top(), needed.bottom() - 1)
                                  - needed.y)[std::clamp(x, needed.left(), needed.right() - 1) - needed.x];
            };
            for (int y = 0; y < r.height; ++y) {
                for (int x = 0; x < r.width; ++x) {
                    Rgba8& out = image.row(y)[x];
                    const PointF p = origin(r.x + x + 0.5, r.y + y + 0.5);
                    const Point pixel{static_cast<int>(std::floor(p.x)), static_cast<int>(std::floor(p.y))};
                    if (!canvas.contains(pixel)) {
                        out = fill;
                        continue;
                    }
                    if (!smoothing) {
                        out = at(pixel.x, pixel.y);
                        continue;
                    }
                    const int baseX = static_cast<int>(std::floor(p.x - 0.5));
                    const int baseY = static_cast<int>(std::floor(p.y - 0.5));
                    const std::array<double, 4> wx = cubicWeights(p.x - 0.5 - baseX);
                    const std::array<double, 4> wy = cubicWeights(p.y - 0.5 - baseY);
                    double red = 0.0;
                    double green = 0.0;
                    double blue = 0.0;
                    double alpha = 0.0;
                    for (int v = 0; v < 4; ++v) {
                        for (int u = 0; u < 4; ++u) {
                            const Rgba8 sample = at(baseX + u - 1, baseY + v - 1);
                            const double weight
                                = wx[static_cast<std::size_t>(u)] * wy[static_cast<std::size_t>(v)] * sample.a;
                            red += weight * sample.r;
                            green += weight * sample.g;
                            blue += weight * sample.b;
                            alpha += weight;
                        }
                    }
                    const std::uint8_t a = toByte(alpha);
                    out = a == 0 ? kTransparent
                                 : Rgba8{toByte(red / alpha), toByte(green / alpha), toByte(blue / alpha), a};
                }
            }
        },
        context);
}

} // namespace

void addStraighten(OperationRegistry& registry)
{
    addLayerOperation(
        registry, "image.straighten", "Straighten",
        {ParamSpec::boolean("automatic", "Find the angle automatically", true)
             .withHelp("Looks for lines and edges that are up to 15° off horizontal or vertical."),
         ParamSpec::real("angle", "Turn clockwise by", 0.0, -45.0, 45.0, 2, "°")
             .withHelp("Used when the angle is not found automatically."),
         ParamSpec::choice("sampling", "Quality", "smooth",
                           {{"smooth", "Smooth, for scans and photos"}, {"exact", "Exact colours, for finished designs"}}),
         ParamSpec::color("fill", "Fill corners with", kTransparent)},
        straighten);
}

} // namespace loom::image
