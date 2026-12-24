#include "pattern_fill/RapportOperations.h"

#include "pattern_fill/RepeatFinder.h"
#include "pattern_fill/RepeatRender.h"
#include "pattern_fill/SeamAnalysis.h"

#include <optional>
#include <string>
#include <utility>

namespace loom {
namespace {

constexpr const char* kArrangementHelp
    = "The arrangement is adapted so that the endless repeat stays the same. Where no arrangement can do that, it is "
      "set to straight.";

/// `direction`: 1 brings the seams to the middle, -1 takes them back.
Result<DocumentState> moveSeams(const DocumentState& state, int direction, const OperationContext& context)
{
    const MovableAxes axes = movableAxes(state.rapport, state.size);
    const Point half{axes.x ? state.size.width / 2 : 0, axes.y ? state.size.height / 2 : 0};
    return offsetInRepeat(state, {direction * half.x, direction * half.y}, context);
}

std::optional<std::string> seamsProblem(const DocumentState& state)
{
    const MovableAxes axes = movableAxes(state.rapport, state.size);
    if (axes.x || axes.y)
        return std::nullopt;
    return "The seams of a mirrored repeat cannot be moved without losing a part of the design.";
}

} // namespace

void registerRapportOperations(OperationRegistry& registry)
{
    Operation centre;
    centre.id = kSeamsToCentreOperation;
    centre.label = "Move Seams to Centre";
    centre.run = [](const DocumentState& state, const ParamSet&, const OperationContext& context) {
        return moveSeams(state, 1, context);
    };
    centre.unavailable = seamsProblem;
    registry.add(std::move(centre));

    Operation edges;
    edges.id = kSeamsToEdgesOperation;
    edges.label = "Move Seams Back to Edges";
    edges.run = [](const DocumentState& state, const ParamSet&, const OperationContext& context) {
        return moveSeams(state, -1, context);
    };
    edges.unavailable = seamsProblem;
    registry.add(std::move(edges));

    Operation offset;
    offset.id = kOffsetOperation;
    offset.label = "Offset with Wrap-Around";
    offset.parameters = {
        ParamSpec::integer("x", "Move right", 0, -kMaxCanvasDimension, kMaxCanvasDimension, " px"),
        ParamSpec::integer("y", "Move down", 0, -kMaxCanvasDimension, kMaxCanvasDimension, " px"),
    };
    offset.run = [](const DocumentState& state, const ParamSet& values, const OperationContext& context) {
        return offsetInRepeat(state, {-values.integer("x"), -values.integer("y")}, context);
    };
    offset.unavailable = seamsProblem;
    registry.add(std::move(offset));

    Operation match;
    match.id = kMatchEdgesOperation;
    match.label = "Match Edges";
    match.parameters = {
        ParamSpec::integer("width", "Strip on each side", 16, 1, 1024, " px"),
        ParamSpec::choice("seams", "Seams", "both",
                          {{"both", "All"}, {"vertical", "Between columns"}, {"horizontal", "Between rows"}}),
        ParamSpec::boolean("existingColors", "Use existing colours only", true)
            .withHelp("Mixes the pixels of both sides instead of their colours, so that no new colours appear."),
    };
    match.run = [](DocumentState state, const ParamSet& values, const OperationContext& context) {
        const std::string seams = values.text("seams");
        return matchEdges(std::move(state),
                          {values.integer("width"), seams != "horizontal", seams != "vertical",
                           values.boolean("existingColors")},
                          context);
    };
    match.unavailable = activeLayerProblem;
    registry.add(std::move(match));

    Operation tile;
    tile.id = kTileDesignOperation;
    tile.label = "Tile into Design";
    tile.parameters = {
        ParamSpec::integer("columns", "Repeats across", 2, 1, 1000).withHelp(kArrangementHelp),
        ParamSpec::integer("rows", "Repeats down", 2, 1, 1000).withHelp(kArrangementHelp),
    };
    tile.run = [](const DocumentState& state, const ParamSet& values, const OperationContext& context) {
        return tileDesign(state, values.integer("columns"), values.integer("rows"), context);
    };
    registry.add(std::move(tile));

    Operation crop;
    crop.id = kCropToRepeatOperation;
    crop.label = "Crop to Smallest Repeat";
    crop.run = [](DocumentState state, const ParamSet&, const OperationContext& context) {
        return cropToSmallestRepeat(std::move(state), context);
    };
    crop.destructive = true;
    registry.add(std::move(crop));
}

} // namespace loom
