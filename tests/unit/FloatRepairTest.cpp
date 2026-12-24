// Binding points that shorten floats.

#include "textile/ClothView.h"
#include "textile/FloatRepair.h"
#include "textile/JacquardJob.h"
#include "textile/WeaveTools.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <memory>
#include <random>
#include <set>
#include <string>
#include <utility>

namespace loom {
namespace {

constexpr Rgba8 kRed{255, 0, 0, 255};

struct Cloth {
    DocumentState state;
    TextileData data;
    LiftPlan plan;
};

Cloth cloth(const std::string& draft, Size size)
{
    Cloth result{DocumentState::create(size, kTransparent), {}, {}};
    result.data.weaves.push_back({"w", "Test", Weave::fromText(draft).value()});
    result.data.groundWeave = "w";
    result.plan = buildLiftPlan(result.state, result.data).value().plan;
    return result;
}

std::string marks(const LiftPlan& plan)
{
    std::string text;
    for (int pick = 0; pick < plan.picks(); ++pick) {
        for (int end = 0; end < plan.ends(); ++end)
            text += plan.isWarpUp(end, pick) ? '1' : '0';
        text += pick + 1 < plan.picks() ? "/" : "";
    }
    return text;
}

/// Longest floats after the points, from a new analysis.
FloatAnalysis after(const Cloth& c, const Repair& repair)
{
    return analyseLayeredFloats(withBindings(c.plan, repair.points).value(), c.data, {}).value().summary;
}

TEST(FloatRepair, OneFloatByHand)
{
    // The first end lies over seven picks. A limit of four allows a point at the
    // third, fourth or fifth of them. At the fourth both neighbours are down already,
    // so the pick would float over three ends; at the others it stands alone.
    const Cloth c = cloth("1101/1010/1101/1010/1101/1010/1101/0010", {4, 8});
    RepairOptions options;
    options.limits = {4, 4, 0, 0};
    const Repair repair = repairFloats(c.state, c.data, c.plan, options).value();
    ASSERT_EQ(repair.points.size(), 1U);
    EXPECT_EQ(repair.points[0].end, 0);
    EXPECT_FALSE(repair.points[0].warpUp);
    EXPECT_TRUE(repair.points[0].pick == 2 || repair.points[0].pick == 4) << repair.points[0].pick;
    EXPECT_LE(after(c, repair).warpFace, 4);

    // Where a colour is kept at these two, only the fourth is left, and with a limit
    // of two for wefts no single point will do.
    Cloth kept = c;
    for (const int pick : {2, 4})
        kept.state.layers[0].pixels.setPixel(0, pick, kRed);
    kept.data.assign(kRed, "w");
    options.keepColors = {kRed};
    const Repair second = repairFloats(kept.state, kept.data, kept.plan, options).value();
    ASSERT_EQ(second.points.size(), 1U);
    EXPECT_EQ(second.points[0].pick, 3);
    options.limits.weftFace = 2;
    const Repair none = repairFloats(kept.state, kept.data, kept.plan, options).value();
    // Only the first and the last pick are left: the float gets shorter, but 5 are too many.
    EXPECT_EQ(none.remaining.warpCount, 1U);
    EXPECT_EQ(none.remaining.weftCount, 0U);
    EXPECT_LT(after(kept, none).warpFace, 7);
}

TEST(FloatRepair, SatinOfEightKeepsToFour)
{
    // Every end floats over seven picks: one point each, 64 threads, 8 x 8.
    const Cloth c = cloth(findWeavePreset("satin8")->weave.toText(), {8, 8});
    ASSERT_EQ(c.plan.ends(), 8);
    RepairOptions options;
    options.limits = {4, 4, 4, 4};
    const Repair repair = repairFloats(c.state, c.data, c.plan, options).value();
    EXPECT_EQ(repair.points.size(), 8U);
    std::set<int> ends;
    for (const BindingPoint& point : repair.points) {
        ends.insert(point.end);
        EXPECT_FALSE(point.warpUp);
    }
    EXPECT_EQ(ends.size(), 8U);
    const FloatAnalysis floats = after(c, repair);
    EXPECT_LE(floats.warpFace, 4);
    EXPECT_LE(floats.weftFace, 4);
    EXPECT_EQ(repair.remaining.warpCount + repair.remaining.weftCount, 0U);
}

TEST(FloatRepair, BindsThreadsThatNothingHeld)
{
    const Cloth c = cloth("1", {8, 8});
    RepairOptions options;
    options.limits = {3, 3, 3, 3};
    const Repair repair = repairFloats(c.state, c.data, c.plan, options).value();
    const FloatAnalysis floats = after(c, repair);
    EXPECT_EQ(floats.looseEnds, 0);
    EXPECT_EQ(floats.loosePicks, 0);
    EXPECT_LE(floats.warpFace, 3);
    EXPECT_LE(floats.weftBack, 3);
    EXPECT_EQ(repair.points.size(), 16U) << "every end needs two points in eight picks";
}

TEST(FloatRepair, KeepsColoursAndTheSelection)
{
    Cloth c = cloth("1", {8, 8});
    for (int y = 0; y < 8; ++y)
        c.state.layers[0].pixels.fillSpan(y, 0, 4, kRed);
    c.data.assign(kRed, "w");
    RepairOptions options;
    options.limits = {3, 3, 0, 0};
    options.keepColors = {kRed};
    const Repair kept = repairFloats(c.state, c.data, c.plan, options).value();
    EXPECT_FALSE(kept.points.empty());
    for (const BindingPoint& point : kept.points)
        EXPECT_GE(point.end, 4);
    EXPECT_EQ(kept.remaining.warpCount, 4U) << "said openly";

    auto selection = std::make_shared<MaskGrid>(Size{8, 8});
    for (int y = 0; y < 8; ++y)
        selection->setPixel(2, y, 255);
    c.state.selection = selection;
    options.keepColors.clear();
    options.selectionOnly = true;
    const Repair selected = repairFloats(c.state, c.data, c.plan, options).value();
    EXPECT_FALSE(selected.points.empty());
    for (const BindingPoint& point : selected.points)
        EXPECT_EQ(point.end, 2);
}

TEST(FloatRepair, RepairsOnlyWhatIsChosen)
{
    const Cloth c = cloth(findWeavePreset("satin8")->weave.toText(), {16, 16});
    RepairOptions options;
    options.limits = {4, 4, 4, 4};
    const std::vector<Float> all = allLongFloats(c.plan, c.data, options.limits, true).value();
    ASSERT_EQ(all.size(), 32U);
    options.only = std::vector<Float>{all[5]};
    const Repair repair = repairFloats(c.state, c.data, c.plan, options).value();
    ASSERT_EQ(repair.points.size(), 1U);
    EXPECT_EQ(repair.points[0].end, all[5].end);
    EXPECT_EQ(repair.remaining.warpCount, 31U);
}

TEST(FloatRepair, LayersStayApart)
{
    DoubleCloth structure;
    structure.faceWeave = "satin8";
    Cloth c{DocumentState::create({16, 16}, kTransparent), {}, {}};
    addWarpSystem(c.data, {"Back", {{kRed, 1}}});
    addWeftSystem(c.data, {"Back", {{kRed, 1}}});
    CompoundWeave compound = doubleCloth(structure, 2, 2);
    compound.id = "c";
    compound.name = "c";
    c.data.compounds.push_back(compound);
    c.data.groundWeave = "c";
    c.plan = buildLiftPlan(c.state, c.data).value().plan;
    RepairOptions options;
    options.limits = {4, 4, 4, 4};
    const Repair repair = repairFloats(c.state, c.data, c.plan, options).value();
    EXPECT_EQ(repair.points.size(), 32U);
    for (const BindingPoint& point : repair.points) {
        EXPECT_EQ(point.end % 2, 0) << "ends of the face";
        EXPECT_EQ(point.pick % 2, 0) << "bound by picks of the face";
    }
    EXPECT_EQ(repair.remaining.warpCount + repair.remaining.weftCount, 0U);
}

TEST(FloatRepair, UnevenOrdersKeepTheirPlaces)
{
    // One thread of the first system to three of the second: a cell is a thread of the
    // second one, and a float may begin in any of them.
    std::mt19937 random(23);
    for (const SystemOrder& order : {SystemOrder{0, 1, 1}, SystemOrder{0, 1, 1, 1}, SystemOrder{1, 0, 1}}) {
        const ThreadCells cells(order, 2);
        for (int cell = 0; cell < 40; ++cell)
            EXPECT_EQ(cells.cellOf(cells.threadAt(cell, cells.finest())), cell);
        Cloth c{DocumentState::create({12, 12}, kTransparent), {}, {}};
        addWeftSystem(c.data, {"Second", {{kRed, 1}}});
        setWeftOrder(c.data, order);
        std::string draft;
        const int picks = static_cast<int>(order.size()) * 6;
        for (int pick = 0; pick < picks; ++pick) {
            for (int end = 0; end < 12; ++end)
                draft += random() % 7 == 0 ? '0' : '1';
            draft += pick + 1 < picks ? "/" : "";
        }
        c.data.weaves.push_back({"w", "Test", Weave::fromText(draft).value()});
        c.data.groundWeave = "w";
        c.plan = buildLiftPlan(c.state, c.data).value().plan;
        RepairOptions options;
        options.limits = {4, 0, 0, 0};
        const Repair repair = repairFloats(c.state, c.data, c.plan, options).value();
        EXPECT_EQ(repair.remaining.warpCount, 0U);
        // No point stands beside a float: each one is on a thread that was too long.
        std::set<int> tooLong;
        const std::vector<Float> floats = allLongFloats(c.plan, c.data, options.limits, true).value();
        for (const Float& item : floats)
            tooLong.insert(item.end);
        std::set<int> loosePicks; // are bound as well
        const std::vector<Float> picksToBind = allLongFloats(c.plan, c.data, options.limits, false).value();
        for (const Float& item : picksToBind)
            loosePicks.insert(item.pick);
        for (const BindingPoint& point : repair.points)
            EXPECT_TRUE(tooLong.contains(point.end) || loosePicks.contains(point.pick));
        // Every listed float begins where the thread before does not float.
        const ClothView view(c.plan, c.data);
        for (const Float& item : floats) {
            const int cell = ThreadCells(c.data.weftOrder, 2).cellOf(item.pick);
            const auto isOver = [&](int at) {
                const ThreadCells wefts(c.data.weftOrder, 2);
                const int count = wefts.cellsOf(c.plan.picks());
                const int wrapped = (at + count) % count;
                return c.plan.isWarpUp(item.end, wefts.threadAt(wrapped, 0)) && c.plan.isWarpUp(item.end, wefts.threadAt(wrapped, 1));
            };
            if (item.length < c.plan.picks()) {
                EXPECT_TRUE(isOver(cell));
                EXPECT_FALSE(isOver(cell - 1));
                EXPECT_FALSE(isOver(cell + item.length));
            }
        }
    }
}

TEST(FloatRepair, NeverMakesOtherFloatsTooLong)
{
    std::mt19937 random(17);
    for (int round = 0; round < 6; ++round) {
        std::string draft;
        for (int pick = 0; pick < 24; ++pick) {
            for (int end = 0; end < 24; ++end)
                draft += random() % 5 == 0 ? '0' : '1';
            draft += pick < 23 ? "/" : "";
        }
        const Cloth c = cloth(draft, {48, 48});
        RepairOptions options;
        options.limits = {3, 2, 2, 4};
        const Repair repair = repairFloats(c.state, c.data, c.plan, options).value();
        const LiftPlan repaired = withBindings(c.plan, repair.points).value();
        std::set<std::pair<int, int>> places;
        for (const BindingPoint& point : repair.points) {
            EXPECT_TRUE(places.insert({point.end, point.pick}).second) << "one point for a crossing";
            EXPECT_NE(c.plan.isWarpUp(point.end, point.pick), point.warpUp);
            EXPECT_EQ(repaired.isWarpUp(point.end, point.pick), point.warpUp);
        }
        const auto tooLong = [&](const LiftPlan& plan) {
            return allLongFloats(plan, c.data, options.limits, true).value().size()
                + allLongFloats(plan, c.data, options.limits, false).value().size();
        };
        const std::size_t left = tooLong(repaired);
        EXPECT_EQ(left, repair.remaining.warpCount + repair.remaining.weftCount);
        EXPECT_LT(left, tooLong(c.plan) / 20) << "of " << tooLong(c.plan);
    }
}

TEST(FloatRepair, PointsBelongToAPlanOfOneSize)
{
    Cloth c = cloth("10/01", {4, 4});
    addBindings(c.data, {{0, 0, false}, {3, 3, true}}, {4, 4});
    addBindings(c.data, {{0, 0, true}, {1, 0, true}}, {4, 4});
    EXPECT_EQ(c.data.bindings, (std::vector<BindingPoint>{{0, 0, true}, {3, 3, true}, {1, 0, true}}));
    ASSERT_TRUE(checkTextileData(c.data).ok());
    EXPECT_EQ(marks(buildLiftPlan(c.state, c.data).value().plan), "1110/0101/1010/0101");
    const DocumentState larger = DocumentState::create({4, 6}, kTransparent);
    EXPECT_EQ(marks(buildLiftPlan(larger, c.data).value().plan), "1010/0101/1010/0101/1010/0101");
    const JacquardJob job = prepareJacquard(larger, c.data).value();
    EXPECT_TRUE(std::any_of(job.findings.begin(), job.findings.end(), [](const Finding& f) {
        return describe(f).find("belong to a cloth of another size") != std::string::npos;
    }));
    addBindings(c.data, {{0, 5, true}}, {4, 6});
    EXPECT_EQ(c.data.bindings.size(), 1U) << "the old ones are gone";
    c.data.bindings.push_back({4, 0, true});
    EXPECT_FALSE(checkTextileData(c.data).ok());
}

} // namespace
} // namespace loom
