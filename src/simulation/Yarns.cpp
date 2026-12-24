#include "simulation/Noise.h"
#include "simulation/Relief.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numbers>

namespace loom::simulation {
namespace {

constexpr float kPi = std::numbers::pi_v<float>;

/// The surface of a plied yarn, seen from the side.
struct YarnStyle {
    float slope = 0.0F;  ///< tangent of the angle between fibres and yarn
    float sine = 0.0F;
    float cosine = 1.0F;
    float groove = 0.0F; ///< depth of the lines between the plies
    float noise = 0.0F;
    float variation = 0.0F;
    bool fibres = false; ///< large enough to show single fibres
};

YarnStyle styleOf(const Material& m, double samplesPerYarn)
{
    YarnStyle style;
    const float angle = static_cast<float>(m.twist) * 48.0F * kPi / 180.0F;
    style.slope = std::tan(angle);
    style.sine = std::sin(angle);
    style.cosine = std::cos(angle);
    style.groove = 0.16F + 0.26F * static_cast<float>(m.twist);
    style.noise = static_cast<float>(m.fibreNoise);
    style.variation = static_cast<float>(m.colorVariation);
    style.fibres = samplesPerYarn >= 12.0;
    return style;
}

struct YarnPoint {
    float profile = 0.0F; ///< height above the yarn's axis; 1 is its radius
    float along = 1.0F;   ///< fibre direction along and across the yarn
    float across = 0.0F;
    float tint = 1.0F;
};

/// `u` runs from -1 to 1 across the yarn, `s` along it in units of its radius.
YarnPoint yarnAt(const YarnStyle& style, float u, double s, std::uint32_t yarn)
{
    constexpr double kPlies = 3.0;
    YarnPoint point;
    const float round = std::sqrt(std::max(0.0F, 1.0F - u * u));
    // Good to 0.005 rad and much cheaper than asin().
    const float side = std::abs(u);
    const float arc = kPi / 2.0F - std::sqrt(1.0F - side) * (1.5707288F + side * (-0.2121144F + side * (0.0742610F - side * 0.0187293F)));
    const double turn = (static_cast<double>(u < 0.0F ? -arc : arc) + s * static_cast<double>(style.slope))
        * (kPlies / (2.0 * std::numbers::pi));
    const double ply = std::floor(turn);
    const float place = static_cast<float>(turn - ply) * 2.0F - 1.0F;
    const float bump = std::sqrt(1.0F - 0.92F * place * place);
    point.profile = round * (1.0F - style.groove * (1.0F - bump));
    point.along = style.cosine;
    point.across = style.sine * round;
    if (style.variation > 0.0F)
        point.tint += style.variation * 0.14F * (unitFloat(hashOf(static_cast<int>(ply), 7, yarn)) * 2.0F - 1.0F);
    if (style.fibres) {
        const float coarse = noise2(yarn + 11U, turn * 9.0, s * 0.45);
        const float fine = noise2(yarn + 12U, turn * 23.0, s * 0.8);
        point.profile += (0.035F * coarse + 0.03F * fine) * (0.35F + style.noise) * round;
        point.tint += (0.1F + 0.3F * style.variation) * (0.55F * coarse + 0.45F * fine);
    }
    return point;
}

/// The surface of a scanned yarn at a place `u` across it (-1..1) and `way` mm along
/// it, between the four nearest pixels.
LinearColor surfaceOf(const YarnLook& yarn, float u, double way, std::uint32_t thread)
{
    // Every thread shows another part of the yarn.
    const double turns = way / static_cast<double>(yarn.length) + static_cast<double>(unitFloat(thread));
    const double column = (turns - std::floor(turns)) * yarn.columns;
    const float row = std::clamp((u + 1.0F) * 0.5F * static_cast<float>(yarn.rows) - 0.5F, 0.0F, static_cast<float>(yarn.rows - 1));
    const int left = std::min(static_cast<int>(column), yarn.columns - 1);
    const int right = (left + 1) % yarn.columns;
    const int upper = static_cast<int>(row);
    const int lower = std::min(upper + 1, yarn.rows - 1);
    const auto x = static_cast<float>(column - left);
    const float y = row - static_cast<float>(upper);
    const auto at = [&](int c, int r) -> const LinearColor& {
        return yarn.texture[static_cast<std::size_t>(r) * static_cast<std::size_t>(yarn.columns) + static_cast<std::size_t>(c)];
    };
    const auto mix = [&](auto channel) {
        const float above = channel(at(left, upper)) * (1.0F - x) + channel(at(right, upper)) * x;
        const float below = channel(at(left, lower)) * (1.0F - x) + channel(at(right, lower)) * x;
        return above * (1.0F - y) + below * y;
    };
    return {mix([](const LinearColor& c) { return c.r; }), mix([](const LinearColor& c) { return c.g; }), mix([](const LinearColor& c) { return c.b; })};
}

void put(Relief& relief, std::size_t i, float z, float tangentX, float tangentY, const LinearColor& color, float tint)
{
    relief.height[i] = z;
    relief.tangentX[i] = tangentX;
    relief.tangentY[i] = tangentY;
    relief.albedo[i] = {color.r * tint, color.g * tint, color.b * tint};
}

/// Single hairs that stand out of the yarn. They are the last thing drawn, as
/// they bring their own normals.
void drawHairs(const Geometry& g, const Cells& cells, Relief& relief, float top)
{
    const auto noise = static_cast<float>(g.settings.material.fibreNoise);
    if (g.unit * relief.scale < 14.0 || noise <= 0.0F)
        return;
    const float unit = g.unit;
    for (int row = cells.area.top(); row < cells.area.bottom(); ++row) {
        for (int column = cells.area.left(); column < cells.area.right(); ++column) {
            const Cells::Cell& cell = cells.at(column, row);
            if (!cell.present)
                continue;
            Random random(hashOf(column, row, static_cast<std::uint32_t>(g.settings.seed) ^ 0x4A17U));
            const int count = static_cast<int>(noise * noise * 9.0F + random.unit());
            const Anchor anchor((column + 0.5) * g.pitchX, (row + 0.5) * g.pitchY, relief.scale);
            for (int k = 0; k < count; ++k) {
                float x = random.symmetric() * 0.5F * static_cast<float>(g.pitchX);
                float y = random.symmetric() * 0.5F * static_cast<float>(g.pitchY);
                float angle = random.unit() * 2.0F * kPi;
                const float bend = random.symmetric() * 1.1F;
                const float lift = (0.02F + 0.16F * random.unit()) * unit;
                const float step = (0.06F + 0.07F * random.unit()) * unit;
                const float tint = 1.05F + 0.25F * random.symmetric();
                Rod rod;
                rod.radius = 0.011F * unit;
                rod.color = {cell.color.r * tint, cell.color.g * tint, cell.color.b * tint};
                constexpr int kParts = 4; // short enough to stay near its cell
                for (int part = 0; part < kParts; ++part) {
                    const float nextX = x + std::cos(angle) * step;
                    const float nextY = y + std::sin(angle) * step;
                    const auto height = [&](int joint) {
                        const float t = static_cast<float>(joint) / static_cast<float>(kParts);
                        return top + lift * 4.0F * t * (1.0F - t) - 0.12F * unit;
                    };
                    rod.top = {x, y, height(part)};
                    rod.bottom = {nextX, nextY, height(part + 1)};
                    drawRod(relief, anchor, rod);
                    x = nextX;
                    y = nextY;
                    angle += bend * 0.5F;
                }
            }
        }
    }
}

} // namespace

void drawLoopPile(const Geometry& g, const Cells& cells, Relief& relief)
{
    const Material& m = g.settings.material;
    const auto thickness = static_cast<float>(m.yarnThickness);
    const auto noise = static_cast<float>(m.fibreNoise);
    const auto variation = static_cast<float>(m.colorVariation);
    const auto pitchX = static_cast<float>(g.pitchX);
    const auto pitchY = static_cast<float>(g.pitchY);
    const auto scale = static_cast<float>(relief.scale);
    const float radius = 0.53F * pitchX * thickness; // half the width of the yarn
    const float length = 0.5F * pitchY * (1.0F + 0.22F * thickness);
    const float thick = 0.8F * std::min(radius, 0.6F * g.unit);
    const float arch = std::min(static_cast<float>(m.pileHeight), 0.85F * g.unit);
    const YarnStyle style = styleOf(m, 2.0 * radius * relief.scale);
    const float patchStrength = g.patchStrength();
    // Among cut pile only some tufts are loops.
    const bool mixed = g.settings.construction == Construction::CutPile;

    for (int row = cells.area.top(); row < cells.area.bottom(); ++row) {
        for (int column = cells.area.left(); column < cells.area.right(); ++column) {
            const Cells::Cell& cell = cells.at(column, row);
            if (!cell.present || cell.bare || cell.loop != mixed)
                continue;
            const double x = (column + 0.5) * g.pitchX;
            const double y = (row + 0.5) * g.pitchY;
            const std::uint32_t id = hashOf(column, row, static_cast<std::uint32_t>(g.settings.seed));
            Random random(id);
            const float angle = random.symmetric() * (0.05F + 0.22F * noise);
            const float sine = std::sin(angle);
            const float cosine = std::cos(angle);
            const float level = random.symmetric() * noise * 0.14F * g.unit - cell.drop;
            const float wide = radius * (1.0F + 0.12F * noise * random.symmetric());
            const float tint = 1.0F + variation * 0.2F * random.symmetric();
            const double start = random.unit() * 20.0;
            const Anchor anchor(x + random.symmetric() * noise * 0.05 * g.pitchX,
                                y + random.symmetric() * noise * 0.05 * g.pitchY, relief.scale);
            const std::array<float, 2> patch = g.patchAt(x, y);
            // A loop that leans is higher on the side it leans to.
            const float tiltX = (g.lean[0] + patch[0] * patchStrength) * 0.9F;
            const float tiltY = (g.lean[1] + patch[1] * patchStrength) * 0.9F;

            const float boxX = (wide * cosine + length * std::abs(sine)) * scale;
            const float boxY = (length * cosine + wide * std::abs(sine)) * scale;
            const int left = std::max(relief.area.left(), anchor.sampleX + static_cast<int>(std::floor(anchor.offsetX - boxX)));
            const int right = std::min(relief.area.right() - 1, anchor.sampleX + static_cast<int>(std::ceil(anchor.offsetX + boxX)));
            const int top = std::max(relief.area.top(), anchor.sampleY + static_cast<int>(std::floor(anchor.offsetY - boxY)));
            const int bottom = std::min(relief.area.bottom() - 1, anchor.sampleY + static_cast<int>(std::ceil(anchor.offsetY + boxY)));
            for (int sampleY = top; sampleY <= bottom; ++sampleY) {
                const float py = (static_cast<float>(sampleY - anchor.sampleY) - anchor.offsetY) / scale;
                for (int sampleX = left; sampleX <= right; ++sampleX) {
                    const float px = (static_cast<float>(sampleX - anchor.sampleX) - anchor.offsetX) / scale;
                    const float across = px * cosine + py * sine;
                    const float along = py * cosine - px * sine;
                    const float s = along / length;
                    if (std::abs(s) >= 1.0F)
                        continue;
                    const float rise = std::sqrt(1.0F - s * s);
                    // Narrower where it dives into the ground.
                    const float u = across / (wide * (0.62F + 0.38F * rise));
                    if (std::abs(u) >= 1.0F)
                        continue;
                    const std::size_t i = relief.index(sampleX, sampleY);
                    const float axis = arch * (rise - 1.0F) - thick + level + px * tiltX + py * tiltY;
                    if (axis + thick * 1.15F <= relief.height[i])
                        continue;
                    // The way along the yarn grows faster than its picture from above.
                    const float way = (along + s * s * s * 0.5F * arch) / wide;
                    const YarnPoint yarn = yarnAt(style, u, start + static_cast<double>(way), id);
                    const float z = axis + thick * yarn.profile;
                    if (z <= relief.height[i])
                        continue;
                    const float flat = yarn.along * rise;
                    put(relief, i, z, yarn.across * cosine - flat * sine, yarn.across * sine + flat * cosine, cell.color,
                        tint * yarn.tint);
                }
            }
        }
    }
    for (int y = relief.area.top(); y < relief.area.bottom(); ++y) {
        const int row = static_cast<int>(std::floor((y + 0.5) / relief.scale / g.pitchY));
        for (int x = relief.area.left(); x < relief.area.right(); ++x) {
            const std::size_t i = relief.index(x, y);
            if (relief.height[i] > kNothing)
                continue;
            const Cells::Cell& cell = cells.at(static_cast<int>(std::floor((x + 0.5) / relief.scale / g.pitchX)), row);
            if (cell.present && (!mixed || (cell.loop && !cell.bare)))
                put(relief, i, cell.bare ? -std::max(arch + thick, cell.drop) : -arch - thick - cell.drop, 0.0F, 1.0F, cell.color, 0.8F);
        }
    }
    relief.computeNormals();
    if (!mixed)
        drawHairs(g, cells, relief, 0.0F);
}

void drawFlatWeave(const Geometry& g, const Cells& cells, Relief& relief)
{
    const Material& m = g.settings.material;
    const auto thickness = static_cast<float>(m.yarnThickness);
    const auto noise = static_cast<float>(m.fibreNoise);
    const auto variation = static_cast<float>(m.colorVariation);
    const auto seed = static_cast<std::uint32_t>(g.settings.seed);
    const LinearColor warpColor = toLinear(g.settings.warpColor);

    // Along the first index runs the thread's own number, along the second the
    // threads it crosses. Warp and weft are the same thing turned by 90 degrees.
    struct Direction {
        double pitch = 1.0; ///< between neighbouring threads
        double cross = 1.0; ///< between the threads it crosses
        float halfWidth = 0.5F;
        float thick = 0.25F;
        std::uint32_t salt = 0;
        YarnStyle style;
    };
    const auto direction = [&](double pitch, double cross, std::uint32_t salt) {
        Direction d;
        d.pitch = pitch;
        d.cross = cross;
        d.halfWidth = static_cast<float>(pitch) * 0.515F * thickness;
        // Threads are pressed flat, the more the denser they lie.
        d.thick = std::min(d.halfWidth * 0.7F, 0.45F * g.unit * thickness);
        d.salt = salt;
        d.style = styleOf(m, 2.0 * d.halfWidth * relief.scale);
        return d;
    };
    const Direction warp = direction(g.pitchX, g.pitchY, 0x3000U);
    const Direction weft = direction(g.pitchY, g.pitchX, 0x7000U);
    const float crimp = 0.5F * (warp.thick + weft.thick);
    const float top = crimp + std::max(warp.thick, weft.thick);

    struct Hit {
        float z = kNothing;
        float along = 1.0F;
        float across = 0.0F;
        float tint = 1.0F;
        int thread = 0;
        int crossing = 0;
        LinearColor color; ///< of a planned cloth, with the surface of its yarn
    };
    // `probe` tells which thread lies at a crossing and whether it is on the face.
    const auto trace = [&](const Direction& d, bool isWarp, double position, double way, const auto& probe, const auto& present) {
        Hit best;
        const double threadPlace = position / d.pitch;
        const int nearest = static_cast<int>(std::floor(threadPlace));
        // Thick threads reach into the space of their neighbours.
        const int other = threadPlace - nearest < 0.5 ? nearest - 1 : nearest + 1;
        for (const int thread : {nearest, other}) {
            const double crossPlace = way / d.cross;
            const int crossing = static_cast<int>(std::floor(crossPlace));
            if (!present(thread, crossing))
                continue;
            const float inside = static_cast<float>(crossPlace - crossing) - 0.5F;
            const int side = inside < 0.0F ? crossing - 1 : crossing + 1;
            const WovenCloth::Thread at = probe(thread, crossing);
            const WovenCloth::Thread beside = probe(thread, side);
            const std::uint32_t id = hashOf(static_cast<int>(at.number), 0, seed ^ d.salt);
            const float here = at.visible ? 1.0F : -1.0F;
            // Where another thread of the cloth comes up, this one goes down.
            const float there = beside.visible && (!at.visible || beside.number == at.number) ? 1.0F : -1.0F;
            // Half way between two crossings the thread changes sides. Over a
            // float it rises a little further, as nothing presses it down.
            const float t = std::abs(inside);
            const float blend = 0.5F * (1.0F - std::cos(kPi * std::min(1.0F, 2.0F * t)));
            float level = here == there ? here * (1.0F + 0.1F * blend) : here * std::cos(kPi * t);
            // Floating threads spread, bound ones are squeezed.
            const float spread = here == there ? 1.0F + 0.07F * blend : 1.0F - 0.1F * blend;
            const float slub = 1.0F + 0.16F * noise * noise1(id + 3U, way / (d.cross * 2.3))
                + 0.1F * noise * noise1(id + 4U, way / (d.cross * 0.6));
            const double wander = 0.07 * static_cast<double>(noise) * d.pitch * static_cast<double>(noise1(id + 5U, way / (d.cross * 3.1)));
            // A thin yarn leaves gaps, a thick one is squeezed by its neighbours.
            const bool measured = at.yarn && at.yarn->width > 0.0F;
            const float own = measured ? std::clamp(0.5F * at.yarn->width, 0.1F * static_cast<float>(d.pitch), 0.75F * static_cast<float>(d.pitch)) : d.halfWidth;
            const float thick = measured ? std::min(own * 0.7F, 0.45F * g.unit * std::max(1.0F, thickness)) : d.thick;
            const float half = own * spread * slub;
            const float u = static_cast<float>(position - (thread + 0.5) * d.pitch - wander) / half;
            if (std::abs(u) >= 1.0F)
                continue;
            level += 0.12F * noise * noise1(id + 6U, way / (d.cross * 1.7));
            YarnStyle style = d.style;
            if (at.yarn && at.yarn->hasTwist) {
                // The same twist rises to the other side in a thread that lies across.
                style.slope = isWarp ? at.yarn->slope : -at.yarn->slope;
                style.cosine = 1.0F / std::sqrt(1.0F + style.slope * style.slope);
                style.sine = style.slope * style.cosine;
            }
            const bool scanned = at.yarn && !at.yarn->texture.empty();
            if (scanned)
                style.groove *= 0.4F; // the scan shows the plies already
            YarnPoint yarn = yarnAt(style, u, way / static_cast<double>(own), id);
            const float z = level * crimp + thick * slub * yarn.profile;
            if (z <= best.z)
                continue;
            // The colour changes where the thread is hidden or, on a float, at
            // the middle between two crossings.
            LinearColor color = at.color;
            if (scanned) {
                const LinearColor factor = surfaceOf(*at.yarn, isWarp ? -u : u, way, id);
                color = {color.r * factor.r, color.g * factor.g, color.b * factor.b};
                yarn.tint = 1.0F;
            }
            best = {z, yarn.along, yarn.across, yarn.tint, thread, crossing, color};
            if (variation > 0.0F)
                best.tint *= 1.0F + 0.2F * variation * noise1(id + 9U, way / (d.cross * 5.3));
        }
        return best;
    };
    const auto endAt = [&](int thread, int crossing) {
        if (g.cloth)
            return g.cloth->end(thread, crossing);
        return WovenCloth::Thread{g.weave.isWarpUp(thread, crossing), static_cast<std::uint32_t>(thread), {}, nullptr};
    };
    const auto pickAt = [&](int thread, int crossing) {
        if (g.cloth)
            return g.cloth->pick(crossing, thread);
        return WovenCloth::Thread{!g.weave.isWarpUp(crossing, thread), static_cast<std::uint32_t>(thread), {}, nullptr};
    };
    const auto warpPresent = [&](int thread, int crossing) { return cells.at(thread, crossing).present; };
    const auto weftPresent = [&](int thread, int crossing) { return cells.at(crossing, thread).present; };

    for (int sampleY = relief.area.top(); sampleY < relief.area.bottom(); ++sampleY) {
        const double y = (sampleY + 0.5) / relief.scale;
        for (int sampleX = relief.area.left(); sampleX < relief.area.right(); ++sampleX) {
            const double x = (sampleX + 0.5) / relief.scale;
            const std::size_t i = relief.index(sampleX, sampleY);
            const Hit a = trace(warp, true, x, y, endAt, warpPresent);
            const Hit b = trace(weft, false, y, x, pickAt, weftPresent);
            if (a.z <= kNothing && b.z <= kNothing) {
                const Cells::Cell& cell = cells.at(static_cast<int>(std::floor(x / g.pitchX)), static_cast<int>(std::floor(y / g.pitchY)));
                if (cell.present) // one sees through; the picture shows a dark gap
                    put(relief, i, -2.0F * g.unit, 0.0F, 0.0F, cell.color, 0.35F);
                continue;
            }
            if (a.z > b.z) {
                const LinearColor& color = g.cloth ? a.color : g.settings.warpFollowsDesign ? cells.at(a.thread, a.crossing).color : warpColor;
                put(relief, i, a.z - top, -a.across, a.along, color, a.tint);
            } else {
                put(relief, i, b.z - top, b.along, -b.across, g.cloth ? b.color : cells.at(b.crossing, b.thread).color, b.tint);
            }
        }
    }
    relief.computeNormals();
    drawHairs(g, cells, relief, 0.0F);
}

} // namespace loom::simulation
