#include "color_operations/ColorOperations.h"

#include "color_operations/ColorCounting.h"
#include "color_operations/ColorReduction.h"
#include "color_operations/ColorTable.h"
#include "colors/ColorScience.h"
#include "colors/PaletteTools.h"

#include <algorithm>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace loom {
namespace {

constexpr std::size_t kMaxColorsToMerge = 65536;

ParamSpec layersParameter()
{
    return ParamSpec::choice("layers", "Change", "active",
                             {{"active", "Current layer"}, {"all", "All visible layers that are not locked"}});
}

ParamSpec toleranceParameter(double value)
{
    return ParamSpec::real("tolerance", "Tolerance", value, 0.0, 50.0, 1)
        .withHelp("Largest difference by CIEDE2000. 0 takes only exactly this colour; about 1 is just visible.");
}

ParamSpec ditheringParameter()
{
    return ParamSpec::choice("dithering", "Dithering", "none",
                             {{"none", "None"}, {"floydSteinberg", "Floyd-Steinberg"}, {"ordered", "Ordered"}})
        .withHelp("Mixes palette colours pixel by pixel to imitate those in between. Leave it off to keep edges clean.");
}

ParamSpec transparencyParameter()
{
    return ParamSpec::boolean("hardTransparency", "Make partly transparent pixels opaque or clear", false);
}

ParamSpec strayParameter()
{
    return ParamSpec::boolean("removeStrayPixels", "Remove single stray pixels", false)
        .withHelp("Gives pixels without a neighbour of their own colour the most frequent colour around them. "
                  "Has no effect together with dithering.");
}

Dithering ditheringFrom(const ParamSet& p)
{
    const std::string id = p.text("dithering");
    return id == "floydSteinberg" ? Dithering::FloydSteinberg : id == "ordered" ? Dithering::Ordered : Dithering::None;
}

Result<std::vector<LayerId>> layersFrom(const DocumentState& state, const ParamSet& p)
{
    return layersToRecolor(state, p.text("layers") == "all");
}

std::vector<Rgba8> colorsOf(const Palette& palette)
{
    std::vector<Rgba8> colors;
    for (const PaletteEntry& entry : palette.entries)
        colors.push_back(entry.color);
    return colors;
}

std::optional<std::string> emptyPaletteProblem(const DocumentState& state)
{
    if (state.palette.entries.empty())
        return "The design's palette is empty.";
    return std::nullopt;
}

/// Uses the names the palette had for colours that it keeps.
void adoptNames(Palette& palette, const Palette& before)
{
    for (PaletteEntry& entry : palette.entries) {
        if (const auto index = before.indexOf(entry.color))
            entry.name = before.entries[*index].name;
    }
}

bool sameRgb(Rgba8 x, Rgba8 y) { return x.r == y.r && x.g == y.g && x.b == y.b; }

/// Replaces from[i] by to[i], all at once: no result is replaced again.
Result<DocumentState> replaceColors(DocumentState state, const std::vector<Rgba8>& from, const std::vector<Rgba8>& to,
                                    double tolerance, const ParamSet& p, const OperationContext& context)
{
    const Result<std::vector<LayerId>> layers = layersFrom(state, p);
    if (!layers)
        return layers.error();
    std::vector<Lab> labs;
    Rgba8 transparentBecomes = kTransparent;
    for (std::size_t i = 0; i < from.size(); ++i) {
        labs.push_back(toLab(from[i]));
        if (from[i].a == 0 && transparentBecomes.a == 0)
            transparentBecomes = to[i];
    }
    const auto change = [&](Rgba8 pixel) {
        // An exact match wins over a similar one, an earlier over a later one.
        std::optional<std::size_t> match;
        for (std::size_t i = 0; i < from.size() && !match; ++i) {
            if (from[i].a != 0 && sameRgb(from[i], pixel) && (from[i].a == 255 || from[i].a == pixel.a))
                match = i;
        }
        if (!match && tolerance > 0.0) {
            const Lab lab = toLab(pixel);
            double best = tolerance;
            for (std::size_t i = 0; i < from.size(); ++i) {
                if (from[i].a != 255 && (from[i].a == 0 || from[i].a != pixel.a))
                    continue;
                if (const double deltaE = deltaE2000(lab, labs[i]); deltaE < best || (deltaE == best && !match)) {
                    best = deltaE;
                    match = i;
                }
            }
        }
        if (!match)
            return pixel;
        const Rgba8 color = to[*match];
        return from[*match].a == 255 ? Rgba8{color.r, color.g, color.b, mul255(pixel.a, color.a)} : color;
    };
    return recolorLayers(std::move(state), layers.value(), change, context, transparentBecomes);
}

Operation replaceColor()
{
    Operation operation;
    operation.id = "colors.replace";
    operation.label = "Replace Colour";
    operation.parameters = {ParamSpec::color("from", "Colour", kBlack), ParamSpec::color("to", "Replace by", kWhite),
                            toleranceParameter(0.0), layersParameter()};
    operation.run = [](DocumentState state, const ParamSet& p, const OperationContext& context) {
        return replaceColors(std::move(state), {p.color("from")}, {p.color("to")}, p.real("tolerance"), p, context);
    };
    return operation;
}

Operation replaceSeveral()
{
    Operation operation;
    operation.id = "colors.replaceSeveral";
    operation.label = "Replace Several Colours";
    operation.parameters = {ParamSpec::colorList("from", "Colours", {})
                                .withHelp("All colours are replaced at the same time, each by the one at the same place below."),
                            ParamSpec::colorList("to", "Replace by", {}), toleranceParameter(0.0), layersParameter()};
    operation.run = [](DocumentState state, const ParamSet& p,
                       const OperationContext& context) -> Result<DocumentState> {
        const std::vector<Rgba8> from = p.colors("from");
        const std::vector<Rgba8> to = p.colors("to");
        if (from.size() != to.size())
            return Error{ErrorCode::InvalidArgument, "Both lists of colours must have the same length."};
        return replaceColors(std::move(state), from, to, p.real("tolerance"), p, context);
    };
    return operation;
}

Operation swapColors()
{
    Operation operation;
    operation.id = "colors.swap";
    operation.label = "Swap Two Colours";
    operation.parameters = {ParamSpec::color("first", "First colour", kBlack),
                            ParamSpec::color("second", "Second colour", kWhite), layersParameter()};
    operation.run = [](DocumentState state, const ParamSet& p, const OperationContext& context) {
        const Rgba8 first = p.color("first");
        const Rgba8 second = p.color("second");
        return replaceColors(std::move(state), {first, second}, {second, first}, 0.0, p, context);
    };
    return operation;
}

Operation mapColors()
{
    Operation operation;
    operation.id = "colors.mapToPalette";
    operation.label = "Map to Palette";
    operation.parameters = {ParamSpec::colorList("palette", "Palette", {}).withHelp("Every pixel takes the most similar of these colours."),
                            ditheringParameter(), strayParameter(), transparencyParameter(), layersParameter()};
    operation.suggest = [](const DocumentState& state, ParamSet& p) {
        p.setColors("palette", colorsOf(state.palette));
    };
    operation.run = [](DocumentState state, const ParamSet& p,
                       const OperationContext& context) -> Result<DocumentState> {
        const Result<std::vector<LayerId>> layers = layersFrom(state, p);
        if (!layers)
            return layers.error();
        PaletteMapping mapping;
        mapping.palette = p.colors("palette");
        mapping.dithering = ditheringFrom(p);
        mapping.removeStrayPixels = p.boolean("removeStrayPixels");
        mapping.hardTransparency = p.boolean("hardTransparency");
        return mapToPalette(std::move(state), layers.value(), mapping, context);
    };
    return operation;
}

Operation reduceColors()
{
    Operation operation;
    operation.id = "colors.reduce";
    operation.label = "Reduce Colours";
    operation.parameters = {
        ParamSpec::choice("method", "Method", "kMeans",
                          {{"kMeans", "Smallest visible difference (k-means)"},
                           {"distinct", "Clearly different colours, for yarns"},
                           {"medianCut", "Even spread of colours (median cut)"},
                           {"palette", "Given palette"}}),
        ParamSpec::integer("count", "Colours", 16, 2, 256).withHelp("Not used with a given palette."),
        ParamSpec::colorList("keep", "Always keep", {}).withHelp("These colours are part of the new palette in any case."),
        ParamSpec::boolean("existingColors", "Use only colours that occur in the design", true),
        ParamSpec::colorList("palette", "Palette", {}).withHelp("Used with the method \"Given palette\"."),
        ParamSpec::colorList("output", "Written as", {})
            .withHelp("Optional: a colour for each one of the palette, written in its place."),
        ditheringParameter(),
        strayParameter(),
        transparencyParameter(),
        ParamSpec::boolean("updatePalette", "Use the result as the design's palette", true),
        layersParameter()};
    operation.run = [](DocumentState state, const ParamSet& p,
                       const OperationContext& context) -> Result<DocumentState> {
        const Result<std::vector<LayerId>> layers = layersFrom(state, p);
        if (!layers)
            return layers.error();
        PaletteMapping mapping;
        const std::string method = p.text("method");
        if (method == "palette") {
            mapping.palette = p.colors("palette");
            mapping.output = p.colors("output");
        } else {
            const Result<ColorCounts> counts = countLayerColors(state, layers.value(), true, context);
            if (!counts)
                return counts.error();
            if (counts.value().colors.empty())
                return state; // nothing but transparency
            QuantizeRequest request;
            request.method = method == "medianCut" ? QuantizeMethod::MedianCut
                : method == "distinct"            ? QuantizeMethod::Distinct
                                                  : QuantizeMethod::KMeans;
            request.count = static_cast<std::size_t>(p.integer("count"));
            request.locked = p.colors("keep");
            if (request.locked.size() > request.count)
                return Error{ErrorCode::InvalidArgument, "There are more colours to keep than colours in the result."};
            request.existingColorsOnly = p.boolean("existingColors");
            request.cancelled = context.cancelled;
            mapping.palette = quantize(counts.value().colors, request);
            if (context.isCancelled())
                return cancelledError();
        }
        mapping.dithering = ditheringFrom(p);
        mapping.removeStrayPixels = p.boolean("removeStrayPixels");
        mapping.hardTransparency = p.boolean("hardTransparency");
        Result<DocumentState> result = mapToPalette(std::move(state), layers.value(), mapping, context);
        if (result && p.boolean("updatePalette")) {
            std::vector<Rgba8> colors = mapping.output.empty() ? mapping.palette : mapping.output;
            for (Rgba8& color : colors)
                color.a = 255;
            Palette palette = paletteOf(colors, "Reduced colours");
            adoptNames(palette, result.value().palette);
            result.value().palette = std::move(palette);
        }
        return result;
    };
    return operation;
}

Operation mergeSimilar()
{
    Operation operation;
    operation.id = "colors.mergeSimilar";
    operation.label = "Merge Similar Colours";
    operation.parameters
        = {ParamSpec::real("tolerance", "Largest difference", 3.0, 0.1, 30.0, 1)
               .withHelp("By CIEDE2000; about 1 is just visible. The most frequent colour of each group stays."),
           ParamSpec::boolean("updatePalette", "Merge the palette's colours, too", true), layersParameter()};
    operation.run = [](DocumentState state, const ParamSet& p,
                       const OperationContext& context) -> Result<DocumentState> {
        const Result<std::vector<LayerId>> layers = layersFrom(state, p);
        if (!layers)
            return layers.error();
        const Result<ColorCounts> counts = countLayerColors(state, layers.value(), true, context);
        if (!counts)
            return counts.error();
        if (counts.value().colors.size() > kMaxColorsToMerge)
            return Error{ErrorCode::LimitExceeded,
                         "There are more than 65536 different colours. Reduce the colours of this design instead."};
        std::vector<Rgba8> colors;
        for (const ColorCount& entry : counts.value().colors)
            colors.push_back(entry.color);
        const bool updatePalette = p.boolean("updatePalette");
        if (updatePalette) {
            // After those of the design, so that a colour in use stays.
            for (const PaletteEntry& entry : state.palette.entries)
                colors.push_back({entry.color.r, entry.color.g, entry.color.b, 255});
        }
        const std::vector<std::size_t> groups = groupSimilar(colors, p.real("tolerance"), context.cancelled);
        if (context.isCancelled())
            return cancelledError();
        ColorTable<Rgba8> merged;
        for (std::size_t i = 0; i < groups.size(); ++i) {
            // Only the first occurrence: a palette colour of the design has one already.
            if (!merged.find(colors[i]))
                merged[colors[i]] = colors[groups[i]];
        }
        const auto change = [&](Rgba8 color) {
            const Rgba8* found = merged.find({color.r, color.g, color.b, 255});
            return found ? Rgba8{found->r, found->g, found->b, color.a} : color;
        };
        if (updatePalette) {
            const Palette before = state.palette;
            recolor(state.palette, change);
            removeDuplicates(state.palette);
            adoptNames(state.palette, before);
        }
        return recolorLayers(std::move(state), layers.value(), change, context);
    };
    return operation;
}

Operation paletteFromDesign()
{
    Operation operation;
    operation.id = "colors.paletteFromDesign";
    operation.label = "Palette from Design";
    operation.parameters
        = {ParamSpec::choice("source", "Colours of", "design",
                             {{"design", "Whole design"}, {"layer", "Current layer"}, {"selection", "Selection"}}),
           ParamSpec::integer("count", "At most", 64, 1, 256)
               .withHelp("If there are more colours, the palette gets those that represent the others best."),
           ParamSpec::boolean("keepExisting", "Keep the colours of the present palette", false)};
    operation.run = [](DocumentState state, const ParamSet& p,
                       const OperationContext& context) -> Result<DocumentState> {
        const std::string source = p.text("source");
        const Result<ColorCounts> counts = countColors(state,
                                                       source == "layer"           ? CountedPixels::Layer
                                                           : source == "selection" ? CountedPixels::Selection
                                                                                   : CountedPixels::Design,
                                                       context);
        if (!counts)
            return counts.error();
        if (counts.value().colors.empty())
            return Error{ErrorCode::InvalidArgument, "There are only transparent pixels."};
        QuantizeRequest request;
        request.count = static_cast<std::size_t>(p.integer("count"));
        request.cancelled = context.cancelled;
        Palette palette = paletteOf(quantize(counts.value().colors, request), "Colours of the design");
        if (context.isCancelled())
            return cancelledError();
        adoptNames(palette, state.palette);
        if (p.boolean("keepExisting")) {
            Palette joined = state.palette;
            joined.entries.insert(joined.entries.end(), palette.entries.begin(), palette.entries.end());
            palette = std::move(joined);
            removeDuplicates(palette);
        }
        state.palette = std::move(palette);
        return state;
    };
    return operation;
}

Operation sortDesignPalette()
{
    Operation operation;
    operation.id = "colors.sortPalette";
    operation.label = "Sort Palette";
    operation.parameters = {ParamSpec::choice("by", "By", "hue",
                                              {{"hue", "Hue"},
                                               {"lightness", "Lightness"},
                                               {"chroma", "Saturation"},
                                               {"name", "Name"},
                                               {"usage", "Area in the design"}}),
                            ParamSpec::boolean("descending", "Reverse order", false)};
    operation.unavailable = emptyPaletteProblem;
    operation.run = [](DocumentState state, const ParamSet& p,
                       const OperationContext& context) -> Result<DocumentState> {
        const std::string by = p.text("by");
        const bool descending = p.boolean("descending");
        if (by == "usage") {
            const Result<ColorCounts> counts = countColors(state, CountedPixels::Design, context);
            if (!counts)
                return counts.error();
            ColorTable<std::uint64_t> usage;
            for (const ColorCount& entry : counts.value().colors)
                usage[{entry.color.r, entry.color.g, entry.color.b, 255}] += entry.pixels;
            // The largest area first is what one expects without "reverse".
            sortPalette(state.palette, PaletteOrder::Usage, !descending, [&](Rgba8 color) {
                const std::uint64_t* pixels = usage.find({color.r, color.g, color.b, 255});
                return pixels ? *pixels : 0;
            });
            return state;
        }
        sortPalette(state.palette,
                    by == "lightness"    ? PaletteOrder::Lightness
                        : by == "chroma" ? PaletteOrder::Chroma
                        : by == "name"   ? PaletteOrder::Name
                                         : PaletteOrder::Hue,
                    descending);
        return state;
    };
    return operation;
}

ParamSpec recolorParameter()
{
    return ParamSpec::boolean("recolorDesign", "Recolour the design in the same way", false);
}

/// Changes the palette and, if wanted, the pixels by the same rule.
Result<DocumentState> changePalette(DocumentState state, const ParamSet& p, const std::function<Rgba8(Rgba8)>& change,
                                    const OperationContext& context)
{
    recolor(state.palette, change);
    if (!p.boolean("recolorDesign"))
        return state;
    const Result<std::vector<LayerId>> layers = layersFrom(state, p);
    if (!layers)
        return layers.error();
    return recolorLayers(std::move(state), layers.value(), change, context);
}

Operation harmonise()
{
    Operation operation;
    operation.id = "colors.harmonise";
    operation.label = "Harmonise Colours";
    operation.parameters = {ParamSpec::choice("scheme", "Scheme", "analogous",
                                              {{"monochromatic", "One hue"},
                                               {"analogous", "Analogous"},
                                               {"complementary", "Complementary"},
                                               {"splitComplementary", "Split complementary"},
                                               {"triadic", "Triadic"},
                                               {"tetradic", "Tetradic"}}),
                            ParamSpec::color("base", "Leading colour", kBlack).withHelp("Its hue is the first one of the scheme."),
                            ParamSpec::real("strength", "Strength", 100.0, 0.0, 100.0, 0, " %"), recolorParameter(),
                            layersParameter()};
    operation.unavailable = emptyPaletteProblem;
    operation.suggest = [](const DocumentState& state, ParamSet& p) {
        // The most vivid colour usually leads a design.
        double most = -1.0;
        for (const PaletteEntry& entry : state.palette.entries) {
            if (const double chroma = toLch(entry.color).c; chroma > most) {
                most = chroma;
                p.setColor("base", {entry.color.r, entry.color.g, entry.color.b, 255});
            }
        }
    };
    operation.run = [](DocumentState state, const ParamSet& p,
                       const OperationContext& context) -> Result<DocumentState> {
        const std::string id = p.text("scheme");
        const HarmonyScheme scheme = id == "monochromatic"   ? HarmonyScheme::Monochromatic
            : id == "complementary"      ? HarmonyScheme::Complementary
            : id == "splitComplementary" ? HarmonyScheme::SplitComplementary
            : id == "triadic"            ? HarmonyScheme::Triadic
            : id == "tetradic"           ? HarmonyScheme::Tetradic
                                         : HarmonyScheme::Analogous;
        const Lch base = toLch(p.color("base"));
        if (base.c < kGreyChroma)
            return Error{ErrorCode::InvalidArgument, "The leading colour is grey and has no hue. Choose a more vivid one."};
        const std::vector<double> hues = harmonyHues(scheme, base.h);
        const double strength = p.real("strength") / 100.0;
        return changePalette(std::move(state), p, [&](Rgba8 color) { return harmonized(color, hues, strength); }, context);
    };
    return operation;
}

Operation adjustPalette()
{
    Operation operation;
    operation.id = "colors.adjustPalette";
    operation.label = "Adjust Palette";
    operation.parameters = {ParamSpec::real("hue", "Hue", 0.0, -180.0, 180.0, 0, "\xC2\xB0"),
                            ParamSpec::real("saturation", "Saturation", 0.0, -100.0, 100.0, 0, " %"),
                            ParamSpec::real("lightness", "Lightness", 0.0, -100.0, 100.0, 0, " %"), recolorParameter(),
                            layersParameter()};
    operation.unavailable = emptyPaletteProblem;
    operation.run = [](DocumentState state, const ParamSet& p, const OperationContext& context) {
        const ColorAdjustment adjustment{p.real("hue"), p.real("saturation") / 100.0, p.real("lightness") / 100.0};
        return changePalette(std::move(state), p, [&](Rgba8 color) { return adjusted(color, adjustment); }, context);
    };
    return operation;
}

} // namespace

void registerColorOperations(OperationRegistry& registry)
{
    registry.add(replaceColor());
    registry.add(replaceSeveral());
    registry.add(swapColors());
    registry.add(mapColors());
    registry.add(reduceColors());
    registry.add(mergeSimilar());
    registry.add(paletteFromDesign());
    registry.add(sortDesignPalette());
    registry.add(harmonise());
    registry.add(adjustPalette());
}

} // namespace loom
