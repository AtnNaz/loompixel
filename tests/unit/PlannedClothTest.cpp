// The simulation of cloths and carpets that are planned thread by thread.

#include "simulation/PlannedCloth.h"
#include "simulation/SurfaceSimulation.h"
#include "textile/CompoundWeave.h"
#include "textile/JacquardJob.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <memory>
#include <numeric>
#include <vector>

namespace loom::simulation {
namespace {

constexpr Rgba8 kRed{170, 40, 40, 255};
constexpr Rgba8 kBlue{40, 60, 150, 255};
constexpr Rgba8 kGold{200, 150, 60, 255};

/// 8 x 8 pixels of 1 mm.
DocumentState design(Rgba8 color = kRed)
{
    DocumentState state = DocumentState::create({8, 8}, color);
    state.properties.pixelsPerInchX = state.properties.pixelsPerInchY = 25.4;
    return state;
}

Settings clothSettings()
{
    Settings settings;
    settings.construction = Construction::FlatWeave;
    settings.material = builtInMaterial("cotton");
    return settings;
}

std::vector<Rgba8> render(const DocumentState& state, const Settings& settings, const Structure& structure, const Rect& area, double scale)
{
    const SurfaceSimulation simulation(std::make_shared<const DesignSource>(state, false), settings, structure);
    std::vector<Rgba8> pixels(static_cast<std::size_t>(area.size().area()));
    EXPECT_TRUE(simulation.render(area, scale, Rendering::Detailed, pixels.data(), area.width));
    return pixels;
}

TEST(PlannedCloth, APlainWeaveLooksLikeTheBuiltInOne)
{
    TextileData data;
    data.groundWeave = "plain";
    data.warp = {{kRed, 1}};
    data.weft = {{kRed, 1}};
    const DocumentState state = design();
    const WovenDesign woven = weaveDesign(state, data, {}, ClothSide::Face).value();
    EXPECT_EQ(woven.picture.size, (Size{8, 8}));
    const Rect area{0, 0, 64, 64};
    EXPECT_EQ(render(woven.picture, clothSettings(), woven.structure, area, 8.0), render(state, clothSettings(), {}, area, 8.0));
}

TEST(PlannedCloth, ThePictureShowsTheThreadsOnTop)
{
    TextileData data;
    data.warp = {{kRed, 1}};
    data.weft = {{kBlue, 1}, {kGold, 1}};
    data.weaves.push_back({"w", "Test", Weave::fromText("1100/0011/1000/0001").value()});
    data.groundWeave = "w";
    const DocumentState state = design();
    const WovenDesign face = weaveDesign(state, data, {}, ClothSide::Face).value();
    const LiftPlan plan = buildLiftPlan(state, data).value().plan;
    const WovenDesign back = weaveDesign(state, data, {}, ClothSide::Back).value();
    for (int pick = 0; pick < 8; ++pick) {
        for (int end = 0; end < 8; ++end) {
            const Rgba8 weft = pick % 2 == 0 ? kBlue : kGold;
            EXPECT_EQ(face.picture.layers[0].pixels.pixel(end, pick), plan.isWarpUp(end, pick) ? kRed : weft);
            EXPECT_EQ(back.picture.layers[0].pixels.pixel(7 - end, pick), plan.isWarpUp(end, pick) ? weft : kRed) << "turned over";
        }
    }
    // It goes on beyond its edges.
    const WovenCloth& cloth = *face.structure.cloth;
    EXPECT_EQ(cloth.end(-1, -3).number, 7U);
    EXPECT_EQ(cloth.end(-1, -3).visible, plan.isWarpUp(7, 5));
    EXPECT_NE(cloth.end(9, 2).visible, cloth.pick(9, 2).visible);
}

TEST(PlannedCloth, OfTwoLayersEachSideShowsOne)
{
    DocumentState state = design();
    TextileData data;
    data.warp = {{kRed, 1}};
    data.weft = {{kRed, 1}};
    addWarpSystem(data, {"Back", {{kBlue, 1}}});
    addWeftSystem(data, {"Back", {{kBlue, 1}}});
    CompoundWeave compound = doubleCloth({}, 2, 2);
    compound.id = compound.name = "c";
    data.compounds.push_back(compound);
    data.groundWeave = "c";
    const Size places = wovenSize(state.size, data);
    const WovenDesign face = weaveDesign(state, data, {}, ClothSide::Face).value();
    const WovenDesign back = weaveDesign(state, data, {}, ClothSide::Back).value();
    ASSERT_EQ(face.picture.size, places);
    EXPECT_EQ(places, state.size) << "layers lie above each other";
    EXPECT_NEAR(face.picture.properties.pixelsPerInchX, 25.4, 1e-9);
    for (int y = 0; y < places.height; ++y) {
        for (int x = 0; x < places.width; ++x) {
            ASSERT_EQ(face.picture.layers[0].pixels.pixel(x, y), kRed);
            ASSERT_EQ(back.picture.layers[0].pixels.pixel(x, y), kBlue);
        }
    }
}

TEST(PlannedCloth, LinkedYarnsAndColourways)
{
    TextileData data;
    data.groundWeave = "plain";
    data.warp = {{kRed, 1}};
    data.weft = {{kBlue, 1}};
    YarnSample wool{"1", "Wool", "", {}, YarnCountUnit::Tex, 500.0, YarnTwist::Z, 0.5, kGold, {}};
    wool.texture = YarnTexture{2, 1, 1.0, {{100, 100, 100, 255}, {200, 200, 200, 255}}};
    YarnSet yarns;
    yarns.link(kRed, &wool, false);
    const auto green = [](Rgba8 c) { return c == kBlue ? Rgba8{0, 120, 0, 255} : c; };
    const WovenDesign woven = weaveDesign(design(), data, yarns, ClothSide::Face, green).value();
    const WovenCloth::Thread end = woven.structure.cloth->end(0, 0);
    ASSERT_NE(end.yarn, nullptr);
    EXPECT_EQ(woven.structure.cloth->pick(0, 0).yarn, nullptr);
    EXPECT_FLOAT_EQ(end.yarn->width, 0.5F);
    EXPECT_NEAR(end.yarn->slope, 3.14159265 * 0.0005 * 500.0, 1e-5) << "circumference in metres times turns for each";
    EXPECT_FLOAT_EQ(end.color.r, toLinear(kGold).r) << "the yarn brings its colour";
    // The factors of the texture leave its mean unchanged.
    EXPECT_NEAR((end.yarn->texture[0].g + end.yarn->texture[1].g) / 2.0F, 1.0F, 1e-5F);
    EXPECT_FLOAT_EQ(woven.structure.cloth->pick(0, 0).color.g, toLinear(Rgba8{0, 120, 0, 255}).g);
    yarns.link(kRed, &wool, true);
    EXPECT_FLOAT_EQ(weaveDesign(design(), data, yarns, ClothSide::Face).value().structure.cloth->end(0, 0).color.r, toLinear(kRed).r) << "dyed";
}

TEST(PlannedCloth, ThinYarnsLeaveGaps)
{
    TextileData data;
    data.groundWeave = "plain";
    data.warp = {{kRed, 1}};
    data.weft = {{kRed, 1}};
    const auto dark = [&](double diameter) {
        YarnSample yarn{"1", "Yarn", "", {}, YarnCountUnit::Tex, {}, YarnTwist::Unknown, diameter, kRed, {}};
        YarnSet yarns;
        yarns.link(kRed, &yarn, false);
        const WovenDesign woven = weaveDesign(design(), data, yarns, ClothSide::Face).value();
        const std::vector<Rgba8> pixels = render(woven.picture, clothSettings(), woven.structure, {16, 16, 64, 64}, 16.0);
        return std::count_if(pixels.begin(), pixels.end(), [](Rgba8 c) { return c.r < 60; });
    };
    EXPECT_GT(dark(0.4), 4 * dark(1.0) + 100) << "0.4 mm of 1 mm";
}

TEST(PlannedCarpet, HeightsLoopsAndGround)
{
    DocumentState state = design();
    for (int y = 0; y < 8; ++y) {
        state.layers[0].pixels.fillSpan(y, 4, 6, kBlue);
        state.layers[0].pixels.fillSpan(y, 6, 8, kGold);
    }
    PileCarpet carpet;
    carpet.frames = {{"", {{kRed, 1}}}, {"", {{kBlue, 1}}}};
    carpet.setRule({kBlue, kBlue, -1, PileKind::Loop, 6.0});
    carpet.setRule({kGold, std::nullopt, -1, PileKind::Cut, std::nullopt});
    const WovenDesign woven = weaveCarpet(state, carpet, false).value();
    EXPECT_EQ(woven.picture.layers[0].pixels.pixel(7, 0), kTransparent);
    EXPECT_EQ(woven.picture.layers[0].pixels.pixel(5, 0), kBlue);
    std::vector<TuftedCarpet::Tuft> tufts(8);
    woven.structure.carpet->tufts(-8, 3, 8, tufts.data());
    EXPECT_FALSE(tufts[0].loop);
    EXPECT_TRUE(tufts[4].loop);
    // Any part of the endless carpet gives the same.
    std::vector<TuftedCarpet::Tuft> part(21);
    woven.structure.carpet->tufts(-3, 11, 21, part.data());
    for (int i = 0; i < 21; ++i)
        EXPECT_EQ(part[static_cast<std::size_t>(i)].loop, tufts[static_cast<std::size_t>((i + 5) % 8)].loop) << i;
    EXPECT_FLOAT_EQ(tufts[4].height, 6.0F);

    Settings settings;
    settings.material = builtInMaterial("wool");
    settings.material.pileHeight = 9.0;
    settings.material.lean = 0.0;
    settings.material.fibreNoise = 0.0;
    settings.material.unevenness = 0.0;
    const SurfaceSimulation simulation(std::make_shared<const DesignSource>(woven.picture, false), settings, woven.structure);
    const Relief relief = simulation.relief({0, 0, 160, 160}, 20.0);
    const auto highest = [&](int left, int right) {
        float height = kNothing;
        for (int y = 40; y < 120; ++y) {
            for (int x = left * 20; x < right * 20; ++x)
                height = std::max(height, relief.height[relief.index(x, y)]);
        }
        return height;
    };
    EXPECT_NEAR(highest(1, 3), 0.0F, 0.3F);
    EXPECT_NEAR(highest(5, 6) - highest(1, 3), -3.0F, 0.4F) << "6 mm beside 9 mm";
    // Half a tuft from the loops nothing stands.
    EXPECT_LT(highest(7, 8), -8.5F) << "the ground is 9 mm below the tips, also below the loops";

    const WovenDesign lower = weaveCarpet(state, carpet, true).value();
    EXPECT_EQ(lower.picture.layers[0].pixels.pixel(0, 0), kTransparent);
    lower.structure.carpet->tufts(0, 0, 8, tufts.data());
    EXPECT_TRUE(tufts[2].loop);
}

TEST(PlannedCloth, TooLargeCloths)
{
    TextileData data;
    data.endsPerPixel = 64;
    EXPECT_FALSE(canWeave(wovenSize({30000, 30000}, data)));
    EXPECT_FALSE(canWeave({0, 5}));
    EXPECT_TRUE(canWeave({8000, 8000}));
}

} // namespace
} // namespace loom::simulation
