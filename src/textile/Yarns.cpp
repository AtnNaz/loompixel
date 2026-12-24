#include "textile/Yarns.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <numeric>
#include <utility>

namespace loom {
namespace {

Error invalid(const char* text) { return Error{ErrorCode::InvalidArgument, text}; }

bool accepts(const std::optional<double>& value, double maximum) { return !value || (*value > 0.0 && *value <= maximum); }
bool sameColor(Rgba8 a, Rgba8 b) { return a.r == b.r && a.g == b.g && a.b == b.b; }

// Light adds up linearly, encoded values do not.
double decoded(std::uint8_t value)
{
    const double v = value / 255.0;
    return v <= 0.04045 ? v / 12.92 : std::pow((v + 0.055) / 1.055, 2.4);
}
std::uint8_t encoded(double value)
{
    const double v = std::clamp(value, 0.0, 1.0);
    return static_cast<std::uint8_t>(std::lround(255.0 * (v <= 0.0031308 ? 12.92 * v : 1.055 * std::pow(v, 1.0 / 2.4) - 0.055)));
}

struct Light {
    double r = 0.0;
    double g = 0.0;
    double b = 0.0;

    void add(const Light& other, double weight)
    {
        r += other.r * weight;
        g += other.g * weight;
        b += other.b * weight;
    }
    [[nodiscard]] Rgba8 color(double divisor = 1.0) const { return {encoded(r / divisor), encoded(g / divisor), encoded(b / divisor), 255}; }
};
Light lightOf(Rgba8 c) { return {decoded(c.r), decoded(c.g), decoded(c.b)}; }

double distance(Rgba8 a, Rgba8 b) { return std::hypot(double(a.r) - b.r, double(a.g) - b.g, double(a.b) - b.b); }

template <typename T>
T median(std::vector<T> values)
{
    const auto middle = values.begin() + static_cast<std::ptrdiff_t>(values.size() / 2);
    std::nth_element(values.begin(), middle, values.end());
    return *middle;
}

/// The part of the picture that is looked at, turned if need be so that the yarn
/// runs from left to right.
class Area {
public:
    Area(const YarnScan& scan, const Rect& area, bool turned) : m_scan(scan), m_area(area), m_turned(turned) {}

    [[nodiscard]] int width() const { return m_turned ? m_area.height : m_area.width; }
    [[nodiscard]] int height() const { return m_turned ? m_area.width : m_area.height; }
    [[nodiscard]] Rgba8 at(int x, int y) const
    {
        const int column = m_area.x + (m_turned ? y : x);
        const int row = m_area.y + (m_turned ? x : y);
        return m_scan.pixels[static_cast<std::size_t>(row) * static_cast<std::size_t>(m_scan.width) + static_cast<std::size_t>(column)];
    }

private:
    const YarnScan& m_scan;
    Rect m_area;
    bool m_turned;
};

/// Where the yarn lies in every column.
struct Course {
    struct Run {
        int first = 0;
        int last = -1; ///< before `first`: no yarn here
    };
    std::vector<Run> columns;
    double found = 0.0; ///< share of the columns with yarn, 0..1
};

/// Median colour of the first and last rows, beside the yarn.
Rgba8 backgroundOf(const Area& area)
{
    std::array<std::vector<std::uint8_t>, 3> values;
    const int rows = std::max(1, area.height() / 40);
    for (int row = 0; row < rows; ++row) {
        for (int x = 0; x < area.width(); ++x) {
            for (const int y : {row, area.height() - 1 - row}) {
                const Rgba8 c = area.at(x, y);
                values[0].push_back(c.r);
                values[1].push_back(c.g);
                values[2].push_back(c.b);
            }
        }
    }
    return {median(std::move(values[0])), median(std::move(values[1])), median(std::move(values[2])), 255};
}

/// Otsu's threshold: the one that separates yarn and background best.
double findTolerance(const Area& area, Rgba8 background)
{
    std::array<double, 442> histogram{};
    double total = 0.0;
    double sum = 0.0;
    for (int y = 0; y < area.height(); ++y) {
        for (int x = 0; x < area.width(); ++x) {
            const auto bin = static_cast<std::size_t>(distance(area.at(x, y), background));
            histogram[bin] += 1.0;
            total += 1.0;
            sum += static_cast<double>(bin);
        }
    }
    double below = 0.0;
    double belowSum = 0.0;
    double best = -1.0;
    std::size_t first = 0;
    std::size_t last = 0;
    for (std::size_t bin = 0; bin < histogram.size(); ++bin) {
        below += histogram[bin];
        belowSum += histogram[bin] * static_cast<double>(bin);
        if (below == 0.0 || below == total)
            continue;
        const double difference = belowSum / below - (sum - belowSum) / (total - below);
        const double between = below * (total - below) * difference * difference;
        if (between > best * (1.0 + 1e-9)) {
            best = between;
            first = bin;
        }
        // Between two clear groups every threshold is as good; the middle is safest.
        if (between >= best * (1.0 - 1e-9))
            last = bin;
    }
    return static_cast<double>(first + last) / 2.0 + 1.0;
}

Course follow(const Area& area, Rgba8 background, double tolerance)
{
    Course course;
    course.columns.resize(static_cast<std::size_t>(area.width()));
    double before = area.height() / 2.0;
    int found = 0;
    for (int x = 0; x < area.width(); ++x) {
        // The thickest run counts, and among similar ones the one nearest to the
        // yarn so far. Single hairs beside it do not.
        Course::Run best;
        double bestScore = -std::numeric_limits<double>::max();
        int start = -1;
        int gap = 0;
        const auto finish = [&](int end) {
            const double score = (end - start + 1) - 0.25 * std::abs((start + end) / 2.0 - before);
            if (score > bestScore) {
                bestScore = score;
                best = {start, end};
            }
            start = -1;
        };
        const int bridge = std::max(1, area.height() / 60); // dark grooves between the plies
        for (int y = 0; y < area.height(); ++y) {
            if (distance(area.at(x, y), background) > tolerance) {
                if (start < 0)
                    start = y;
                gap = 0;
            } else if (start >= 0 && ++gap > bridge) {
                finish(y - gap);
                gap = 0;
            }
        }
        if (start >= 0)
            finish(area.height() - 1 - gap);
        course.columns[static_cast<std::size_t>(x)] = best;
        if (best.last >= best.first) {
            before = 0.7 * before + 0.3 * (best.first + best.last) / 2.0;
            ++found;
        }
    }
    course.found = static_cast<double>(found) / area.width();
    return course;
}

/// Mean over neighbouring columns.
std::vector<double> smoothed(const std::vector<double>& values, int radius)
{
    std::vector<double> sums(values.size() + 1, 0.0);
    for (std::size_t i = 0; i < values.size(); ++i)
        sums[i + 1] = sums[i] + values[i];
    std::vector<double> result(values.size());
    const int count = static_cast<int>(values.size());
    for (int i = 0; i < count; ++i) {
        // The same on both sides, so that a slope stays one at the ends.
        const int reach = std::min({radius, i, count - 1 - i});
        result[static_cast<std::size_t>(i)] = (sums[static_cast<std::size_t>(i + reach + 1)] - sums[static_cast<std::size_t>(i - reach)]) / (2 * reach + 1);
    }
    return result;
}

/// Averages down to a size that is not larger.
YarnScan reduced(const YarnScan& source, int width, int height)
{
    YarnScan result{width, height, std::vector<Rgba8>(static_cast<std::size_t>(width) * static_cast<std::size_t>(height))};
    for (int y = 0; y < height; ++y) {
        const double top = static_cast<double>(y) * source.height / height;
        const double bottom = static_cast<double>(y + 1) * source.height / height;
        for (int x = 0; x < width; ++x) {
            const double left = static_cast<double>(x) * source.width / width;
            const double right = static_cast<double>(x + 1) * source.width / width;
            Light sum;
            double weight = 0.0;
            for (int row = static_cast<int>(top); row < std::min(source.height, static_cast<int>(std::ceil(bottom))); ++row) {
                const double high = std::min(bottom, row + 1.0) - std::max(top, static_cast<double>(row));
                for (int column = static_cast<int>(left); column < std::min(source.width, static_cast<int>(std::ceil(right))); ++column) {
                    const double part = high * (std::min(right, column + 1.0) - std::max(left, static_cast<double>(column)));
                    sum.add(lightOf(source.pixels[static_cast<std::size_t>(row) * static_cast<std::size_t>(source.width) + static_cast<std::size_t>(column)]), part);
                    weight += part;
                }
            }
            result.pixels[static_cast<std::size_t>(y) * static_cast<std::size_t>(width) + static_cast<std::size_t>(x)] = sum.color(weight);
        }
    }
    return result;
}

/// Shortens a strip so that its end runs over into its beginning.
YarnScan joined(const YarnScan& strip)
{
    const int width = strip.width;
    const int overlap = std::clamp(width / 8, 1, 64);
    const auto at = [&](int x, int y) { return strip.pixels[static_cast<std::size_t>(y) * static_cast<std::size_t>(width) + static_cast<std::size_t>(x)]; };
    // The place in the last third that looks most like the beginning.
    int cut = width - overlap;
    double best = std::numeric_limits<double>::max();
    for (int from = width - overlap; from >= std::max(overlap, width * 2 / 3); --from) {
        double difference = 0.0;
        for (int y = 0; y < strip.height; ++y) {
            for (int x = 0; x < overlap; ++x) {
                const double d = distance(at(x, y), at(from + x, y));
                difference += d * d;
            }
        }
        if (difference < best) {
            best = difference;
            cut = from;
        }
    }
    YarnScan result{cut, strip.height, std::vector<Rgba8>(static_cast<std::size_t>(cut) * static_cast<std::size_t>(strip.height))};
    for (int y = 0; y < strip.height; ++y) {
        for (int x = 0; x < cut; ++x) {
            Rgba8 color = at(x, y);
            if (x < overlap) {
                // What follows the cut fades into what follows the beginning.
                const double share = (x + 1.0) / (overlap + 1.0);
                Light mixed;
                mixed.add(lightOf(at(cut + x, y)), 1.0 - share);
                mixed.add(lightOf(color), share);
                color = mixed.color();
            }
            result.pixels[static_cast<std::size_t>(y) * static_cast<std::size_t>(cut) + static_cast<std::size_t>(x)] = color;
        }
    }
    return result;
}

} // namespace

Status checkYarn(const YarnSample& yarn)
{
    if (yarn.id.empty() || yarn.id.size() > YarnSample::kMaxText || yarn.name.empty() || yarn.name.size() > YarnSample::kMaxText
        || yarn.material.size() > YarnSample::kMaxText)
        return invalid("The yarn needs a name of at most 100 characters.");
    if (!accepts(yarn.count, YarnSample::kMaxCount) || !accepts(yarn.turns, YarnSample::kMaxTurns) || !accepts(yarn.diameter, YarnSample::kMaxDiameter)
        || yarn.color.a != 255)
        return invalid("A value of the yarn is out of range.");
    if (yarn.texture) {
        const YarnTexture& t = *yarn.texture;
        if (t.width < 1 || t.height < 1 || t.width > YarnTexture::kMaxWidth || t.height > YarnTexture::kMaxHeight || !(t.length > 0.0 && t.length <= 1.0e5)
            || t.pixels.size() != static_cast<std::size_t>(t.width) * static_cast<std::size_t>(t.height)
            || std::any_of(t.pixels.begin(), t.pixels.end(), [](Rgba8 c) { return c.a != 255; }))
            return invalid("The picture of the yarn is not valid.");
    }
    return okStatus();
}

const YarnSample* YarnSet::find(const std::string& id) const
{
    const auto found = std::find_if(yarns.begin(), yarns.end(), [&](const YarnSample& yarn) { return yarn.id == id; });
    return found == yarns.end() ? nullptr : &*found;
}

const YarnLink* YarnSet::linkOf(Rgba8 thread) const
{
    const auto found = std::find_if(links.begin(), links.end(), [&](const YarnLink& link) { return sameColor(link.thread, thread); });
    return found == links.end() ? nullptr : &*found;
}

void YarnSet::link(Rgba8 thread, const YarnSample* yarn, bool dyed)
{
    std::erase_if(links, [&](const YarnLink& link) { return sameColor(link.thread, thread); });
    if (yarn) {
        // The latest version of the yarn holds for the whole design.
        const YarnSample copy = *yarn;
        std::erase_if(yarns, [&](const YarnSample& old) { return old.id == copy.id; });
        links.push_back({{thread.r, thread.g, thread.b, 255}, copy.id, dyed});
        yarns.push_back(copy);
    }
    std::erase_if(yarns, [&](const YarnSample& sample) {
        return std::none_of(links.begin(), links.end(), [&](const YarnLink& link) { return link.yarn == sample.id; });
    });
}

Status checkYarnSet(const YarnSet& set)
{
    if (set.yarns.size() > YarnSet::kMaxYarns || set.links.size() > YarnSet::kMaxLinks)
        return invalid("The design has too many yarns.");
    for (const YarnSample& yarn : set.yarns) {
        if (const Status valid = checkYarn(yarn); !valid)
            return valid;
        if (set.find(yarn.id) != &yarn)
            return invalid("A yarn of the design occurs twice.");
    }
    for (const YarnLink& link : set.links) {
        if (!set.find(link.yarn) || set.linkOf(link.thread) != &link)
            return invalid("The yarns of the threads are not valid.");
    }
    return okStatus();
}

Result<ScannedYarn> scanYarn(const YarnScan& scan, const YarnScanOptions& options, const OperationContext& context)
{
    const Rect area = options.area.intersected({0, 0, scan.width, scan.height});
    if (area.width < 8 || area.height < 8 || scan.pixels.size() != static_cast<std::size_t>(scan.width) * static_cast<std::size_t>(scan.height))
        return invalid("The area is too small.");
    if (!(options.pixelsPerMm >= 0.0) || !(options.tolerance >= 0.0))
        return invalid("A value of the yarn is out of range.");

    // Whichever way the yarn can be followed without a break is its direction.
    std::optional<Area> view;
    Course course;
    double tolerance = 0.0;
    for (const bool turned : {area.height > area.width, area.height <= area.width}) {
        const Area candidate(scan, area, turned);
        const Rgba8 background = backgroundOf(candidate);
        const double limit = options.tolerance > 0.0 ? options.tolerance : findTolerance(candidate, background);
        Course found = follow(candidate, background, limit);
        // A yarn that fills the height is one seen across, or no yarn at all.
        std::vector<int> widths;
        for (const Course::Run& run : found.columns) {
            if (run.last >= run.first)
                widths.push_back(run.last - run.first + 1);
        }
        const bool fits = !widths.empty() && median(widths) < candidate.height() * 9 / 10;
        if (fits && found.found > course.found) {
            course = std::move(found);
            tolerance = limit;
            view.emplace(candidate);
        }
        if (course.found > 0.98)
            break;
        if (context.isCancelled())
            return cancelledError();
    }
    // An even picture has some threshold as well; what it separates is noise.
    if (!view || course.found < 0.8 || tolerance < 6.0)
        return Error{ErrorCode::InvalidArgument,
                     "No yarn was found. It must run through the area from one side to the other, with some background on both sides."};

    // The middle and the width, column by column. Gaps are bridged.
    std::vector<double> middle(course.columns.size());
    std::vector<double> widths;
    double last = -1.0;
    std::size_t open = 0;
    for (std::size_t x = 0; x < middle.size(); ++x) {
        const Course::Run& run = course.columns[x];
        if (run.last < run.first)
            continue;
        const double now = (run.first + run.last) / 2.0;
        for (std::size_t i = open; i < x; ++i)
            middle[i] = last < 0.0 ? now : last + (now - last) * static_cast<double>(i - open + 1) / static_cast<double>(x - open + 1);
        middle[x] = now;
        widths.push_back(run.last - run.first + 1.0);
        last = now;
        open = x + 1;
    }
    std::fill(middle.begin() + static_cast<std::ptrdiff_t>(open), middle.end(), last);
    const double seen = median(widths);
    middle = smoothed(middle, std::max(2, static_cast<int>(std::lround(seen))));

    // The way along the yarn is longer than the picture where it is not level.
    const auto columns = static_cast<int>(middle.size());
    std::vector<double> way(middle.size(), 0.0);
    double slopes = 0.0;
    for (std::size_t x = 1; x < middle.size(); ++x) {
        const double step = std::hypot(1.0, middle[x] - middle[x - 1]);
        way[x] = way[x - 1] + step;
        slopes += 1.0 / step;
    }
    const double thickness = seen * slopes / (columns - 1);
    const int stripWidth = std::max(4, static_cast<int>(std::lround(way.back())));
    const int stripHeight = std::max(2, static_cast<int>(std::lround(thickness)));

    ScannedYarn result;
    result.tolerance = tolerance;
    result.straight = {stripWidth, stripHeight, std::vector<Rgba8>(static_cast<std::size_t>(stripWidth) * static_cast<std::size_t>(stripHeight))};
    std::size_t column = 0;
    Light sum;
    for (int x = 0; x < stripWidth; ++x) {
        const double target = (x + 0.5) * way.back() / stripWidth;
        while (column + 2 < way.size() && way[column + 1] < target)
            ++column;
        const double length = way[column + 1] - way[column];
        const double place = static_cast<double>(column) + (target - way[column]) / length;
        const double slope = middle[column + 1] - middle[column];
        const double middleY = middle[column] + slope * (place - static_cast<double>(column));
        for (int y = 0; y < stripHeight; ++y) {
            const double out = (y + 0.5 - stripHeight / 2.0) / length;
            const int px = std::clamp(static_cast<int>(std::lround(place - slope * out)), 0, columns - 1);
            int py = std::clamp(static_cast<int>(std::lround(middleY + out)), 0, view->height() - 1);
            // Beside an uneven edge the nearest fibre is shown, never the background.
            if (const Course::Run& run = course.columns[static_cast<std::size_t>(px)]; run.last >= run.first) {
                const int inside = run.last - run.first > 4 ? 1 : 0; // edges are mixed with the background
                py = std::clamp(py, run.first + inside, run.last - inside);
            }
            Rgba8 color = view->at(px, py);
            color.a = 255;
            result.straight.pixels[static_cast<std::size_t>(y) * static_cast<std::size_t>(stripWidth) + static_cast<std::size_t>(x)] = color;
            sum.add(lightOf(color), 1.0);
        }
    }
    if (context.isCancelled())
        return cancelledError();
    result.color = sum.color(static_cast<double>(stripWidth) * stripHeight);
    if (options.pixelsPerMm > 0.0)
        result.diameter = thickness / options.pixelsPerMm;

    // One scale for both directions as long as the yarn is not extremely long.
    const double scale = std::min(1.0, static_cast<double>(YarnTexture::kMaxHeight) / stripHeight);
    const int height = std::max(1, static_cast<int>(std::lround(stripHeight * scale)));
    const int used = std::min(stripWidth, static_cast<int>(YarnTexture::kMaxWidth / scale));
    YarnScan part = result.straight;
    if (used < stripWidth) {
        part = {used, stripHeight, {}};
        for (int y = 0; y < stripHeight; ++y) {
            const auto row = result.straight.pixels.begin() + static_cast<std::ptrdiff_t>(y) * stripWidth;
            part.pixels.insert(part.pixels.end(), row, row + used);
        }
    }
    const YarnScan small = reduced(part, std::clamp(static_cast<int>(std::lround(used * scale)), 2, YarnTexture::kMaxWidth), height);
    YarnScan seamless = joined(small);
    result.texture.width = seamless.width;
    result.texture.height = seamless.height;
    result.texture.pixels = std::move(seamless.pixels);
    if (options.pixelsPerMm > 0.0)
        result.texture.length = static_cast<double>(seamless.width) / small.width * used / options.pixelsPerMm;
    return result;
}

} // namespace loom
