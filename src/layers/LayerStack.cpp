#include "layers/LayerStack.h"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <string_view>
#include <utility>

namespace loom {
namespace {

/// More than this many layers would make a project that cannot be opened.
constexpr std::size_t kMaxLayers = 4096;

/// The stack as it is shown in the layer list: single layers and whole groups,
/// from bottom to top. Working on this form keeps members adjacent.
struct Node {
    GroupId group = 0;
    std::vector<Layer> layers; ///< exactly one when `group` is 0
};

std::vector<Node> takeNodes(DocumentState& state)
{
    std::vector<Node> nodes;
    for (Layer& layer : state.layers) {
        if (layer.group == 0 || nodes.empty() || nodes.back().group != layer.group)
            nodes.push_back({layer.group, {}});
        nodes.back().layers.push_back(std::move(layer));
    }
    state.layers.clear();
    return nodes;
}

void putNodes(DocumentState& state, std::vector<Node> nodes)
{
    state.layers.clear();
    for (Node& node : nodes) {
        for (Layer& layer : node.layers) {
            layer.group = node.group;
            state.layers.push_back(std::move(layer));
        }
    }
    removeEmptyGroups(state);
}

Error invalid(std::string message) { return {ErrorCode::InvalidArgument, std::move(message)}; }
Error missing() { return invalid("The layer does not exist any more."); }

bool exists(const DocumentState& state, const StackItem& item)
{
    return item.isGroup() ? state.findGroup(item.group) != nullptr : state.findLayer(item.layer) != nullptr;
}

bool contains(const std::vector<StackItem>& items, const StackItem& item)
{
    return std::find(items.begin(), items.end(), item) != items.end();
}

/// Whether the layer is meant by one of the items, by itself or with its group.
bool covers(const std::vector<StackItem>& items, const Layer& layer)
{
    return contains(items, StackItem::ofLayer(layer.id))
        || (layer.group != 0 && contains(items, StackItem::ofGroup(layer.group)));
}

std::string trimmed(const std::string& text)
{
    constexpr std::string_view kSpace = " \t\r\n";
    const std::size_t first = text.find_first_not_of(kSpace);
    return first == std::string::npos ? std::string() : text.substr(first, text.find_last_not_of(kSpace) - first + 1);
}

template <typename Items>
bool isNameUsed(const Items& items, const std::string& name)
{
    return std::any_of(items.begin(), items.end(), [&](const auto& item) { return item.name == name; });
}

template <typename Items>
std::string numberedName(const Items& items, const std::string& prefix)
{
    std::size_t number = items.size() + 1;
    while (isNameUsed(items, prefix + std::to_string(number)))
        ++number;
    return prefix + std::to_string(number);
}

/// "Leaf copy", then "Leaf copy 2" instead of "Leaf copy copy".
template <typename Items>
std::string copyName(const Items& items, const std::string& name)
{
    constexpr std::string_view kSuffix = " copy";
    std::string base = name;
    const std::size_t digits = base.find_last_not_of("0123456789") + 1;
    if (digits < base.size() && digits > 0 && base[digits - 1] == ' ' && base.substr(0, digits - 1).ends_with(kSuffix))
        base.resize(digits - 1);
    if (!base.ends_with(kSuffix))
        base = name + std::string(kSuffix);
    std::string result = base;
    for (int number = 2; isNameUsed(items, result); ++number)
        result = base + " " + std::to_string(number);
    return result;
}

std::size_t indexOf(const DocumentState& state, LayerId id)
{
    const auto it = std::find_if(state.layers.begin(), state.layers.end(), [id](const Layer& l) { return l.id == id; });
    return static_cast<std::size_t>(it - state.layers.begin());
}

std::ptrdiff_t signedIndex(std::size_t index) { return static_cast<std::ptrdiff_t>(index); }

/// The items on the same level as one of them, bottom to top.
struct Neighbours {
    std::vector<StackItem> siblings;
    std::size_t index = 0;
};

Neighbours neighboursOf(const DocumentState& state, const StackItem& item)
{
    const Layer* self = state.findLayer(item.layer);
    const GroupId inside = item.isGroup() || !self ? 0 : self->group;
    Neighbours result;
    for (const Layer& layer : state.layers) {
        StackItem sibling = StackItem::ofLayer(layer.id);
        if (inside != 0) {
            if (layer.group != inside)
                continue;
        } else if (layer.group != 0) {
            sibling = StackItem::ofGroup(layer.group);
            if (!result.siblings.empty() && result.siblings.back() == sibling)
                continue;
        }
        if (sibling == item)
            result.index = result.siblings.size();
        result.siblings.push_back(sibling);
    }
    return result;
}

struct Destination {
    GroupId into = 0;
    std::optional<StackItem> below;
};

std::optional<Destination> destinationOf(const DocumentState& state, const StackItem& item, StackMove move)
{
    if (!exists(state, item))
        return std::nullopt;
    const Neighbours neighbours = neighboursOf(state, item);
    const std::vector<StackItem>& siblings = neighbours.siblings;
    const std::size_t index = neighbours.index;
    if (siblings.empty() || siblings[index] != item)
        return std::nullopt; // a group without layers
    const Layer* self = state.findLayer(item.layer);
    const GroupId inside = item.isGroup() ? 0 : self->group;
    const bool isTop = index + 1 == siblings.size();
    const bool isBottom = index == 0;
    const auto belowPosition = [&](const std::vector<StackItem>& list, std::size_t i) {
        return i == 0 ? std::optional<StackItem>() : std::optional(list[i - 1]);
    };

    switch (move) {
    case StackMove::Top:
        return isTop ? std::nullopt : std::optional(Destination{inside, siblings.back()});
    case StackMove::Bottom:
        return isBottom ? std::nullopt : std::optional(Destination{inside, std::nullopt});
    case StackMove::Up:
        if (isTop)
            return inside == 0 ? std::nullopt : std::optional(Destination{0, StackItem::ofGroup(inside)});
        if (!item.isGroup() && siblings[index + 1].isGroup())
            return Destination{siblings[index + 1].group, std::nullopt};
        return Destination{inside, siblings[index + 1]};
    case StackMove::Down:
        if (isBottom) {
            if (inside == 0)
                return std::nullopt;
            const Neighbours outer = neighboursOf(state, StackItem::ofGroup(inside));
            return Destination{0, belowPosition(outer.siblings, outer.index)};
        }
        if (!item.isGroup() && siblings[index - 1].isGroup()) {
            const Layer& topMember = state.layers[indexOf(state, item.layer) - 1];
            return Destination{siblings[index - 1].group, StackItem::ofLayer(topMember.id)};
        }
        return Destination{inside, belowPosition(siblings, index - 1)};
    }
    return std::nullopt;
}

/// Inserts `moved` at `position` of `list` and drops what `isMoved` accepts.
template <typename T, typename Predicate>
std::vector<T> spliced(std::vector<T> list, std::vector<T> moved, std::size_t position, const Predicate& isMoved)
{
    std::vector<T> result;
    result.reserve(list.size() + moved.size());
    const auto keep = [&](std::size_t from, std::size_t to) {
        for (std::size_t i = from; i < to; ++i) {
            if (!isMoved(list[i]))
                result.push_back(std::move(list[i]));
        }
    };
    keep(0, position);
    std::move(moved.begin(), moved.end(), std::back_inserter(result));
    keep(position, list.size());
    return result;
}

} // namespace

std::optional<Error> layerLimitProblem(const DocumentState& state, std::size_t count)
{
    if (state.layers.size() + count > kMaxLayers || !fitsTileBudget(state.size, state.layers.size() + count))
        return Error{ErrorCode::LimitExceeded, "A design of this size cannot have more layers."};
    return std::nullopt;
}

void removeEmptyGroups(DocumentState& state)
{
    std::erase_if(state.groups, [&](const LayerGroup& group) {
        return std::none_of(state.layers.begin(), state.layers.end(),
                            [&](const Layer& layer) { return layer.group == group.id; });
    });
}

void absorbGroupOpacity(DocumentState& state, GroupId id)
{
    LayerGroup* group = state.findGroup(id);
    if (!group)
        return;
    for (Layer& layer : state.layers) {
        if (layer.group == id)
            layer.opacity = state.effectiveOpacity(layer);
    }
    group->opacity = 1.0F;
}

LayerId insertAboveActive(DocumentState& state, Layer layer)
{
    layer.id = state.nextLayerId();
    layer.group = 0;
    auto position = state.layers.end();
    if (const Layer* active = state.findLayer(state.activeLayer)) {
        position = state.layers.begin() + signedIndex(indexOf(state, active->id)) + 1;
        const LayerGroup* group = state.findGroup(active->group);
        if (group && group->visible && !group->locked) {
            layer.group = group->id;
        } else if (group) {
            position = std::find_if(position, state.layers.end(),
                                    [&](const Layer& other) { return other.group != group->id; });
        }
    }
    const LayerId id = layer.id;
    state.layers.insert(position, std::move(layer));
    state.activeLayer = id;
    return id;
}

Result<DocumentState> addLayer(DocumentState state, const std::string& name)
{
    if (const std::optional<Error> problem = layerLimitProblem(state))
        return *problem;
    Layer layer;
    layer.name = trimmed(name);
    if (layer.name.empty())
        layer.name = numberedName(state.layers, "Layer ");
    layer.pixels = TileGrid(state.size);
    insertAboveActive(state, std::move(layer));
    return state;
}

Result<DocumentState> removeItems(DocumentState state, const std::vector<StackItem>& items)
{
    const auto removed = [&](const Layer& layer) { return covers(items, layer); };
    const auto count = std::count_if(state.layers.begin(), state.layers.end(), removed);
    if (count == 0)
        return missing();
    if (static_cast<std::size_t>(count) == state.layers.size())
        return invalid("A design needs at least one layer.");
    if (std::any_of(state.layers.begin(), state.layers.end(),
                    [&](const Layer& layer) { return removed(layer) && state.isLocked(layer); }))
        return invalid("A locked layer cannot be deleted. Unlock it first.");

    // The layer below takes over, or the one above at the bottom of the stack.
    const std::size_t active = indexOf(state, state.activeLayer);
    if (active < state.layers.size() && removed(state.layers[active])) {
        const auto start = state.layers.begin() + signedIndex(active);
        const auto lower = std::find_if_not(std::make_reverse_iterator(start), state.layers.rend(), removed);
        state.activeLayer
            = lower != state.layers.rend() ? lower->id : std::find_if_not(start, state.layers.end(), removed)->id;
    }
    std::erase_if(state.layers, removed);
    removeEmptyGroups(state);
    return state;
}

Result<DocumentState> duplicateItem(DocumentState state, const StackItem& item)
{
    if (!exists(state, item))
        return missing();
    std::vector<Layer> copies;
    std::size_t position = 0;
    for (std::size_t i = 0; i < state.layers.size(); ++i) {
        if (covers({item}, state.layers[i])) {
            copies.push_back(state.layers[i]);
            position = i + 1;
        }
    }
    if (copies.empty())
        return missing();
    if (const std::optional<Error> problem = layerLimitProblem(state, copies.size()))
        return *problem;

    if (const LayerGroup* original = state.findGroup(item.group)) {
        LayerGroup group = *original;
        group.id = state.nextGroupId();
        group.name = copyName(state.groups, original->name);
        for (Layer& layer : copies)
            layer.group = group.id;
        state.groups.push_back(std::move(group));
    } else {
        copies.front().name = copyName(state.layers, copies.front().name);
    }
    LayerId id = state.nextLayerId();
    for (Layer& layer : copies) {
        // In a copied group, the copy of the active layer becomes active.
        if (layer.id == state.activeLayer || !item.isGroup())
            state.activeLayer = id;
        layer.id = id++;
    }
    if (item.isGroup() && state.activeLayer < copies.front().id)
        state.activeLayer = copies.back().id;
    state.layers.insert(state.layers.begin() + signedIndex(position), std::make_move_iterator(copies.begin()),
                        std::make_move_iterator(copies.end()));
    return state;
}

Result<DocumentState> renameItem(DocumentState state, const StackItem& item, const std::string& name)
{
    if (!exists(state, item))
        return missing();
    std::string next = trimmed(name);
    if (next.empty())
        return invalid("Enter a name.");
    (item.isGroup() ? state.findGroup(item.group)->name : state.findLayer(item.layer)->name) = std::move(next);
    return state;
}

Result<DocumentState> setItemVisible(DocumentState state, const StackItem& item, bool visible)
{
    if (!exists(state, item))
        return missing();
    (item.isGroup() ? state.findGroup(item.group)->visible : state.findLayer(item.layer)->visible) = visible;
    return state;
}

Result<DocumentState> setItemLocked(DocumentState state, const StackItem& item, bool locked)
{
    if (!exists(state, item))
        return missing();
    (item.isGroup() ? state.findGroup(item.group)->locked : state.findLayer(item.layer)->locked) = locked;
    return state;
}

Result<DocumentState> setItemOpacity(DocumentState state, const StackItem& item, float opacity)
{
    if (!exists(state, item))
        return missing();
    if (!(opacity >= 0.0F && opacity <= 1.0F)) // also refuses NaN
        return invalid("The opacity must lie between 0 and 100 %.");
    if (item.isGroup()) {
        LayerGroup& group = *state.findGroup(item.group);
        if (group.locked)
            return invalid("The group is locked.");
        group.opacity = opacity;
    } else {
        Layer& layer = *state.findLayer(item.layer);
        if (state.isLocked(layer))
            return invalid("The layer is locked.");
        layer.opacity = opacity;
    }
    return state;
}

Result<DocumentState> setLayerMetadata(DocumentState state, LayerId id, std::map<std::string, std::string> metadata)
{
    Layer* layer = state.findLayer(id);
    if (!layer)
        return missing();
    if (std::any_of(metadata.begin(), metadata.end(), [](const auto& entry) { return trimmed(entry.first).empty(); }))
        return invalid("Every entry needs a name.");
    layer->metadata = std::move(metadata);
    return state;
}

Result<DocumentState> moveItems(DocumentState state, const std::vector<StackItem>& items, GroupId into,
                                const std::optional<StackItem>& below)
{
    if (items.empty() || !std::all_of(items.begin(), items.end(), [&](const StackItem& i) { return exists(state, i); }))
        return missing();
    if (into != 0) {
        if (!state.findGroup(into))
            return missing();
        if (std::any_of(items.begin(), items.end(), [](const StackItem& item) { return item.isGroup(); }))
            return invalid("A group cannot be put into another group.");
    }

    std::vector<Node> nodes = takeNodes(state);

    // Find the place first: it may be described by an item that moves away.
    std::size_t position = 0;
    if (below) {
        bool found = false;
        if (into == 0) {
            for (std::size_t i = 0; i < nodes.size() && !found; ++i) {
                const Node& node = nodes[i];
                found = below->isGroup() ? node.group == below->group
                                         : node.group == 0 && node.layers.front().id == below->layer;
                position = i + 1;
            }
        } else {
            const auto node
                = std::find_if(nodes.begin(), nodes.end(), [&](const Node& n) { return n.group == into; });
            for (std::size_t i = 0; node != nodes.end() && i < node->layers.size() && !found; ++i) {
                found = !below->isGroup() && node->layers[i].id == below->layer;
                position = i + 1;
            }
        }
        if (!found)
            return invalid("The layers cannot be moved there.");
    }

    // Take the items out. A member moves with its group when that moves, too.
    std::vector<Node> moved;
    for (Node& node : nodes) {
        if (node.group != 0 && contains(items, StackItem::ofGroup(node.group))) {
            moved.push_back(std::exchange(node, {}));
            continue;
        }
        std::vector<Layer> staying;
        for (Layer& layer : node.layers) {
            if (contains(items, StackItem::ofLayer(layer.id))) {
                moved.push_back({0, {}});
                moved.back().layers.push_back(std::move(layer));
                layer.id = 0; // marks the gap when it stays in the same group
            } else if (node.group != into || into == 0) {
                staying.push_back(std::move(layer));
            }
        }
        if (node.group != into || into == 0)
            node.layers = std::move(staying);
    }

    if (into == 0) {
        nodes = spliced(std::move(nodes), std::move(moved), position, [](const Node& n) { return n.layers.empty(); });
    } else {
        std::vector<Layer> layers;
        for (Node& node : moved)
            layers.push_back(std::move(node.layers.front()));
        const auto target = std::find_if(nodes.begin(), nodes.end(), [&](const Node& n) { return n.group == into; });
        if (target == nodes.end())
            return missing(); // a group without layers has no place in the stack
        target->layers = spliced(std::move(target->layers), std::move(layers), position,
                                 [](const Layer& layer) { return layer.id == 0; });
    }
    putNodes(state, std::move(nodes));
    return state;
}

Result<DocumentState> moveItem(DocumentState state, const StackItem& item, StackMove move)
{
    const std::optional<Destination> destination = destinationOf(state, item, move);
    if (!destination)
        return invalid(move == StackMove::Up || move == StackMove::Top ? "This is the topmost position already."
                                                                       : "This is the lowest position already.");
    return moveItems(std::move(state), {item}, destination->into, destination->below);
}

bool canMoveItem(const DocumentState& state, const StackItem& item, StackMove move)
{
    return destinationOf(state, item, move).has_value();
}

Result<DocumentState> groupLayers(DocumentState state, const std::vector<LayerId>& layers, const std::string& name)
{
    std::vector<StackItem> items;
    for (const LayerId id : layers) {
        if (!state.findLayer(id))
            return missing();
        items.push_back(StackItem::ofLayer(id));
    }
    if (items.empty())
        return missing();

    LayerGroup group;
    group.id = state.nextGroupId();
    group.name = trimmed(name);
    if (group.name.empty())
        group.name = numberedName(state.groups, "Group ");

    // First next to each other outside of groups, above the topmost of them.
    const auto topmost
        = std::find_if(state.layers.rbegin(), state.layers.rend(),
                       [&](const Layer& layer) { return contains(items, StackItem::ofLayer(layer.id)); });
    const StackItem below
        = topmost->group != 0 ? StackItem::ofGroup(topmost->group) : StackItem::ofLayer(topmost->id);
    Result<DocumentState> moved = moveItems(std::move(state), items, 0, below);
    if (!moved)
        return moved;
    DocumentState next = std::move(moved).value();
    for (Layer& layer : next.layers) {
        if (contains(items, StackItem::ofLayer(layer.id)))
            layer.group = group.id;
    }
    next.groups.push_back(std::move(group));
    return next;
}

Result<DocumentState> ungroup(DocumentState state, GroupId id)
{
    const LayerGroup* group = state.findGroup(id);
    if (!group)
        return missing();
    absorbGroupOpacity(state, id);
    for (Layer& layer : state.layers) {
        if (layer.group == id) {
            layer.visible = layer.visible && group->visible;
            layer.locked = layer.locked || group->locked;
            layer.group = 0;
        }
    }
    removeEmptyGroups(state);
    return state;
}

} // namespace loom
