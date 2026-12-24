#include "pattern_fill/SeamAnalysis.h"

#include "pattern_fill/RepeatRender.h"
#include "pattern_fill/TileJobs.h"
#include "rendering/Compositor.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <iterator>
#include <optional>
#include <string>
#include <utility>

namespace loom {
namespace {

constexpr int kStretch = 16;     // pixels averaged into one value
constexpr int kInsideLines = 32; // lines inside the design that are compared

/// The largest difference of any channel, 0..255.
int difference(Rgba8 a, Rgba8 b)
{
    a = premultiplied(a); // colours of transparent pixels do not show
    b = premultiplied(b);
    return std::max({std::abs(a.r - b.r), std::abs(a.g - b.g), std::abs(a.b - b.b), std::abs(a.a - b.a)});
}

struct Range {
    int start = 0;
    int length = 0;
};

/// Splits a line into stretches of nearly equal length.
std::vector<Range> stretches(int length)
{
    const int count = std::max(1, (length + kStretch / 2) / kStretch);
    std::vector<Range> result;
    int start = 0;
    for (int i = 1; i <= count; ++i) {
        const int end = static_cast<int>(std::int64_t{length} * i / count);
        result.push_back({start, end - start});
        start = end;
    }
    return result;
}

/// Average difference per stretch between two lines of pixels, 0..1.
template <typename First, typename Second>
std::vector<double> profile(const std::vector<Range>& ranges, const First& first, const Second& second)
{
    std::vector<double> result;
    for (const Range& range : ranges) {
        std::int64_t sum = 0;
        for (int at = range.start; at < range.start + range.length; ++at)
            sum += difference(first(at), second(at));
        result.push_back(static_cast<double>(sum) / (255.0 * range.length));
    }
    return result;
}

double average(const std::vector<double>& values)
{
    double sum = 0.0;
    for (const double value : values)
        sum += value;
    return values.empty() ? 0.0 : sum / static_cast<double>(values.size());
}

/// One pixel wide column or one pixel high row of the visible design.
std::vector<Rgba8> readLine(const DocumentState& state, bool vertical, int position)
{
    const Rect rect = vertical ? Rect{position, 0, 1, state.size.height} : Rect{0, position, state.size.width, 1};
    std::vector<Rgba8> line(static_cast<std::size_t>(rect.size().area()));
    compositeStraight(state, rect, line.data(), rect.width);
    return line;
}

/// Measures lines inside the design: `inside` and `expected`.
void measureInside(const DocumentState& state, bool vertical, SeamReport::Direction& direction)
{
    const int across = vertical ? state.size.width : state.size.height;
    const std::vector<Range> ranges = stretches(vertical ? state.size.height : state.size.width);
    std::vector<int> positions;
    const int count = std::min(kInsideLines, across - 1);
    for (int i = 0; i < count; ++i)
        positions.push_back(1 + static_cast<int>(std::int64_t{across - 1} * i / count));
    std::vector<std::vector<double>> profiles(positions.size());
    parallelFor(positions.size(), [&](std::size_t i) {
        const std::vector<Rgba8> before = readLine(state, vertical, positions[i] - 1);
        const std::vector<Rgba8> after = readLine(state, vertical, positions[i]);
        const auto at = [](const std::vector<Rgba8>& line) {
            return [&line](int index) { return line[static_cast<std::size_t>(index)]; };
        };
        profiles[i] = profile(ranges, at(before), at(after));
    });
    std::vector<double> all;
    std::vector<double> contours;
    for (const std::vector<double>& values : profiles) {
        all.insert(all.end(), values.begin(), values.end());
        std::copy_if(values.begin(), values.end(), std::back_inserter(contours), [](double v) { return v > 0.0; });
    }
    direction.inside = average(all);
    // Flat areas say nothing about how strong the design's contours are.
    const double mean = average(contours);
    double variance = 0.0;
    for (const double value : contours)
        variance += (value - mean) * (value - mean);
    if (!contours.empty())
        variance /= static_cast<double>(contours.size());
    direction.expected = mean + std::sqrt(variance);
}

/// A seam in the endless repeat: between `position` - 1 and `position`.
struct SeamLine {
    bool vertical = false;
    int position = 0;
    int length = 0;
};

/// Every seam that differs from the others. All further ones look the same.
std::vector<SeamLine> distinctSeams(const RapportSettings& settings, Size size)
{
    const RepeatShift shift = repeatShift(settings, size);
    // Half steps of an odd length are not the same up and down.
    const bool unevenColumns = settings.shiftMode == RapportShift::HalfDrop && size.height % 2 != 0;
    const bool unevenRows = settings.shiftMode == RapportShift::Brick && size.width % 2 != 0;
    const int height = size.height * (settings.mirrorY && shift.perColumn != 0 ? 2 : 1);
    const int width = size.width * (settings.mirrorX && shift.perRow != 0 ? 2 : 1);
    std::vector<SeamLine> seams{{true, size.width, height}, {false, size.height, width}};
    // With mirroring, right edges meet at one seam and left edges at the next.
    if (settings.mirrorX || unevenColumns)
        seams.push_back({true, 0, height});
    if (settings.mirrorY || unevenRows)
        seams.push_back({false, 0, width});
    return seams;
}

} // namespace

Result<SeamReport> checkSeams(const DocumentState& state, const OperationContext& context)
{
    SeamReport report;
    if (state.size.isEmpty())
        return report;
    const Size size = state.size;
    const RapportLayout layout(state.rapport, size);
    measureInside(state, true, report.vertical);
    if (context.isCancelled())
        return cancelledError();
    measureInside(state, false, report.horizontal);
    if (context.isCancelled())
        return cancelledError();

    const std::vector<Rgba8> left = readLine(state, true, 0);
    const std::vector<Rgba8> right = readLine(state, true, size.width - 1);
    const std::vector<Rgba8> top = readLine(state, false, 0);
    const std::vector<Rgba8> bottom = readLine(state, false, size.height - 1);

    struct Ranked {
        SeamPlace place;
        double excess = 0.0;
    };
    std::vector<Ranked> ranked;
    std::vector<double> averages[2];
    for (const SeamLine& seam : distinctSeams(state.rapport, size)) {
        const SeamReport::Direction& direction = seam.vertical ? report.vertical : report.horizontal;
        const auto side = [&](int offset) {
            return [&, offset](int along) {
                const Point world = seam.vertical ? Point{seam.position + offset, along}
                                                  : Point{along, seam.position + offset};
                const Point pixel = layout.locate(world).pixel;
                if (seam.vertical)
                    return (pixel.x == 0 ? left : right)[static_cast<std::size_t>(pixel.y)];
                return (pixel.y == 0 ? top : bottom)[static_cast<std::size_t>(pixel.x)];
            };
        };
        const std::vector<Range> ranges = stretches(seam.length);
        const std::vector<double> values = profile(ranges, side(-1), side(0));
        averages[seam.vertical ? 0 : 1].push_back(average(values));
        // Neighbouring stretches form one place.
        for (std::size_t i = 0; i < values.size();) {
            if (values[i] <= direction.expected) {
                ++i;
                continue;
            }
            Ranked entry;
            entry.place.vertical = seam.vertical;
            entry.place.start = ranges[i].start;
            for (; i < values.size() && values[i] > direction.expected; ++i) {
                entry.excess += (values[i] - direction.expected) * ranges[i].length;
                entry.place.length += ranges[i].length;
                if (values[i] > entry.place.difference) {
                    entry.place.difference = values[i];
                    const int middle = ranges[i].start + ranges[i].length / 2;
                    entry.place.worst = seam.vertical ? Point{seam.position, middle} : Point{middle, seam.position};
                }
            }
            ranked.push_back(entry);
        }
    }
    report.vertical.seam = average(averages[0]);
    report.horizontal.seam = average(averages[1]);
    std::stable_sort(ranked.begin(), ranked.end(),
                     [](const Ranked& a, const Ranked& b) { return a.excess > b.excess; });
    for (const Ranked& entry : ranked) {
        if (report.places.size() < kMaxSeamPlaces)
            report.places.push_back(entry.place);
        else
            ++report.omitted;
    }
    return report;
}

// ---------------------------------------------------------------- matchEdges

namespace {

/// Thresholds of an 8 x 8 ordered dither, 0..63, each once.
constexpr int ditherThreshold(int x, int y)
{
    int value = 0;
    for (int bit = 0; bit < 3; ++bit) {
        const int a = (x >> bit) & 1;
        const int b = (y >> bit) & 1;
        value = value << 2 | ((a ^ b) << 1 | b);
    }
    return value;
}

/// Strips on both sides of a seam. Row t holds the pixels at position t along
/// the seam, counted away from it.
class SeamStrips {
public:
    SeamStrips(const TileGrid& grid, bool vertical, int width)
        : m_vertical(vertical), m_size(grid.size()), m_length(vertical ? m_size.height : m_size.width)
    {
        for (PixelImage* strip : {&before, &after})
            *strip = PixelImage({width, m_length});
        parallelFor(static_cast<std::size_t>(m_length), [&](std::size_t index) {
            const int t = static_cast<int>(index);
            for (int d = 0; d < width; ++d) {
                const Point a = beforePixel(t, d);
                const Point b = afterPixel(t, d);
                before.row(t)[d] = grid.pixel(a.x, a.y);
                after.row(t)[d] = grid.pixel(b.x, b.y);
            }
        });
    }

    [[nodiscard]] int length() const { return m_length; }
    /// Left of a vertical seam: at the right edge of the design.
    [[nodiscard]] Point beforePixel(int t, int d) const
    {
        return m_vertical ? Point{m_size.width - 1 - d, t} : Point{t, m_size.height - 1 - d};
    }
    [[nodiscard]] Point afterPixel(int t, int d) const { return m_vertical ? Point{d, t} : Point{t, d}; }

    PixelImage before;
    PixelImage after;

private:
    bool m_vertical;
    Size m_size;
    int m_length;
};

/// `shift`: how much further along the seam the design after it lies.
void matchSeam(TileGrid& grid, const MaskGrid* selection, bool vertical, int shift, int width, bool existingOnly)
{
    const int across = vertical ? grid.size().width : grid.size().height;
    width = std::min(width, across / 2); // the strips must not meet
    if (width < 1)
        return;
    SeamStrips strips(grid, vertical, width);
    const SeamStrips original = strips;
    const int length = strips.length();
    for (int t = 0; t < length; ++t) {
        const int partner = (t - shift % length + length) % length;
        // The dither runs inward from both ends of the seam: where the other
        // seams have been matched already, equal pixels stay equal.
        const int along = std::min(t, length - 1 - t);
        for (int d = 0; d < width; ++d) {
            const Rgba8 a = original.before.row(t)[d];
            const Rgba8 b = original.after.row(partner)[d];
            Rgba8& newA = strips.before.row(t)[d];
            Rgba8& newB = strips.after.row(partner)[d];
            // The share of the other side: one half at the seam.
            const double share = 0.5 * (width - d) / width;
            if (existingOnly) {
                // Next to the seam exactly one side takes over the colour of the
                // other, so that both are equal there.
                const double threshold = (ditherThreshold(d & 7, along & 7) + 0.5) / 64.0;
                newA = threshold < share ? b : a;
                newB = threshold > 1.0 - share ? a : b;
            } else {
                const auto coverage = static_cast<std::uint8_t>(std::lround(share * 255.0));
                newA = mixColors(a, b, coverage);
                newB = d == 0 ? newA : mixColors(b, a, coverage);
            }
        }
    }
    const auto write = [&](Point p, Rgba8 before, Rgba8 color) {
        const std::uint8_t covered = selection ? selection->pixel(p.x, p.y) : std::uint8_t{255};
        if (existingOnly ? covered >= 128 : covered == 255)
            grid.setPixel(p.x, p.y, color);
        else if (!existingOnly && covered != 0)
            grid.setPixel(p.x, p.y, mixColors(before, color, covered));
    };
    for (int t = 0; t < length; ++t) {
        for (int d = 0; d < width; ++d) {
            write(strips.beforePixel(t, d), original.before.row(t)[d], strips.before.row(t)[d]);
            write(strips.afterPixel(t, d), original.after.row(t)[d], strips.after.row(t)[d]);
        }
    }
}

} // namespace

Result<DocumentState> matchEdges(DocumentState state, const MatchEdgesOptions& options, const OperationContext& context)
{
    if (const std::optional<std::string> problem = activeLayerProblem(state))
        return Error{ErrorCode::InvalidArgument, *problem};
    if (options.width < 1 || (!options.vertical && !options.horizontal))
        return Error{ErrorCode::InvalidArgument, "Choose at least one direction."};
    const RapportSettings& rapport = state.rapport;
    const RepeatShift shift = repeatShift(rapport, state.size);
    if ((rapport.mirrorX || rapport.mirrorY) && (shift.perColumn != 0 || shift.perRow != 0))
        return Error{ErrorCode::InvalidArgument,
                     "Edges cannot be matched in a repeat that is both mirrored and offset."};

    TileGrid& grid = state.findLayer(state.activeLayer)->pixels;
    // Mirrored edges meet themselves and match already.
    const bool columns = options.vertical && !rapport.mirrorX;
    const bool rows = options.horizontal && !rapport.mirrorY;
    // The straight seams first: what the second pass does along the shifted ones
    // reaches across their corners and keeps them matched.
    const bool rowsFirst = shift.perColumn != 0;
    for (const bool vertical : {!rowsFirst, rowsFirst}) {
        if (context.isCancelled())
            return cancelledError();
        if (vertical ? columns : rows) {
            matchSeam(grid, state.selection.get(), vertical, vertical ? shift.perColumn : shift.perRow, options.width,
                      options.existingColorsOnly);
        }
        context.report(vertical == rowsFirst ? 1.0 : 0.5);
    }
    return state;
}

} // namespace loom
