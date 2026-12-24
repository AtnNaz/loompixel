#pragma once

#include "colors/Color.h"
#include "operations/Parameters.h"
#include "pattern_fill/Weave.h"

#include <string>
#include <string_view>
#include <vector>

namespace loom::simulation {

enum class Construction { CutPile, LoopPile, FlatWeave };

/// How a yarn looks. These are settings for a picture, chosen by eye; they are
/// not measured data of the fibre they are named after.
struct Material {
    std::string id; ///< "wool", ... for a built-in one
    std::string name;
    double pileHeight = 9.0;     ///< mm
    double yarnThickness = 1.0;  ///< 1: neighbouring yarns just touch
    double twist = 0.4;          ///< 0 none .. 1 strong
    double fibreNoise = 0.5;     ///< 0 smooth and even .. 1 hairy and uneven
    double sheen = 0.2;          ///< 0 dull .. 1 lustrous
    double roughness = 0.6;      ///< 0 small, bright highlights .. 1 wide, soft ones
    double lean = 12.0;          ///< degrees between the pile and upright
    double colorVariation = 0.3; ///< 0 every fibre has the same colour .. 1 strongly mixed
    double unevenness = 0.3;     ///< large patches in which the pile lies differently, 0..1
    friend bool operator==(const Material&, const Material&) = default;
};

struct Light {
    double azimuth = 315.0;   ///< where it comes from: 0 top of the design, 90 right, clockwise
    double elevation = 50.0;  ///< degrees above the surface
    double intensity = 1.0;
    double ambient = 0.45;    ///< light from all sides
    friend bool operator==(const Light&, const Light&) = default;
};

struct Settings {
    Construction construction = Construction::CutPile;
    std::string weave = "plain"; ///< for FlatWeave; see weaveChoices()
    /// Tufts, or crossings, for each design pixel in either direction.
    double density = 1.0;
    Material material;
    double pileDirection = 180.0; ///< where the pile tips point, as Light::azimuth
    Light light;
    /// Flat weave: warp yarns take the colour of the design, or have their own.
    bool warpFollowsDesign = true;
    Rgba8 warpColor{236, 230, 215, 255};
    Rgba8 ground{236, 230, 215, 255}; ///< yarn where the design is transparent
    int seed = 1;
    friend bool operator==(const Settings&, const Settings&) = default;
};

[[nodiscard]] const std::vector<Material>& builtInMaterials();
/// The first one if the id is unknown.
[[nodiscard]] const Material& builtInMaterial(std::string_view id);

[[nodiscard]] const std::vector<ParamSpec>& materialParameters();
[[nodiscard]] ParamSet toParameters(const Material& material);
/// Fails if a value is missing its range or type; missing values get defaults.
[[nodiscard]] Result<Material> materialFrom(const ParamSet& values, std::string id, std::string name);

/// Construction, density, colours and seed: everything but material and light.
[[nodiscard]] const std::vector<ParamSpec>& constructionParameters();
[[nodiscard]] ParamSet constructionValues(const Settings& settings);
/// Replaces those parts of `settings`. `values` must have passed validate().
void applyConstruction(const ParamSet& values, Settings& settings);

[[nodiscard]] const std::vector<ParamSpec>& lightParameters();
[[nodiscard]] ParamSet toParameters(const Light& light);
[[nodiscard]] Light lightFrom(const ParamSet& values);

[[nodiscard]] const std::vector<ParamChoice>& weaveChoices();
/// Plain weave if the id is unknown.
[[nodiscard]] Weave weaveFor(std::string_view id);

/// `settings` with every number forced into the range the renderer supports.
[[nodiscard]] Settings sanitized(Settings settings);

} // namespace loom::simulation
