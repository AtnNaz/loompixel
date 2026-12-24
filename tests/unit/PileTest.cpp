// Pile carpets with frames: which frame makes a tuft, dead yarn, and consumption.

#include "production/PileStorage.h"
#include "production/ProductionAnalysis.h"
#include "textile/PileCarpet.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <limits>
#include <string>
#include <vector>

namespace loom {
namespace {

using namespace production;

constexpr Rgba8 kRed{200, 30, 40, 255};
constexpr Rgba8 kDarkRed{180, 25, 35, 255};
constexpr Rgba8 kBlue{20, 60, 180, 255};
constexpr Rgba8 kGold{220, 180, 40, 255};

/// 4 x 5 pixels of 2.5 mm. Columns: red, red, blue, gold, with the last row blue.
DocumentState design()
{
    DocumentState state = DocumentState::create({4, 5}, kRed);
    for (int y = 0; y < 5; ++y) {
        state.layers[0].pixels.setPixel(2, y, kBlue);
        state.layers[0].pixels.setPixel(3, y, kGold);
    }
    state.layers[0].pixels.fillSpan(4, 0, 4, kBlue);
    state.properties.pixelsPerInchX = state.properties.pixelsPerInchY = 25.4 / 2.5;
    return state;
}

PileCarpet twoFrames()
{
    PileCarpet carpet;
    carpet.frames = {{"Red", {{kRed, 1}}}, {"Planted", {{kBlue, 3}, {kGold, 1}}}};
    return carpet;
}

const PilePlan::DesignColor& entry(const PilePlan& plan, Rgba8 color)
{
    return *std::find_if(plan.colors().begin(), plan.colors().end(), [&](const auto& c) { return c.rule.design == color; });
}

bool finds(const PileCarpet& carpet, const PilePlan& plan, const std::string& text)
{
    const std::vector<Finding> findings = checkPile(carpet, plan);
    return std::any_of(findings.begin(), findings.end(), [&](const Finding& f) { return describe(f).find(text) != std::string::npos; });
}

TEST(Pile, EveryTuftTakesTheFrameWithItsYarn)
{
    const DocumentState state = design();
    const PileCarpet carpet = twoFrames();
    const PilePlan plan = PilePlan::build(state, carpet).value();
    EXPECT_EQ(plan.tufts(), (Size{4, 5}));
    EXPECT_EQ(plan.frameAt(kRed, 0), 1);
    EXPECT_EQ(plan.frameAt(kBlue, 2), 2);
    EXPECT_EQ(plan.frameAt(kGold, 3), 2);
    EXPECT_EQ(plan.frameAt(kBlue, 3), PilePlan::kMissing) << "the fourth thread of frame 2 is gold";
    EXPECT_EQ(plan.frameAt(kTransparent, 0), PilePlan::kNoPile);

    // Red 2 x 4, blue 5 + 2 + 1, gold 4. One blue tuft has no thread.
    EXPECT_EQ(entry(plan, kRed).tufts, 8U);
    EXPECT_EQ(entry(plan, kBlue).tufts, 8U);
    EXPECT_EQ(entry(plan, kBlue).missing, 1U);
    EXPECT_EQ(entry(plan, kBlue).firstMissing, (Point{3, 4}));
    EXPECT_EQ(entry(plan, kGold).tufts, 4U);
    // Two frames with four threads of five tufts: 40 places, 19 of them used.
    EXPECT_EQ(plan.pileTufts(), 19U);
    EXPECT_EQ(plan.deadTufts(), 21U);
    ASSERT_EQ(plan.threads().size(), 3U);
    for (const PilePlan::ThreadUse& use : plan.threads()) {
        const std::uint64_t dead = use.color == kRed ? 12U : use.color == kBlue ? 8U : 1U;
        EXPECT_EQ(use.dead, dead) << toHex(use.color);
        EXPECT_EQ(use.pile + use.dead, static_cast<std::uint64_t>(use.threads) * 5U);
    }
    EXPECT_EQ(plan.mostYarnsInColumn(), 2);
    EXPECT_TRUE(finds(carpet, plan, "1 of the 8 tufts of the colour #143CB4 stand where no frame has the yarn #143CB4."));
    EXPECT_TRUE(finds(carpet, plan, "47.5 % of the places"));
}

TEST(Pile, TuftsPerPixelAndRules)
{
    const DocumentState state = design();
    PileCarpet carpet = twoFrames();
    carpet.tuftsPerPixelX = 2;
    carpet.tuftsPerPixelY = 3;
    carpet.frames[1].colors = {{kBlue, 1}};
    carpet.setRule({kGold, std::nullopt, -1, PileKind::Cut, std::nullopt});
    const PilePlan plan = PilePlan::build(state, carpet).value();
    EXPECT_EQ(plan.tufts(), (Size{8, 15}));
    EXPECT_EQ(plan.frameAt(kGold, 7), PilePlan::kNoPile);
    EXPECT_EQ(plan.pileTufts(), 16U * 6U);
    EXPECT_EQ(plan.deadTufts(), 2U * 8U * 15U - 96U);

    // A rule may name the frame, even one without the yarn.
    carpet.setRule({kRed, kRed, 1, PileKind::Cut, std::nullopt});
    EXPECT_EQ(PilePlan::build(state, carpet).value().frameAt(kRed, 0), PilePlan::kMissing);
    carpet.setRule({kRed, kRed, 7, PileKind::Cut, std::nullopt});
    EXPECT_TRUE(finds(carpet, PilePlan::build(state, carpet).value(), "frame 8, which does not exist"));
    // The same as without a rule: nothing is stored.
    carpet.setRule({kRed, kRed, -1, PileKind::Cut, std::nullopt});
    EXPECT_EQ(carpet.findRule(kRed), nullptr);
}

TEST(Pile, TheMostSimilarYarnCanStandIn)
{
    const DocumentState state = design();
    PileCarpet carpet;
    carpet.frames = {{"", {{kDarkRed, 1}}}, {"", {{kBlue, 1}}}};
    EXPECT_EQ(PilePlan::build(state, carpet).value().frameAt(kRed, 0), PilePlan::kMissing);
    carpet.substitute = true;
    const PilePlan plan = PilePlan::build(state, carpet).value();
    EXPECT_EQ(plan.frameAt(kRed, 0), 1);
    EXPECT_EQ(entry(plan, kRed).missing, 0U);
    EXPECT_EQ(entry(plan, kRed).substituted, 8U);
}

TEST(Pile, ChecksSayWhatDoesNotFit)
{
    const DocumentState state = design();
    PileCarpet carpet;
    EXPECT_TRUE(finds(carpet, PilePlan::build(state, carpet).value(), "no frames yet"));
    carpet.frames = {{"", {{kRed, 1}}}};
    carpet.machineFrames = 1;
    EXPECT_TRUE(finds(carpet, PilePlan::build(state, carpet).value(), "Column 1 of the design needs 2 pile yarns, but there are only 1"));
    carpet.frames.push_back({"", {{kWhite, 1}}});
    carpet.faceToFace = true;
    carpet.setRule({kRed, kRed, -1, PileKind::Loop, std::nullopt});
    const PilePlan plan = PilePlan::build(state, carpet).value();
    EXPECT_TRUE(finds(carpet, plan, "The carpet has 2 frames, but the machine takes only 1."));
    EXPECT_TRUE(finds(carpet, plan, "Frame 2 makes no pile"));
    EXPECT_TRUE(finds(carpet, plan, "all pile is cut"));
    EXPECT_TRUE(finds(carpet, plan, "mirrored"));
}

TEST(Pile, FramesFromTheDesign)
{
    const DocumentState state = design();
    PileCarpet carpet;
    carpet.frames = framesForDesign(state, carpet, 3).value();
    ASSERT_EQ(carpet.frames.size(), 3U) << "one for each yarn";
    EXPECT_EQ(PilePlan::build(state, carpet).value().pileTufts(), 20U);

    // With two frames only blue is needed everywhere; red and gold share the other one.
    carpet.frames = framesForDesign(state, carpet, 2).value();
    ASSERT_EQ(carpet.frames.size(), 2U);
    const PilePlan plan = PilePlan::build(state, carpet).value();
    EXPECT_EQ(plan.pileTufts(), 20U);
    EXPECT_EQ(plan.deadTufts(), 20U);
    // With one frame the yarn with the most tufts of each column wins.
    carpet.frames = framesForDesign(state, carpet, 1).value();
    ASSERT_EQ(carpet.frames.size(), 1U);
    EXPECT_EQ(carpet.frames[0].colors, (std::vector<ThreadGroup>{{kRed, 2}, {kBlue, 1}, {kGold, 1}}));
    EXPECT_EQ(PilePlan::build(state, carpet).value().pileTufts(), 17U);
    EXPECT_FALSE(framesForDesign(state, carpet, 0).ok());
}

TEST(Pile, StripesAreNotNarrowerThanAsked)
{
    // 60 columns with three rare yarns in turn, on a ground that is everywhere.
    DocumentState state = DocumentState::create({60, 10}, kRed);
    const Rgba8 rare[] = {kBlue, kGold, {10, 120, 60, 255}};
    for (int x = 0; x < 60; ++x)
        state.layers[0].pixels.setPixel(x, x % 10, rare[x % 3]);
    PileCarpet carpet;
    const auto narrowestOf = [&](int asked) {
        const std::vector<PileFrame> frames = framesForDesign(state, carpet, 2, asked).value();
        int narrowest = 1000;
        for (const PileFrame& frame : frames) {
            int total = 0;
            for (const ThreadGroup& group : frame.colors) {
                narrowest = std::min(narrowest, frame.colors.size() == 1 ? 1000 : group.count);
                total += group.count;
            }
            EXPECT_TRUE(frame.colors.size() == 1 || total == 60);
        }
        return narrowest;
    };
    EXPECT_EQ(narrowestOf(1), 1);
    EXPECT_GE(narrowestOf(7), 7) << "also at the right edge, where 4 are left over";
    carpet.tuftsPerPixelX = 3;
    const std::vector<PileFrame> frames = framesForDesign(state, carpet, 2, 7).value();
    for (const PileFrame& frame : frames) {
        for (const ThreadGroup& group : frame.colors)
            EXPECT_TRUE(frame.colors.size() == 1 || group.count >= 7);
    }
}

TEST(Pile, WarnsOfYarnsThatLookAlike)
{
    DocumentState state = DocumentState::create({4, 4}, {28, 39, 82, 255});
    state.layers[0].pixels.fillSpan(0, 0, 4, {28, 42, 79, 255});
    state.layers[0].pixels.fillSpan(1, 0, 4, kGold);
    PileCarpet carpet;
    carpet.frames = framesForDesign(state, carpet, 3).value();
    const PilePlan plan = PilePlan::build(state, carpet).value();
    EXPECT_TRUE(finds(carpet, plan, "The yarns #1C2752 and #1C2A4F look almost alike"));
    const std::vector<Finding> findings = checkPile(carpet, plan);
    EXPECT_EQ(std::count_if(findings.begin(), findings.end(), [](const Finding& f) { return f.text.find("alike") != std::string::npos; }), 1);
    // Joined, the rarer one is woven with the yarn of the other; gold stays. What was set
    // since the plan was made is kept, but not a frame that has the other yarn.
    carpet.setRule({{28, 42, 79, 255}, Rgba8{28, 42, 79, 255}, 1, PileKind::Loop, 7.5});
    carpet = withJoinedYarns(carpet, plan);
    EXPECT_EQ(*carpet.findRule({28, 42, 79, 255}), (PileRule{{28, 42, 79, 255}, Rgba8{28, 39, 82, 255}, -1, PileKind::Loop, 7.5}));
    EXPECT_EQ(carpet.rules.size(), 1U);
    EXPECT_EQ(carpet.ruleFor({28, 42, 79, 255}).yarn, (Rgba8{28, 39, 82, 255}));
    carpet.frames = framesForDesign(state, carpet, 3).value();
    EXPECT_EQ(carpet.frames.size(), 2U);
    EXPECT_FALSE(finds(carpet, PilePlan::build(state, carpet).value(), "alike"));
}

TEST(Pile, LowerCarpetIsMirrored)
{
    const DocumentState state = design();
    const PileCarpet carpet = twoFrames();
    const PilePlan plan = PilePlan::build(state, carpet).value();
    std::vector<Rgba8> pixels(20);
    renderPile(state, carpet, plan, PileLook::Upper, 0, {0, 0, 4, 5}, pixels.data(), 4);
    EXPECT_EQ(pixels[0], kRed);
    EXPECT_EQ(pixels[3], kGold);
    EXPECT_EQ(pixels[19], (Rgba8{255, 0, 255, 255})) << "the tuft without a frame";
    renderPile(state, carpet, plan, PileLook::Lower, 0, {0, 0, 4, 5}, pixels.data(), 4);
    EXPECT_EQ(pixels[0], kGold);
    EXPECT_EQ(pixels[3], kRed);
    std::vector<Rgba8> part(2);
    renderPile(state, carpet, plan, PileLook::Lower, 0, {1, 0, 2, 1}, part.data(), 2);
    EXPECT_EQ(part[0], pixels[1]);
    EXPECT_EQ(part[1], pixels[2]);
    renderPile(state, carpet, plan, PileLook::Upper, 2, {0, 0, 4, 1}, pixels.data(), 4);
    EXPECT_EQ(pixels[0], kWhite);
    EXPECT_EQ(pixels[2], kBlack);
    EXPECT_NE(creelCsv(carpet, plan).find("2,\"Planted\",4,4,1,#DCB428"), std::string::npos) << creelCsv(carpet, plan);
}

TEST(Pile, ConsumptionByHand)
{
    DocumentState state = design(); // 10 mm x 12.5 mm
    PileCarpet carpet = twoFrames();
    carpet.frames[1].colors = {{kBlue, 1}};
    carpet.frames.push_back({"Gold", {{kGold, 1}}});
    carpet.deadCrimp = 10.0;
    setPileCarpet(state, carpet);
    ProductionData data;
    data.construction = Construction::PileCarpet;
    data.yarns = {{1, "Wool", 1000.0, DensityUnit::Tex, std::nullopt}};
    for (const Rgba8 color : {kRed, kBlue, kGold})
        data.assign(color, 1);
    data.pileHeight = 10.0;
    data.backLength = 3.0;
    const Measurement measured = measureDesign(state).value();
    ASSERT_TRUE(measured.pile.has_value()) << measured.pileProblem;
    const ProductionResult r = analyzeProduction(measured, data);
    EXPECT_NEAR(r.tufts.value, 20.0, 1e-9);
    // Pile: 20 tufts of 23 mm. Dead: 60 places less 20, each 2.5 mm x 1.1.
    EXPECT_NEAR(r.yarns[0].length.value, 0.020 * 23.0 + 0.040 * 2.75, 1e-9);
    EXPECT_NEAR(r.mass.value, r.yarns[0].length.value, 1e-9) << "1000 tex is 1 g per metre";
    EXPECT_NEAR(r.faceMass.value, r.mass.value, 1e-9);

    // Two carpets share the dead yarn. Blue is lower, gold has no pile.
    carpet.faceToFace = true;
    carpet.setRule({kBlue, kBlue, -1, PileKind::Cut, 5.0});
    carpet.setRule({kGold, std::nullopt, -1, PileKind::Cut, std::nullopt});
    setPileCarpet(state, carpet);
    const ProductionResult two = analyzeProduction(measureDesign(state).value(), data);
    // 8 red x 23, 8 blue x 13; dead: 60 - 16 = 44 places.
    EXPECT_NEAR(two.yarns[0].length.value, (8 * 23.0 + 8 * 13.0 + 44 * 2.75 / 2.0) / 1000.0, 1e-9);

    carpet.deadCrimp.reset();
    setPileCarpet(state, carpet);
    const ProductionResult open = analyzeProduction(measureDesign(state).value(), data);
    EXPECT_FALSE(open.mass.available()) << "nothing is made up";
    EXPECT_NE(open.mass.missing.front().find("crimp of the dead yarn"), std::string::npos);
}

TEST(Pile, YarnsOfTheFramesCount)
{
    // Dark red threads make the red of the design; white ones make nothing.
    DocumentState state = design();
    PileCarpet carpet;
    carpet.deadCrimp = 0.0;
    carpet.frames = {{"", {{kDarkRed, 1}}}, {"", {{kBlue, 1}}}, {"", {{kGold, 1}}}, {"", {{kWhite, 1}}}};
    carpet.setRule({kRed, kDarkRed, -1, PileKind::Cut, std::nullopt});
    setPileCarpet(state, carpet);
    const Measurement measured = measureDesign(state).value();
    ASSERT_EQ(measured.colors.size(), 5U) << "dark red and white are offered too";
    ProductionData data;
    data.yarns = {{1, "Dark", 1000.0, DensityUnit::Tex, std::nullopt}, {2, "Other", 1000.0, DensityUnit::Tex, std::nullopt}};
    data.pileHeight = 1.0;
    data.backLength = 0.0;
    data.assign(kDarkRed, 1);
    for (const Rgba8 color : {kBlue, kGold, kWhite})
        data.assign(color, 2);
    const ProductionResult r = analyzeProduction(measured, data);
    EXPECT_NEAR(r.yarns[0].length.value, (8 * 2.0 + 12 * 2.5) / 1000.0, 1e-9);
    EXPECT_NEAR(r.yarns[1].length.value, (12 * 2.0 + 48 * 2.5) / 1000.0, 1e-9);
    EXPECT_TRUE(r.mass.available());
    // The design was assigned before the frames were set up: the dark yarn needs no
    // assignment of its own.
    data.assign(kDarkRed, std::nullopt);
    data.assign(kRed, 1);
    EXPECT_TRUE(analyzeProduction(measured, data).mass.available());
    // A flat woven design has no frames.
    data.construction = Construction::FlatWoven;
    const ProductionResult flat = analyzeProduction(measured, data);
    for (const ColorResult& color : flat.colors)
        EXPECT_FALSE(color.dead);
}

TEST(Pile, Storage)
{
    PileCarpet carpet = twoFrames();
    carpet.frames[0].name = "Kırmızı \"tarak\"";
    carpet.kind = PileKind::Loop;
    carpet.substitute = true;
    carpet.tuftsPerPixelX = 2;
    carpet.machineFrames = 8;
    carpet.deadCrimp = 2.5;
    carpet.rules = {{kGold, std::nullopt, -1, PileKind::Cut, std::nullopt}, {kRed, kBlue, 1, PileKind::Loop, 7.5}};
    EXPECT_EQ(pileFromJson(pileToJson(carpet)).value(), carpet);
    DocumentState state = design();
    setPileCarpet(state, carpet);
    EXPECT_EQ(pileCarpet(state).value(), carpet);
    setPileCarpet(state, {});
    EXPECT_FALSE(state.extensions.contains(kPileExtension));
    EXPECT_EQ(pileCarpet(state).value(), PileCarpet{});

    for (const char* bad : {"", "[]", R"({"version": 1})", R"({"version": 2, "pile": "cut"})",
                            R"({"version": 1, "pile": "cut", "tuftsX": 0, "tuftsY": 1, "machineFrames": 0})",
                            R"({"version": 1, "pile": "cut", "tuftsX": 1.5, "tuftsY": 1, "machineFrames": 0})",
                            R"({"version": 1, "pile": "cut", "tuftsX": 1, "tuftsY": 1, "machineFrames": 0, "deadCrimp": -1})",
                            R"({"version": 1, "pile": "cut", "tuftsX": 1, "tuftsY": 1, "machineFrames": 0, "frames": [{"yarns": []}]})",
                            R"({"version": 1, "pile": "cut", "tuftsX": 1, "tuftsY": 1, "machineFrames": 0, "frames": [{"yarns": [{"color": "red", "threads": 1}]}]})",
                            R"({"version": 1, "pile": "cut", "tuftsX": 1, "tuftsY": 1, "machineFrames": 0, "rules": [{"design": "#FF0000", "pile": "cut"}, {"design": "#FF0000", "pile": "cut"}]})"})
        EXPECT_FALSE(pileFromJson(bad).ok()) << bad;
    // Damaged data does not keep the rest from being calculated.
    state.extensions[kPileExtension] = "{}";
    const Measurement measured = measureDesign(state).value();
    EXPECT_FALSE(measured.pile.has_value());
    EXPECT_FALSE(measured.pileProblem.empty());
}

TEST(Pile, LimitsHold)
{
    DocumentState state = DocumentState::create({32, 16}, kRed);
    for (int i = 0; i < 300; ++i)
        state.layers[0].pixels.setPixel(i % 32, i / 32, {static_cast<std::uint8_t>(i % 256), static_cast<std::uint8_t>(i / 256), 7, 255});
    EXPECT_EQ(PilePlan::build(state, twoFrames()).error().code, ErrorCode::LimitExceeded);
    PileCarpet carpet = twoFrames();
    carpet.deadCrimp = std::numeric_limits<double>::quiet_NaN();
    EXPECT_FALSE(checkPileCarpet(carpet).ok());
    carpet = twoFrames();
    carpet.frames.resize(33, carpet.frames[0]);
    EXPECT_FALSE(checkPileCarpet(carpet).ok());
}

} // namespace
} // namespace loom
