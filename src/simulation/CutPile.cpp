#include "simulation/Noise.h"
#include "simulation/Relief.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numbers>

namespace loom::simulation {

int strandCount(double samplesPerTuft)
{
    // Real tufts have hundreds of fibres. Each strand stands for as many as
    // cannot be told apart at this size.
    if (samplesPerTuft < 9.0)
        return 14;
    if (samplesPerTuft < 20.0)
        return 34;
    return samplesPerTuft < 60.0 ? 100 : 280;
}

void drawCutPile(const Geometry& g, const Cells& cells, Relief& relief)
{
    const Material& m = g.settings.material;
    const auto noise = static_cast<float>(m.fibreNoise);
    const auto twist = static_cast<float>(m.twist);
    const auto variation = static_cast<float>(m.colorVariation);
    const auto thickness = static_cast<float>(m.yarnThickness);
    const int strands = strandCount(g.unit * relief.scale);
    const float perStrand = 1.0F / static_cast<float>(strands);
    // Loose yarn blooms at the tip until it meets its neighbours.
    const float open = 0.5F * thickness * (1.22F - 0.24F * twist);
    const float closed = 0.5F * thickness * 0.85F;
    const auto pitchX = static_cast<float>(g.pitchX);
    const auto pitchY = static_cast<float>(g.pitchY);
    const float strandRadius = 0.5F * g.unit * thickness * std::sqrt((strands < 50 ? 1.25F : 0.85F) * perStrand);
    const float depth = g.depth;
    const float patchStrength = g.patchStrength();
    constexpr float kGoldenAngle = 2.3999632F;

    for (int row = cells.area.top(); row < cells.area.bottom(); ++row) {
        for (int column = cells.area.left(); column < cells.area.right(); ++column) {
            const Cells::Cell& cell = cells.at(column, row);
            if (!cell.present || cell.loop || cell.bare)
                continue;
            const double x = (column + 0.5) * g.pitchX;
            const double y = (row + 0.5) * g.pitchY;
            const Anchor anchor(x, y, relief.scale);
            Random random(hashOf(column, row, static_cast<std::uint32_t>(g.settings.seed)));
            const float level = random.symmetric() * noise * 0.16F * g.unit - cell.drop;
            const float turn = random.unit() * 2.0F * std::numbers::pi_v<float>;
            const float tuftTint = 1.0F + variation * 0.22F * random.symmetric();
            const std::array<float, 2> patch = g.patchAt(x, y);
            const float tuftLeanX = g.lean[0] + patch[0] * patchStrength + random.symmetric() * noise * 0.16F;
            const float tuftLeanY = g.lean[1] + patch[1] * patchStrength + random.symmetric() * noise * 0.16F;
            const float shiftX = random.symmetric() * noise * 0.17F * pitchX;
            const float shiftY = random.symmetric() * noise * 0.17F * pitchY;

            for (int k = 0; k < strands; ++k) {
                const float distance = std::sqrt((static_cast<float>(k) + 0.5F) * perStrand);
                const float angle = turn + static_cast<float>(k) * kGoldenAngle + random.symmetric() * 0.5F;
                // Neighbours press the round tuft into a nearly square cell.
                const float circleX = std::cos(angle);
                const float circleY = std::sin(angle);
                const float corner = distance * (1.0F + 0.3F * std::min(std::abs(circleX), std::abs(circleY)));
                const float ux = corner * circleX;
                const float uy = corner * circleY;
                // The two twisted ends of the yarn leave a shallow groove.
                const float ply = std::cos(2.0F * (angle - turn) + 2.5F * distance);
                const float tipHeight = level - (0.14F + 0.42F * twist) * g.unit * distance * distance
                    + 0.08F * twist * g.unit * ply * distance
                    + random.symmetric() * (0.05F + 0.17F * noise) * g.unit;

                const float wild = 0.22F + 0.6F * noise * random.unit();
                const float swirl = twist * 0.6F * distance;
                const float bendX = random.symmetric() * wild - swirl * uy;
                const float bendY = random.symmetric() * wild + swirl * ux;

                const float tipX = shiftX + ux * open * pitchX;
                const float tipY = shiftY + uy * open * pitchY;
                // The tip bends over most. Below, the strand straightens and runs
                // together with the others of its tuft.
                const float gather = (open - closed) / depth;
                const std::array<float, 3> parts{0.2F * depth, 0.3F * depth, 0.5F * depth};
                constexpr std::array<float, 3> kBend{1.7F, 0.9F, 0.0F};
                constexpr std::array<float, 3> kLean{1.3F, 1.0F, 0.7F}; ///< share of the tuft's own lean
                constexpr std::array<float, 3> kWidth{0.85F, 1.1F, 1.5F}; ///< fibres part towards the tip

                const float tint = tuftTint * (1.0F + variation * 0.42F * random.symmetric());
                const LinearColor color{cell.color.r * tint, cell.color.g * tint, cell.color.b * tint};
                const float bulge = 0.3F + 0.75F * twist;
                Rod rod;
                const float radius = strandRadius * (1.0F + 0.25F * noise * random.symmetric());
                rod.bulge = {ux * bulge, uy * bulge};
                rod.color = color;
                rod.bottom = {tipX, tipY, tipHeight - radius};
                for (std::size_t part = 0; part < parts.size(); ++part) {
                    const float down = parts[part];
                    rod.radius = radius * kWidth[part];
                    const float slopeX = bendX * kBend[part] + tuftLeanX * kLean[part] + ux * gather * pitchX;
                    const float slopeY = bendY * kBend[part] + tuftLeanY * kLean[part] + uy * gather * pitchY;
                    rod.top = rod.bottom;
                    rod.bottom = {rod.top[0] - slopeX * down, rod.top[1] - slopeY * down, rod.top[2] - down};
                    drawRod(relief, anchor, rod);
                }
            }
        }
    }

    // What still shows between the tufts are the feet of the pile.
    for (int y = relief.area.top(); y < relief.area.bottom(); ++y) {
        const int row = static_cast<int>(std::floor((y + 0.5) / relief.scale / g.pitchY));
        for (int x = relief.area.left(); x < relief.area.right(); ++x) {
            const std::size_t i = relief.index(x, y);
            if (relief.height[i] > kNothing)
                continue;
            const int column = static_cast<int>(std::floor((x + 0.5) / relief.scale / g.pitchX));
            const Cells::Cell& cell = cells.at(column, row);
            if (!cell.present)
                continue;
            relief.height[i] = cell.bare ? -std::max(depth, cell.drop) : -depth - cell.drop;
            relief.albedo[i] = cell.color;
        }
    }
}

} // namespace loom::simulation
