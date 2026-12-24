#include "simulation/Relief.h"

#include "simulation/Noise.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace loom::simulation {
namespace {

constexpr double kRadians = std::numbers::pi / 180.0;
/// Rods thinner than this would fall between the samples.
constexpr float kSmallestRadius = 0.62F;

} // namespace

Relief::Relief(const Rect& samples, double samplesPerMm) : area(samples), scale(samplesPerMm)
{
    const auto count = static_cast<std::size_t>(samples.size().area());
    height.assign(count, kNothing);
    normalX.assign(count, 0.0F);
    normalY.assign(count, 0.0F);
    tangentX.assign(count, 0.0F);
    tangentY.assign(count, 0.0F);
    albedo.resize(count);
}

void Relief::computeNormals()
{
    const auto perSample = static_cast<float>(scale * 0.5);
    for (int y = area.top(); y < area.bottom(); ++y) {
        for (int x = area.left(); x < area.right(); ++x) {
            const std::size_t i = index(x, y);
            const float here = height[i];
            if (here <= kNothing)
                continue;
            const auto neighbour = [&](int nx, int ny) {
                nx = std::clamp(nx, area.left(), area.right() - 1);
                ny = std::clamp(ny, area.top(), area.bottom() - 1);
                const float z = height[index(nx, ny)];
                return z <= kNothing ? here : z;
            };
            // At the step from one yarn to the next the slope means nothing.
            const auto limit = [](float slope) { return std::clamp(slope, -2.5F, 2.5F); };
            const float dx = limit((neighbour(x + 1, y) - neighbour(x - 1, y)) * perSample);
            const float dy = limit((neighbour(x, y + 1) - neighbour(x, y - 1)) * perSample);
            const float inverse = 1.0F / std::sqrt(dx * dx + dy * dy + 1.0F);
            normalX[i] = -dx * inverse;
            normalY[i] = -dy * inverse;
        }
    }
}

std::array<float, 2> Geometry::patchAt(double x, double y) const
{
    if (uniformPatch)
        return patch;
    if (settings.construction == Construction::FlatWeave || settings.material.unevenness <= 0.0)
        return {};
    // Two sizes of patches, stretched along the pile as brushing leaves them.
    const auto seed = static_cast<std::uint32_t>(settings.seed);
    const auto field = [&](std::uint32_t salt) {
        const std::uint32_t s = hashOf(seed, salt, 0x51ED27U);
        return std::clamp(1.1F * noise2(s, x / 70.0 + 0.31, y / 110.0 + 0.77)
                              + 0.5F * noise2(s + 1U, x / 19.0 + 0.13, y / 27.0 + 0.59),
                          -1.0F, 1.0F);
    };
    return {field(1), field(2)};
}

float Geometry::patchStrength() const { return static_cast<float>(settings.material.unevenness) * 0.6F; }

Geometry makeGeometry(const Settings& wanted, double pixelPitchX, double pixelPitchY)
{
    Geometry g;
    g.settings = sanitized(wanted);
    g.weave = weaveFor(g.settings.weave);
    g.pitchX = pixelPitchX / g.settings.density;
    g.pitchY = pixelPitchY / g.settings.density;
    g.unit = static_cast<float>(std::min(g.pitchX, g.pitchY));
    const auto pile = static_cast<float>(g.settings.material.pileHeight);
    // Deeper down nothing can be seen between dense tufts.
    g.depth = g.settings.construction == Construction::FlatWeave ? g.unit : std::min(pile, 1.8F * g.unit);
    if (g.settings.construction != Construction::FlatWeave) {
        const double slope = std::tan(g.settings.material.lean * kRadians);
        const double angle = g.settings.pileDirection * kRadians;
        g.lean = {static_cast<float>(std::sin(angle) * slope), static_cast<float>(-std::cos(angle) * slope)};
    }
    return g;
}

Rect cellsFor(const Geometry& g, const Rect& samples, double samplesPerMm)
{
    // How far a tuft can show beyond its own cell: the spread of its tips plus the
    // sideways way of its strands, the largest that drawCutPile() can produce.
    double reach = 2.0 / samplesPerMm;
    if (g.settings.construction == Construction::CutPile)
        reach += g.depth * (std::hypot(g.lean[0], g.lean[1]) + g.patchStrength() + 0.16 + 0.9);
    const auto first = [&](int sample, double pitch) {
        return static_cast<int>(std::floor((sample / samplesPerMm - reach) / pitch - 1.0));
    };
    const auto last = [&](int sample, double pitch) {
        return static_cast<int>(std::floor((sample / samplesPerMm + reach) / pitch + 1.0));
    };
    return Rect::fromEdges(first(samples.left(), g.pitchX), first(samples.top(), g.pitchY),
                           last(samples.right(), g.pitchX) + 1, last(samples.bottom(), g.pitchY) + 1);
}

void buildRelief(const Geometry& geometry, const Cells& cells, Relief& relief)
{
    switch (geometry.settings.construction) {
    case Construction::CutPile:
        if (cells.hasLoops)
            drawLoopPile(geometry, cells, relief);
        drawCutPile(geometry, cells, relief);
        break;
    case Construction::LoopPile: drawLoopPile(geometry, cells, relief); break;
    case Construction::FlatWeave: drawFlatWeave(geometry, cells, relief); break;
    }
}

Anchor::Anchor(double x, double y, double samplesPerMm)
{
    const double sx = x * samplesPerMm;
    const double sy = y * samplesPerMm;
    sampleX = static_cast<int>(std::floor(sx));
    sampleY = static_cast<int>(std::floor(sy));
    // Samples lie in the middle of their square.
    offsetX = static_cast<float>(sx - sampleX) - 0.5F;
    offsetY = static_cast<float>(sy - sampleY) - 0.5F;
}

void drawRod(Relief& relief, const Anchor& anchor, const Rod& rod)
{
    const auto scale = static_cast<float>(relief.scale);
    const float ax = rod.top[0] * scale + anchor.offsetX;
    const float ay = rod.top[1] * scale + anchor.offsetY;
    const float bx = rod.bottom[0] * scale + anchor.offsetX;
    const float by = rod.bottom[1] * scale + anchor.offsetY;
    const float radius = std::max(kSmallestRadius, rod.radius * scale);
    const int left = std::max(relief.area.left(), anchor.sampleX + static_cast<int>(std::ceil(std::min(ax, bx) - radius)));
    const int right = std::min(relief.area.right() - 1, anchor.sampleX + static_cast<int>(std::floor(std::max(ax, bx) + radius)));
    const int top = std::max(relief.area.top(), anchor.sampleY + static_cast<int>(std::ceil(std::min(ay, by) - radius)));
    const int bottom = std::min(relief.area.bottom() - 1, anchor.sampleY + static_cast<int>(std::floor(std::max(ay, by) + radius)));
    if (left > right || top > bottom)
        return;

    const float dx = bx - ax;
    const float dy = by - ay;
    const float dz = rod.bottom[2] - rod.top[2];
    const float lengthSquared = dx * dx + dy * dy;
    const float perLength = lengthSquared > 1.0e-9F ? 1.0F / lengthSquared : 0.0F;
    const float radiusSquared = radius * radius;
    const float perRadius = 1.0F / radius;
    const float cap = std::max(rod.radius, radius / scale);
    // From the root to the tip, so that z is positive.
    float tx = -dx / scale;
    float ty = -dy / scale;
    const float inverse = 1.0F / std::sqrt(tx * tx + ty * ty + dz * dz + 1.0e-12F);
    tx *= inverse;
    ty *= inverse;

    for (int y = top; y <= bottom; ++y) {
        const float py = static_cast<float>(y - anchor.sampleY) - ay;
        std::size_t i = relief.index(left, y);
        for (int x = left; x <= right; ++x, ++i) {
            const float px = static_cast<float>(x - anchor.sampleX) - ax;
            const float t = std::clamp((px * dx + py * dy) * perLength, 0.0F, 1.0F);
            const float ox = px - t * dx;
            const float oy = py - t * dy;
            const float distance = ox * ox + oy * oy;
            if (distance >= radiusSquared)
                continue;
            const float up = std::sqrt(1.0F - distance / radiusSquared);
            const float z = rod.top[2] + dz * t + cap * up;
            if (z <= relief.height[i])
                continue;
            relief.height[i] = z;
            const float nx = ox * perRadius + rod.bulge[0];
            const float ny = oy * perRadius + rod.bulge[1];
            const float n = 1.0F / std::sqrt(nx * nx + ny * ny + (up + 0.35F) * (up + 0.35F));
            relief.normalX[i] = nx * n;
            relief.normalY[i] = ny * n;
            relief.tangentX[i] = tx;
            relief.tangentY[i] = ty;
            relief.albedo[i] = rod.color;
        }
    }
}

} // namespace loom::simulation
