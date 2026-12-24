// Yarns cut out of pictures.

#include "textile/Yarns.h"

#include <gtest/gtest.h>

#include <cmath>
#include <cstdlib>
#include <functional>
#include <random>

namespace loom {
namespace {

constexpr Rgba8 kPaper{240, 240, 236, 255};
constexpr Rgba8 kWool{150, 40, 30, 255};

/// A yarn around the line y = middle(x) with its colour as a function of the place
/// along it, on slightly noisy paper.
YarnScan picture(int width, int height, double thickness, const std::function<double(double)>& middle,
                 const std::function<Rgba8(double, double)>& color)
{
    std::mt19937 random(3);
    YarnScan scan{width, height, {}};
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            const double slope = middle(x + 0.5) - middle(x - 0.5);
            const double across = (y - middle(x)) / std::hypot(1.0, slope);
            if (std::abs(across) < thickness / 2.0) {
                scan.pixels.push_back(color(x, across));
            } else {
                const auto noise = static_cast<std::uint8_t>(random() % 6);
                scan.pixels.push_back({static_cast<std::uint8_t>(kPaper.r - noise), static_cast<std::uint8_t>(kPaper.g - noise), kPaper.b, 255});
            }
        }
    }
    return scan;
}

int worst(Rgba8 a, Rgba8 b) { return std::max({std::abs(a.r - b.r), std::abs(a.g - b.g), std::abs(a.b - b.b)}); }

TEST(YarnScan, ALevelYarn)
{
    const YarnScan scan = picture(400, 100, 20.0, [](double) { return 49.5; }, [](double, double) { return kWool; });
    const ScannedYarn yarn = scanYarn(scan, {{0, 0, 400, 100}, 10.0, 0.0}).value();
    ASSERT_TRUE(yarn.diameter.has_value());
    EXPECT_NEAR(*yarn.diameter, 2.0, 1e-9) << "20 pixels at 10 for each millimetre";
    EXPECT_EQ(yarn.straight.width, 399);
    EXPECT_LE(worst(yarn.color, kWool), 1);
    for (const Rgba8 pixel : yarn.texture.pixels)
        ASSERT_LE(worst(pixel, kWool), 1) << "no paper in the texture";
    EXPECT_LE(yarn.texture.height, YarnTexture::kMaxHeight);
    EXPECT_NEAR(yarn.texture.length, yarn.texture.width / 10.0, 0.2) << "not reduced";
    EXPECT_FALSE(scanYarn(scan, {{0, 0, 400, 100}, 0.0, 0.0}).value().diameter.has_value()) << "sizes are not made up";
}

TEST(YarnScan, SlantedAndCurvedYarnsAreStraightened)
{
    // 3:4:5 - a yarn 20 thick that rises 3 for every 4: 25 high in the picture.
    const YarnScan slanted = picture(400, 400, 20.0, [](double x) { return 50.0 + 0.75 * x; }, [](double, double) { return kWool; });
    const ScannedYarn a = scanYarn(slanted, {{0, 0, 400, 400}, 10.0, 0.0}).value();
    EXPECT_NEAR(*a.diameter, 2.0, 0.12);
    EXPECT_NEAR(a.straight.width, 399 * 1.25, 3.0);
    const YarnScan curved = picture(600, 160, 24.0, [](double x) { return 80.0 + 25.0 * std::sin(x / 90.0); }, [](double, double) { return kWool; });
    const ScannedYarn b = scanYarn(curved, {{0, 0, 600, 160}, 12.0, 0.0}).value();
    EXPECT_NEAR(*b.diameter, 2.0, 0.12);
    for (const Rgba8 pixel : b.straight.pixels)
        ASSERT_LE(worst(pixel, kWool), 1);
}

TEST(YarnScan, UprightYarnsAreTurned)
{
    const YarnScan level = picture(400, 100, 20.0, [](double) { return 50.0; }, [](double x, double) { return x < 200 ? kWool : kBlack; });
    YarnScan upright{100, 400, std::vector<Rgba8>(40000)};
    for (int y = 0; y < 400; ++y) {
        for (int x = 0; x < 100; ++x)
            upright.pixels[static_cast<std::size_t>(y * 100 + x)] = level.pixels[static_cast<std::size_t>(x * 400 + y)];
    }
    const ScannedYarn a = scanYarn(level, {{0, 0, 400, 100}, 10.0, 0.0}).value();
    const ScannedYarn b = scanYarn(upright, {{0, 0, 100, 400}, 10.0, 0.0}).value();
    EXPECT_EQ(a.texture.pixels, b.texture.pixels);
    // Also in a square area, where the shape says nothing about the direction.
    EXPECT_EQ(scanYarn(upright, {{0, 100, 100, 100}, 10.0, 0.0}).value().straight.width, 99);
}

TEST(YarnScan, TheTextureHasNoSeam)
{
    // Stripes with a period of 37 pixels, darker towards the edges.
    const YarnScan scan = picture(500, 90, 24.0, [](double) { return 45.0; }, [](double x, double across) {
        const double light = (0.55 + 0.35 * std::sin(x * 2.0 * 3.14159265 / 37.0)) * (1.0 - std::abs(across) / 30.0);
        const auto value = static_cast<std::uint8_t>(20 + 160 * light);
        return Rgba8{value, static_cast<std::uint8_t>(value / 3), 30, 255};
    });
    const YarnTexture texture = scanYarn(scan, {{0, 0, 500, 90}, 10.0, 0.0}).value().texture;
    int inside = 0;
    int seam = 0;
    for (int y = 0; y < texture.height; ++y) {
        const auto at = [&](int x) { return texture.pixels[static_cast<std::size_t>(y * texture.width + x)]; };
        for (int x = 0; x + 1 < texture.width; ++x)
            inside = std::max(inside, worst(at(x), at(x + 1)));
        seam = std::max(seam, worst(at(texture.width - 1), at(0)));
    }
    EXPECT_LE(seam, inside + 2);
    EXPECT_NEAR(std::remainder(texture.width, 37.0), 0.0, 1.5) << "cut where the pattern repeats";
}

TEST(YarnScan, LargePicturesGiveSmallTextures)
{
    const YarnScan scan = picture(4000, 400, 160.0, [](double) { return 200.0; }, [](double, double) { return kWool; });
    const ScannedYarn yarn = scanYarn(scan, {{0, 0, 4000, 400}, 80.0, 0.0}).value();
    EXPECT_NEAR(*yarn.diameter, 2.0, 0.03);
    EXPECT_EQ(yarn.texture.height, 48);
    EXPECT_LE(yarn.texture.width, 512);
    // Pixels stay square: 48 of them are 2 mm.
    EXPECT_NEAR(yarn.texture.length / yarn.texture.width, 2.0 / 48.0, 0.001);
}

TEST(YarnScan, SaysWhenThereIsNoYarn)
{
    const YarnScan paper = picture(200, 100, 0.0, [](double) { return 50.0; }, [](double, double) { return kWool; });
    EXPECT_FALSE(scanYarn(paper, {{0, 0, 200, 100}, 10.0, 0.0}).ok());
    YarnScan even{100, 100, std::vector<Rgba8>(10000, kPaper)};
    EXPECT_FALSE(scanYarn(even, {{0, 0, 100, 100}, 10.0, 0.0}).ok());
    // It ends in the middle of the area.
    const YarnScan half = picture(200, 100, 20.0, [](double) { return 50.0; }, [](double x, double) { return x < 100 ? kWool : kPaper; });
    EXPECT_FALSE(scanYarn(half, {{0, 0, 200, 100}, 10.0, 0.0}).ok());
    EXPECT_TRUE(scanYarn(half, {{0, 0, 95, 100}, 10.0, 0.0}).ok());
    EXPECT_FALSE(scanYarn(half, {{0, 0, 4, 100}, 10.0, 0.0}).ok());
    EXPECT_FALSE(scanYarn(half, {{500, 0, 95, 100}, 10.0, 0.0}).ok());
}

TEST(YarnSet, LinksKeepOnlyWhatIsUsed)
{
    YarnSet set;
    const YarnSample wool{"1", "Wool", "", 28.0, YarnCountUnit::Nm, 400.0, YarnTwist::Z, 0.4, kWool, {}};
    YarnSample silk = wool;
    silk.id = "2";
    set.link(kBlack, &wool, false);
    set.link(kWhite, &wool, true);
    set.link(kBlack, &silk, false);
    EXPECT_EQ(set.yarns.size(), 2U);
    EXPECT_EQ(set.linkOf(kBlack)->yarn, "2");
    ASSERT_TRUE(checkYarnSet(set).ok());
    // A newer version of a yarn replaces the old one everywhere.
    YarnSample thicker = wool;
    thicker.diameter = 0.6;
    set.link(kWool, &thicker, false);
    EXPECT_EQ(set.find("1")->diameter, 0.6);
    set.link(kBlack, nullptr, false);
    EXPECT_EQ(set.yarns.size(), 1U);
    set.links.push_back({kBlack, "9", false});
    EXPECT_FALSE(checkYarnSet(set).ok());
    YarnSample bad = wool;
    bad.diameter = -1.0;
    EXPECT_FALSE(checkYarn(bad).ok());
    bad = wool;
    bad.texture = YarnTexture{2, 2, 1.0, {}};
    EXPECT_FALSE(checkYarn(bad).ok());
}

} // namespace
} // namespace loom
