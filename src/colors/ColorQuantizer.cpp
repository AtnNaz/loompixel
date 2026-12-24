#include "colors/ColorQuantizer.h"

#include "colors/ColorScience.h"
#include "core/Parallel.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <numeric>
#include <utility>

namespace loom {
namespace {

/// Clustering works on at most this many points. Photographs have millions of
/// colours; neighbouring ones are then taken together first.
constexpr std::size_t kMaxPoints = 32768;
constexpr int kMaxIterations = 40;

using Vector3 = std::array<double, 3>;

double squaredDistance(const Vector3& x, const Vector3& y)
{
    const double a = x[0] - y[0];
    const double b = x[1] - y[1];
    const double c = x[2] - y[2];
    return a * a + b * b + c * c;
}

Vector3 labVector(Rgba8 color)
{
    const Lab lab = toLab(color);
    return {lab.l, lab.a, lab.b};
}
Vector3 rgbVector(Rgba8 color) { return {double(color.r), double(color.g), double(color.b)}; }

struct Sample {
    Vector3 position{};
    double weight = 0.0;
};

/// The colours, or cells of the RGB cube when there are too many of them.
struct PointSet {
    std::vector<Sample> points;
    std::vector<std::uint32_t> pointOf; ///< by input colour
};

PointSet makePoints(const std::vector<ColorCount>& colors, const std::vector<Vector3>& positions)
{
    PointSet set;
    set.pointOf.resize(colors.size());
    if (colors.size() <= kMaxPoints) {
        set.points.resize(colors.size());
        for (std::size_t i = 0; i < colors.size(); ++i) {
            set.points[i] = {positions[i], double(colors[i].pixels)};
            set.pointOf[i] = static_cast<std::uint32_t>(i);
        }
        return set;
    }
    constexpr std::uint32_t none = std::numeric_limits<std::uint32_t>::max();
    std::vector<std::uint32_t> cells(kMaxPoints, none);
    for (std::size_t i = 0; i < colors.size(); ++i) {
        const Rgba8 c = colors[i].color;
        std::uint32_t& cell = cells[static_cast<std::size_t>((c.r >> 3) << 10 | (c.g >> 3) << 5 | c.b >> 3)];
        if (cell == none) {
            cell = static_cast<std::uint32_t>(set.points.size());
            set.points.emplace_back();
        }
        Sample& point = set.points[cell];
        const double weight = double(colors[i].pixels);
        point.weight += weight;
        for (std::size_t axis = 0; axis < 3; ++axis)
            point.position[axis] += positions[i][axis] * weight;
        set.pointOf[i] = cell;
    }
    for (Sample& point : set.points) {
        for (double& v : point.position)
            v /= std::max(point.weight, 1.0);
    }
    return set;
}

/// Group of every point.
using Groups = std::vector<std::uint32_t>;

Groups medianCut(const std::vector<Sample>& points, std::size_t count)
{
    struct Box {
        std::vector<std::uint32_t> members;
        std::size_t axis = 0;
        double error = 0.0; ///< spread along the axis, weighted; 0 if it cannot be split
    };
    const auto measure = [&](Box& box) {
        Vector3 sum{};
        Vector3 squares{};
        double weight = 0.0;
        for (const std::uint32_t i : box.members) {
            for (std::size_t axis = 0; axis < 3; ++axis) {
                const double v = points[i].position[axis];
                sum[axis] += v * points[i].weight;
                squares[axis] += v * v * points[i].weight;
            }
            weight += points[i].weight;
        }
        box.error = 0.0;
        for (std::size_t axis = 0; axis < 3 && box.members.size() > 1; ++axis) {
            const double spread = squares[axis] - sum[axis] * sum[axis] / weight;
            if (spread > box.error) {
                box.error = spread;
                box.axis = axis;
            }
        }
    };

    std::vector<Box> boxes(1);
    boxes[0].members.resize(points.size());
    std::iota(boxes[0].members.begin(), boxes[0].members.end(), 0U);
    measure(boxes[0]);
    while (boxes.size() < count) {
        const auto widest = std::max_element(boxes.begin(), boxes.end(),
                                             [](const Box& x, const Box& y) { return x.error < y.error; });
        if (widest->error <= 0.0)
            break;
        std::vector<std::uint32_t>& members = widest->members;
        const std::size_t axis = widest->axis;
        std::sort(members.begin(), members.end(), [&](std::uint32_t x, std::uint32_t y) {
            const double vx = points[x].position[axis];
            const double vy = points[y].position[axis];
            return vx != vy ? vx < vy : x < y;
        });
        const double total = std::accumulate(members.begin(), members.end(), 0.0,
                                             [&](double w, std::uint32_t i) { return w + points[i].weight; });
        // Cut at the weighted median, leaving at least one member on each side.
        std::size_t cut = 0;
        double left = 0.0;
        while (cut + 1 < members.size() && (cut == 0 || left + points[members[cut]].weight / 2.0 < total / 2.0))
            left += points[members[cut++]].weight;
        Box upper;
        upper.members.assign(members.begin() + static_cast<std::ptrdiff_t>(cut), members.end());
        members.resize(cut);
        measure(*widest);
        measure(upper);
        boxes.push_back(std::move(upper));
    }

    Groups groups(points.size());
    for (std::size_t box = 0; box < boxes.size(); ++box) {
        for (const std::uint32_t i : boxes[box].members)
            groups[i] = static_cast<std::uint32_t>(box);
    }
    return groups;
}

/// Lloyd's algorithm. The first centres are `fixed` and never move.
Groups kMeans(const std::vector<Sample>& points, std::size_t count, const std::vector<Vector3>& fixed,
              const std::function<bool()>& cancelled)
{
    std::vector<Vector3> centers = fixed;
    std::vector<double> distance(points.size(), std::numeric_limits<double>::infinity());
    Groups groups(points.size(), 0);
    const auto offer = [&](std::size_t center) {
        for (std::size_t i = 0; i < points.size(); ++i) {
            if (const double d = squaredDistance(points[i].position, centers[center]); d < distance[i]) {
                distance[i] = d;
                groups[i] = static_cast<std::uint32_t>(center);
            }
        }
    };
    /// The point that contributes most to the total error.
    const auto worst = [&] {
        std::size_t best = 0;
        double error = 0.0;
        for (std::size_t i = 0; i < points.size(); ++i) {
            if (const double e = distance[i] * points[i].weight; e > error) {
                error = e;
                best = i;
            }
        }
        return std::pair{best, error};
    };

    // A deterministic k-means++: start with the most frequent colour, then add
    // the worst represented one each time.
    for (std::size_t i = 0; i < centers.size(); ++i)
        offer(i);
    if (centers.empty()) {
        centers.push_back(std::max_element(points.begin(), points.end(), [](const Sample& x, const Sample& y) {
                              return x.weight < y.weight;
                          })->position);
        offer(0);
    }
    while (centers.size() < count) {
        const auto [point, error] = worst();
        if (error <= 0.0)
            break;
        centers.push_back(points[point].position);
        offer(centers.size() - 1);
    }

    constexpr std::size_t chunk = 2048;
    for (int iteration = 0; iteration < kMaxIterations; ++iteration) {
        if (cancelled && cancelled())
            break;
        std::vector<Vector3> sums(centers.size());
        std::vector<double> weights(centers.size(), 0.0);
        for (std::size_t i = 0; i < points.size(); ++i) {
            weights[groups[i]] += points[i].weight;
            for (std::size_t axis = 0; axis < 3; ++axis)
                sums[groups[i]][axis] += points[i].position[axis] * points[i].weight;
        }
        double moved = 0.0;
        for (std::size_t c = fixed.size(); c < centers.size(); ++c) {
            Vector3 next = centers[c];
            if (weights[c] > 0.0) {
                for (std::size_t axis = 0; axis < 3; ++axis)
                    next[axis] = sums[c][axis] / weights[c];
            } else {
                // An empty group is of use where the error is largest.
                const auto [point, error] = worst();
                if (error <= 0.0)
                    continue;
                next = points[point].position;
                distance[point] = 0.0;
            }
            moved = std::max(moved, squaredDistance(next, centers[c]));
            centers[c] = next;
        }
        if (moved < 1.0e-4)
            break;
        parallelFor((points.size() + chunk - 1) / chunk, [&](std::size_t task) {
            const std::size_t end = std::min(points.size(), (task + 1) * chunk);
            for (std::size_t i = task * chunk; i < end; ++i) {
                distance[i] = std::numeric_limits<double>::infinity();
                for (std::size_t c = 0; c < centers.size(); ++c) {
                    if (const double d = squaredDistance(points[i].position, centers[c]); d < distance[i]) {
                        distance[i] = d;
                        groups[i] = static_cast<std::uint32_t>(c);
                    }
                }
            }
        });
    }
    return groups;
}

/// Joins groups until `count` are left. The first `fixed` groups keep their places and
/// are not joined with each other. Two groups are joined early if they look alike or if
/// one of them is hardly there: size counts, but far less than in k-means, where it
/// makes two of one noisy area before it notices a small one of another colour.
Groups joined(const std::vector<Sample>& points, Groups groups, std::size_t count, const std::vector<Vector3>& fixed)
{
    const std::size_t before = static_cast<std::size_t>(*std::max_element(groups.begin(), groups.end())) + 1;
    std::vector<Sample> centers(std::max(before, fixed.size()));
    double total = 0.0;
    for (std::size_t i = 0; i < points.size(); ++i) {
        Sample& center = centers[groups[i]];
        center.weight += points[i].weight;
        total += points[i].weight;
        for (std::size_t axis = 0; axis < 3; ++axis)
            center.position[axis] += points[i].position[axis] * points[i].weight;
    }
    std::vector<std::size_t> target(centers.size());
    std::iota(target.begin(), target.end(), std::size_t{0});
    std::vector<std::size_t> alive;
    for (std::size_t c = 0; c < centers.size(); ++c) {
        for (double& v : centers[c].position)
            v /= std::max(centers[c].weight, 1.0);
        if (c < fixed.size())
            centers[c].position = fixed[c];
        if (c < fixed.size() || centers[c].weight > 0.0)
            alive.push_back(c);
    }
    while (alive.size() > count) {
        double least = std::numeric_limits<double>::infinity();
        std::pair<std::size_t, std::size_t> pair{0, 0};
        for (std::size_t i = 0; i < alive.size(); ++i) {
            for (std::size_t j = i + 1; j < alive.size(); ++j) {
                if (alive[j] < fixed.size())
                    continue; // both are fixed
                const Sample& a = centers[alive[i]];
                const Sample& b = centers[alive[j]];
                const double share = (alive[i] < fixed.size() ? b.weight : std::min(a.weight, b.weight)) / total;
                const double cost = squaredDistance(a.position, b.position) * std::sqrt(share);
                if (cost < least) {
                    least = cost;
                    pair = {i, j};
                }
            }
        }
        if (!std::isfinite(least))
            break;
        Sample& into = centers[alive[pair.first]];
        const Sample& from = centers[alive[pair.second]];
        const double weight = into.weight + from.weight;
        if (alive[pair.first] >= fixed.size()) {
            for (std::size_t axis = 0; axis < 3; ++axis)
                into.position[axis] = (into.position[axis] * into.weight + from.position[axis] * from.weight) / weight;
        }
        into.weight = weight;
        target[alive[pair.second]] = alive[pair.first];
        alive.erase(alive.begin() + static_cast<std::ptrdiff_t>(pair.second));
    }
    for (std::uint32_t& group : groups) {
        std::size_t place = group;
        while (target[place] != place)
            place = target[place];
        group = static_cast<std::uint32_t>(place);
    }
    return groups;
}

struct Representative {
    Rgba8 color;
    std::uint64_t pixels = 0;
};

/// One colour per non-empty group.
std::vector<Representative> representatives(const std::vector<ColorCount>& colors, const std::vector<Vector3>& positions,
                                            const PointSet& set, const Groups& groups, const QuantizeRequest& request)
{
    struct Group {
        Vector3 sum{};
        std::uint64_t pixels = 0;
        std::size_t largest = 0;
        std::size_t nearest = 0;
        double nearestDistance = std::numeric_limits<double>::infinity();
        bool used = false;
    };
    std::vector<Group> all(static_cast<std::size_t>(*std::max_element(groups.begin(), groups.end())) + 1);
    const auto groupOf = [&](std::size_t color) -> Group& { return all[groups[set.pointOf[color]]]; };
    for (std::size_t i = 0; i < colors.size(); ++i) {
        Group& group = groupOf(i);
        for (std::size_t axis = 0; axis < 3; ++axis)
            group.sum[axis] += positions[i][axis] * double(colors[i].pixels);
        group.pixels += colors[i].pixels;
        if (!group.used || colors[i].pixels > colors[group.largest].pixels)
            group.largest = i;
        group.used = true;
    }
    for (Group& group : all) {
        for (double& v : group.sum)
            v /= std::max(double(group.pixels), 1.0);
    }
    for (std::size_t i = 0; i < colors.size(); ++i) {
        Group& group = groupOf(i);
        if (const double d = squaredDistance(positions[i], group.sum); d < group.nearestDistance) {
            group.nearestDistance = d;
            group.nearest = i;
        }
    }

    std::vector<Representative> result;
    for (const Group& group : all) {
        if (!group.used)
            continue;
        Rgba8 color;
        if (request.existingColorsOnly) {
            // A yarn colour with its soft edges: the yarn colour is meant.
            const bool dominated = colors[group.largest].pixels >= group.pixels - colors[group.largest].pixels;
            color = colors[dominated ? group.largest : group.nearest].color;
        } else if (request.method != QuantizeMethod::MedianCut) {
            color = fromLab({group.sum[0], group.sum[1], group.sum[2]});
        } else {
            const auto byte = [](double v) { return static_cast<std::uint8_t>(std::lround(std::clamp(v, 0.0, 255.0))); };
            color = {byte(group.sum[0]), byte(group.sum[1]), byte(group.sum[2]), 255};
        }
        result.push_back({color, group.pixels});
    }
    std::stable_sort(result.begin(), result.end(),
                     [](const Representative& x, const Representative& y) { return x.pixels > y.pixels; });
    return result;
}

/// Makes every colour opaque and adds up those that become equal.
void joinAlphas(std::vector<ColorCount>& colors)
{
    for (ColorCount& entry : colors)
        entry.color.a = 255;
    const auto key = [](Rgba8 c) { return static_cast<std::uint32_t>(c.r << 16 | c.g << 8 | c.b); };
    std::sort(colors.begin(), colors.end(),
              [&](const ColorCount& x, const ColorCount& y) { return key(x.color) < key(y.color); });
    std::size_t kept = 0;
    for (std::size_t i = 1; i < colors.size(); ++i) {
        if (colors[i].color == colors[kept].color)
            colors[kept].pixels += colors[i].pixels;
        else
            colors[++kept] = colors[i];
    }
    colors.resize(kept + 1);
}

} // namespace

std::vector<Rgba8> quantize(const std::vector<ColorCount>& input, const QuantizeRequest& request)
{
    std::vector<Rgba8> result;
    const auto append = [&](Rgba8 color) {
        color.a = 255;
        if (result.size() < request.count && std::find(result.begin(), result.end(), color) == result.end())
            result.push_back(color);
    };
    for (const Rgba8 color : request.locked)
        append(color);
    const std::size_t lockedCount = result.size();
    const std::size_t wanted = request.count - lockedCount;
    if (wanted == 0 || input.empty())
        return result;

    // The same colour may come with several alpha values. Otherwise there is
    // nothing to join, and sorting millions of colours would take a while.
    std::vector<ColorCount> colors = input;
    const bool allOpaque
        = std::all_of(input.begin(), input.end(), [](const ColorCount& entry) { return entry.color.a == 255; });
    if (!allOpaque)
        joinAlphas(colors);
    const auto isNew = [&](const ColorCount& entry) {
        return std::find(result.begin(), result.end(), entry.color) == result.end();
    };
    if (std::cmp_less_equal(std::count_if(colors.begin(), colors.end(), isNew), wanted)) {
        std::stable_sort(colors.begin(), colors.end(),
                         [](const ColorCount& x, const ColorCount& y) { return x.pixels > y.pixels; });
        for (const ColorCount& entry : colors)
            append(entry.color);
        return result;
    }

    const bool lab = request.method != QuantizeMethod::MedianCut;
    std::vector<Vector3> positions(colors.size());
    constexpr std::size_t chunk = 8192;
    parallelFor((colors.size() + chunk - 1) / chunk, [&](std::size_t task) {
        const std::size_t end = std::min(colors.size(), (task + 1) * chunk);
        for (std::size_t i = task * chunk; i < end; ++i)
            positions[i] = lab ? labVector(colors[i].color) : rgbVector(colors[i].color);
    });
    const PointSet set = makePoints(colors, positions);

    if (lab) {
        std::vector<Vector3> fixed;
        for (const Rgba8 color : result)
            fixed.push_back(labVector(color));
        // First many small groups, then those that hardly differ are joined.
        constexpr std::size_t kFineGroups = 96;
        const bool distinct = request.method == QuantizeMethod::Distinct;
        Groups groups = kMeans(set.points, distinct ? std::max(kFineGroups, 2 * request.count) : request.count, fixed, request.cancelled);
        if (distinct && !(request.cancelled && request.cancelled()))
            groups = joined(set.points, std::move(groups), request.count, fixed);
        if (request.cancelled && request.cancelled())
            return {};
        // Groups around a locked colour are represented by that colour.
        std::vector<ColorCount> free;
        std::vector<Vector3> freePositions;
        PointSet freeSet{{}, {}};
        for (std::size_t i = 0; i < colors.size(); ++i) {
            if (groups[set.pointOf[i]] < lockedCount)
                continue;
            free.push_back(colors[i]);
            freePositions.push_back(positions[i]);
            freeSet.pointOf.push_back(set.pointOf[i]);
        }
        if (!free.empty()) {
            for (const Representative& group : representatives(free, freePositions, freeSet, groups, request))
                append(group.color);
        }
        return result;
    }

    std::vector<Representative> groups
        = representatives(colors, positions, set, medianCut(set.points, request.count), request);
    if (request.cancelled && request.cancelled())
        return {};
    // Each locked colour takes the place of the group most similar to it.
    for (std::size_t i = 0; i < lockedCount && !groups.empty(); ++i) {
        const Vector3 locked = rgbVector(result[i]);
        groups.erase(std::min_element(groups.begin(), groups.end(), [&](const Representative& x, const Representative& y) {
            return squaredDistance(rgbVector(x.color), locked) < squaredDistance(rgbVector(y.color), locked);
        }));
    }
    for (const Representative& group : groups)
        append(group.color);
    return result;
}

} // namespace loom
