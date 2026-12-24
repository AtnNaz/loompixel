// Several warp and weft systems: compound weaves, face, back, floats and sections.

#include "textile/ClothView.h"
#include "textile/CompoundWeave.h"
#include "textile/CrossSection.h"
#include "textile/JacquardJob.h"
#include "textile/LiftPlanBuilder.h"
#include "textile/WeaveTools.h"

#include <gtest/gtest.h>

#include <functional>
#include <random>
#include <string>
#include <vector>

namespace loom {
namespace {

constexpr Rgba8 kRed{255, 0, 0, 255};
constexpr Rgba8 kBlue{0, 0, 255, 255};
constexpr Rgba8 kGreen{0, 160, 0, 255};
constexpr Rgba8 kYellow{255, 220, 0, 255};

const Weave* preset(const std::string& id)
{
    const WeavePreset* found = findWeavePreset(id);
    return found ? &found->weave : nullptr;
}

/// Red over blue warp, green over yellow weft, one thread each in turn.
TextileData doubleClothData(const DoubleCloth& cloth = {})
{
    TextileData data;
    data.warp = {{kRed, 1}};
    data.weft = {{kGreen, 1}};
    addWarpSystem(data, {"Back", {{kBlue, 1}}});
    addWeftSystem(data, {"Back", {{kYellow, 1}}});
    CompoundWeave compound = doubleCloth(cloth, 2, 2);
    compound.id = "c1";
    compound.name = "Double";
    data.compounds.push_back(compound);
    data.groundWeave = "c1";
    return data;
}

LiftPlan planOf(const TextileData& data, Size size = {4, 4})
{
    return buildLiftPlan(DocumentState::create(size, kTransparent), data).value().plan;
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

// ------------------------------------------------------------ compound weaves

TEST(CompoundWeave, NumbersThreadsWithinTheirSystem)
{
    const SystemOrder order{0, 0, 1};
    EXPECT_EQ(threadsOfSystem(order, 0), 2);
    EXPECT_EQ(threadsOfSystem(order, 1), 1);
    const int expected[] = {0, 1, 0, 2, 3, 1, 4, 5, 2};
    for (int thread = 0; thread < 9; ++thread)
        EXPECT_EQ(numberInSystem(order, thread), expected[thread]) << thread;
}

TEST(CompoundWeave, DoubleClothByHand)
{
    // Ends f b f b, picks F B F B. The face end lies over all back picks and the
    // back end under all face picks; each cloth is plain by itself.
    const CompoundWeave compound = doubleCloth({}, 2, 2);
    EXPECT_EQ(composeWeave(compound, {0, 1}, {0, 1}, preset).value().toText(), "1000/1110/0010/1011");
}

TEST(CompoundWeave, StitchesBindTheLayers)
{
    DoubleCloth cloth;
    cloth.backEndsUp = "sateen5"; // one end over one pick in five
    const Weave up = composeWeave(doubleCloth(cloth, 2, 2), {0, 1}, {0, 1}, preset).value();
    ASSERT_EQ(up.ends(), 20);
    ASSERT_EQ(up.picks(), 20);
    int lifted = 0;
    for (int pick = 0; pick < 20; pick += 2) {
        for (int end = 1; end < 20; end += 2) {
            lifted += up.isWarpUp(end, pick) ? 1 : 0;
            EXPECT_EQ(up.isWarpUp(end, pick), preset("sateen5")->isWarpUp(end / 2, pick / 2));
        }
    }
    EXPECT_EQ(lifted, 20) << "10 ends of the back, each over 2 of 10 picks";

    cloth.backEndsUp.clear();
    cloth.faceEndsDown = "sateen5";
    cloth.stitchShiftEnds = 1;
    const Weave down = composeWeave(doubleCloth(cloth, 2, 2), {0, 1}, {0, 1}, preset).value();
    for (int pick = 1; pick < 20; pick += 2) {
        for (int end = 0; end < 20; end += 2)
            EXPECT_EQ(down.isWarpUp(end, pick), !preset("sateen5")->isWarpUp(end / 2 - 1, pick / 2));
    }
}

TEST(CompoundWeave, TakingApartGivesTheBaseWeaves)
{
    DoubleCloth cloth;
    cloth.faceWeave = "twill22z";
    cloth.backWeave = "satin5";
    cloth.backEndsUp = "twill13s";
    const SystemOrder warp{0, 0, 1};
    const SystemOrder weft{0, 1};
    const Weave draft = composeWeave(doubleCloth(cloth, 2, 2), warp, weft, preset).value();
    EXPECT_EQ(draft.ends() % 3, 0);
    const std::vector<Weave> parts = decomposeWeave(draft, warp, weft).value();
    ASSERT_EQ(parts.size(), 4U);
    EXPECT_EQ(parts[0], *preset("twill22z"));
    EXPECT_EQ(parts[1].toText(), "1") << "above all picks of the back";
    EXPECT_EQ(parts[2], *preset("twill13s"));
    EXPECT_EQ(parts[3], *preset("satin5"));
    // A draft that does not end with the order goes on until both do.
    EXPECT_EQ(decomposeWeave(Weave::twill(2, 1, TwillLine::S), {0, 1}, {0}).value().size(), 2U);
}

TEST(CompoundWeave, AnyDraftSurvivesTakingApartAndPuttingTogether)
{
    std::mt19937 random(3);
    const SystemOrder orders[] = {{0, 1}, {0, 0, 1}, {0, 1, 2}, {1, 0, 0, 1}};
    for (const SystemOrder& warp : orders) {
        for (const SystemOrder& weft : orders) {
            const Weave draft = makeWeave(static_cast<int>(warp.size()) * 3, static_cast<int>(weft.size()) * 2,
                                          [&](int, int) { return random() % 2 == 0; });
            const std::vector<Weave> parts = decomposeWeave(draft, warp, weft).value();
            CompoundWeave compound;
            compound.warps = *std::max_element(warp.begin(), warp.end()) + 1;
            compound.wefts = *std::max_element(weft.begin(), weft.end()) + 1;
            compound.crossings.clear();
            for (std::size_t i = 0; i < parts.size(); ++i)
                compound.crossings.push_back({Crossing::Kind::Weave, std::to_string(i), 0, 0, false});
            const Weave again = composeWeave(compound, warp, weft, [&](const std::string& id) { return &parts[std::stoul(id)]; }).value();
            EXPECT_EQ(again.reduced(), draft.reduced());
        }
    }
}

TEST(CompoundWeave, RefusesWhatCannotBeBuilt)
{
    DoubleCloth cloth;
    cloth.faceWeave = "nothing";
    EXPECT_FALSE(composeWeave(doubleCloth(cloth, 2, 2), {0, 1}, {0, 1}, preset).ok());
    EXPECT_FALSE(composeWeave(doubleCloth({}, 2, 2), {0, 2}, {0, 1}, preset).ok()) << "no third warp";
    // 251 and 241 threads repeat together only after 60491.
    const Weave a = makeWeave(251, 1, [](int end, int) { return end == 0; });
    const Weave b = makeWeave(241, 1, [](int end, int) { return end == 0; });
    CompoundWeave compound{"c", "c", 2, 1, {{Crossing::Kind::Weave, "a", 0, 0, false}, {Crossing::Kind::Weave, "b", 0, 0, false}}};
    EXPECT_EQ(composeWeave(compound, {0, 1}, {0}, [&](const std::string& id) { return id == "a" ? &a : &b; }).error().code,
              ErrorCode::LimitExceeded);
}

// ----------------------------------------------------------------------- data

TEST(ThreadSystems, KeepTheDensityOfTheOthers)
{
    TextileData data;
    data.endsPerCm = 40;
    addWarpSystem(data, {"Back", {{kBlue, 1}}});
    EXPECT_EQ(data.warpOrder, (SystemOrder{0, 1}));
    EXPECT_DOUBLE_EQ(data.endsPerCm, 80) << "40 of each";
    setWarpOrder(data, {0, 0, 1});
    EXPECT_DOUBLE_EQ(data.endsPerCm, 60) << "still 40 in front, 20 behind";
    EXPECT_TRUE(checkTextileData(data).ok());
    removeWarpSystem(data, 0);
    EXPECT_FALSE(data.isLayered());
    EXPECT_DOUBLE_EQ(data.endsPerCm, 20);
    EXPECT_EQ(data.warp.front().color, kBlue);
    EXPECT_EQ(data.warpName, "Back");
    removeWarpSystem(data, 0);
    EXPECT_EQ(data.warpSystems(), 1) << "one always stays";
}

TEST(ThreadSystems, CompoundWeavesFollow)
{
    TextileData data = doubleClothData();
    const CompoundWeave before = data.compounds[0];
    addWarpSystem(data, {"Extra", {{kBlack, 1}}});
    ASSERT_TRUE(checkTextileData(data).ok()) << checkTextileData(data).error().message;
    EXPECT_EQ(data.compounds[0].at(2, 0).kind, Crossing::Kind::WarpBelow);
    EXPECT_EQ(data.compounds[0].at(1, 1), before.at(1, 1));
    addWeftSystem(data, {"Extra", {{kBlack, 1}}});
    EXPECT_EQ(data.compounds[0].at(0, 2).kind, Crossing::Kind::WarpAbove);
    removeWarpSystem(data, 2);
    removeWeftSystem(data, 2);
    EXPECT_EQ(data.compounds[0], before);
    removeWeftSystem(data, 0);
    EXPECT_EQ(data.compounds[0].wefts, 1);
    EXPECT_EQ(data.compounds[0].at(0, 0).kind, Crossing::Kind::WarpAbove);
    EXPECT_EQ(data.compounds[0].at(1, 0), before.at(1, 1));
}

TEST(ThreadSystems, RefusesInvalidData)
{
    const auto broken = [](const std::function<void(TextileData&)>& edit) {
        TextileData data = doubleClothData();
        edit(data);
        return !checkTextileData(data).ok();
    };
    EXPECT_FALSE(broken([](TextileData&) {}));
    EXPECT_TRUE(broken([](TextileData& d) { d.warpOrder = {}; }));
    EXPECT_TRUE(broken([](TextileData& d) { d.warpOrder = {0}; })) << "leaves the back out";
    EXPECT_TRUE(broken([](TextileData& d) { d.warpOrder = {0, 1, 2}; }));
    EXPECT_TRUE(broken([](TextileData& d) { d.warpOrder = {0, 1, -1}; }));
    EXPECT_TRUE(broken([](TextileData& d) { d.extraWefts[0].colors = {}; }));
    EXPECT_TRUE(broken([](TextileData& d) { d.compounds[0].crossings.pop_back(); }));
    EXPECT_TRUE(broken([](TextileData& d) { d.compounds[0].warps = 3; }));
    EXPECT_TRUE(broken([](TextileData& d) { d.compounds[0].at(0, 0).weave.clear(); }));
    EXPECT_TRUE(broken([](TextileData& d) { d.compounds[0].id = "plain"; }));
    EXPECT_TRUE(broken([](TextileData& d) { d.extraWarps.resize(8, d.extraWarps[0]); }));
}

// ----------------------------------------------------------------------- plan

TEST(CompoundPlan, EveryPixelBecomesARoundOfThreads)
{
    const TextileData data = doubleClothData();
    EXPECT_EQ(marks(planOf(data, {2, 2})), "1000/1110/0010/1011");
    EXPECT_EQ(warpThreadColors(data, 5), (std::vector<Rgba8>{kRed, kBlue, kRed, kBlue, kRed}));
    EXPECT_EQ(weftThreadColors(data, 3), (std::vector<Rgba8>{kGreen, kYellow, kGreen}));
}

TEST(CompoundPlan, ColoursCanExchangeTheLayers)
{
    TextileData data = doubleClothData();
    CompoundWeave swapped = doubleCloth({1, 1, 0, 0, "plain", "plain", {}, {}, 0, 0}, 2, 2);
    swapped.id = "c2";
    swapped.name = "Exchanged";
    data.compounds.push_back(swapped);
    data.assign(kBlack, "c2");
    DocumentState state = DocumentState::create({4, 2}, kTransparent);
    for (int y = 0; y < 2; ++y)
        state.layers[0].pixels.fillSpan(y, 2, 4, kBlack);
    const LiftPlan plan = buildLiftPlan(state, data).value().plan;
    const ClothView view(plan, data);
    ASSERT_EQ(view.cells(), (Size{4, 2}));
    // Plain weave of red and green on the left, of blue and yellow on the right.
    const auto seen = [&](ClothSide side, int x, int y) {
        const VisibleThreads threads = view.visible(side, {x, y});
        EXPECT_EQ(threads.count, 1);
        return view.colorOf(threads.list[0]);
    };
    EXPECT_EQ(seen(ClothSide::Face, 0, 0), kRed);
    EXPECT_EQ(seen(ClothSide::Face, 1, 0), kGreen);
    EXPECT_EQ(seen(ClothSide::Face, 2, 0), kBlue);
    EXPECT_EQ(seen(ClothSide::Face, 3, 0), kYellow);
    // Behind it is the other cloth, and the back is seen mirrored.
    EXPECT_EQ(seen(ClothSide::Back, 3, 0), kYellow);
    EXPECT_EQ(seen(ClothSide::Back, 2, 0), kBlue);
    EXPECT_EQ(seen(ClothSide::Back, 1, 0), kGreen);
    EXPECT_EQ(seen(ClothSide::Back, 0, 0), kRed);
}

TEST(ClothView, ASingleSystemLooksAsBefore)
{
    std::mt19937 random(9);
    TextileData data;
    data.warp = {{kRed, 2}, {kBlue, 1}};
    data.weft = {{kGreen, 1}, {kYellow, 3}};
    data.weaves.push_back({"w", "Random", makeWeave(24, 24, [&](int, int) { return random() % 3 == 0; })});
    data.groundWeave = "w";
    const LiftPlan plan = planOf(data, {96, 72});
    const ClothView view(plan, data, ClothView(plan, data).overviews().value());
    const PlanRenderer old(plan, data);
    for (const PlanScale scale : {PlanScale{1, 1}, PlanScale{1, 2}, PlanScale{1, 8}, PlanScale{1, 16}, PlanScale{1, 32}, PlanScale{3, 1}}) {
        const Size size = scale.imageSize(96, 72);
        std::vector<Rgba8> a(static_cast<std::size_t>(size.area()));
        std::vector<Rgba8> b = a;
        old.render(PlanLook::Cloth, scale, Rect::fromSize(size), a.data(), size.width);
        view.render(ClothSide::Face, scale, Rect::fromSize(size), b.data(), size.width);
        int differ = 0;
        for (std::size_t i = 0; i < a.size(); ++i)
            differ += std::abs(a[i].r - b[i].r) > 1 || std::abs(a[i].g - b[i].g) > 1 || std::abs(a[i].b - b[i].b) > 1 ? 1 : 0;
        EXPECT_EQ(differ, 0) << scale.pixelsPerThread << " / " << scale.threadsPerPixel;
    }
}

TEST(ClothView, TheBackIsTheInverseSeenFromBehind)
{
    TextileData data;
    data.warp = {{kRed, 1}, {kBlue, 1}};
    data.weft = {{kGreen, 1}, {kYellow, 1}};
    data.groundWeave = "twill21s";
    const LiftPlan plan = planOf(data, {12, 6});
    const ClothView view(plan, data);
    const PlanRenderer renderer(plan, data);
    std::vector<Rgba8> a(72);
    std::vector<Rgba8> b(72);
    renderer.render(PlanLook::Back, {1, 1}, {0, 0, 12, 6}, a.data(), 12);
    view.render(ClothSide::Back, {1, 1}, {0, 0, 12, 6}, b.data(), 12);
    EXPECT_EQ(a, b);
    for (int pick = 0; pick < 6; ++pick) {
        for (int end = 0; end < 12; ++end)
            EXPECT_EQ(a[static_cast<std::size_t>(pick * 12 + 11 - end)], plan.isWarpUp(end, pick) ? (pick % 2 ? kYellow : kGreen) : (end % 2 ? kBlue : kRed));
    }
    std::vector<Rgba8> small(6);
    renderer.render(PlanLook::Back, {1, 4}, {0, 0, 3, 2}, small.data(), 3);
    std::vector<Rgba8> other(6);
    view.render(ClothSide::Back, {1, 4}, {0, 0, 3, 2}, other.data(), 3);
    EXPECT_EQ(small, other);
}

TEST(ClothView, FindsThreadsAgain)
{
    const TextileData data = doubleClothData();
    const LiftPlan plan = planOf(data, {6, 5});
    const ClothView view(plan, data);
    for (const ClothSide side : {ClothSide::Face, ClothSide::Back}) {
        for (int end = 0; end < plan.ends(); ++end) {
            const Rect cell = view.cellsOf(side, {end, 3, 1, 1});
            EXPECT_EQ(cell.width, 1);
            const Rect threads = view.threadsAt(side, {cell.x, cell.y});
            EXPECT_TRUE(threads.contains(Point{end, 3})) << end;
        }
    }
}

TEST(ClothView, CellsOfUnequalSystems)
{
    const ThreadCells cells({0, 0, 1}, 2);
    EXPECT_EQ(cells.round(), 3);
    EXPECT_EQ(cells.cells(), 2);
    EXPECT_EQ(cells.cellsOf(9), 6);
    EXPECT_EQ(cells.threadAt(0, 0), 0);
    EXPECT_EQ(cells.threadAt(1, 0), 1);
    EXPECT_EQ(cells.threadAt(0, 1), 2) << "the single thread behind covers both";
    EXPECT_EQ(cells.threadAt(1, 1), 2);
    EXPECT_EQ(cells.threadAt(3, 0), 4);
    EXPECT_EQ(cells.cellOf(4), 3);
}

// --------------------------------------------------------------------- floats

TEST(LayeredFloats, CountOnlyWhatIsSeen)
{
    // Plain weave in both layers: no thread floats over more than one other.
    const TextileData data = doubleClothData();
    const LiftPlan plan = planOf(data, {8, 8});
    const PlanFloats floats = analyseLayeredFloats(plan, data, {1, 1, 1, 1}).value();
    EXPECT_EQ(floats.warpCount + floats.weftCount, 0U);
    EXPECT_EQ(floats.summary.warpFace, 1);
    EXPECT_EQ(floats.summary.warpBack, 1);
    EXPECT_EQ(floats.summary.weftFace, 1);
    EXPECT_EQ(floats.summary.weftBack, 1);
    EXPECT_EQ(floats.summary.looseEnds, 0);
}

TEST(LayeredFloats, SatinFloatsOnTheFaceOnly)
{
    DoubleCloth cloth;
    cloth.faceWeave = "satin5"; // ends over four picks, under one
    const TextileData data = doubleClothData(cloth);
    const LiftPlan plan = planOf(data, {10, 10});
    const PlanFloats floats = analyseLayeredFloats(plan, data, {3, 3, 3, 3}).value();
    EXPECT_EQ(floats.summary.warpFace, 4);
    EXPECT_EQ(floats.summary.warpBack, 1);
    EXPECT_EQ(floats.summary.weftFace, 1);
    // Behind the face satin its wefts float over four ends, but the back hides them.
    EXPECT_EQ(floats.summary.weftBack, 1);
    EXPECT_EQ(floats.warpCount, 20U) << "ten face ends, two floats each";
    ASSERT_FALSE(floats.warp.empty());
    EXPECT_TRUE(floats.warp[0].face);
    EXPECT_EQ(floats.warp[0].end % 2, 0) << "ends of the face";
}

TEST(LayeredFloats, FindsThreadsThatNothingHolds)
{
    TextileData data = doubleClothData();
    data.compounds[0].at(1, 1).kind = Crossing::Kind::WarpBelow; // the back is not woven any more
    const LiftPlan plan = planOf(data);
    const PlanFloats floats = analyseLayeredFloats(plan, data, {}).value();
    EXPECT_EQ(floats.summary.looseEnds, 4);
    EXPECT_EQ(floats.summary.loosePicks, 4);
}

TEST(LayeredFloats, AgreeWithTheSimpleAnalysisForOneSystem)
{
    std::mt19937 random(21);
    TextileData data;
    data.weaves.push_back({"w", "Random", makeWeave(70, 66, [&](int, int) { return random() % 3 != 0; })});
    data.groundWeave = "w";
    const LiftPlan plan = planOf(data, {140, 132});
    const FloatLimits limits{4, 2, 3, 5};
    const PlanFloats a = analyseFloats(plan, limits).value();
    const PlanFloats b = analyseLayeredFloats(plan, data, limits).value();
    EXPECT_EQ(a.warpCount, b.warpCount);
    EXPECT_EQ(a.weftCount, b.weftCount);
    EXPECT_EQ(a.summary.warpFace, b.summary.warpFace);
    EXPECT_EQ(a.summary.warpBack, b.summary.warpBack);
    EXPECT_EQ(a.summary.weftFace, b.summary.weftFace);
    EXPECT_EQ(a.summary.weftBack, b.summary.weftBack);
    EXPECT_EQ(a.warp.front(), b.warp.front());
}

TEST(LayeredJob, ReportsWeavesThatIgnoreTheSystems)
{
    TextileData data = doubleClothData();
    const DocumentState state = DocumentState::create({8, 8}, kTransparent);
    EXPECT_TRUE(prepareJacquard(state, data).value().fit.fits());
    data.groundWeave = "plain";
    const JacquardJob job = prepareJacquard(state, data).value();
    EXPECT_TRUE(std::any_of(job.findings.begin(), job.findings.end(), [](const Finding& f) {
        return describe(f).find("is not a compound weave") != std::string::npos;
    }));
}

// -------------------------------------------------------------------- section

TEST(CrossSection, SeparatesTheLayers)
{
    const TextileData data = doubleClothData();
    const LiftPlan plan = planOf(data, {8, 8});
    const CrossSection cut = crossSection(plan, data, true, 0, 8, 0);
    ASSERT_EQ(cut.cuts.size(), 8U);
    ASSERT_EQ(cut.runs.size(), 2U);
    for (std::size_t i = 0; i < 8; ++i) {
        const bool face = i % 2 == 0;
        EXPECT_EQ(cut.cuts[i].center.y > 0, face);
        for (const CrossSection::Run& run : cut.runs) {
            const bool above = plan.isWarpUp(static_cast<int>(i), run.thread);
            EXPECT_EQ(cut.cuts[i].center.y > run.heights[i], above) << i;
            EXPECT_GE(std::abs(cut.cuts[i].center.y - run.heights[i]), 1.0) << "threads do not run into each other";
        }
    }
    EXPECT_GT(cut.runs[0].heights[1], cut.runs[1].heights[1]) << "the face pick stays in front of the back pick";
}

TEST(CrossSection, TheEndOfTheBackRisesWhereTheLayersAreBound)
{
    DoubleCloth cloth;
    cloth.backEndsUp = "sateen5";
    const TextileData data = doubleClothData(cloth);
    const LiftPlan plan = planOf(data, {10, 10});
    const CrossSection cut = crossSection(plan, data, true, 0, 20, 0);
    int risen = 0;
    for (std::size_t i = 1; i < 20; i += 2) {
        const bool bound = plan.isWarpUp(static_cast<int>(i), 0);
        risen += bound ? 1 : 0;
        EXPECT_EQ(cut.cuts[i].center.y > 0, bound) << "the face pick stays where it is";
    }
    EXPECT_EQ(risen, 2);
}

TEST(CrossSection, AgreesWithThePlanInBothDirections)
{
    std::mt19937 random(5);
    TextileData data = doubleClothData();
    data.weaves.push_back({"r", "Random", makeWeave(16, 16, [&](int, int) { return random() % 2 == 0; })});
    data.groundWeave = "r";
    const LiftPlan plan = planOf(data, {16, 16});
    for (const bool alongWeft : {true, false}) {
        for (int along = 0; along < 32; along += 7) {
            const CrossSection cut = crossSection(plan, data, alongWeft, 29, 8, along);
            ASSERT_EQ(cut.cuts.size(), 8U);
            EXPECT_EQ(cut.cuts[3].thread, 0) << "goes on beyond the edge";
            for (std::size_t i = 0; i < cut.cuts.size(); ++i) {
                for (const CrossSection::Run& run : cut.runs) {
                    const bool warpUp = alongWeft ? plan.isWarpUp(cut.cuts[i].thread, run.thread)
                                                  : plan.isWarpUp(run.thread, cut.cuts[i].thread);
                    EXPECT_EQ(cut.cuts[i].center.y > run.heights[i], alongWeft ? warpUp : !warpUp);
                }
            }
        }
    }
}

} // namespace
} // namespace loom
