#pragma once

#include "core/Result.h"
#include "document/DocumentState.h"

#include <cstddef>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace loom {

/// A layer or a group; exactly one of the two ids is set.
struct StackItem {
    LayerId layer = 0;
    GroupId group = 0;

    [[nodiscard]] static StackItem ofLayer(LayerId id) { return {id, 0}; }
    [[nodiscard]] static StackItem ofGroup(GroupId id) { return {0, id}; }
    [[nodiscard]] bool isGroup() const { return group != 0; }
    friend bool operator==(const StackItem&, const StackItem&) = default;
};

// Changes of the layer stack. Every function takes a state and returns the next
// one or explains why it cannot. The results keep the rules of isValidState():
// members of a group stay adjacent, groups do not nest and the last layer stays.
// A group disappears together with its last member.
//
// A lock protects pixels, opacity and existence. Order, name and visibility may
// still change.

/// Why the state cannot take `count` more layers, or nothing when it can.
[[nodiscard]] std::optional<Error> layerLimitProblem(const DocumentState& state, std::size_t count = 1);

/// Puts `layer` directly above the active layer and makes it active. It joins
/// the active layer's group unless that group is locked or hidden: a new layer
/// has to be usable at once. The layer gets a new id; returns that id.
LayerId insertAboveActive(DocumentState& state, Layer layer);

/// An empty layer above the active one. An empty name becomes "Layer <n>".
[[nodiscard]] Result<DocumentState> addLayer(DocumentState state, const std::string& name = {});
/// Groups go with all of their layers.
[[nodiscard]] Result<DocumentState> removeItems(DocumentState state, const std::vector<StackItem>& items);
/// The copy lies directly above the original and becomes active.
[[nodiscard]] Result<DocumentState> duplicateItem(DocumentState state, const StackItem& item);

/// Fails for a name without visible characters; removes spaces at both ends.
[[nodiscard]] Result<DocumentState> renameItem(DocumentState state, const StackItem& item, const std::string& name);
[[nodiscard]] Result<DocumentState> setItemVisible(DocumentState state, const StackItem& item, bool visible);
[[nodiscard]] Result<DocumentState> setItemLocked(DocumentState state, const StackItem& item, bool locked);
/// `opacity` is 0..1. Fails for a locked item.
[[nodiscard]] Result<DocumentState> setItemOpacity(DocumentState state, const StackItem& item, float opacity);
[[nodiscard]] Result<DocumentState> setLayerMetadata(DocumentState state, LayerId layer,
                                                     std::map<std::string, std::string> metadata);

/// Moves items, keeping their order, into group `into` (0: outside of groups),
/// directly above `below` or, without it, to the bottom. `below` has to be a
/// member of `into`, or an ungrouped layer or a group when `into` is 0. It may
/// be one of the moved items.
[[nodiscard]] Result<DocumentState> moveItems(DocumentState state, const std::vector<StackItem>& items, GroupId into,
                                              const std::optional<StackItem>& below);

enum class StackMove { Up, Down, Top, Bottom };
/// Up and Down go one step as shown in the layer list: a layer passes through
/// groups, a group passes over them. Top and Bottom stay inside the layer's
/// group. Fails when there is no further position.
[[nodiscard]] Result<DocumentState> moveItem(DocumentState state, const StackItem& item, StackMove move);
[[nodiscard]] bool canMoveItem(const DocumentState& state, const StackItem& item, StackMove move);

/// Puts layers into a new group at the place of the topmost one. An empty name
/// becomes "Group <n>".
[[nodiscard]] Result<DocumentState> groupLayers(DocumentState state, const std::vector<LayerId>& layers,
                                                const std::string& name = {});
/// Dissolves a group. Its opacity, visibility and lock pass to the members, so
/// the design looks the same.
[[nodiscard]] Result<DocumentState> ungroup(DocumentState state, GroupId group);

/// Moves the opacity of a group into its members without changing the picture.
void absorbGroupOpacity(DocumentState& state, GroupId group);
/// Removes groups that no layer refers to.
void removeEmptyGroups(DocumentState& state);

} // namespace loom
