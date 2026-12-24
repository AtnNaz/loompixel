#include "simulation/Material.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace loom::simulation {
namespace {

Material make(std::string id, std::string name, double pileHeight, double thickness, double twist, double noise,
              double sheen, double roughness, double lean, double variation, double unevenness)
{
    Material m;
    m.id = std::move(id);
    m.name = std::move(name);
    m.pileHeight = pileHeight;
    m.yarnThickness = thickness;
    m.twist = twist;
    m.fibreNoise = noise;
    m.sheen = sheen;
    m.roughness = roughness;
    m.lean = lean;
    m.colorVariation = variation;
    m.unevenness = unevenness;
    return m;
}

/// Brings `value` into the range of its description; a value that is not a
/// number becomes the default.
double limited(const std::vector<ParamSpec>& specs, std::string_view id, double value)
{
    const auto spec = std::find_if(specs.begin(), specs.end(), [id](const ParamSpec& s) { return s.id == id; });
    if (spec == specs.end())
        return value;
    if (!std::isfinite(value))
        value = std::get<double>(spec->defaultValue);
    return std::clamp(value, spec->minimum, spec->maximum);
}

} // namespace

const std::vector<Material>& builtInMaterials()
{
    static const std::vector<Material> materials{
        make("wool", "Wool", 9.0, 1.0, 0.45, 0.55, 0.12, 0.8, 10.0, 0.35, 0.25),
        make("viscose", "Viscose", 8.0, 0.95, 0.25, 0.3, 0.75, 0.35, 24.0, 0.15, 0.9),
        make("polypropylene", "Polypropylene", 9.0, 0.95, 0.4, 0.3, 0.35, 0.5, 10.0, 0.12, 0.2),
        make("acrylic", "Acrylic", 10.0, 1.0, 0.35, 0.45, 0.3, 0.6, 14.0, 0.2, 0.3),
        make("cotton", "Cotton", 6.0, 0.95, 0.6, 0.45, 0.05, 0.9, 8.0, 0.2, 0.15),
        make("jute", "Jute", 6.0, 0.95, 0.5, 0.9, 0.12, 0.75, 8.0, 0.75, 0.1),
        make("silk", "Silk-like", 5.0, 0.95, 0.15, 0.12, 1.0, 0.22, 26.0, 0.1, 0.8),
    };
    return materials;
}

const Material& builtInMaterial(std::string_view id)
{
    const auto& all = builtInMaterials();
    const auto found = std::find_if(all.begin(), all.end(), [id](const Material& m) { return m.id == id; });
    return found == all.end() ? all.front() : *found;
}

const std::vector<ParamSpec>& materialParameters()
{
    static const std::vector<ParamSpec> specs{
        ParamSpec::real("pileHeight", "Pile height", 9.0, 0.5, 60.0, 1, " mm")
            .withHelp("Length of the pile above the backing. A flat weave has none."),
        ParamSpec::real("yarnThickness", "Yarn thickness", 1.0, 0.4, 1.6, 2)
            .withHelp("1: neighbouring yarns just touch. Less leaves gaps, more makes them press together."),
        ParamSpec::real("twist", "Twist", 0.4, 0.0, 1.0, 2)
            .withHelp("Strongly twisted yarn stays a separate tuft; loosely twisted yarn opens and blends."),
        ParamSpec::real("fibreNoise", "Fibre noise", 0.5, 0.0, 1.0, 2)
            .withHelp("Unevenness of single fibres and the hairs that stand out of the yarn."),
        ParamSpec::real("sheen", "Sheen", 0.2, 0.0, 1.0, 2).withHelp("Strength of the highlights."),
        ParamSpec::real("roughness", "Roughness", 0.6, 0.0, 1.0, 2).withHelp("Width of the highlights."),
        ParamSpec::real("lean", "Pile lean", 12.0, 0.0, 45.0, 0, "°")
            .withHelp("How far the pile leans over. The shade then depends on the pile direction."),
        ParamSpec::real("colorVariation", "Colour variation", 0.3, 0.0, 1.0, 2)
            .withHelp("Differences in lightness between fibres and between tufts."),
        ParamSpec::real("unevenness", "Pile shading", 0.3, 0.0, 1.0, 2)
            .withHelp("Large patches in which the pile lies in a slightly different direction."),
    };
    return specs;
}

ParamSet toParameters(const Material& m)
{
    return {{"pileHeight", m.pileHeight}, {"yarnThickness", m.yarnThickness}, {"twist", m.twist},
            {"fibreNoise", m.fibreNoise}, {"sheen", m.sheen}, {"roughness", m.roughness}, {"lean", m.lean},
            {"colorVariation", m.colorVariation}, {"unevenness", m.unevenness}};
}

Result<Material> materialFrom(const ParamSet& values, std::string id, std::string name)
{
    const Result<ParamSet> valid = validate(materialParameters(), values);
    if (!valid)
        return valid.error();
    const ParamSet& v = valid.value();
    return make(std::move(id), std::move(name), v.real("pileHeight"), v.real("yarnThickness"), v.real("twist"),
                v.real("fibreNoise"), v.real("sheen"), v.real("roughness"), v.real("lean"), v.real("colorVariation"),
                v.real("unevenness"));
}

const std::vector<ParamSpec>& constructionParameters()
{
    static const std::vector<ParamSpec> specs = [] {
        const Settings defaults;
        return std::vector<ParamSpec>{
            ParamSpec::choice("construction", "Construction", "cut",
                              {{"cut", "Cut pile"}, {"loop", "Loop pile"}, {"flat", "Flat weave"}}),
            ParamSpec::choice("weave", "Weave", "plain", weaveChoices()).withHelp("Used by the flat weave."),
            ParamSpec::real("density", "Tufts per pixel", defaults.density, 0.05, 4.0, 2)
                .withHelp("Tufts or yarns for each design pixel, in both directions. "
                          "Below 1, one tuft covers several pixels and takes the colour of the middle one."),
            ParamSpec::real("pileDirection", "Pile direction", defaults.pileDirection, 0.0, 360.0, 0, "°")
                .withHelp("Where the tips point: 0 to the top of the design, 90 to the right."),
            ParamSpec::boolean("warpFollowsDesign", "Warp takes the design's colours", defaults.warpFollowsDesign)
                .withHelp("Flat weave: otherwise only the weft shows the design."),
            ParamSpec::color("warpColor", "Warp colour", defaults.warpColor),
            ParamSpec::color("ground", "Colour of transparent areas", defaults.ground),
            ParamSpec::integer("seed", "Seed", defaults.seed, 0, 999999)
                .withHelp("Another number gives other random details of the same kind."),
        };
    }();
    return specs;
}

ParamSet constructionValues(const Settings& s)
{
    ParamSet values;
    values.set("construction", s.construction == Construction::CutPile        ? "cut"
                                   : s.construction == Construction::LoopPile ? "loop"
                                                                              : "flat");
    values.set("weave", s.weave);
    values.set("density", s.density);
    values.set("pileDirection", s.pileDirection);
    values.set("warpFollowsDesign", s.warpFollowsDesign);
    values.setColor("warpColor", s.warpColor);
    values.setColor("ground", s.ground);
    values.set("seed", s.seed);
    return values;
}

void applyConstruction(const ParamSet& values, Settings& s)
{
    const std::string construction = values.text("construction");
    s.construction = construction == "loop"   ? Construction::LoopPile
                     : construction == "flat" ? Construction::FlatWeave
                                              : Construction::CutPile;
    s.weave = values.text("weave");
    s.density = values.real("density");
    s.pileDirection = values.real("pileDirection");
    s.warpFollowsDesign = values.boolean("warpFollowsDesign");
    s.warpColor = values.color("warpColor");
    s.ground = values.color("ground");
    s.seed = values.integer("seed");
}

const std::vector<ParamSpec>& lightParameters()
{
    static const std::vector<ParamSpec> specs{
        ParamSpec::real("azimuth", "Direction", Light{}.azimuth, 0.0, 360.0, 0, "°")
            .withHelp("Where the light comes from: 0 the top of the design, 90 the right side."),
        ParamSpec::real("elevation", "Height", Light{}.elevation, 10.0, 90.0, 0, "°")
            .withHelp("Angle above the surface. Low light shows the relief."),
        ParamSpec::real("intensity", "Strength", Light{}.intensity, 0.0, 2.0, 2),
        ParamSpec::real("ambient", "Light from all sides", Light{}.ambient, 0.0, 1.0, 2),
    };
    return specs;
}

ParamSet toParameters(const Light& light)
{
    return {{"azimuth", light.azimuth}, {"elevation", light.elevation}, {"intensity", light.intensity},
            {"ambient", light.ambient}};
}

Light lightFrom(const ParamSet& values)
{
    return {values.real("azimuth"), values.real("elevation"), values.real("intensity"), values.real("ambient")};
}

const std::vector<ParamChoice>& weaveChoices()
{
    static const std::vector<ParamChoice> choices{
        {"plain", "Plain weave"},     {"basket2", "Basket weave 2/2"}, {"twill21", "Twill 2/1"},
        {"twill22", "Twill 2/2"},     {"twill31", "Twill 3/1"},        {"weft13", "Weft twill 1/3"},
        {"satin5", "Satin, 5 ends"},  {"satin8", "Satin, 8 ends"},     {"sateen5", "Weft satin, 5 ends"},
    };
    return choices;
}

Weave weaveFor(std::string_view id)
{
    const auto satin = [](int threads, int step, bool warpFaced) {
        Result<Weave> result = Weave::satin(threads, step, warpFaced);
        return result ? result.value() : Weave::plain();
    };
    if (id == "basket2")
        return Weave::basket(2);
    if (id == "twill21")
        return Weave::twill(2, 1, TwillLine::Z);
    if (id == "twill22")
        return Weave::twill(2, 2, TwillLine::Z);
    if (id == "twill31")
        return Weave::twill(3, 1, TwillLine::Z);
    if (id == "weft13")
        return Weave::twill(1, 3, TwillLine::Z);
    if (id == "satin5")
        return satin(5, 2, true);
    if (id == "satin8")
        return satin(8, 3, true);
    if (id == "sateen5")
        return satin(5, 2, false);
    return Weave::plain();
}

Settings sanitized(Settings s)
{
    const auto& material = materialParameters();
    Material& m = s.material;
    m.pileHeight = limited(material, "pileHeight", m.pileHeight);
    m.yarnThickness = limited(material, "yarnThickness", m.yarnThickness);
    m.twist = limited(material, "twist", m.twist);
    m.fibreNoise = limited(material, "fibreNoise", m.fibreNoise);
    m.sheen = limited(material, "sheen", m.sheen);
    m.roughness = limited(material, "roughness", m.roughness);
    m.lean = limited(material, "lean", m.lean);
    m.colorVariation = limited(material, "colorVariation", m.colorVariation);
    m.unevenness = limited(material, "unevenness", m.unevenness);
    s.density = limited(constructionParameters(), "density", s.density);
    s.pileDirection = limited(constructionParameters(), "pileDirection", s.pileDirection);
    s.light.azimuth = limited(lightParameters(), "azimuth", s.light.azimuth);
    s.light.elevation = limited(lightParameters(), "elevation", s.light.elevation);
    s.light.intensity = limited(lightParameters(), "intensity", s.light.intensity);
    s.light.ambient = limited(lightParameters(), "ambient", s.light.ambient);
    return s;
}

} // namespace loom::simulation
