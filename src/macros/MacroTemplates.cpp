#include "macros/MacroTemplates.h"

#include "colors/Palette.h"

#include <QCoreApplication>

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace loom {
namespace {

using namespace Qt::StringLiterals;

struct Text {
    Q_DECLARE_TR_FUNCTIONS(MacroTemplates)
};

ParamSet defaultPaletteValues()
{
    std::vector<Rgba8> colors;
    for (const PaletteEntry& entry : Palette::defaultPalette().entries)
        colors.push_back(entry.color);
    ParamSet values;
    values.setColors("palette", colors);
    values.set("layers", "all");
    return values;
}

} // namespace

std::vector<MacroTemplate> macroTemplates()
{
    const auto real = [](double value) { return ParamValue(value); };
    const auto whole = [](int value) { return ParamValue(std::int64_t{value}); };
    const auto text = [](const char* value) { return ParamValue(std::string(value)); };

    std::vector<MacroTemplate> templates;
    templates.push_back(
        {u"template.production"_s,
         {Text::tr("Prepare for Production"),
          Text::tr("Reduces noise, reduces the design to 16 colours, maps them to a palette and resizes the design to "
                   "1000 pixels in width. Duplicate it to set your own yarn colours and size. Batch processing then "
                   "exports the results."),
          {{"image.median", {{"radius", whole(1)}}},
           {"colors.reduce", {{"count", whole(16)}, {"layers", text("all")}}},
           {"colors.mapToPalette", defaultPaletteValues()},
           {"transform.canvasResize",
            {{"width", whole(1000)}, {"proportional", ParamValue(true)}, {"resampling", text("nearest")}}}}}});
    templates.push_back(
        {u"template.scan"_s,
         {Text::tr("Clean Up a Scan"),
          Text::tr("Cuts off the border of a scan, stretches the contrast and removes noise. Straightening is switched off: "
                   "it only works for scans that show straight lines or edges."),
          {{"image.straighten", {{"fill", text("#FFFFFF")}}, false},
           {"image.cropToContent", {{"least", whole(4)}}},
           {"image.autoContrast", {}},
           {"image.nonLocalMeans", {{"strength", real(10.0)}}}}}});
    templates.push_back(
        {u"template.flatColors"_s,
         {Text::tr("Flat Colours for Jacquard"),
          Text::tr("Merges similar colours and removes specks, so that each area has one clean colour. Creates no new "
                   "colours."),
          {{"colors.mergeSimilar", {{"tolerance", real(5.0)}}},
           {"image.majority", {{"radius", whole(1)}}},
           {"image.removeSpecks", {{"size", whole(6)}}}}}});
    templates.push_back(
        {u"template.repeat"_s,
         {Text::tr("Seamless Repeat Sheet"),
          Text::tr("Blends opposite edges into each other and lays out 3 × 3 repeats to check the seams."),
          {{"rapport.matchEdges", {{"width", whole(16)}}},
           {"rapport.tile", {{"columns", whole(3)}, {"rows", whole(3)}}}}}});
    templates.push_back(
        {u"template.preview"_s,
         {Text::tr("Small Preview Image"),
          Text::tr("Makes the design 800 pixels wide with smooth reduction, for catalogues and e-mail."),
          {{"transform.canvasResize",
            {{"width", whole(800)}, {"proportional", ParamValue(true)}, {"resampling", text("area")}}}}}});
    return templates;
}

} // namespace loom
