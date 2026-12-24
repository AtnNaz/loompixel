// Layer stack, groups, merging, layers from selections, thumbnails.

#include "layers/LayerOperations.h"
#include "layers/LayerPixels.h"
#include "layers/LayerStack.h"

#include "document/Document.h"
#include "rendering/Compositor.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <random>
#include <string>
#include <utility>
#include <vector>

using namespace loom;

namespace {

constexpr Rgba8 kInk{200, 10, 20, 255};

StackItem L(LayerId id) { return StackItem::ofLayer(id); }
StackItem G(GroupId id) { return StackItem::ofGroup(id); }

/// Builds a stack from a picture of it, bottom to top. "1 g2[3 4]" has layer 1
/// and, above it, group 2 with the layers 3 and 4.
DocumentState stackOf(const std::string& picture, Size size = {8, 8})
{
    DocumentState state = DocumentState::create(size, kTransparent);
    state.layers.clear();
    GroupId group = 0;
    for (std::size_t i = 0; i < picture.size(); ++i) {
        const char c = picture[i];
        if (c == 'g') {
            group = static_cast<GroupId>(picture[++i] - '0');
            state.groups.push_back({group, "Group " + std::to_string(group), true, false, 1.0F});
            ++i; // '['
        } else if (c == ']') {
            group = 0;
        } else if (c != ' ') {
            Layer layer;
            layer.id = static_cast<LayerId>(c - '0');
            layer.name = "Layer " + std::string(1, c);
            layer.group = group;
            layer.pixels = TileGrid(size);
            state.layers.push_back(std::move(layer));
        }
    }
    state.activeLayer = state.layers.back().id;
    return state;
}

std::string pictureOf(const DocumentState& state)
{
    EXPECT_TRUE(isValidState(state));
    std::string text;
    GroupId group = 0;
    for (const Layer& layer : state.layers) {
        if (layer.group != group && group != 0)
            text += ']';
        if (!text.empty())
            text += ' ';
        if (layer.group != group && layer.group != 0)
            text += "g" + std::to_string(layer.group) + "[";
        group = layer.group;
        text += std::to_string(layer.id);
    }
    return group != 0 ? text + "]" : text;
}

std::string pictureOf(const Result<DocumentState>& result)
{
    return result ? pictureOf(result.value()) : "error: " + result.error().message;
}

std::vector<Rgba8> composite(const DocumentState& state)
{
    std::vector<Rgba8> pixels(static_cast<std::size_t>(state.size.area()));
    compositeStraight(state, Rect::fromSize(state.size), pixels.data(), state.size.width);
    return pixels;
}

int largestDifference(const std::vector<Rgba8>& a, const std::vector<Rgba8>& b)
{
    int largest = 0;
    for (std::size_t i = 0; i < a.size(); ++i) {
        const Rgba8 p = premultiplied(a[i]);
        const Rgba8 q = premultiplied(b[i]);
        for (const auto& [x, y] : {std::pair{p.r, q.r}, std::pair{p.g, q.g}, std::pair{p.b, q.b}, std::pair{p.a, q.a}})
            largest = std::max(largest, std::abs(int{x} - int{y}));
    }
    return largest;
}

/// Five noisy layers with holes and translucent pixels, two of them in a group
/// with an opacity of its own.
DocumentState richDesign(Size size)
{
    DocumentState state = stackOf("1 g1[2 3] 4 5", size);
    std::mt19937 random(7);
    const auto byte = [&] { return static_cast<std::uint8_t>(random() & 0xFF); };
    for (Layer& layer : state.layers) {
        for (int y = 0; y < size.height; ++y) {
            for (int x = static_cast<int>(random() % 30); x < size.width; x += 30) {
                const std::uint8_t alpha = random() % 3 == 0 ? byte() : std::uint8_t{255};
                layer.pixels.fillSpan(y, x, x + 19, {byte(), byte(), byte(), alpha});
            }
        }
    }
    state.layers[1].opacity = 0.7F;
    state.layers[3].opacity = 0.45F;
    state.groups[0].opacity = 0.5F;
    return state;
}

std::shared_ptr<const MaskGrid> maskOf(Size size, const Rect& rect, std::uint8_t coverage = 255)
{
    auto mask = std::make_shared<MaskGrid>(size);
    for (int y = rect.top(); y < rect.bottom(); ++y)
        mask->fillSpan(y, rect.left(), rect.right(), coverage);
    return mask;
}

} // namespace

// ------------------------------------------------------------ create, delete

TEST(LayerStack, NewLayerLiesAboveTheActiveOneInItsGroup)
{
    DocumentState state = stackOf("1 g1[2 3] 4");
    state.activeLayer = 2;
    const Result<DocumentState> added = addLayer(state);
    EXPECT_EQ(pictureOf(added), "1 g1[2 5 3] 4");
    EXPECT_EQ(added.value().activeLayer, 5u);
    EXPECT_EQ(added.value().findLayer(5)->name, "Layer 5");
    EXPECT_EQ(added.value().findLayer(5)->pixels.uniqueBytes(), 0u);
    EXPECT_EQ(addLayer(state, "  Leaf\n").value().findLayer(5)->name, "Leaf");

    // In a locked or hidden group it could not be used.
    state.groups[0].locked = true;
    EXPECT_EQ(pictureOf(addLayer(state)), "1 g1[2 3] 5 4");
    state.groups[0].locked = false;
    state.groups[0].visible = false;
    EXPECT_EQ(pictureOf(addLayer(state)), "1 g1[2 3] 5 4");
}

TEST(LayerStack, NumberedNamesAreNotUsedTwice)
{
    DocumentState state = stackOf("1 2");
    state.layers[0].name = "Layer 3";
    EXPECT_EQ(addLayer(state).value().findLayer(3)->name, "Layer 4");
}

TEST(LayerStack, RefusesMoreLayersThanFit)
{
    // 32768 x 32768 has 65536 tiles; the tables may hold 256 times as many.
    DocumentState state = DocumentState::create({8, 8}, kTransparent);
    state.size = {32768, 32768};
    EXPECT_FALSE(layerLimitProblem(state, 255));
    EXPECT_TRUE(layerLimitProblem(state, 256));
    state.size = {8, 8};
    EXPECT_FALSE(layerLimitProblem(state, 4095));
    EXPECT_TRUE(layerLimitProblem(state, 4096));
}

TEST(LayerStack, DeletingKeepsAUsefulActiveLayer)
{
    DocumentState state = stackOf("1 g1[2 3] 4");
    state.activeLayer = 3;
    Result<DocumentState> removed = removeItems(state, {L(3)});
    EXPECT_EQ(pictureOf(removed), "1 g1[2] 4");
    EXPECT_EQ(removed.value().activeLayer, 2u);

    removed = removeItems(state, {G(1)});
    EXPECT_EQ(pictureOf(removed), "1 4");
    EXPECT_TRUE(removed.value().groups.empty());
    EXPECT_EQ(removed.value().activeLayer, 1u);

    state.activeLayer = 1;
    EXPECT_EQ(removeItems(state, {L(1)}).value().activeLayer, 2u);
    state.activeLayer = 4;
    EXPECT_EQ(removeItems(state, {L(1), L(2)}).value().activeLayer, 4u);
    EXPECT_EQ(pictureOf(removeItems(state, {L(2), L(3)})), "1 4") << "an empty group disappears";
}

TEST(LayerStack, RefusesToDeleteTheLastOrALockedLayer)
{
    EXPECT_FALSE(removeItems(stackOf("1"), {L(1)}));
    EXPECT_FALSE(removeItems(stackOf("g1[1 2]"), {G(1)}));
    EXPECT_FALSE(removeItems(stackOf("1 2"), {L(1), L(2)}));
    EXPECT_FALSE(removeItems(stackOf("1 2"), {L(9)}));
    EXPECT_FALSE(removeItems(stackOf("1 2"), {}));
    DocumentState state = stackOf("1 g1[2 3]");
    state.layers[0].locked = true;
    EXPECT_FALSE(removeItems(state, {L(1)}));
    state.groups[0].locked = true;
    EXPECT_FALSE(removeItems(state, {L(2)}));
}

TEST(LayerStack, DuplicatesLayersAndGroupsSharingTheirPixels)
{
    DocumentState state = stackOf("1 g1[2 3] 4");
    state.layers[1].pixels.fill(kInk);
    state.layers[1].opacity = 0.5F;
    state.layers[1].metadata["yarn"] = "wool";
    const DocumentState layer = duplicateItem(state, L(2)).value();
    EXPECT_EQ(pictureOf(layer), "1 g1[2 5 3] 4");
    EXPECT_EQ(layer.activeLayer, 5u);
    EXPECT_EQ(layer.findLayer(5)->name, "Layer 2 copy");
    EXPECT_EQ(layer.findLayer(5)->opacity, 0.5F);
    EXPECT_EQ(layer.findLayer(5)->metadata.at("yarn"), "wool");
    EXPECT_EQ(layer.findLayer(5)->pixels.tileData({0, 0}), state.layers[1].pixels.tileData({0, 0}));
    EXPECT_EQ(duplicateItem(layer, L(5)).value().findLayer(6)->name, "Layer 2 copy 2");
    EXPECT_EQ(duplicateItem(layer, L(2)).value().findLayer(6)->name, "Layer 2 copy 2");

    state.activeLayer = 2;
    const DocumentState group = duplicateItem(state, G(1)).value();
    EXPECT_EQ(pictureOf(group), "1 g1[2 3] g2[5 6] 4");
    EXPECT_EQ(group.findGroup(2)->name, "Group 1 copy");
    EXPECT_EQ(group.activeLayer, 5u) << "the copy of the active layer";
    state.activeLayer = 1;
    EXPECT_EQ(duplicateItem(state, G(1)).value().activeLayer, 6u);
    EXPECT_FALSE(duplicateItem(state, L(9)));
}

// --------------------------------------------------------------- properties

TEST(LayerStack, SetsPropertiesOfLayersAndGroups)
{
    DocumentState state = stackOf("1 g1[2]");
    EXPECT_EQ(renameItem(state, L(1), " Border ").value().layers[0].name, "Border");
    EXPECT_EQ(renameItem(state, G(1), "Field").value().groups[0].name, "Field");
    EXPECT_FALSE(renameItem(state, L(1), " \t"));
    EXPECT_FALSE(setItemVisible(state, G(1), false).value().groups[0].visible);
    EXPECT_TRUE(setItemLocked(state, L(2), true).value().layers[1].locked);
    EXPECT_EQ(setItemOpacity(state, G(1), 0.25F).value().groups[0].opacity, 0.25F);
    EXPECT_FALSE(setItemOpacity(state, L(1), 1.5F));
    EXPECT_FALSE(setItemOpacity(state, L(1), std::numeric_limits<float>::quiet_NaN()));
    EXPECT_FALSE(setItemVisible(state, L(7), true));
    EXPECT_FALSE(setItemLocked(state, G(7), true));

    EXPECT_EQ(setLayerMetadata(state, 1, {{"a", "b"}}).value().layers[0].metadata.at("a"), "b");
    EXPECT_FALSE(setLayerMetadata(state, 1, {{" ", "b"}}));
    EXPECT_FALSE(setLayerMetadata(state, 7, {}));

    state.groups[0].locked = true;
    EXPECT_FALSE(setItemOpacity(state, G(1), 0.5F));
    EXPECT_FALSE(setItemOpacity(state, L(2), 0.5F)) << "the lock of a group protects its members";
    EXPECT_TRUE(setItemVisible(state, L(2), false));
}

// -------------------------------------------------------------------- order

TEST(LayerStack, MovesItemsAnywhere)
{
    const DocumentState state = stackOf("1 g1[2 3] 4 g2[5 6]");
    const auto moved = [&](std::vector<StackItem> items, GroupId into, std::optional<StackItem> below) {
        return pictureOf(moveItems(state, items, into, below));
    };
    EXPECT_EQ(moved({L(4)}, 0, std::nullopt), "4 1 g1[2 3] g2[5 6]");
    EXPECT_EQ(moved({L(1)}, 0, G(2)), "g1[2 3] 4 g2[5 6] 1");
    EXPECT_EQ(moved({G(2)}, 0, L(1)), "1 g2[5 6] g1[2 3] 4");
    // Into, out of and between groups.
    EXPECT_EQ(moved({L(4)}, 1, L(2)), "1 g1[2 4 3] g2[5 6]");
    EXPECT_EQ(moved({L(4)}, 1, std::nullopt), "1 g1[4 2 3] g2[5 6]");
    EXPECT_EQ(moved({L(3)}, 0, L(1)), "1 3 g1[2] 4 g2[5 6]");
    EXPECT_EQ(moved({L(2), L(3)}, 2, L(5)), "1 4 g2[5 2 3 6]") << "the empty group disappears";
    // Within a group.
    EXPECT_EQ(moved({L(2)}, 1, L(3)), "1 g1[3 2] 4 g2[5 6]");
    // Several at once keep their order, whatever order they are given in.
    EXPECT_EQ(moved({L(6), L(1), G(1)}, 0, L(4)), "4 1 g1[2 3] 6 g2[5]");
    EXPECT_EQ(moved({G(1), L(2)}, 0, L(4)), "1 4 g1[2 3] g2[5 6]") << "a member goes with its group";
    // The place may be given by what moves.
    EXPECT_EQ(moved({L(4)}, 0, L(4)), pictureOf(state));
    EXPECT_EQ(moved({L(2), L(3)}, 0, G(1)), "1 2 3 4 g2[5 6]");
}

TEST(LayerStack, RefusesImpossibleMoves)
{
    const DocumentState state = stackOf("1 g1[2 3] g2[4]");
    EXPECT_FALSE(moveItems(state, {G(2)}, 1, L(2))) << "groups do not nest";
    EXPECT_FALSE(moveItems(state, {L(1)}, 0, L(2))) << "a place inside a group without the group";
    EXPECT_FALSE(moveItems(state, {L(1)}, 1, L(4)));
    EXPECT_FALSE(moveItems(state, {L(1)}, 1, G(2)));
    EXPECT_FALSE(moveItems(state, {L(1)}, 9, std::nullopt));
    EXPECT_FALSE(moveItems(state, {L(9)}, 0, std::nullopt));
    EXPECT_FALSE(moveItems(state, {}, 0, std::nullopt));
}

TEST(LayerStack, StepsWalkThroughGroupsAndBack)
{
    const std::vector<std::string> steps{"1 g1[2 3] 4", "g1[1 2 3] 4", "g1[2 1 3] 4", "g1[2 3 1] 4", "g1[2 3] 1 4",
                                         "g1[2 3] 4 1"};
    DocumentState state = stackOf(steps.front());
    for (std::size_t i = 1; i < steps.size(); ++i) {
        ASSERT_TRUE(canMoveItem(state, L(1), StackMove::Up));
        state = moveItem(state, L(1), StackMove::Up).value();
        ASSERT_EQ(pictureOf(state), steps[i]);
    }
    EXPECT_FALSE(canMoveItem(state, L(1), StackMove::Up));
    EXPECT_FALSE(moveItem(state, L(1), StackMove::Up));
    for (std::size_t i = steps.size() - 1; i-- > 0;) {
        state = moveItem(state, L(1), StackMove::Down).value();
        ASSERT_EQ(pictureOf(state), steps[i]);
    }
    EXPECT_FALSE(canMoveItem(state, L(1), StackMove::Down));
}

TEST(LayerStack, GroupsStepOverGroups)
{
    const DocumentState state = stackOf("1 g1[2 3] g2[4]");
    EXPECT_EQ(pictureOf(moveItem(state, G(1), StackMove::Up)), "1 g2[4] g1[2 3]");
    EXPECT_EQ(pictureOf(moveItem(state, G(1), StackMove::Down)), "g1[2 3] 1 g2[4]");
    EXPECT_EQ(pictureOf(moveItem(state, G(2), StackMove::Bottom)), "g2[4] 1 g1[2 3]");
    EXPECT_FALSE(moveItem(state, G(2), StackMove::Top));
    EXPECT_FALSE(canMoveItem(state, G(8), StackMove::Up));
    // Top and bottom stay within the group.
    EXPECT_EQ(pictureOf(moveItem(state, L(2), StackMove::Top)), "1 g1[3 2] g2[4]");
    EXPECT_EQ(pictureOf(moveItem(state, L(3), StackMove::Bottom)), "1 g1[3 2] g2[4]");
    // The only member leaves its group, which ends it.
    EXPECT_EQ(pictureOf(moveItem(state, L(4), StackMove::Up)), "1 g1[2 3] 4");
}

TEST(LayerStack, RandomMovesNeverBreakTheRules)
{
    DocumentState state = stackOf("1 g1[2 3] 4 g2[5 6 7] 8");
    std::mt19937 random(3);
    for (int i = 0; i < 2000; ++i) {
        const auto pick = [&] { return state.layers[random() % state.layers.size()]; };
        const Layer a = pick();
        const Layer b = pick();
        Result<DocumentState> next = Error{};
        switch (random() % 4) {
        case 0: next = moveItem(state, L(a.id), random() % 2 ? StackMove::Up : StackMove::Down); break;
        case 1: next = moveItems(state, {L(a.id)}, b.group, L(b.id)); break;
        case 2: next = moveItems(state, {a.group ? G(a.group) : L(a.id)}, 0, b.group ? G(b.group) : L(b.id)); break;
        default: next = groupLayers(state, {a.id, b.id}); break;
        }
        if (!next)
            continue;
        state = std::move(next).value();
        ASSERT_TRUE(isValidState(state));
        ASSERT_EQ(state.layers.size(), 8u);
        for (const LayerGroup& group : state.groups) {
            ASSERT_TRUE(std::any_of(state.layers.begin(), state.layers.end(),
                                    [&](const Layer& l) { return l.group == group.id; }));
        }
    }
}

// ------------------------------------------------------------------- groups

TEST(LayerStack, GroupsTakeThePlaceOfTheTopmostLayer)
{
    const DocumentState state = stackOf("1 2 3 4");
    EXPECT_EQ(pictureOf(groupLayers(state, {3, 1})), "2 g1[1 3] 4");
    EXPECT_EQ(groupLayers(state, {1}).value().groups[0].name, "Group 1");
    EXPECT_EQ(groupLayers(state, {1}, "Border").value().groups[0].name, "Border");
    // Layers from inside another group end up above the rest of it.
    EXPECT_EQ(pictureOf(groupLayers(stackOf("1 g1[2 3 4] 5"), {1, 3})), "g1[2 4] g2[1 3] 5");
    EXPECT_EQ(pictureOf(groupLayers(stackOf("1 g1[2 3]"), {2, 3})), "1 g2[2 3]");
    EXPECT_FALSE(groupLayers(state, {}));
    EXPECT_FALSE(groupLayers(state, {9}));
}

TEST(LayerStack, UngroupingKeepsThePicture)
{
    DocumentState state = richDesign({140, 20});
    const DocumentState open = ungroup(state, 1).value();
    EXPECT_EQ(pictureOf(open), "1 2 3 4 5");
    EXPECT_TRUE(open.groups.empty());
    EXPECT_EQ(composite(open), composite(state));

    state.groups[0].visible = false;
    state.groups[0].locked = true;
    const DocumentState hidden = ungroup(state, 1).value();
    EXPECT_FALSE(hidden.layers[1].visible);
    EXPECT_TRUE(hidden.layers[2].locked);
    EXPECT_EQ(composite(hidden), composite(state));
    EXPECT_FALSE(ungroup(state, 5));
}

// ------------------------------------------------------------------ merging

TEST(LayerMerge, VisibleLayersMergeToExactlyTheSamePicture)
{
    DocumentState state = richDesign({300, 140}); // edge tiles in both directions
    state.layers[4].visible = false;
    const DocumentState merged = mergeVisible(state).value();
    EXPECT_EQ(pictureOf(merged), "1 5");
    EXPECT_EQ(merged.activeLayer, 1u);
    EXPECT_EQ(merged.layers[0].opacity, 1.0F);
    EXPECT_EQ(composite(merged), composite(state));
    EXPECT_FALSE(merged.layers[1].visible);
}

TEST(LayerMerge, MergingIntoATranslucentGroupKeepsThePicture)
{
    DocumentState state = richDesign({200, 30});
    state.layers[0].visible = false;
    state.layers[4].visible = false;
    state.activeLayer = 4;
    // Layers 2, 3 and 4 remain. 4 goes into 3, a member of the 50 % group.
    const DocumentState merged = mergeDown(state).value();
    EXPECT_EQ(pictureOf(merged), "1 g1[2 3] 5");
    EXPECT_EQ(merged.groups[0].opacity, 1.0F);
    EXPECT_LE(largestDifference(composite(merged), composite(state)), 3);

    // Without layer 2 nothing translucent is left below: exact.
    state.layers[1].visible = false;
    EXPECT_EQ(composite(mergeDown(state).value()), composite(state));
}

TEST(LayerMerge, FlattenKeepsThePictureAndDropsTheRest)
{
    DocumentState state = richDesign({200, 150});
    state.layers[0].visible = false;
    const DocumentState flat = flatten(state).value();
    ASSERT_EQ(flat.layers.size(), 1u);
    EXPECT_EQ(flat.layers[0].group, 0u);
    EXPECT_TRUE(flat.groups.empty());
    EXPECT_TRUE(isValidState(flat));
    EXPECT_EQ(composite(flat), composite(state));
    EXPECT_FALSE(flatten(flat)) << "nothing left to do";

    DocumentState single = DocumentState::create({10, 10}, kInk);
    single.layers[0].opacity = 0.5F;
    const DocumentState baked = flatten(single).value();
    EXPECT_EQ(baked.layers[0].opacity, 1.0F);
    EXPECT_EQ(baked.layers[0].pixels.pixel(3, 3), (Rgba8{200, 10, 20, 128}));
}

TEST(LayerMerge, OpaqueWorkMergesDownExactlyAndKeepsItsColors)
{
    DocumentState state = stackOf("1 2 3", {300, 40});
    state.layers[0].pixels.fill({9, 8, 7, 90});
    state.layers[1].pixels.fillSpan(5, 0, 200, kInk);
    state.layers[2].pixels.fillSpan(5, 100, 300, kBlack);
    state.layers[1].metadata = {{"a", "lower"}};
    state.layers[2].metadata = {{"a", "upper"}, {"b", "upper"}};
    const DocumentState merged = mergeDown(state).value();
    EXPECT_EQ(pictureOf(merged), "1 2");
    EXPECT_EQ(merged.activeLayer, 2u);
    EXPECT_EQ(composite(merged), composite(state));
    EXPECT_EQ(merged.layers[1].pixels.pixel(99, 5), kInk);
    EXPECT_EQ(merged.layers[1].pixels.pixel(100, 5), kBlack);
    EXPECT_EQ(merged.layers[1].pixels.pixel(100, 6), kTransparent);
    EXPECT_EQ(merged.layers[1].metadata, (std::map<std::string, std::string>{{"a", "lower"}, {"b", "upper"}}));
    // The third tile has pixels of the upper layer only.
    EXPECT_EQ(merged.layers[1].pixels.tileData({2, 0}), state.layers[2].pixels.tileData({2, 0}));
}

TEST(LayerMerge, SharedTilesStaySharedOnHugeCanvases)
{
    DocumentState state = DocumentState::create({32768, 32768}, kWhite);
    state = addLayer(std::move(state)).value();
    state.layers[1].pixels.fill({200, 10, 20, 100});
    state.layers[1].opacity = 0.5F;
    const DocumentState merged = mergeDown(state).value();
    EXPECT_LE(merged.layers[0].pixels.uniqueBytes(), 4 * kTileBytes);
    Rgba8 expected;
    compositeStraight(state, {32767, 32767, 1, 1}, &expected, 1);
    EXPECT_EQ(merged.layers[0].pixels.pixel(32767, 32767), expected);
    EXPECT_EQ(merged.layers[0].pixels.pixel(0, 0), expected);
}

TEST(LayerMerge, ExplainsWhenItCannotMerge)
{
    DocumentState state = stackOf("1 2 3");
    state.activeLayer = 1;
    EXPECT_FALSE(mergeDown(state)) << "nothing below";
    state.activeLayer = 2;
    state.layers[0].visible = false;
    EXPECT_FALSE(mergeDown(state));
    EXPECT_TRUE(mergeVisible(state));
    state.layers[1].visible = false;
    EXPECT_FALSE(mergeVisible(state)) << "a single visible layer";
    state.layers[2].visible = false;
    EXPECT_FALSE(flatten(state)) << "nothing visible";
    state = stackOf("1 2");
    state.layers[0].locked = true;
    EXPECT_FALSE(mergeDown(state));
    EXPECT_FALSE(mergeVisible(state));
    EXPECT_FALSE(flatten(state));
}

TEST(LayerMerge, CanBeCancelled)
{
    OperationContext context;
    context.cancelled = [] { return true; };
    const Result<DocumentState> result = mergeVisible(richDesign({200, 30}), context);
    ASSERT_FALSE(result);
    EXPECT_EQ(result.error().code, ErrorCode::Cancelled);
}

// ---------------------------------------------------- layers from selections

TEST(LayerFromSelection, CopiesOnlyWhatIsSelected)
{
    DocumentState state = DocumentState::create({300, 200}, kInk);
    const Rect area{100, 30, 120, 140};
    state.selection = maskOf(state.size, area);
    const DocumentState copied = layerFromSelection(state, false).value();
    ASSERT_EQ(copied.layers.size(), 2u);
    EXPECT_EQ(copied.activeLayer, 2u);
    EXPECT_EQ(copied.selection, state.selection);
    for (int y = 0; y < 200; ++y) {
        for (int x = 0; x < 300; ++x) {
            ASSERT_EQ(copied.layers[1].pixels.pixel(x, y), (area.contains(Point{x, y}) ? kInk : kTransparent));
            ASSERT_EQ(copied.layers[0].pixels.pixel(x, y), kInk);
        }
    }
}

TEST(LayerFromSelection, CuttingLeavesThePictureUnchanged)
{
    DocumentState state = richDesign({300, 140});
    state.groups[0].opacity = 1.0F;
    state.activeLayer = 2;
    state.selection = maskOf(state.size, {40, 10, 200, 100});
    const DocumentState cut = layerFromSelection(state, true).value();
    EXPECT_EQ(pictureOf(cut), "1 g1[2 6 3] 4 5");
    EXPECT_EQ(composite(cut), composite(state));
    EXPECT_EQ(cut.findLayer(2)->pixels.pixel(100, 50), kTransparent);
    EXPECT_EQ(cut.findLayer(6)->pixels.pixel(100, 50), state.findLayer(2)->pixels.pixel(100, 50));
}

TEST(LayerFromSelection, SoftEdgesBecomeTranslucent)
{
    DocumentState state = DocumentState::create({20, 20}, kInk);
    state.selection = maskOf(state.size, {0, 0, 10, 20}, 100);
    const DocumentState cut = layerFromSelection(state, true).value();
    EXPECT_EQ(cut.layers[1].pixels.pixel(5, 5), (Rgba8{200, 10, 20, 100}));
    EXPECT_EQ(cut.layers[0].pixels.pixel(5, 5), (Rgba8{200, 10, 20, 155}));
    EXPECT_EQ(cut.layers[0].pixels.pixel(15, 5), kInk);
}

TEST(LayerFromSelection, WholeHugeCanvasCostsNoPixels)
{
    DocumentState state = DocumentState::create({32768, 32768}, kInk);
    auto mask = std::make_shared<MaskGrid>(state.size);
    mask->fill(255);
    state.selection = mask;
    const DocumentState cut = layerFromSelection(state, true).value();
    EXPECT_EQ(cut.layers[0].pixels.uniqueBytes(), 0u);
    EXPECT_EQ(cut.layers[1].pixels.uniqueBytes(), kTileBytes);
}

TEST(LayerFromSelection, NeedsASelectionWithPixels)
{
    DocumentState state = DocumentState::create({300, 20}, kTransparent);
    EXPECT_FALSE(layerFromSelection(state, false)) << "nothing selected";
    state.selection = maskOf(state.size, {0, 0, 10, 10});
    EXPECT_FALSE(layerFromSelection(state, false)) << "the layer is empty";
    // Pixels outside of the canvas do not count: a filled tile has some.
    state.layers[0].pixels.fill(kInk);
    for (int y = 0; y < 20; ++y)
        state.layers[0].pixels.fillSpan(y, 0, 300, kTransparent);
    EXPECT_FALSE(layerFromSelection(state, false));
    state.layers[0].pixels.fill(kInk);
    state.layers[0].locked = true;
    EXPECT_TRUE(layerFromSelection(state, false));
    EXPECT_FALSE(layerFromSelection(state, true)) << "a locked layer keeps its pixels";
}

TEST(LayerFromSelection, OutsideOfALockedGroupItLooksTheSame)
{
    DocumentState state = stackOf("g1[1 2]");
    state.layers[0].pixels.fill(kInk);
    state.layers[0].opacity = 0.5F;
    state.groups[0].opacity = 0.5F;
    state.groups[0].locked = true;
    state.activeLayer = 1;
    state.selection = maskOf(state.size, {0, 0, 4, 4});
    const DocumentState copied = layerFromSelection(state, false).value();
    EXPECT_EQ(pictureOf(copied), "g1[1 2] 3");
    EXPECT_EQ(copied.layers[2].opacity, 0.25F);
}

// --------------------------------------------------------------- thumbnails

TEST(LayerThumbnail, KeepsTheShapeAndPlainColors)
{
    TileGrid grid({1000, 500});
    for (int y = 0; y < 500; ++y)
        grid.fillSpan(y, 0, 500, kInk);
    const PixelImage image = layerThumbnail(grid, {40, 40});
    ASSERT_EQ(image.size, (Size{40, 20}));
    for (int y = 0; y < 20; ++y) {
        for (int x = 0; x < 40; ++x)
            ASSERT_EQ(image.at(x, y), x < 20 ? kInk : kTransparent);
    }
}

TEST(LayerThumbnail, ShowsThinLinesOfSlightlyLargerDesigns)
{
    TileGrid grid({100, 100});
    grid.fillSpan(51, 0, 100, kInk);
    const PixelImage image = layerThumbnail(grid, {60, 60});
    int covered = 0;
    for (int y = 0; y < 60; ++y)
        covered += image.at(30, y).a != 0 ? 1 : 0;
    EXPECT_GE(covered, 1);
}

TEST(LayerThumbnail, HandlesExtremeSizes)
{
    TileGrid line({32768, 1});
    line.fill(kInk);
    EXPECT_EQ(layerThumbnail(line, {40, 40}).size, (Size{40, 1}));
    TileGrid small({2, 1});
    small.setPixel(1, 0, kInk);
    const PixelImage enlarged = layerThumbnail(small, {8, 8});
    ASSERT_EQ(enlarged.size, (Size{8, 4}));
    EXPECT_EQ(enlarged.at(3, 2), kTransparent);
    EXPECT_EQ(enlarged.at(4, 2), kInk);
    EXPECT_TRUE(layerThumbnail(TileGrid(), {8, 8}).isEmpty());
    EXPECT_TRUE(layerThumbnail(small, {0, 8}).isEmpty());
}

// --------------------------------------------------------------- operations

TEST(LayerOperations, WorkOnTheActiveLayer)
{
    OperationRegistry registry;
    registerLayerOperations(registry);
    DocumentState state = stackOf("1 2");
    const auto run = [&](const char* id, const ParamSet& values = {}) {
        Result<DocumentState> result = registry.run(id, state, values);
        ASSERT_TRUE(result) << id << ": " << result.error().message;
        state = std::move(result).value();
    };
    run("layer.new", {{"name", std::string("Leaf")}});
    EXPECT_EQ(pictureOf(state), "1 2 3");
    run("layer.rename", {{"name", std::string("Stem")}});
    run("layer.opacity", {{"opacity", 40.0}});
    run("layer.visible", {{"visible", false}});
    run("layer.setEntry", {{"key", std::string("yarn")}, {"value", std::string("silk")}});
    run("layer.down");
    run("layer.group");
    const Layer& layer = *state.findLayer(3);
    EXPECT_EQ(layer.name, "Stem");
    EXPECT_EQ(layer.opacity, 0.4F);
    EXPECT_FALSE(layer.visible);
    EXPECT_EQ(layer.metadata.at("yarn"), "silk");
    EXPECT_EQ(pictureOf(state), "1 g1[3] 2");
    run("layer.setEntry", {{"key", std::string("yarn")}});
    EXPECT_TRUE(state.findLayer(3)->metadata.empty());
    run("layer.ungroup");
    EXPECT_FALSE(registry.run("layer.ungroup", state, {}));
    run("layer.top");
    run("layer.duplicate");
    run("layer.locked", {{"locked", true}});
    EXPECT_FALSE(registry.run("layer.delete", state, {}));
    run("layer.locked", {{"locked", false}});
    run("layer.delete");
    run("layer.bottom");
    EXPECT_EQ(pictureOf(state), "3 1 2");
    EXPECT_FALSE(registry.run("layer.copySelection", state, {}));
    run("layer.mergeVisible");
    run("layer.flatten");
    EXPECT_EQ(state.layers.size(), 1u);
}

TEST(LayerOperations, EveryChangeIsOneUndoStep)
{
    Document document(stackOf("1 g1[2 3] 4"));
    const auto undone = [&](Result<DocumentState> next) {
        EXPECT_TRUE(next && document.apply(std::move(next).value(), "x"));
        EXPECT_TRUE(document.undo());
        const bool clean = !document.canUndo() && document.activeLayer();
        return clean ? pictureOf(document.state()) : "not undone";
    };
    const std::string before = pictureOf(document.state());
    EXPECT_EQ(undone(addLayer(document.snapshot())), before);
    EXPECT_EQ(undone(removeItems(document.snapshot(), {G(1), L(4)})), before);
    EXPECT_EQ(undone(moveItems(document.snapshot(), {L(2)}, 0, std::nullopt)), before);
    EXPECT_EQ(undone(groupLayers(document.snapshot(), {1, 2})), before);
    EXPECT_EQ(undone(mergeVisible(document.snapshot())), before);
    EXPECT_EQ(undone(flatten(document.snapshot())), before);
}
