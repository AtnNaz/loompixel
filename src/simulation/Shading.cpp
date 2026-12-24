#include "simulation/Shading.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <numbers>

namespace loom::simulation {

Shader::Shader(const Geometry& g, const Light& light, double samplesPerMm)
{
    const double azimuth = light.azimuth * std::numbers::pi / 180.0;
    const double elevation = std::clamp(light.elevation, 1.0, 90.0) * std::numbers::pi / 180.0;
    const double flat = std::cos(elevation);
    m_toLight = {static_cast<float>(std::sin(azimuth) * flat), static_cast<float>(-std::cos(azimuth) * flat),
                 static_cast<float>(std::sin(elevation))};
    const float hz = m_toLight[2] + 1.0F;
    const float length = std::sqrt(m_toLight[0] * m_toLight[0] + m_toLight[1] * m_toLight[1] + hz * hz);
    m_half = {m_toLight[0] / length, m_toLight[1] / length, hz / length};
    m_intensity = static_cast<float>(light.intensity);
    m_ambient = static_cast<float>(light.ambient);
    m_pile = g.settings.construction == Construction::CutPile;
    m_sheen = static_cast<float>(g.settings.material.sheen);
    m_exponent = 4.0F * std::pow(16.0F, 1.0F - static_cast<float>(g.settings.material.roughness));
    m_hollow = (m_pile ? 1.9F : 1.7F) / g.unit;

    const auto scale = static_cast<float>(samplesPerMm);
    const float unit = g.unit;
    const double tangent = std::tan(elevation);
    const double farthest = 0.75 * unit;
    // Coarse steps would show as several edges of one shadow in a close-up.
    const int steps = std::clamp(static_cast<int>(unit * scale * 0.25F), 6, 40);
    int reach = 0;
    for (int k = 0; k < steps; ++k) {
        // The first step leaves the fibre itself; the later ones grow.
        const double distance = farthest * std::pow((k + 1.0) / steps, 1.5);
        Step step;
        step.dx = static_cast<int>(std::lround(std::sin(azimuth) * distance * samplesPerMm));
        step.dy = static_cast<int>(std::lround(-std::cos(azimuth) * distance * samplesPerMm));
        // Light from straight above casts no shadow, however steep the ray.
        step.rise = static_cast<float>(distance * std::min(tangent, 1.0e3));
        step.softness = 1.0F / (0.1F * unit + 0.35F * static_cast<float>(distance));
        reach = std::max({reach, std::abs(step.dx), std::abs(step.dy)});
        m_steps.push_back(step);
    }
    const float radius = 0.42F * unit * scale;
    const int taps = std::clamp(static_cast<int>(radius / 2.0F), 4, 20); // on either side
    m_blurStep = std::max(1, static_cast<int>(std::lround(radius / static_cast<float>(taps))));
    float sum = 0.0F;
    for (int k = 0; k <= taps; ++k) {
        m_weights.push_back(static_cast<float>(taps + 1 - k));
        sum += m_weights.back() * (k == 0 ? 1.0F : 2.0F);
    }
    for (float& weight : m_weights)
        weight /= sum;
    m_margin = std::max(reach, m_blurStep * taps) + 1;
}

void Shader::light(const Relief& relief, const Rect& area, std::vector<Lit>& lit) const
{
    lit.assign(static_cast<std::size_t>(area.size().area()), {});
    const std::ptrdiff_t stride = relief.area.width;

    // Mean height around each sample. Every sample is summed on its own, in the
    // same order: a running sum would depend on where the tile begins.
    const int taps = static_cast<int>(m_weights.size()) - 1;
    const int reach = m_blurStep * taps;
    const Rect rows{area.x, area.y - reach, area.width, area.height + 2 * reach};
    std::vector<float> across(static_cast<std::size_t>(rows.size().area()));
    // Beside the carpet there is nothing that could cast a shadow on it.
    const auto known = [](float z, float own) { return z <= kNothing ? own : z; };
    for (int y = rows.top(); y < rows.bottom(); ++y) {
        const float* from = relief.height.data() + relief.index(rows.left(), y);
        float* to = across.data() + static_cast<std::ptrdiff_t>(y - rows.y) * rows.width;
        for (int x = 0; x < rows.width; ++x) {
            const float own = from[x];
            if (own <= kNothing) {
                to[x] = kNothing;
                continue;
            }
            float sum = own * m_weights[0];
            for (int k = 1; k <= taps; ++k) {
                const std::ptrdiff_t offset = static_cast<std::ptrdiff_t>(k) * m_blurStep;
                sum += (known(from[x - offset], own) + known(from[x + offset], own)) * m_weights[static_cast<std::size_t>(k)];
            }
            to[x] = sum;
        }
    }

    for (int y = area.top(); y < area.bottom(); ++y) {
        const std::size_t start = relief.index(area.left(), y);
        const float* mean = across.data() + static_cast<std::ptrdiff_t>(y - rows.y) * rows.width;
        const std::ptrdiff_t blurStride = static_cast<std::ptrdiff_t>(rows.width) * m_blurStep;
        Lit* out = lit.data() + static_cast<std::ptrdiff_t>(y - area.y) * area.width;
        for (int x = 0; x < area.width; ++x) {
            const std::size_t i = start + static_cast<std::size_t>(x);
            const float z = relief.height[i];
            if (z <= kNothing)
                continue;
            const float own = mean[x];
            float around = own * m_weights[0];
            for (int k = 1; k <= taps; ++k) {
                around += (known(mean[x - k * blurStride], own) + known(mean[x + k * blurStride], own))
                    * m_weights[static_cast<std::size_t>(k)];
            }
            const float below = (around - z) * m_hollow;
            // 1 on an even surface, less in a hollow and a little more on a tip.
            const float open = below > 0.0F ? 1.0F / (1.0F + 1.7F * below + below * below) : 1.0F + 0.25F * std::min(1.0F, -below);

            const float* here = relief.height.data() + i;
            float blocked = 0.0F;
            for (const Step& step : m_steps) {
                const float other = here[step.dy * stride + step.dx];
                blocked = std::max(blocked, (other - z - step.rise) * step.softness);
            }
            const float sun = 1.0F - 0.88F * std::min(1.0F, blocked);

            const float nx = relief.normalX[i];
            const float ny = relief.normalY[i];
            const float nz = std::sqrt(std::max(0.0F, 1.0F - nx * nx - ny * ny));
            const float tx = relief.tangentX[i];
            const float ty = relief.tangentY[i];
            // In yarn the fibres lie in the surface; in cut pile they stand up.
            const float tz = m_pile ? std::sqrt(std::max(0.0F, 1.0F - tx * tx - ty * ty)) : 0.0F;

            constexpr float kWrap = 0.35F; // light also passes through fibres
            const float facing = nx * m_toLight[0] + ny * m_toLight[1] + nz * m_toLight[2];
            const float surface = std::max(0.0F, (facing + kWrap) / (1.0F + kWrap));
            const float along = tx * m_toLight[0] + ty * m_toLight[1] + tz * m_toLight[2];
            // A fibre is brightest when the light falls on its side.
            const float side = std::sqrt(std::max(0.0F, 1.0F - along * along));
            const float direct = (m_pile ? 0.5F * surface + 0.5F * side * (0.35F + 0.65F * surface)
                                         : 0.75F * surface + 0.25F * side * surface);
            const float ambient = m_ambient * open * (0.55F + 0.45F * nz);
            out[x].diffuse = m_intensity * direct * sun * (0.35F + 0.65F * open) + ambient;

            if (m_sheen > 0.0F && m_intensity > 0.0F) {
                const float th = tx * m_half[0] + ty * m_half[1] + tz * m_half[2];
                const float nh = std::max(0.0F, nx * m_half[0] + ny * m_half[1] + nz * m_half[2]);
                const float gloss = std::pow(std::max(0.0F, 1.0F - th * th) * nh * nh, m_exponent * 0.5F);
                out[x].sheen = m_intensity * gloss * sun * std::min(1.0F, open);
            }
        }
    }
}

} // namespace loom::simulation
