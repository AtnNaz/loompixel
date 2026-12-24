// Which hook lifts which end, by hand for small harnesses.

#include "textile/HarnessLift.h"
#include "textile/JacquardExporter.h"
#include "textile/JacquardJob.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <string>
#include <vector>

namespace loom {
namespace {

using Kind = HarnessSection::Kind;
using Content = ReservedHooks::Content;

/// Hooks counted from 1, as for the user; 0 for ends without one.
std::vector<int> hooksOf(const HarnessPlan& plan)
{
    const HarnessMap map(plan);
    std::vector<int> list;
    for (int end = 0; end < map.ends(); ++end)
        list.push_back(map.hookOf(end) + 1);
    return list;
}

bool mentions(const std::vector<Finding>& findings, const std::string& text)
{
    return std::any_of(findings.begin(), findings.end(), [&](const Finding& item) { return describe(item).find(text) != std::string::npos; });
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

TEST(Harness, ArrangementsByHand)
{
    const auto section = [](Kind kind, bool reversed = false, bool doubled = false, int repeats = 1) {
        HarnessPlan plan;
        plan.sections.push_back({kind, 2, 4, repeats, reversed, doubled, "", "plain"});
        return hooksOf(plan);
    };
    EXPECT_EQ(section(Kind::Straight), (std::vector<int>{3, 4, 5, 6}));
    EXPECT_EQ(section(Kind::Straight, true), (std::vector<int>{6, 5, 4, 3}));
    EXPECT_EQ(section(Kind::Straight, false, false, 2), (std::vector<int>{3, 4, 5, 6, 3, 4, 5, 6}));
    EXPECT_EQ(section(Kind::Pointed), (std::vector<int>{3, 4, 5, 6, 5, 4}));
    EXPECT_EQ(section(Kind::Pointed, false, true), (std::vector<int>{3, 4, 5, 6, 6, 5, 4, 3}));
    EXPECT_EQ(section(Kind::Pointed, true, false, 2), (std::vector<int>{6, 5, 4, 3, 4, 5, 6, 5, 4, 3, 4, 5}));
}

TEST(Harness, OrdersWrittenByHand)
{
    EXPECT_EQ(parseHookOrder("1-4 3-2, 7;7").value(), (std::vector<int>{0, 1, 2, 3, 2, 1, 6, 6}));
    EXPECT_EQ(parseHookOrder("2-1x2 0 5x3").value(), (std::vector<int>{1, 0, 1, 0, -1, 4, 4, 4}));
    EXPECT_TRUE(parseHookOrder("").value().empty());
    for (const char* wrong : {"a", "1-", "-3", "1-3-5", "0-4", "4x", "4x0", "1.5", "70000", "3 x 2"})
        EXPECT_FALSE(parseHookOrder(wrong).ok()) << wrong;
    EXPECT_EQ(parseHookOrder("1-30000x100").error().code, ErrorCode::LimitExceeded);
}

/// 2 selvedge ends, 3 hooks pointed, 2 selvedge ends; hook 6 is empty, 7 selects blue.
HarnessPlan towel()
{
    HarnessPlan plan;
    plan.sections = {{Kind::Selvedge, 0, 2, 1, false, false, "", "plain"},
                     {Kind::Pointed, 2, 3, 1, false, true, "", "plain"},
                     {Kind::Selvedge, 0, 2, 1, false, false, "", "plain"}};
    plan.reserved = {{"", Content::Empty, 5, 1, "plain", kBlack}, {"Selector", Content::WeftColor, 6, 1, "plain", {0, 0, 255, 255}}};
    return plan;
}

TEST(Harness, LooksUpBothWays)
{
    const HarnessMap map(towel());
    EXPECT_EQ(map.hooks(), 7);
    EXPECT_EQ(hooksOf(towel()), (std::vector<int>{1, 2, 3, 4, 5, 5, 4, 3, 1, 2}));
    EXPECT_EQ(map.endsOf(3), (std::vector<int>{3, 6}));
    EXPECT_EQ(map.endsOf(0), (std::vector<int>{0, 8}));
    EXPECT_TRUE(map.endsOf(6).empty());
    EXPECT_EQ(map.designHooks(), (std::vector<int>{2, 3, 4}));
    EXPECT_EQ(map.designEndOf(4), 2);
    EXPECT_EQ(map.designEndOf(0), -1);
    EXPECT_EQ(map.sectionOf(9), 2);
    EXPECT_EQ(map.useOf(0).claims, 1) << "both selvedges share their hooks";
    EXPECT_TRUE(checkHarness(towel(), {}, 3).empty());
}

TEST(Harness, LiftsHooksAndEnds)
{
    TextileData data;
    data.weft = {{kWhite, 1}, {{0, 0, 255, 255}, 1}};
    data.weaves.push_back({"d", "Design", Weave::fromText("100/011").value()});
    data.groundWeave = "d";
    const LiftPlan design = buildLiftPlan(DocumentState::create({3, 2}, kTransparent), data).value().plan;
    const HarnessPlan harness = towel();
    // Plain selvedge on hooks 1 and 2, the design on 3 to 5, 6 empty, 7 at the blue pick.
    const LiftPlan hooks = hookPlan(design, harness, data).value();
    const std::string plain0 = Weave::plain().isWarpUp(0, 0) ? "10" : "01";
    const std::string plain1 = Weave::plain().isWarpUp(0, 0) ? "01" : "10";
    EXPECT_EQ(marks(hooks), plain0 + "10000/" + plain1 + "01101");
    EXPECT_EQ(marks(clothPlan(hooks, HarnessMap(harness)).value()), plain0 + "100001" + plain0 + "/" + plain1 + "011110" + plain1);
}

TEST(Harness, FaceDownInvertsOnlyTheCloth)
{
    TextileData data;
    data.weft = {{kWhite, 1}, {{0, 0, 255, 255}, 1}};
    data.warp = {{kBlack, 1}, {{200, 0, 0, 255}, 1}, {{0, 200, 0, 255}, 1}};
    data.weaves.push_back({"d", "Design", Weave::fromText("100/011").value()});
    data.groundWeave = "d";
    const DocumentState state = DocumentState::create({3, 2}, kTransparent);
    const LiftPlan design = buildLiftPlan(state, data).value().plan;
    HarnessPlan harness = towel();
    // Hooks 6 and 7 are reserved: empty, and lifted at the blue pick.
    const LiftPlan up = hookPlan(design, harness, data).value();
    const LiftPlan down = hookPlan(design, harness, data, true).value();
    for (int pick = 0; pick < 2; ++pick) {
        for (int hook = 0; hook < 7; ++hook)
            EXPECT_EQ(down.isWarpUp(hook, pick), hook < 5 ? !up.isWarpUp(hook, pick) : up.isWarpUp(hook, pick)) << hook << "," << pick;
    }
    // Through the export the format does not invert once more.
    data.harness = harness;
    const JacquardJob job = prepareJacquard(state, data).value();
    const JacquardExporter* text = jacquardExporters().find("lift.text");
    std::string out;
    ASSERT_TRUE(exportJacquard(*text, job, ParamSet{{"columns", std::string("hooks")}, {"side", std::string("back")}},
                               [&](std::string_view part) { out += part; return true; }, {}).ok());
    std::string digits;
    for (const char c : out)
        digits += c == '0' || c == '1' ? std::string(1, c) : std::string();
    std::string wanted = marks(down);
    std::erase(wanted, '/');
    EXPECT_EQ(digits, wanted);

    // Every column has the colour of the end of the design that it follows.
    const std::vector<Rgba8> cloth = harnessColors(HarnessMap(harness), data, 3, true);
    ASSERT_EQ(cloth.size(), 10U);
    const Rgba8 red{200, 0, 0, 255};
    const Rgba8 green{0, 200, 0, 255};
    EXPECT_EQ(cloth, (std::vector<Rgba8>{kBlack, kBlack, kBlack, red, green, green, red, kBlack, kBlack, kBlack}));
}

TEST(Harness, LargePlansAgreeWithTheMap)
{
    TextileData data;
    data.groundWeave = "satin7";
    const LiftPlan design = buildLiftPlan(DocumentState::create({300, 130}, kTransparent), data).value().plan;
    HarnessPlan harness;
    harness.sections = {{Kind::Pointed, 40, 300, 3, true, false, "", "plain"}};
    const HarnessMap map(harness);
    const LiftPlan hooks = hookPlan(design, harness, data).value();
    const LiftPlan cloth = clothPlan(hooks, map).value();
    ASSERT_EQ(cloth.ends(), 3 * 598);
    for (int pick = 0; pick < 130; pick += 13) {
        for (int end = 0; end < cloth.ends(); ++end)
            ASSERT_EQ(cloth.isWarpUp(end, pick), design.isWarpUp(map.designEndOf(map.hookOf(end)), pick)) << end;
    }
}

TEST(Harness, FindsConflictsAndGaps)
{
    TextileData data;
    HarnessPlan plan = towel();
    plan.sections[1].firstHook = 1; // over the second hook of the selvedge
    plan.sections[1].hooks = 6;     // and over both reserved ones
    std::vector<Finding> list = checkHarness(plan, data, 6);
    EXPECT_TRUE(mentions(list, "Hooks 2 to 2 follow the design and also a selvedge."));
    EXPECT_TRUE(mentions(list, "Hooks 6 to 6 follow the design, but are also reserved."));

    plan = towel();
    plan.sections[2].weave = "warpRib2";
    list = checkHarness(plan, data, 4);
    EXPECT_TRUE(mentions(list, "Hooks 1 to 2 lift two selvedges with different weaves."));
    EXPECT_TRUE(mentions(list, "The design has 4 ends, but only 3 hooks of the harness follow it."));

    plan = towel();
    plan.hooks = 6;
    EXPECT_TRUE(mentions(checkHarness(plan, data, 3), "The harness uses hook 7, but the machine has only 6."));
    plan.hooks = 20;
    list = checkHarness(plan, data, 2);
    EXPECT_TRUE(mentions(list, "13 hooks have neither ends nor a purpose; the first is hook 8."));
    EXPECT_TRUE(mentions(list, "3 hooks of the harness follow the design, which has only 2 ends."));
    plan.sections.push_back({Kind::Manual, 0, 1, 1, false, false, "0 0", "plain"});
    plan.reserved.push_back(plan.reserved[0]);
    plan.sections[0].weave = "gone";
    list = checkHarness(plan, data, 3);
    EXPECT_TRUE(mentions(list, "2 ends have no hook and are never lifted; the first is end 11 of the cloth."));
    EXPECT_TRUE(mentions(list, "Hooks 6 to 6 are reserved twice."));
    EXPECT_TRUE(mentions(list, "The weave \"gone\" of a selvedge is missing."));
    EXPECT_TRUE(mentions(checkHarness({}, data, 3), "has no ends yet"));
}

TEST(Harness, RefusesValuesOutOfRange)
{
    const auto valid = [](const HarnessSection& section) {
        HarnessPlan plan;
        plan.sections = {section};
        return checkHarnessValues(plan).ok();
    };
    EXPECT_TRUE(valid({Kind::Straight, 0, 32768, 1, false, false, "", "plain"}));
    EXPECT_FALSE(valid({Kind::Straight, 1, 32768, 1, false, false, "", "plain"}));
    EXPECT_FALSE(valid({Kind::Straight, -1, 4, 1, false, false, "", "plain"}));
    EXPECT_FALSE(valid({Kind::Straight, 0, 0, 1, false, false, "", "plain"}));
    EXPECT_FALSE(valid({Kind::Straight, 0, 1000, 201, false, false, "", "plain"})) << "too wide";
    EXPECT_FALSE(valid({Kind::Manual, 0, 1, 1, false, false, "1-x", "plain"}));
    EXPECT_FALSE(valid({Kind::Selvedge, 0, 1, 1, false, false, "", ""}));
}

} // namespace
} // namespace loom
