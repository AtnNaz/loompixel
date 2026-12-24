#include "pattern_fill/Structures.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace loom {
namespace {

double fraction(double value) { return value - std::floor(value); }

/// Number of the band that `position` (0..1) falls into.
int band(double position, int bands) { return std::clamp(static_cast<int>(position * bands), 0, bands - 1); }

/// A colour other than the ground, if there is one.
int figure(int number, int colors) { return colors < 2 ? 0 : 1 + number % (colors - 1); }

/// Whether a position (0..1) across a strip lies in the joint around it.
bool inJoint(double across, double joint) { return across < joint / 2.0 || across >= 1.0 - joint / 2.0; }

int herringbone(double u, double v, double joint, int colors)
{
    // Bricks of 2 x 1 units on a 4 x 4 grid; each row starts one unit later.
    const double x = u * 4.0;
    const double y = v * 4.0;
    const int column = std::min(static_cast<int>(x), 3);
    const int row = std::min(static_cast<int>(y), 3);
    const double inColumn = x - column;
    const double inRow = y - row;
    const int phase = (column - row + 4) % 4;
    const bool lying = phase < 2;
    const double along = (lying ? inColumn + phase : inRow + (3 - phase)) / 2.0;
    const double across = lying ? inRow : inColumn;
    // The joint has the same width on all sides of a brick.
    if (inJoint(across, joint) || inJoint(along, joint / 2.0))
        return 0;
    return figure(lying ? 0 : 1, colors);
}

int scales(double u, double v, double weight, int colors)
{
    // Discs in rows half a cell apart. As on a roof, every row covers the top of
    // the one below, so the first disc found from above is the visible one.
    constexpr double kRadius = 0.5;
    for (int row = -1; row <= 2; ++row) {
        const double dy = v - row * 0.5;
        const double dx = fraction(u + (row % 2 == 0 ? 0.5 : 0.0)) - 0.5;
        const double distance = std::hypot(dx, dy) / kRadius;
        if (distance > 1.0)
            continue;
        const double inner = 1.0 - weight * 0.5;
        if (distance >= inner)
            return 0;
        return colors < 2 ? 0 : 1 + band(distance / inner, colors - 1);
    }
    return 0;
}

} // namespace

const std::vector<StructureInfo>& structureLibrary()
{
    static const std::vector<StructureInfo> library{
        {Structure::Stripes, "stripes", "Stripes"},
        {Structure::Checks, "checks", "Checks"},
        {Structure::Diagonal, "diagonal", "Diagonal stripes"},
        {Structure::Grid, "grid", "Grid lines"},
        {Structure::Dots, "dots", "Dots"},
        {Structure::Diamonds, "diamonds", "Diamonds"},
        {Structure::Zigzag, "zigzag", "Zigzag"},
        {Structure::Waves, "waves", "Waves"},
        {Structure::Bricks, "bricks", "Bricks"},
        {Structure::Herringbone, "herringbone", "Herringbone"},
        {Structure::Basket, "basket", "Basket"},
        {Structure::Scales, "scales", "Scales"},
    };
    return library;
}

int structureColor(Structure structure, double u, double v, double weight, int colors)
{
    switch (structure) {
    case Structure::Stripes: return band(u, colors);
    case Structure::Checks: return (band(u, colors) + band(v, colors)) % colors;
    case Structure::Diagonal: return band(fraction(u + v), colors);
    case Structure::Grid:
        if (u < weight && v < weight)
            return figure(1, colors);
        return u < weight || v < weight ? figure(0, colors) : 0;
    case Structure::Dots: {
        // One dot in the middle, one on the corners. They touch at weight 1.
        const double radius = weight * std::numbers::sqrt2 / 4.0;
        if (std::hypot(u - 0.5, v - 0.5) < radius)
            return figure(0, colors);
        const double cornerX = std::min(u, 1.0 - u);
        const double cornerY = std::min(v, 1.0 - v);
        return std::hypot(cornerX, cornerY) < radius ? figure(1, colors) : 0;
    }
    case Structure::Diamonds: {
        const double distance = std::abs(u - 0.5) + std::abs(v - 0.5); // 0..1
        if (distance >= weight)
            return 0;
        return colors < 2 ? 0 : colors - 1 - band(distance / weight, colors - 1);
    }
    case Structure::Zigzag: return band(fraction(v + std::abs(u - 0.5)), colors);
    case Structure::Waves:
        return band(fraction(v + 0.25 * weight * std::sin(2.0 * std::numbers::pi * u)), colors);
    case Structure::Bricks: {
        const int course = band(v, 2);
        const double along = fraction(u + (course == 0 ? 0.0 : 0.5));
        const double across = fraction(v * 2.0);
        const double joint = weight * 0.5;
        return inJoint(across, joint) || inJoint(along, joint / 2.0) ? 0 : figure(course, colors);
    }
    case Structure::Herringbone: return herringbone(u, v, weight * 0.5, colors);
    case Structure::Basket: {
        // Blocks of three strands, lying and standing by turns.
        const bool lying = band(u, 2) == band(v, 2);
        const double across = fraction((lying ? v : u) * 6.0);
        return inJoint(across, weight * 0.8) ? 0 : figure(lying ? 0 : 1, colors);
    }
    case Structure::Scales: return scales(u, v, weight, colors);
    }
    return 0;
}

} // namespace loom
