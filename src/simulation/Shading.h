#pragma once

#include "simulation/Relief.h"

#include <array>
#include <cmath>
#include <vector>

namespace loom::simulation {

/// The light on one sample: what the yarn colour is multiplied by, and how
/// strongly the surface shines.
struct Lit {
    float diffuse = 0.0F;
    float sheen = 0.0F;
};

/// How light the yarn colour and the highlights are drawn; see exposureFor().
struct Exposure {
    float diffuse = 1.0F;
    float sheen = 1.0F;
};

/// Turns a relief into light. Set up once for a scene and a sampling density.
class Shader {
public:
    Shader(const Geometry& geometry, const Light& light, double samplesPerMm);

    /// How many samples around `area` the relief must have for shadows.
    [[nodiscard]] int margin() const { return m_margin; }
    /// Lights the samples of `area`, which must lie margin() inside the relief.
    /// Samples without carpet are left at zero.
    void light(const Relief& relief, const Rect& area, std::vector<Lit>& lit) const;

private:
    struct Step {
        int dx = 0;
        int dy = 0;
        float rise = 0.0F;     ///< height of the ray towards the light, mm
        float softness = 1.0F; ///< 1 / mm
    };

    std::vector<Step> m_steps;
    std::vector<float> m_weights; ///< of the mean height: the middle, then either side
    std::array<float, 3> m_toLight{};
    std::array<float, 3> m_half{}; ///< between the light and the eye above
    float m_intensity = 1.0F;
    float m_ambient = 0.4F;
    float m_sheen = 0.0F;
    float m_exponent = 20.0F;
    float m_hollow = 1.0F; ///< darkening for each mm below the surroundings
    int m_blurStep = 1;
    int m_margin = 1;
    bool m_pile = true;
};

/// Compresses highlights, so that light yarn keeps its structure instead of
/// turning into a white area.
[[nodiscard]] inline float softened(float value)
{
    constexpr float kKnee = 0.8F;
    if (value <= kKnee)
        return value;
    const float over = (value - kKnee) / (1.0F - kKnee);
    return kKnee + (1.0F - kKnee) * (over / (1.0F + 0.5F * over));
}

/// One channel of the light that reaches the eye. Highlights take part of the
/// yarn's colour, as they do in dyed fibres; white ones would make dark yarn grey.
[[nodiscard]] inline float shown(float yarn, const Lit& lit, const Exposure& exposure)
{
    return softened(yarn * lit.diffuse * exposure.diffuse + lit.sheen * exposure.sheen * (0.1F + 0.9F * std::sqrt(yarn)));
}

} // namespace loom::simulation
