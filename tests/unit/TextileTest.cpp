// Weave tools, lift plans, floats, repeat fitting, validation, preview, exporters.

#include "textile/JacquardExporter.h"
#include "textile/JacquardJob.h"
#include "textile/LiftPlan.h"
#include "textile/LiftPlanBuilder.h"
#include "textile/PlanCheck.h"
#include "textile/PlanRenderer.h"
#include "textile/TextileData.h"
#include "textile/WeaveTools.h"
#include "textile/WifExporter.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <memory>
#include <random>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace loom {
namespace {

constexpr Rgba8 kRed{255, 0, 0, 255};
constexpr Rgba8 kBlue{0, 0, 255, 255};

DocumentState design(Size size, const std::function<Rgba8(int, int)>& color)
{
    DocumentState state = DocumentState::create(size, kTransparent);
    for (int y = 0; y < size.height; ++y) {
        for (int x = 0; x < size.width; ++x)
            state.layers[0].pixels.setPixel(x, y, color(x, y));
    }
    return state;
}

LiftPlan planOf(int ends, int picks, const std::function<bool(int, int)>& up)
{
    return LiftPlan::build(ends, picks, [&](int blockRow, std::vector<LiftPlan::Block>& blocks) {
               for (int i = 0; i < 64; ++i) {
                   for (int end = 0; end < static_cast<int>(blocks.size()) * 64; ++end) {
                       // Beyond the plan as well: build() has to cut that off.
                       if (end >= ends || blockRow * 64 + i >= picks || up(end, blockRow * 64 + i))
                           blocks[static_cast<std::size_t>(end / 64)][static_cast<std::size_t>(i)]
                               |= std::uint64_t{1} << (end % 64);
                   }
               }
           })
        .value();
}

TextileData twoWeaves()
{
    TextileData data;
    data.groundWeave = "plain";
    data.assign(kRed, "satin5");
    data.assign(kBlue, "twill31z");
    return data;
}

bool mentions(const std::vector<Finding>& findings, const std::string& text)
{
    return std::any_of(findings.begin(), findings.end(),
                       [&](const Finding& item) { return describe(item).find(text) != std::string::npos; });
}

// ---------------------------------------------------------------- weave tools

TEST(WeaveTools, EveryPresetBindsAllThreads)
{
    std::set<std::string> ids;
    for (const WeavePreset& preset : weavePresets()) {
        SCOPED_TRACE(preset.id);
        EXPECT_TRUE(ids.insert(preset.id).second);
        EXPECT_EQ(findWeavePreset(preset.id), &preset);
        const FloatAnalysis floats = preset.weave.analyseFloats();
        EXPECT_EQ(floats.looseEnds, 0);
        EXPECT_EQ(floats.loosePicks, 0);
        EXPECT_EQ(preset.weave.reduced(), preset.weave) << "the smallest repeat";
    }
    EXPECT_GE(ids.size(), 30U);
    EXPECT_EQ(findWeavePreset("nothing"), nullptr);
}

TEST(WeaveTools, PresetsHaveTheirStructure)
{
    EXPECT_EQ(findWeavePreset("warpRib2")->weave.toText(), "10/10/01/01");
    EXPECT_EQ(findWeavePreset("weftRib2")->weave.toText(), "1100/0011");
    EXPECT_EQ(findWeavePreset("hopsack21")->weave.toText(), "110/110/001");
    EXPECT_EQ(findWeavePreset("brokenTwill13")->weave.toText(), "1000/0100/0001/0010");
    // Herringbone: neighbouring ends are opposite where the direction changes.
    const Weave& bone = findWeavePreset("herringbone")->weave;
    for (int pick = 0; pick < 4; ++pick) {
        EXPECT_NE(bone.isWarpUp(7, pick), bone.isWarpUp(8, pick));
        EXPECT_NE(bone.isWarpUp(15, pick), bone.isWarpUp(0, pick));
    }
    EXPECT_LE(bone.analyseFloats().weftFace, 2);
}

TEST(WeaveTools, TransformsMoveMarks)
{
    const Weave weave = Weave::fromText("100/010").value();
    EXPECT_EQ(shifted(weave, 1, 0).toText(), "010/001");
    EXPECT_EQ(shifted(weave, 0, 1).toText(), "010/100");
    EXPECT_EQ(shifted(weave, -3, 4), weave);
    EXPECT_EQ(mirroredEnds(weave).toText(), "001/010");
    EXPECT_EQ(mirroredPicks(weave).toText(), "010/100");
    EXPECT_EQ(rotated(weave).toText(), "01/10/00") << "clockwise";
    EXPECT_EQ(rotated(rotated(rotated(rotated(weave)))), weave);
    EXPECT_EQ(resized(weave, 4, 1).toText(), "1000");
    EXPECT_EQ(resized(weave, 2, 3).toText(), "10/01/00");
    EXPECT_EQ(withMark(weave, 2, 1, true).toText(), "100/011");
    // Both draw the same line, though not from the same thread on.
    const Weave turned = mirroredEnds(Weave::twill(2, 1, TwillLine::S));
    bool same = false;
    for (int shift = 0; shift < 3; ++shift)
        same |= shifted(turned, shift, 0) == Weave::twill(2, 1, TwillLine::Z);
    EXPECT_TRUE(same);
}

// ----------------------------------------------------------------------- data

TEST(TextileData, AssignsAndFindsWeaves)
{
    TextileData data;
    data.weaves.push_back({"w1", "Mine", Weave::twill(5, 1, TwillLine::S)});
    data.assign(kRed, "w1");
    data.assign(kRed, "satin5");
    data.assign(kBlue, "w1");
    ASSERT_EQ(data.assignments.size(), 2U);
    EXPECT_EQ(data.findAssignment(kRed)->weave, "satin5");
    EXPECT_EQ(data.weaveName("w1"), "Mine");
    EXPECT_EQ(data.weaveName("satin5"), "Satin, 5 ends");
    EXPECT_EQ(data.weaveName("gone"), "gone");
    EXPECT_EQ(data.findWeave("w1")->ends(), 6);
    EXPECT_EQ(data.findWeave("gone"), nullptr);
    EXPECT_TRUE(checkTextileData(data));
    data.assign(kRed, {});
    EXPECT_EQ(data.findAssignment(kRed), nullptr);
}

TEST(TextileData, RefusesValuesOutOfRange)
{
    const auto refused = [](const std::function<void(TextileData&)>& change) {
        TextileData data = twoWeaves();
        change(data);
        return !checkTextileData(data);
    };
    EXPECT_FALSE(refused([](TextileData&) {}));
    EXPECT_TRUE(refused([](TextileData& d) { d.endsPerCm = 0.0; }));
    EXPECT_TRUE(refused([](TextileData& d) { d.picksPerCm = std::nan(""); }));
    EXPECT_TRUE(refused([](TextileData& d) { d.endsPerPixel = 17; }));
    EXPECT_TRUE(refused([](TextileData& d) { d.repeatsAcross = 0; }));
    EXPECT_TRUE(refused([](TextileData& d) { d.warp.clear(); }));
    EXPECT_TRUE(refused([](TextileData& d) { d.weft = {{kRed, 0}}; }));
    EXPECT_TRUE(refused([](TextileData& d) { d.weft = {{kRed, 32768}, {kBlue, 1}}; }));
    EXPECT_TRUE(refused([](TextileData& d) { d.assignments.push_back({kRed, "plain"}); }));
    EXPECT_TRUE(refused([](TextileData& d) { d.assignments.push_back({kTransparent, "plain"}); }));
    EXPECT_TRUE(refused([](TextileData& d) { d.weaves.push_back({"plain", "Hides a preset", Weave::plain()}); }));
    EXPECT_TRUE(refused([](TextileData& d) { d.weaves.push_back({"big", "Big", makeWeave(257, 2, [](int, int) { return true; })}); }));
    EXPECT_TRUE(refused([](TextileData& d) { d.machine.hooks = -1; }));
    EXPECT_TRUE(refused([](TextileData& d) {
        d.machine.minEndsPerCm = 30;
        d.machine.maxEndsPerCm = 20;
    }));
}

TEST(TextileData, ThreadColoursRepeat)
{
    const std::vector<ThreadGroup> sequence{{kRed, 2}, {kBlue, 1}};
    EXPECT_EQ(threadColors(sequence, 5), (std::vector<Rgba8>{kRed, kRed, kBlue, kRed, kRed}));
    EXPECT_TRUE(threadColors(sequence, 0).empty());
    EXPECT_EQ(sequenceLength(sequence), 3);
    EXPECT_EQ(distinctColors({{kRed, 1}, {kBlue, 1}, {kRed, 3}}), 2);
}

// ------------------------------------------------------------------ lift plan

TEST(LiftPlan, TransposesABlock)
{
    std::mt19937_64 random(1);
    LiftPlan::Block block;
    for (std::uint64_t& word : block)
        word = random();
    const LiftPlan::Block turned = transposed(block);
    for (std::size_t r = 0; r < 64; ++r) {
        for (std::size_t c = 0; c < 64; ++c)
            ASSERT_EQ(block[r] >> c & 1U, turned[c] >> r & 1U);
    }
}

TEST(LiftPlan, KeepsMarksAndSharesEqualBlocks)
{
    const auto up = [](int end, int pick) { return (end * 7 + pick * 13) % 11 < 4; };
    const LiftPlan plan = planOf(130, 70, up);
    EXPECT_EQ(plan.blockColumns(), 3);
    EXPECT_EQ(plan.blockRows(), 2);
    for (int pick = 0; pick < 70; ++pick) {
        for (int end = 0; end < 130; ++end)
            ASSERT_EQ(plan.isWarpUp(end, pick), up(end, pick)) << end << "," << pick;
    }
    EXPECT_EQ(plan.word(2, 5) >> 2, 0U) << "nothing beyond the last end";
    EXPECT_EQ(plan.block(0, 1)[6], 0U) << "nothing beyond the last pick";
    EXPECT_EQ(plan, planOf(130, 70, up));
    EXPECT_FALSE(plan == planOf(130, 70, [&](int e, int p) { return up(e, p) != (e == 129 && p == 69); }));

    const LiftPlan large = LiftPlan::build(32768, 32768, [](int, std::vector<LiftPlan::Block>& blocks) {
                               for (LiftPlan::Block& block : blocks)
                                   block.fill(0x5555555555555555ULL);
                           }).value();
    EXPECT_LT(large.memoryBytes(), std::size_t{2} << 20);

    EXPECT_FALSE(LiftPlan::build(0, 5, {}));
    EXPECT_EQ(LiftPlan::build(32769, 5, {}).error().code, ErrorCode::LimitExceeded);
}

TEST(LiftPlanBuilder, ColoursBecomeTheirWeaves)
{
    const Size size{150, 90};
    const auto color = [](int x, int y) {
        return x < 70 ? kRed : y < 40 ? kBlue : (x + y) % 9 == 0 ? kTransparent : kWhite;
    };
    const DocumentState state = design(size, color);
    TextileData data = twoWeaves();
    data.endsPerPixel = 3; // so that blocks and pixels do not line up
    data.picksPerPixel = 5;
    const WovenPlan woven = buildLiftPlan(state, data).value();
    ASSERT_EQ(woven.plan.ends(), 450);
    ASSERT_EQ(woven.plan.picks(), 450);
    std::uint64_t transparent = 0;
    for (int pick = 0; pick < 450; ++pick) {
        for (int end = 0; end < 450; ++end) {
            const Rgba8 c = color(end / 3, pick / 5);
            const std::string id = c == kRed ? "satin5" : c == kBlue ? "twill31z" : "plain";
            ASSERT_EQ(woven.plan.isWarpUp(end, pick), data.findWeave(id)->isWarpUp(end, pick)) << end << "," << pick;
        }
    }
    for (int y = 0; y < 90; ++y) {
        for (int x = 0; x < 150; ++x)
            transparent += color(x, y).a == 0 ? 1U : 0U;
    }
    EXPECT_EQ(woven.use.assigned, (std::vector<std::uint64_t>{70 * 90, 80 * 40}));
    EXPECT_EQ(woven.use.transparent, transparent);
    EXPECT_EQ(woven.use.unassigned, 80U * 50U - transparent);
    EXPECT_EQ(woven.use.firstUnassigned, (Point{70, 40}));
}

TEST(LiftPlanBuilder, WeaveBeginsAnewInEveryArea)
{
    // Two red areas that are not connected, one of them not a rectangle: it is
    // joined only in its third row, and its left-most pixel is not in the first.
    const std::vector<std::string> picture{
        "....R.R....RR.",
        "...RR.RR...RR.",
        "...RRRRR......",
        "..............",
    };
    const DocumentState state = design({14, 4}, [&](int x, int y) {
        return picture[static_cast<std::size_t>(y)][static_cast<std::size_t>(x)] == 'R' ? kRed : kTransparent;
    });
    TextileData data;
    data.assign(kRed, "satin5");
    data.origin = WeaveOrigin::Area;
    data.endsPerPixel = 2;
    data.picksPerPixel = 3;
    const WovenPlan woven = buildLiftPlan(state, data).value();
    const Weave& satin = *data.findWeave("satin5");
    for (int pick = 0; pick < 12; ++pick) {
        for (int end = 0; end < 28; ++end) {
            const int x = end / 2;
            const bool red = picture[static_cast<std::size_t>(pick / 3)][static_cast<std::size_t>(x)] == 'R';
            const int left = x >= 11 ? 22 : 6;
            const bool expected = red ? satin.isWarpUp(end - left, pick) : Weave::plain().isWarpUp(end, pick);
            ASSERT_EQ(woven.plan.isWarpUp(end, pick), expected) << end << "," << pick;
        }
    }
    EXPECT_EQ(woven.use.assigned.at(0), 15U);
}

TEST(LiftPlanBuilder, RefusesWhatIsTooLargeAndStops)
{
    TextileData data;
    data.endsPerPixel = 16;
    EXPECT_EQ(buildLiftPlan(DocumentState::create({2049, 4}, kWhite), data).error().code, ErrorCode::LimitExceeded);
    data.endsPerPixel = 0;
    EXPECT_EQ(buildLiftPlan(DocumentState::create({4, 4}, kWhite), data).error().code, ErrorCode::InvalidArgument);
    OperationContext context;
    context.cancelled = [] { return true; };
    for (const WeaveOrigin origin : {WeaveOrigin::Cloth, WeaveOrigin::Area}) {
        TextileData other;
        other.origin = origin;
        EXPECT_EQ(buildLiftPlan(DocumentState::create({400, 400}, kWhite), other, context).error().code,
                  ErrorCode::Cancelled);
    }
}

TEST(LiftPlanBuilder, MissingWeavesFallBackToTheGround)
{
    TextileData data;
    data.groundWeave = "twill22z";
    data.assign(kRed, "gone");
    const LiftPlan plan = buildLiftPlan(DocumentState::create({8, 8}, kRed), data).value().plan;
    EXPECT_EQ(plan, planOf(8, 8, [](int e, int p) { return Weave::twill(2, 2, TwillLine::Z).isWarpUp(e, p); }));
}

// --------------------------------------------------------------------- floats

TEST(PlanFloats, AgreeWithTheWeaveAnalysis)
{
    std::mt19937 random(7);
    for (const Size size : {Size{1, 1}, Size{3, 5}, Size{64, 64}, Size{65, 130}, Size{200, 63}}) {
        std::vector<std::uint8_t> marks(static_cast<std::size_t>(size.area()));
        for (std::uint8_t& mark : marks)
            mark = random() % 4 == 0 ? 1 : 0;
        const Weave weave = Weave::create(size.width, size.height, marks).value();
        const LiftPlan plan = planOf(size.width, size.height, [&](int e, int p) { return weave.isWarpUp(e, p); });
        const PlanFloats floats = analyseFloats(plan, {6, 6, 6, 6}).value();
        const FloatAnalysis expected = weave.analyseFloats();
        EXPECT_EQ(floats.summary.warpFace, expected.warpFace);
        EXPECT_EQ(floats.summary.warpBack, expected.warpBack);
        EXPECT_EQ(floats.summary.weftFace, expected.weftFace);
        EXPECT_EQ(floats.summary.weftBack, expected.weftBack);
        EXPECT_EQ(floats.summary.looseEnds, expected.looseEnds);
        EXPECT_EQ(floats.summary.loosePicks, expected.loosePicks);
        EXPECT_DOUBLE_EQ(floats.summary.warpShare, expected.warpShare);
        const std::vector<Float> longer = weave.floatsLongerThan(6);
        const auto warps = static_cast<std::uint64_t>(
            std::count_if(longer.begin(), longer.end(), [](const Float& item) { return item.warp; }));
        EXPECT_EQ(floats.warpCount, warps);
        EXPECT_EQ(floats.weftCount, longer.size() - warps);
        for (const std::vector<Float>* list : {&floats.warp, &floats.weft}) {
            EXPECT_TRUE(std::is_sorted(list->begin(), list->end(),
                                       [](const Float& a, const Float& b) { return a.length > b.length; }));
            for (const Float& item : *list)
                EXPECT_NE(std::find(longer.begin(), longer.end(), item), longer.end());
        }
    }
}

TEST(PlanFloats, CrossTheEdgeAndAreCappedAtTheWorst)
{
    // Pick 0 is up from end 298 over the edge to end 3.
    const LiftPlan plan = planOf(300, 4, [](int e, int p) { return p == 0 ? e >= 298 || e <= 3 : (e + p) % 2 == 0; });
    const PlanFloats floats = analyseFloats(plan, {0, 0, 5, 5}).value();
    ASSERT_EQ(floats.weft.size(), 2U);
    EXPECT_EQ(floats.weft[0], (Float{false, true, 4, 0, 294}));
    EXPECT_EQ(floats.weft[1], (Float{false, false, 298, 0, 6}));

    const LiftPlan many = planOf(1000, 600, [](int e, int p) { return (e + p) % 10 < 5 + (p == 77 ? 1 : 0); });
    const PlanFloats listed = analyseFloats(many, {0, 0, 4, 4}).value();
    EXPECT_EQ(listed.weft.size(), PlanFloats::kMaxListed);
    EXPECT_EQ(listed.weftCount, 600U * 200U - 100U) << "pick 77 has floats of six and four";
    EXPECT_EQ(listed.weft.front().pick, 77);
    EXPECT_EQ(listed.weft.front().length, 6);
}

// ------------------------------------------------------------ alignment, check

TEST(RepeatFit, ProposesTheNearestSizes)
{
    TextileData data = twoWeaves(); // satin 5 and twill 4: 20
    WeaveUse use;
    use.assigned = {10, 10};
    RepeatFit fit = fitRepeat({100, 90}, data, use);
    EXPECT_EQ(fit.ends, (AxisFit{100, 20, true, 100, 100}));
    EXPECT_EQ(fit.picks, (AxisFit{90, 20, false, 80, 100}));
    EXPECT_FALSE(fit.fits());

    data.endsPerPixel = 8; // 20 ends are 2.5 pixels, so five pixels are needed
    fit = fitRepeat({13, 7}, data, use);
    EXPECT_EQ(fit.ends, (AxisFit{104, 20, false, 10, 15}));
    EXPECT_EQ(fit.picks.smaller, 0) << "nothing smaller";
    EXPECT_EQ(fit.picks.larger, 20);

    use.assigned = {10, 0}; // weaves that do not occur do not count
    EXPECT_EQ(fitRepeat({100, 90}, data, use).picks.period, 5);
    use.unassigned = 1; // the ground does now
    EXPECT_EQ(fitRepeat({100, 90}, data, use).picks.period, 10);

    data.weaves = {{"a", "A", makeWeave(251, 2, [](int e, int p) { return (e + p) % 2 == 0; })},
                   {"b", "B", makeWeave(241, 2, [](int e, int p) { return (e + p) % 2 == 0; })}};
    data.assignments = {{kRed, "a"}, {kBlue, "b"}};
    use.assigned = {1, 1};
    fit = fitRepeat({100, 90}, data, use);
    EXPECT_EQ(fit.ends.period, 0) << "251 x 241 x 2 ends are too many";
    EXPECT_FALSE(fit.ends.fits);
    EXPECT_EQ(fit.ends.larger, 0);
}

TEST(PlanCheck, FindsNothingInASoundDesign)
{
    DocumentState state = DocumentState::create({40, 40}, kRed);
    state.properties.pixelsPerInchX = state.properties.pixelsPerInchY = 101.6; // 40 per cm
    TextileData data = twoWeaves();
    data.machine = {"Loom", 40, 1, 4, 4, 1, 1, 10, 50, 10, 50, 1.0};
    const JacquardJob job = prepareJacquard(state, data).value();
    EXPECT_TRUE(job.findings.empty()) << describe(job.findings.front());
    EXPECT_TRUE(job.fit.fits());
    EXPECT_EQ(job.floats.summary.warpFace, 4);
}

TEST(PlanCheck, ReportsEveryViolation)
{
    DocumentState state = design({42, 40}, [](int x, int y) { return x == 30 && y == 20 ? kWhite : kRed; });
    TextileData data = twoWeaves();
    data.assignments[1].weave = "gone"; // blue does not occur, so nobody misses it
    data.hooks = 41;
    data.repeatsAcross = 3;
    data.warp = {{kRed, 4}, {kBlue, 4}};
    data.weft = {{kRed, 3}, {kBlue, 4}, {kWhite, 2}};
    data.machine = {"Loom", 32, 2, 3, 3, 1, 2, 50, 60, 10, 20, 3.0};
    const JacquardJob job = prepareJacquard(state, data).value();
    const std::vector<Finding>& list = job.findings;
    EXPECT_TRUE(mentions(list, "One repeat has 42 ends, but the harness uses only 41 hooks"));
    EXPECT_TRUE(mentions(list, "One repeat needs 42 hooks, but the machine has 32"));
    EXPECT_TRUE(mentions(list, "The cloth has 3 repeats across, but the harness makes only 2"));
    EXPECT_TRUE(mentions(list, "The cloth is 3.15 cm wide, but the machine weaves only 3 cm"));
    EXPECT_TRUE(mentions(list, "40 ends per cm is below the lowest one of the machine, 50"));
    EXPECT_TRUE(mentions(list, "40 picks per cm is above the highest one of the machine, 20"));
    EXPECT_TRUE(mentions(list, "The warp has 2 colours, but the machine takes only 1"));
    EXPECT_TRUE(mentions(list, "The weft has 3 colours, but the machine takes only 2"));
    EXPECT_TRUE(mentions(list, "The warp colours repeat after 8 ends, which does not divide the 42 ends"));
    EXPECT_TRUE(mentions(list, "The weft colours repeat after 9 picks"));
    EXPECT_TRUE(mentions(list, "The weaves repeat after 10 ends, which does not divide the 42 ends"));
    EXPECT_FALSE(mentions(list, "top and bottom edges")) << "40 picks fit";
    EXPECT_TRUE(mentions(list, "becomes 1.05 x 1 cm of cloth, but the design is set to 1.07 x 1.02 cm"));
    EXPECT_FALSE(mentions(list, "missing"));
    EXPECT_TRUE(std::is_sorted(list.begin(), list.end(),
                               [](const Finding& a, const Finding& b) { return a.severity < b.severity; }));

    const auto unassigned = std::find_if(list.begin(), list.end(), [](const Finding& item) {
        return describe(item).starts_with("Pixels whose colour has no weave: 1 (0.06 %)");
    });
    ASSERT_NE(unassigned, list.end());
    EXPECT_EQ(unassigned->place, (Rect{30, 20, 1, 1}));
    const auto floating = std::find_if(list.begin(), list.end(), [](const Finding& item) {
        return describe(item).find("warp float over 4 picks on the face") != std::string::npos;
    });
    ASSERT_NE(floating, list.end());
    const Rect place = *floating->place;
    EXPECT_EQ(place.width, 1);
    for (int pick = place.top(); pick < place.bottom(); ++pick)
        EXPECT_TRUE(job.plan.isWarpUp(place.x, pick));
}

TEST(PlanCheck, ReportsMissingWeavesAndLooseThreads)
{
    TextileData data;
    data.weaves.push_back({"flat", "Flat", Weave::fromText("10").value()});
    data.assign(kRed, "flat");
    data.assign(kBlue, "gone");
    const DocumentState state = design({8, 8}, [](int x, int) { return x < 6 ? kRed : kBlue; });
    const JacquardJob job = prepareJacquard(state, data).value();
    EXPECT_TRUE(mentions(job.findings, "The weave \"gone\" is missing"));
    EXPECT_TRUE(mentions(job.findings, "End 1 is never bound."));
    EXPECT_EQ(job.floats.summary.looseEnds, 6);
}

TEST(PlanCheck, NumbersAreShortAndTextsKeepOtherPercentSigns)
{
    EXPECT_EQ(shortNumber(3.0), "3");
    EXPECT_EQ(shortNumber(3.149), "3.15");
    EXPECT_EQ(shortNumber(0.05), "0.05");
    EXPECT_EQ(shortNumber(12.5), "12.5");
    EXPECT_EQ(shortNumber(-0.001), "0");
    EXPECT_EQ(describe({Severity::Info, "%2 of %1 is 5 % or %3", {"%2", "x"}, {}}), "x of %2 is 5 % or %3");
}

// -------------------------------------------------------------------- preview

TEST(PlanRenderer, ReducedPicturesShowExactAverages)
{
    TextileData data;
    data.warp = {{kRed, 1}, {kBlue, 2}};
    data.weft = {{kWhite, 3}, {{0, 100, 0, 255}, 1}};
    std::mt19937 random(3);
    std::vector<bool> marks(150 * 100);
    for (std::size_t i = 0; i < marks.size(); ++i)
        marks[i] = random() % 3 == 0;
    const LiftPlan plan = planOf(150, 100, [&](int e, int p) { return marks[static_cast<std::size_t>(p * 150 + e)]; });
    const PlanRenderer renderer(plan, data);
    const std::vector<Rgba8> warp = threadColors(data.warp, 150);
    const std::vector<Rgba8> weft = threadColors(data.weft, 100);
    for (const int threads : {2, 8, 64}) {
        const PlanScale scale{1, threads};
        const Size size = scale.imageSize(150, 100);
        const Rect area{-1, -1, size.width + 2, size.height + 2};
        std::vector<Rgba8> lift(static_cast<std::size_t>(area.size().area()), kRed);
        std::vector<Rgba8> cloth = lift;
        renderer.render(PlanLook::Lift, scale, area, lift.data(), area.width);
        renderer.render(PlanLook::Cloth, scale, area, cloth.data(), area.width);
        EXPECT_EQ(lift.front(), kTransparent);
        EXPECT_EQ(cloth.back(), kTransparent);
        for (int y = 0; y < size.height; ++y) {
            for (int x = 0; x < size.width; ++x) {
                int count = 0;
                int up = 0;
                int red = 0;
                for (int p = y * threads; p < std::min(100, (y + 1) * threads); ++p) {
                    for (int e = x * threads; e < std::min(150, (x + 1) * threads); ++e) {
                        const bool isUp = plan.isWarpUp(e, p);
                        ++count;
                        up += isUp ? 1 : 0;
                        red += (isUp ? warp[static_cast<std::size_t>(e)] : weft[static_cast<std::size_t>(p)]).r;
                    }
                }
                const auto index = static_cast<std::size_t>((y + 1) * area.width + x + 1);
                ASSERT_EQ(lift[index].r, (255 * (count - up) + count / 2) / count);
                ASSERT_EQ(cloth[index].r, (red + count / 2) / count);
                ASSERT_EQ(cloth[index].a, 255);
            }
        }
    }
}

TEST(PlanRenderer, EnlargedPicturesShowThreads)
{
    TextileData data;
    data.warp = {{kRed, 1}};
    data.weft = {{kBlue, 1}};
    const LiftPlan plan = planOf(2, 2, [](int e, int p) { return e == p; });
    const PlanRenderer renderer(plan, data);
    std::vector<Rgba8> pixels(16 * 16);
    renderer.render(PlanLook::Cloth, {8, 1}, {0, 0, 16, 16}, pixels.data(), 16);
    EXPECT_EQ(pixels[4 * 16 + 4], kRed);
    EXPECT_EQ(pixels[4 * 16 + 12], kBlue);
    EXPECT_EQ(pixels[4 * 16 + 0], (Rgba8{178, 0, 0, 255})) << "the edge of an end";
    EXPECT_EQ(pixels[0 * 16 + 12], (Rgba8{0, 0, 178, 255})) << "the edge of a pick";
    renderer.render(PlanLook::Lift, {8, 1}, {0, 0, 16, 16}, pixels.data(), 16);
    EXPECT_EQ(pixels[4 * 16 + 4], kBlack);
    EXPECT_EQ(pixels[4 * 16 + 12], kWhite);
    renderer.render(PlanLook::Lift, {1, 1}, {0, 0, 2, 2}, pixels.data(), 2);
    EXPECT_EQ(pixels[0], kBlack);
    EXPECT_EQ(pixels[1], kWhite);
}

TEST(PlanScale, StepsAndFits)
{
    EXPECT_EQ(PlanScale{}.larger(), (PlanScale{2, 1}));
    EXPECT_EQ(PlanScale{}.smaller(), (PlanScale{1, 2}));
    EXPECT_EQ((PlanScale{1, 64}).smaller(), (PlanScale{1, 64}));
    EXPECT_EQ((PlanScale{32, 1}).larger(), (PlanScale{32, 1}));
    EXPECT_EQ((PlanScale{1, 64}).imageSize(65, 64), (Size{2, 1}));
    EXPECT_EQ(PlanScale::fitting(100, 50, {410, 410}), (PlanScale{4, 1}));
    EXPECT_EQ(PlanScale::fitting(1000, 50, {400, 400}), (PlanScale{1, 4}));
    EXPECT_EQ(PlanScale::fitting(32768, 32768, {5, 5}), (PlanScale{1, 64}));
}

// ------------------------------------------------------------------- shafts

TEST(ShaftDraft, SharesShaftsAndTreadles)
{
    // Ends 0, 1, 2, 1 of a 2/1 twill, 70 picks.
    const LiftPlan plan = planOf(4, 70, [](int e, int p) { return ((e == 3 ? 1 : e) + p) % 3 < 2; });
    const ShaftDraft draft = reduceToShafts(plan, 3).value();
    EXPECT_EQ(draft.shafts, 3);
    EXPECT_EQ(draft.treadles, 3);
    EXPECT_EQ(draft.threading, (std::vector<int>{1, 2, 3, 2}));
    ASSERT_EQ(draft.treadling.size(), 70U);
    for (int pick = 0; pick < 70; ++pick) {
        const auto& lifted = draft.tieUp[static_cast<std::size_t>(draft.treadling[static_cast<std::size_t>(pick)]) - 1];
        for (int end = 0; end < 4; ++end)
            EXPECT_EQ(std::binary_search(lifted.begin(), lifted.end(), draft.threading[static_cast<std::size_t>(end)]),
                      plan.isWarpUp(end, pick));
    }
    EXPECT_EQ(reduceToShafts(plan, 2).error().code, ErrorCode::LimitExceeded);
}

// ----------------------------------------------------------------- exporters

class NamedExporter final : public JacquardExporter {
public:
    explicit NamedExporter(std::string id) : m_id(std::move(id)) {}
    std::string id() const override { return m_id; }
    std::string name() const override { return "Test"; }
    std::string description() const override { return "Test"; }
    std::string suffix() const override { return "tst"; }
    std::vector<Finding> validate(const JacquardJob& job, const ParamSet&) const override
    {
        if (job.plan.ends() > 8)
            return {{Severity::Error, "More than %1 ends.", {"8"}, {}}};
        return {{Severity::Warning, "Only a test.", {}, {}}};
    }
    Status write(const JacquardJob&, const ParamSet&, const ByteSink& sink, const OperationContext&) const override
    {
        return sink("done") ? okStatus() : Status(exportWriteError());
    }

private:
    std::string m_id;
};

TEST(JacquardExporterRegistry, TakesFurtherFormats)
{
    JacquardExporterRegistry registry;
    EXPECT_TRUE(registry.add(std::make_unique<NamedExporter>("plugin.test")));
    EXPECT_FALSE(registry.add(std::make_unique<NamedExporter>("plugin.test")));
    EXPECT_FALSE(registry.add(std::make_unique<NamedExporter>("")));
    EXPECT_FALSE(registry.add(nullptr));
    ASSERT_EQ(registry.all().size(), 1U);
    const JacquardExporter* exporter = registry.find("plugin.test");
    ASSERT_TRUE(exporter);
    EXPECT_EQ(registry.find("other"), nullptr);

    std::string out;
    const ByteSink sink = [&](std::string_view bytes) {
        out += bytes;
        return true;
    };
    JacquardJob job;
    EXPECT_FALSE(exportJacquard(*exporter, job, {}, sink)) << "no plan";
    job.plan = planOf(8, 2, [](int, int) { return true; });
    EXPECT_TRUE(exportJacquard(*exporter, job, {}, sink));
    EXPECT_EQ(out, "done");
    EXPECT_FALSE(exportJacquard(*exporter, job, {{"unknown", true}}, sink));
    EXPECT_EQ(exportJacquard(*exporter, job, {}, [](std::string_view) { return false; }).error().code,
              ErrorCode::WriteFailed);
    job.plan = planOf(9, 2, [](int, int) { return true; });
    EXPECT_EQ(exportJacquard(*exporter, job, {}, sink).error().message, "More than 8 ends.");
}

TEST(LiftRows, FollowTheSettings)
{
    const LiftPlan plan = planOf(70, 3, [](int e, int p) { return e == p || e == 69; });
    const LiftRows plain(plan, {});
    EXPECT_TRUE(plain.isLifted(0, 0));
    std::vector<std::uint8_t> bytes(9);
    plain.packRow(1, bytes.data());
    EXPECT_EQ(bytes[0], 0x40);
    EXPECT_EQ(bytes[8], 0x04);
    const LiftRows turned(plan, {{"firstPick", std::string("bottom")}, {"side", std::string("back")}});
    EXPECT_FALSE(turned.isLifted(2, 0));
    EXPECT_TRUE(turned.isLifted(0, 0));
    EXPECT_EQ(turned.word(1, 0), 0x1FU) << "the last end stays down, and nothing lies beyond it";
}

} // namespace
} // namespace loom

namespace {

std::string made(const char* firstPick, int step, bool pointedEnds = false, bool pointedPicks = false)
{
    const auto numbers = loom::parseFirstPick(firstPick);
    if (!numbers)
        return "error";
    const auto weave = loom::weaveFrom({numbers.value(), step, pointedEnds, pointedPicks});
    return weave ? weave.value().toText() : "error";
}

} // namespace

TEST(WeaveFormula, TheUsualNotation)
{
    using namespace loom;
    EXPECT_EQ(made("1/1", 1), "10/01") << "plain";
    EXPECT_EQ(made("2/1", 1), "110/011/101");
    EXPECT_EQ(made("2 1", -1), "110/101/011") << "the line runs the other way";
    EXPECT_EQ(made("3/1 1/3", 1).substr(0, 17), "11101000/01110100");
    EXPECT_EQ(made("4/4", 2), "11110000/00111100/00001111/11000011") << "steep: half as many picks";
    // Satins of the library are found again, up to where they begin.
    const Weave satin = weaveFrom({{4, 1}, 2, false, false}).value();
    const FloatAnalysis floats = satin.analyseFloats();
    EXPECT_EQ(satin.ends(), 5);
    EXPECT_EQ(satin.picks(), 5);
    EXPECT_EQ(floats.warpFace, 4);
    EXPECT_EQ(floats.weftFace, 1);
    // Pointed: 1 2 3 4 3 2, the turning threads stand once.
    EXPECT_EQ(made("2/2", 1, true, false), "110001/011011/001110/100100");
    EXPECT_EQ(weaveFrom({{2, 2}, 1, true, true}).value().picks(), 6);
    const Weave diamond = weaveFrom({{3, 1, 1, 3}, 1, true, true}).value();
    for (int pick = 0; pick < diamond.picks(); ++pick) {
        for (int end = 0; end < diamond.ends(); ++end) {
            const bool mark = diamond.isWarpUp(end, pick);
            EXPECT_EQ(mark, diamond.isWarpUp((diamond.ends() - end) % diamond.ends(), pick));
            EXPECT_EQ(mark, diamond.isWarpUp(end, (diamond.picks() - pick) % diamond.picks()));
        }
    }
    for (const char* bad : {"", "3", "3/1/2", "a", "0/3", "3/1 x", "200/200", "99999999999/1"})
        EXPECT_FALSE(parseFirstPick(bad).ok()) << bad;
    EXPECT_FALSE(weaveFrom({{2, 2}, 4, false, false}).ok()) << "all picks alike";
    EXPECT_FALSE(weaveFrom({{1, 1, 1, 1}, 2, false, false}).ok()) << "the first pick repeats after two ends";
    EXPECT_FALSE(weaveFrom({{2, 1, 2, 1}, -3, false, false}).ok());
    EXPECT_TRUE(weaveFrom({{2, 1, 2, 1}, 1, false, false}).ok());
    EXPECT_FALSE(weaveFrom({{100, 100}, 1, true, false}).ok()) << "398 ends";
    EXPECT_FALSE(weaveFrom({{2, 2, 1}, 1, false, false}).ok());
}
