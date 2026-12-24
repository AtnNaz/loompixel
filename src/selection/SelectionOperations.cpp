#include "selection/Selection.h"

#include "selection/ColorSelection.h"
#include "selection/Content.h"
#include "selection/Mask.h"
#include "selection/MaskTiles.h"

#include <functional>
#include <optional>
#include <string>
#include <utility>

namespace loom {
namespace {

using namespace selection;

std::optional<std::string> nothingSelected(const DocumentState& state)
{
    if (!state.selection)
        return "Nothing is selected.";
    return std::nullopt;
}

/// Stores a new mask. Keeps the old one when both are equal, so that no undo
/// step without effect comes about. An operation that would leave nothing
/// selected fails instead of silently freeing the whole canvas for edits.
Result<DocumentState> withSelection(DocumentState state, MaskPtr mask, const OperationContext& context,
                                    const char* whenEmpty)
{
    if (context.isCancelled())
        return cancelledError();
    if (!mask)
        return Error{ErrorCode::InvalidArgument, whenEmpty};
    if (!sameMask(state.selection, mask))
        state.selection = std::move(mask);
    return state;
}

ParamSpec radiusParameter(const char* label, int value)
{
    return ParamSpec::integer("radius", label, value, 1, kMaxEffectRadius, " px");
}

ParamSpec cornersParameter()
{
    return ParamSpec::choice("corners", "Corners", "round", {{"round", "Round"}, {"square", "Square"}});
}

ParamSpec canvasEdgeParameter(bool value)
{
    return ParamSpec::boolean("canvasEdge", "Apply at the edge of the canvas", value)
        .withHelp("Off: the selection is treated as if it went on beyond the canvas.");
}

Corners cornersOf(const ParamSet& values)
{
    return values.text("corners") == "square" ? Corners::Square : Corners::Round;
}

Outside outsideOf(const ParamSet& values)
{
    return values.boolean("canvasEdge") ? Outside::Unselected : Outside::ContinuesEdge;
}

} // namespace

void registerSelectionOperations(OperationRegistry& registry, std::function<Rgba8()> drawingColor)
{
    const auto suggestColor = [current = std::move(drawingColor)](const DocumentState&, ParamSet& values) {
        if (current)
            values.setColor("color", current());
    };

    Operation all;
    all.id = "selection.all";
    all.label = "Select All";
    all.run = [](DocumentState state, const ParamSet&, const OperationContext& context) {
        MaskPtr mask = everything(state.size);
        return withSelection(std::move(state), std::move(mask), context, "");
    };
    registry.add(std::move(all));

    Operation none;
    none.id = "selection.none";
    none.label = "Deselect";
    none.run = [](DocumentState state, const ParamSet&, const OperationContext&) -> Result<DocumentState> {
        state.selection = nullptr;
        return state;
    };
    registry.add(std::move(none));

    Operation inverse;
    inverse.id = "selection.inverse";
    inverse.label = "Invert Selection";
    inverse.unavailable = nothingSelected;
    inverse.run = [](DocumentState state, const ParamSet&, const OperationContext& context) {
        MaskPtr mask = inverted(state.size, state.selection);
        return withSelection(std::move(state), std::move(mask), context,
                             "Everything is selected, so the inverse would be empty.");
    };
    registry.add(std::move(inverse));

    Operation color;
    color.id = "selection.byColor";
    color.label = "Select by Colour";
    color.parameters = {ParamSpec::color("color", "Colour", kBlack),
                        ParamSpec::integer("tolerance", "Tolerance", 0, 0, 255)
                            .withHelp("Largest difference in the red, green, blue or alpha value. 0 selects "
                                      "exactly this colour."),
                        sampledLayersParameter(), maskModeParameter()};
    color.suggest = suggestColor;
    color.run = [](DocumentState state, const ParamSet& values,
                   const OperationContext& context) -> Result<DocumentState> {
        const ColorMatch match{values.color("color"), values.integer("tolerance"), values.text("layers") == "all"};
        const MaskPtr found = byColor(state, match, context);
        if (!found && !context.isCancelled())
            return Error{ErrorCode::InvalidArgument, "No pixel has this colour."};
        MaskPtr mask = combine(normalized(state.selection), found, maskModeFromId(values.text("mode")));
        return withSelection(std::move(state), std::move(mask), context, "Nothing would be left of the selection.");
    };
    registry.add(std::move(color));

    Operation content;
    content.id = "selection.growToContent";
    content.label = "Grow to Layer Content";
    content.unavailable = [](const DocumentState& state) -> std::optional<std::string> {
        if (!state.findLayer(state.activeLayer))
            return "The design has no layer to work on.";
        return std::nullopt;
    };
    content.run = [](DocumentState state, const ParamSet&, const OperationContext& context) {
        MaskPtr mask = grownToContent(state, context);
        return withSelection(std::move(state), std::move(mask), context, "The current layer is empty.");
    };
    registry.add(std::move(content));

    Operation feather;
    feather.id = "selection.feather";
    feather.label = "Feather Selection";
    feather.unavailable = nothingSelected;
    feather.parameters = {radiusParameter("Radius", 5).withHelp(
                              "The edge fades out over this many pixels on each side. Changing pixels through a "
                              "soft edge mixes colours and so creates new ones."),
                          canvasEdgeParameter(false)};
    feather.run = [](DocumentState state, const ParamSet& values, const OperationContext& context) {
        MaskPtr mask = feathered(state.selection, values.integer("radius"), outsideOf(values), context);
        return withSelection(std::move(state), std::move(mask), context,
                             "The selection is too small for this radius.");
    };
    registry.add(std::move(feather));

    Operation expand;
    expand.id = "selection.expand";
    expand.label = "Expand Selection";
    expand.unavailable = nothingSelected;
    expand.parameters = {radiusParameter("Expand by", 1), cornersParameter()};
    expand.run = [](DocumentState state, const ParamSet& values, const OperationContext& context) {
        MaskPtr mask = expanded(state.selection, values.integer("radius"), cornersOf(values), context);
        return withSelection(std::move(state), std::move(mask), context, "Nothing is selected.");
    };
    registry.add(std::move(expand));

    Operation contract;
    contract.id = "selection.contract";
    contract.label = "Contract Selection";
    contract.unavailable = nothingSelected;
    contract.parameters = {radiusParameter("Contract by", 1), cornersParameter(), canvasEdgeParameter(true)};
    contract.run = [](DocumentState state, const ParamSet& values, const OperationContext& context) {
        MaskPtr mask
            = contracted(state.selection, values.integer("radius"), cornersOf(values), outsideOf(values), context);
        return withSelection(std::move(state), std::move(mask), context,
                             "Nothing would be left of the selection.");
    };
    registry.add(std::move(contract));

    Operation band;
    band.id = "selection.border";
    band.label = "Select Border";
    band.unavailable = nothingSelected;
    band.parameters = {ParamSpec::integer("width", "Width", 3, 1, kMaxEffectRadius, " px"),
                       ParamSpec::choice("position", "Position", "inside",
                                         {{"inside", "Inside the edge"},
                                          {"centre", "On both sides"},
                                          {"outside", "Outside the edge"}}),
                       cornersParameter(), canvasEdgeParameter(true)};
    band.run = [](DocumentState state, const ParamSet& values, const OperationContext& context) {
        const int width = values.integer("width");
        const std::string position = values.text("position");
        const int inner = position == "inside" ? width : position == "outside" ? 0 : width / 2;
        MaskPtr mask = border(state.selection, width - inner, inner, cornersOf(values), outsideOf(values), context);
        return withSelection(std::move(state), std::move(mask), context, "There is no edge to follow.");
    };
    registry.add(std::move(band));

    Operation fill;
    fill.id = "selection.fill";
    fill.label = "Fill Selection";
    fill.parameters = {ParamSpec::color("color", "Colour", kBlack)};
    fill.suggest = suggestColor;
    fill.unavailable = activeLayerProblem;
    fill.run = [](DocumentState state, const ParamSet& values, const OperationContext& context) {
        return fillSelected(std::move(state), values.color("color"), context);
    };
    registry.add(std::move(fill));

    Operation clear;
    clear.id = "selection.clear";
    clear.label = "Clear Selected Pixels";
    clear.unavailable = [](const DocumentState& state) {
        const std::optional<std::string> problem = nothingSelected(state);
        return problem ? problem : activeLayerProblem(state);
    };
    clear.run = [](DocumentState state, const ParamSet&, const OperationContext& context) {
        return fillSelected(std::move(state), kTransparent, context);
    };
    registry.add(std::move(clear));

    Operation duplicate;
    duplicate.id = "selection.duplicate";
    duplicate.label = "Duplicate to New Layer";
    duplicate.run = [](DocumentState state, const ParamSet&, const OperationContext&) {
        return duplicateSelected(std::move(state));
    };
    registry.add(std::move(duplicate));

    Operation crop;
    crop.id = "selection.crop";
    crop.label = "Crop Canvas to Selection";
    crop.destructive = true;
    crop.unavailable = nothingSelected;
    crop.run = [](DocumentState state, const ParamSet&, const OperationContext& context) {
        return cropToSelection(std::move(state), context);
    };
    registry.add(std::move(crop));
}

} // namespace loom
