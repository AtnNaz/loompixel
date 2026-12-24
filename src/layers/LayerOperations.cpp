#include "layers/LayerOperations.h"

#include "layers/LayerPixels.h"
#include "layers/LayerStack.h"

#include <functional>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace loom {
namespace {

using Run = std::function<Result<DocumentState>(DocumentState, const ParamSet&, const OperationContext&)>;

Operation make(std::string id, std::string label, std::vector<ParamSpec> parameters, Run run)
{
    Operation operation;
    operation.id = std::move(id);
    operation.label = std::move(label);
    operation.parameters = std::move(parameters);
    operation.run = std::move(run);
    return operation;
}

StackItem active(const DocumentState& state) { return StackItem::ofLayer(state.activeLayer); }

} // namespace

void registerLayerOperations(OperationRegistry& registry)
{
    const auto nameSpec = [](const char* help) {
        return ParamSpec::text("name", "Name", "").withHelp(help);
    };
    registry.add(make("layer.new", "New Layer", {nameSpec("Leave empty to number the layers.")},
                      [](DocumentState state, const ParamSet& values, const OperationContext&) {
                          return addLayer(std::move(state), values.text("name"));
                      }));
    registry.add(make("layer.duplicate", "Duplicate Layer", {},
                      [](DocumentState state, const ParamSet&, const OperationContext&) {
                          const StackItem item = active(state);
                          return duplicateItem(std::move(state), item);
                      }));
    Operation remove = make("layer.delete", "Delete Layer", {},
                            [](DocumentState state, const ParamSet&, const OperationContext&) {
                                const StackItem item = active(state);
                                return removeItems(std::move(state), {item});
                            });
    remove.destructive = true;
    registry.add(std::move(remove));

    Operation rename = make("layer.rename", "Rename Layer", {ParamSpec::text("name", "Name", "Layer")},
                            [](DocumentState state, const ParamSet& values, const OperationContext&) {
                                const StackItem item = active(state);
                                return renameItem(std::move(state), item, values.text("name"));
                            });
    rename.suggest = [](const DocumentState& state, ParamSet& values) {
        if (const Layer* layer = state.findLayer(state.activeLayer))
            values.set("name", layer->name);
    };
    registry.add(std::move(rename));
    registry.add(make("layer.visible", "Layer Visibility", {ParamSpec::boolean("visible", "Visible", true)},
                      [](DocumentState state, const ParamSet& values, const OperationContext&) {
                          const StackItem item = active(state);
                          return setItemVisible(std::move(state), item, values.boolean("visible"));
                      }));
    registry.add(make("layer.locked", "Layer Lock", {ParamSpec::boolean("locked", "Locked", true)},
                      [](DocumentState state, const ParamSet& values, const OperationContext&) {
                          const StackItem item = active(state);
                          return setItemLocked(std::move(state), item, values.boolean("locked"));
                      }));
    Operation opacity
        = make("layer.opacity", "Layer Opacity", {ParamSpec::real("opacity", "Opacity", 100.0, 0.0, 100.0, 0, " %")},
               [](DocumentState state, const ParamSet& values, const OperationContext&) {
                   const StackItem item = active(state);
                   return setItemOpacity(std::move(state), item, static_cast<float>(values.real("opacity") / 100.0));
               });
    opacity.suggest = [](const DocumentState& state, ParamSet& values) {
        if (const Layer* layer = state.findLayer(state.activeLayer))
            values.set("opacity", ParamValue(static_cast<double>(layer->opacity) * 100.0));
    };
    registry.add(std::move(opacity));
    registry.add(make("layer.setEntry", "Set Layer Metadata",
                      {ParamSpec::text("key", "Name", "note"),
                       ParamSpec::text("value", "Value", "").withHelp("Leave empty to remove the entry.")},
                      [](DocumentState state, const ParamSet& values, const OperationContext&) {
                          std::map<std::string, std::string> metadata;
                          if (const Layer* layer = state.findLayer(state.activeLayer))
                              metadata = layer->metadata;
                          if (values.text("value").empty())
                              metadata.erase(values.text("key"));
                          else
                              metadata[values.text("key")] = values.text("value");
                          const LayerId id = state.activeLayer;
                          return setLayerMetadata(std::move(state), id, std::move(metadata));
                      }));

    struct Move {
        const char* id;
        const char* label;
        StackMove move;
    };
    for (const Move& entry : {Move{"layer.up", "Move Layer Up", StackMove::Up},
                              Move{"layer.down", "Move Layer Down", StackMove::Down},
                              Move{"layer.top", "Move Layer to Top", StackMove::Top},
                              Move{"layer.bottom", "Move Layer to Bottom", StackMove::Bottom}}) {
        registry.add(make(entry.id, entry.label, {},
                          [move = entry.move](DocumentState state, const ParamSet&, const OperationContext&) {
                              const StackItem item = active(state);
                              return moveItem(std::move(state), item, move);
                          }));
    }

    registry.add(make("layer.group", "Group Layers", {nameSpec("Leave empty to number the groups.")},
                      [](DocumentState state, const ParamSet& values, const OperationContext&) {
                          const LayerId id = state.activeLayer;
                          return groupLayers(std::move(state), {id}, values.text("name"));
                      }));
    Operation dissolve = make("layer.ungroup", "Ungroup Layers", {},
                              [](DocumentState state, const ParamSet&, const OperationContext&) {
                                  const GroupId group = state.findLayer(state.activeLayer)->group;
                                  return ungroup(std::move(state), group);
                              });
    dissolve.unavailable = [](const DocumentState& state) -> std::optional<std::string> {
        const Layer* layer = state.findLayer(state.activeLayer);
        if (!layer || layer->group == 0)
            return "The current layer is not in a group.";
        return std::nullopt;
    };
    registry.add(std::move(dissolve));

    for (const bool cut : {false, true}) {
        Operation operation = make(cut ? "layer.cutSelection" : "layer.copySelection",
                                   cut ? "Cut Selection to New Layer" : "Copy Selection to New Layer", {},
                                   [cut](DocumentState state, const ParamSet&, const OperationContext& context) {
                                       return layerFromSelection(std::move(state), cut, context);
                                   });
        operation.unavailable = [cut](const DocumentState& state) { return layerFromSelectionProblem(state, cut); };
        registry.add(std::move(operation));
    }

    struct Merge {
        const char* id;
        const char* label;
        std::optional<std::string> (*problem)(const DocumentState&);
        Result<DocumentState> (*run)(DocumentState, const OperationContext&);
    };
    for (const Merge& entry : {Merge{"layer.mergeDown", "Merge Down", mergeDownProblem, mergeDown},
                               Merge{"layer.mergeVisible", "Merge Visible Layers", mergeVisibleProblem, mergeVisible},
                               Merge{"layer.flatten", "Flatten Design", flattenProblem, flatten}}) {
        Operation operation = make(entry.id, entry.label, {},
                                   [run = entry.run](DocumentState state, const ParamSet&,
                                                     const OperationContext& context) {
                                       return run(std::move(state), context);
                                   });
        operation.unavailable = entry.problem;
        operation.destructive = true;
        registry.add(std::move(operation));
    }
}

} // namespace loom
