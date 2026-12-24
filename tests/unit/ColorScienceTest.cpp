// Lab, colour differences, nearest colours, quantisation and palette helpers.

#include "colors/ColorQuantizer.h"
#include "colors/ColorScience.h"
#include "colors/PaletteTools.h"

#include <map>
#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <random>
#include <set>
#include <string>
#include <vector>

using namespace loom;

namespace {

Rgba8 randomColor(std::mt19937& random)
{
    const std::uint32_t bits = random();
    return {static_cast<std::uint8_t>(bits & 0xFF), static_cast<std::uint8_t>(bits >> 8 & 0xFF),
            static_cast<std::uint8_t>(bits >> 16 & 0xFF), 255};
}

std::vector<ColorCount> counted(const std::vector<Rgba8>& colors)
{
    std::vector<ColorCount> result;
    for (const Rgba8 color : colors)
        result.push_back({color, 1});
    return result;
}

/// The sum of squared Lab distances to the nearest palette colour.
double error(const std::vector<ColorCount>& colors, const std::vector<Rgba8>& palette)
{
    double sum = 0.0;
    for (const ColorCount& entry : colors) {
        double best = 1.0e9;
        for (const Rgba8 color : palette)
            best = std::min(best, deltaE76(toLab(entry.color), toLab(color)));
        sum += best * best * double(entry.pixels);
    }
    return sum;
}

std::vector<std::string> names(const Palette& palette)
{
    std::vector<std::string> result;
    for (const PaletteEntry& entry : palette.entries)
        result.push_back(entry.name);
    return result;
}

} // namespace

TEST(ColorScience, Ciede2000MatchesThePublishedTestData)
{
    // Sharma, Wu, Dalal (2005), table 1.
    struct Row {
        Lab x;
        Lab y;
        double deltaE;
    };
    const Row rows[] = {
        {{50.0000, 2.6772, -79.7751}, {50.0000, 0.0000, -82.7485}, 2.0425},
        {{50.0000, 3.1571, -77.2803}, {50.0000, 0.0000, -82.7485}, 2.8615},
        {{50.0000, 2.8361, -74.0200}, {50.0000, 0.0000, -82.7485}, 3.4412},
        {{50.0000, -1.3802, -84.2814}, {50.0000, 0.0000, -82.7485}, 1.0000},
        {{50.0000, -1.1848, -84.8006}, {50.0000, 0.0000, -82.7485}, 1.0000},
        {{50.0000, -0.9009, -85.5211}, {50.0000, 0.0000, -82.7485}, 1.0000},
        {{50.0000, 0.0000, 0.0000}, {50.0000, -1.0000, 2.0000}, 2.3669},
        {{50.0000, -1.0000, 2.0000}, {50.0000, 0.0000, 0.0000}, 2.3669},
        {{50.0000, 2.4900, -0.0010}, {50.0000, -2.4900, 0.0009}, 7.1792},
        {{50.0000, 2.4900, -0.0010}, {50.0000, -2.4900, 0.0010}, 7.1792},
        {{50.0000, 2.4900, -0.0010}, {50.0000, -2.4900, 0.0011}, 7.2195},
        {{50.0000, 2.4900, -0.0010}, {50.0000, -2.4900, 0.0012}, 7.2195},
        {{50.0000, -0.0010, 2.4900}, {50.0000, 0.0009, -2.4900}, 4.8045},
        {{50.0000, -0.0010, 2.4900}, {50.0000, 0.0010, -2.4900}, 4.8045},
        {{50.0000, -0.0010, 2.4900}, {50.0000, 0.0011, -2.4900}, 4.7461},
        {{50.0000, 2.5000, 0.0000}, {50.0000, 0.0000, -2.5000}, 4.3065},
        {{50.0000, 2.5000, 0.0000}, {73.0000, 25.0000, -18.0000}, 27.1492},
        {{50.0000, 2.5000, 0.0000}, {61.0000, -5.0000, 29.0000}, 22.8977},
        {{50.0000, 2.5000, 0.0000}, {56.0000, -27.0000, -3.0000}, 31.9030},
        {{50.0000, 2.5000, 0.0000}, {58.0000, 24.0000, 15.0000}, 19.4535},
        {{50.0000, 2.5000, 0.0000}, {50.0000, 3.1736, 0.5854}, 1.0000},
        {{50.0000, 2.5000, 0.0000}, {50.0000, 3.2972, 0.0000}, 1.0000},
        {{50.0000, 2.5000, 0.0000}, {50.0000, 1.8634, 0.5757}, 1.0000},
        {{50.0000, 2.5000, 0.0000}, {50.0000, 3.2592, 0.3350}, 1.0000},
        {{60.2574, -34.0099, 36.2677}, {60.4626, -34.1751, 39.4387}, 1.2644},
        {{63.0109, -31.0961, -5.8663}, {62.8187, -29.7946, -4.0864}, 1.2630},
        {{61.2901, 3.7196, -5.3901}, {61.4292, 2.2480, -4.9620}, 1.8731},
        {{35.0831, -44.1164, 3.7933}, {35.0232, -40.0716, 1.5901}, 1.8645},
        {{22.7233, 20.0904, -46.6940}, {23.0331, 14.9730, -42.5619}, 2.0373},
        {{36.4612, 47.8580, 18.3852}, {36.2715, 50.5065, 21.2231}, 1.4146},
        {{90.8027, -2.0831, 1.4410}, {91.1528, -1.6435, 0.0447}, 1.4441},
        {{90.9257, -0.5406, -0.9208}, {88.6381, -0.8985, -0.7239}, 1.5381},
        {{6.7747, -0.2908, -2.4247}, {5.8714, -0.0985, -2.2286}, 0.6377},
        {{2.0776, 0.0795, -1.1350}, {0.9033, -0.0636, -0.5514}, 0.9082},
    };
    for (const Row& row : rows) {
        EXPECT_NEAR(deltaE2000(row.x, row.y), row.deltaE, 0.00005);
        EXPECT_NEAR(deltaE2000(row.y, row.x), row.deltaE, 0.00005);
    }
}

TEST(ColorScience, LabOfKnownColors)
{
    const auto expect = [](Rgba8 color, double l, double a, double b) {
        const Lab lab = toLab(color);
        EXPECT_NEAR(lab.l, l, 0.02);
        EXPECT_NEAR(lab.a, a, 0.02);
        EXPECT_NEAR(lab.b, b, 0.02);
    };
    expect(kWhite, 100.0, 0.0, 0.0);
    expect(kBlack, 0.0, 0.0, 0.0);
    expect({255, 0, 0, 255}, 53.24, 80.09, 67.20);
    expect({0, 255, 0, 255}, 87.73, -86.18, 83.18);
    expect({0, 0, 255, 255}, 32.30, 79.19, -107.86);
    expect({119, 119, 119, 255}, 50.03, 0.0, 0.0);
    EXPECT_DOUBLE_EQ(deltaE76({50, 3, 4}, {50, 0, 0}), 5.0);
}

TEST(ColorScience, EveryColorSurvivesTheRoundTrip)
{
    for (int r = 0; r < 256; r += 5) {
        for (int g = 0; g < 256; g += 5) {
            for (int b = 0; b < 256; b += 3) {
                const Rgba8 color{static_cast<std::uint8_t>(r), static_cast<std::uint8_t>(g),
                                  static_cast<std::uint8_t>(b), 77};
                ASSERT_EQ(fromLab(toLab(color), 77), color);
                ASSERT_EQ(fromLch(toLch(color), 77), color);
            }
        }
    }
}

TEST(ColorScience, ColorsOutsideSrgbLoseChromaOnly)
{
    const Rgba8 shown = fromLch({60.0, 200.0, 140.0});
    const Lch lch = toLch(shown);
    EXPECT_NEAR(lch.l, 60.0, 0.5);
    EXPECT_NEAR(lch.h, 140.0, 1.0);
    EXPECT_GT(lch.c, 60.0);
    EXPECT_EQ(fromLab({130.0, 0.0, 0.0}), kWhite);
    EXPECT_EQ(fromLab({-5.0, 20.0, 0.0}), kBlack);
}

TEST(ColorScience, HueArithmetic)
{
    EXPECT_DOUBLE_EQ(normalizedHue(-30.0), 330.0);
    EXPECT_DOUBLE_EQ(normalizedHue(720.0), 0.0);
    EXPECT_DOUBLE_EQ(hueDifference(350.0, 10.0), 20.0);
    EXPECT_DOUBLE_EQ(hueDifference(10.0, 350.0), -20.0);
    EXPECT_DOUBLE_EQ(hueDifference(0.0, 180.0), 180.0);
    EXPECT_DOUBLE_EQ(toLch(Rgba8{90, 90, 90, 255}).c, 0.0);
}

TEST(NearestColor, SkipsNoCandidateThatIsNearer)
{
    std::mt19937 random(7);
    std::vector<Rgba8> palette;
    for (int i = 0; i < 200; ++i)
        palette.push_back(randomColor(random));
    palette.push_back(palette[3]); // a duplicate: the first one counts
    const NearestColor nearest(palette);
    for (int i = 0; i < 3000; ++i) {
        const Rgba8 color = i < 200 ? palette[static_cast<std::size_t>(i)] : randomColor(random);
        std::size_t expected = 0;
        for (std::size_t k = 1; k < palette.size(); ++k) {
            if (deltaE2000(toLab(color), toLab(palette[k])) < deltaE2000(toLab(color), toLab(palette[expected])))
                expected = k;
        }
        ASSERT_EQ(nearest.find(color)->index, expected);
    }
}

TEST(NearestColor, RespectsTheLimitAndEmptyLists)
{
    EXPECT_FALSE(NearestColor().find(kWhite));
    const NearestColor nearest(std::vector<Rgba8>{kBlack, {250, 250, 250, 255}});
    const double distance = nearest.find(kWhite)->deltaE;
    EXPECT_EQ(nearest.find(kWhite, distance)->index, 1U) << "the limit itself is allowed";
    EXPECT_FALSE(nearest.find(kWhite, distance * 0.99));
}

TEST(Quantize, FewColorsAreKeptExactly)
{
    const std::vector<ColorCount> colors{{{1, 2, 3, 255}, 5}, {{9, 9, 9, 128}, 50}, {{9, 9, 9, 255}, 1}, {{200, 0, 0, 255}, 20}};
    for (const QuantizeMethod method : {QuantizeMethod::MedianCut, QuantizeMethod::KMeans, QuantizeMethod::Distinct}) {
        QuantizeRequest request;
        request.method = method;
        request.count = 3;
        EXPECT_EQ(quantize(colors, request), (std::vector<Rgba8>{{9, 9, 9, 255}, {200, 0, 0, 255}, {1, 2, 3, 255}}));
        EXPECT_TRUE(quantize({}, request).empty());
        request.count = 0;
        EXPECT_TRUE(quantize(colors, request).empty());
    }
}

TEST(Quantize, GroupsNoiseAroundTheYarnColors)
{
    // Three yarns, each with many slightly different pixels.
    const std::vector<Rgba8> yarns{{200, 30, 40, 255}, {20, 60, 150, 255}, {235, 225, 200, 255}};
    std::mt19937 random(3);
    std::vector<ColorCount> colors;
    for (const Rgba8 yarn : yarns) {
        colors.push_back({yarn, 100000});
        for (int i = 0; i < 200; ++i) {
            const auto near = [&](std::uint8_t v) { return static_cast<std::uint8_t>(v - 8 + static_cast<int>(random() % 17)); };
            colors.push_back({{near(yarn.r), near(yarn.g), near(yarn.b), 255}, 1 + random() % 5});
        }
    }
    for (const QuantizeMethod method : {QuantizeMethod::MedianCut, QuantizeMethod::KMeans, QuantizeMethod::Distinct}) {
        QuantizeRequest request;
        request.method = method;
        request.count = 3;
        const std::vector<Rgba8> palette = quantize(colors, request);
        EXPECT_EQ(std::set<std::string>({toHex(palette[0]), toHex(palette[1]), toHex(palette[2])}),
                  std::set<std::string>({toHex(yarns[0]), toHex(yarns[1]), toHex(yarns[2])}));
    }
}

TEST(Quantize, HoldsTheLimitsAndIsRepeatable)
{
    std::mt19937 random(11);
    std::vector<Rgba8> all;
    for (int i = 0; i < 60000; ++i) // more than are clustered one by one
        all.push_back(randomColor(random));
    const std::vector<ColorCount> colors = counted(all);
    for (const QuantizeMethod method : {QuantizeMethod::MedianCut, QuantizeMethod::KMeans, QuantizeMethod::Distinct}) {
        for (const bool existing : {true, false}) {
            QuantizeRequest request;
            request.method = method;
            request.count = 32;
            request.existingColorsOnly = existing;
            const std::vector<Rgba8> palette = quantize(colors, request);
            EXPECT_EQ(palette.size(), 32U);
            EXPECT_EQ(quantize(colors, request), palette);
            for (const Rgba8 color : palette) {
                EXPECT_EQ(std::count(palette.begin(), palette.end(), color), 1);
                if (existing)
                    EXPECT_NE(std::find(all.begin(), all.end(), color), all.end());
            }
        }
    }
}

TEST(Quantize, KMeansBeatsMedianCutInLab)
{
    std::mt19937 random(5);
    std::vector<Rgba8> all;
    for (int i = 0; i < 2000; ++i)
        all.push_back(randomColor(random));
    const std::vector<ColorCount> colors = counted(all);
    QuantizeRequest request;
    request.count = 12;
    request.existingColorsOnly = false;
    const double kMeans = error(colors, quantize(colors, request));
    request.method = QuantizeMethod::MedianCut;
    EXPECT_LT(kMeans, error(colors, quantize(colors, request)));
}

TEST(Quantize, LockedColorsComeFirstAndUnchanged)
{
    std::mt19937 random(5);
    std::vector<Rgba8> all;
    for (int i = 0; i < 500; ++i)
        all.push_back(randomColor(random));
    const Rgba8 locked{1, 254, 3, 255};
    for (const QuantizeMethod method : {QuantizeMethod::MedianCut, QuantizeMethod::KMeans, QuantizeMethod::Distinct}) {
        QuantizeRequest request;
        request.method = method;
        request.count = 6;
        request.locked = {locked, all[9]};
        const std::vector<Rgba8> palette = quantize(counted(all), request);
        ASSERT_EQ(palette.size(), 6U);
        EXPECT_EQ(palette[0], locked);
        EXPECT_EQ(palette[1], all[9]);
        request.count = 1;
        EXPECT_EQ(quantize(counted(all), request), std::vector<Rgba8>{locked});
    }
}

TEST(Quantize, CanBeCancelled)
{
    std::mt19937 random(5);
    std::vector<Rgba8> all;
    for (int i = 0; i < 500; ++i)
        all.push_back(randomColor(random));
    QuantizeRequest request;
    request.count = 6;
    request.cancelled = [] { return true; };
    EXPECT_TRUE(quantize(counted(all), request).empty());
}

TEST(PaletteTools, SortsByEveryOrder)
{
    const Palette palette{"p",
                          {{{0, 0, 255, 255}, "blue"},
                           {{120, 120, 120, 255}, "grey"},
                           {{255, 0, 0, 255}, "red"},
                           {{20, 20, 20, 255}, "black"},
                           {{0, 160, 0, 255}, "green"}}};
    const auto sorted = [&](PaletteOrder order, bool descending = false) {
        Palette copy = palette;
        sortPalette(copy, order, descending, [](Rgba8 c) { return std::uint64_t{c.r}; });
        return names(copy);
    };
    using List = std::vector<std::string>;
    EXPECT_EQ(sorted(PaletteOrder::Hue), (List{"black", "grey", "red", "green", "blue"}));
    EXPECT_EQ(sorted(PaletteOrder::Lightness), (List{"black", "blue", "grey", "red", "green"}));
    EXPECT_EQ(sorted(PaletteOrder::Lightness, true), (List{"green", "red", "grey", "blue", "black"}));
    EXPECT_EQ(sorted(PaletteOrder::Name), (List{"black", "blue", "green", "grey", "red"}));
    EXPECT_EQ(sorted(PaletteOrder::Usage, true), (List{"red", "grey", "black", "blue", "green"}));
    EXPECT_EQ(sorted(PaletteOrder::Chroma)[4], "blue");
}

TEST(PaletteTools, GroupsSimilarColorsInOrder)
{
    const std::vector<Rgba8> colors{{200, 0, 0, 255}, {0, 0, 200, 255}, {202, 1, 0, 255}, {2, 0, 199, 255}, {0, 200, 0, 255}};
    EXPECT_EQ(groupSimilar(colors, 2.0), (std::vector<std::size_t>{0, 1, 0, 1, 4}));
    EXPECT_EQ(groupSimilar(colors, 0.0), (std::vector<std::size_t>{0, 1, 2, 3, 4}));
    EXPECT_TRUE(groupSimilar(colors, 2.0, [] { return true; }).empty());
}

TEST(PaletteTools, HarmonyTurnsHuesOnly)
{
    const std::vector<double> hues = harmonyHues(HarmonyScheme::Complementary, 200.0);
    EXPECT_EQ(hues, (std::vector<double>{200.0, 20.0}));
    const Rgba8 color = fromLch({55.0, 25.0, 60.0}, 90);
    const Lch turned = toLch(harmonized(color, hues, 1.0));
    EXPECT_NEAR(turned.h, 20.0, 1.0);
    EXPECT_NEAR(turned.c, 25.0, 0.7);
    EXPECT_NEAR(turned.l, 55.0, 0.5);
    EXPECT_NEAR(toLch(harmonized(color, hues, 0.5)).h, 40.0, 1.0);
    EXPECT_EQ(harmonized(color, hues, 1.0).a, 90);
    EXPECT_EQ(harmonized(color, hues, 0.0), color);
    EXPECT_EQ(harmonized({80, 80, 80, 255}, hues, 1.0), (Rgba8{80, 80, 80, 255}));
}

TEST(PaletteTools, AdjustmentReachesItsEnds)
{
    const Rgba8 color{180, 60, 70, 200};
    EXPECT_EQ(adjusted(color, {}), color);
    EXPECT_EQ(adjusted(color, {0.0, 0.0, 1.0}), (Rgba8{255, 255, 255, 200}));
    EXPECT_EQ(adjusted(color, {0.0, 0.0, -1.0}), (Rgba8{0, 0, 0, 200}));
    const Rgba8 grey = adjusted(color, {0.0, -1.0, 0.0});
    EXPECT_EQ(grey.r, grey.g);
    EXPECT_EQ(grey.g, grey.b);
    EXPECT_NEAR(toLab(grey).l, toLab(color).l, 0.5);
}

TEST(PaletteTools, RecoloringKeepsRealNames)
{
    Palette palette{"p", {{kWhite, "Ivory"}, {kBlack, toHex(kBlack)}}};
    recolor(palette, [](Rgba8) { return Rgba8{1, 2, 3, 255}; });
    EXPECT_EQ(names(palette), (std::vector<std::string>{"Ivory", "#010203"}));
    removeDuplicates(palette);
    EXPECT_EQ(names(palette), (std::vector<std::string>{"Ivory"}));
}

TEST(PaletteTools, ComparisonFindsNearestPairs)
{
    const Palette first{"a", {{{250, 0, 0, 255}, ""}, {{0, 0, 250, 255}, ""}, {kWhite, ""}}};
    const Palette second{"b", {{kWhite, ""}, {{0, 0, 255, 255}, ""}, {{255, 0, 0, 255}, ""}}};
    const std::vector<PalettePair> pairs = nearestPairs(first, second);
    ASSERT_EQ(pairs.size(), 3U);
    EXPECT_EQ(pairs[0].second, 2U);
    EXPECT_EQ(pairs[1].second, 1U);
    EXPECT_EQ(pairs[2].second, 0U);
    EXPECT_EQ(pairs[2].deltaE, 0.0);
    EXPECT_GT(pairs[0].deltaE, 0.0);
    EXPECT_TRUE(nearestPairs(first, {}).empty());
    EXPECT_TRUE(nearestPairs({}, second).empty());
}

TEST(PaletteTools, NamesSortByTheTurkishAlphabet)
{
    std::vector<std::string> names{"Zeytin", "\xC5\x9E" "arap", "beyaz", "\xC3\x87ivit", "Siyah", "Alt\xC4\xB1n", "cam", "\xC4\xB0pek"};
    std::sort(names.begin(), names.end(), [](const auto& a, const auto& b) { return nameSortKey(a) < nameSortKey(b); });
    EXPECT_EQ(names, (std::vector<std::string>{"Alt\xC4\xB1n", "beyaz", "cam", "\xC3\x87ivit", "\xC4\xB0pek", "Siyah",
                                               "\xC5\x9E" "arap", "Zeytin"}));
}

TEST(Quantize, FindsTheYarnsOfANoisyScan)
{
    using namespace loom;
    // Six yarns with noise and uneven light; brown covers one hundredth.
    const Rgba8 yarns[] = {{160, 42, 40, 255}, {28, 44, 80, 255}, {206, 160, 80, 255}, {232, 222, 200, 255}, {70, 100, 75, 255}, {105, 62, 38, 255}};
    const double shares[] = {0.30, 0.37, 0.10, 0.07, 0.15, 0.01};
    std::mt19937 random(7);
    std::normal_distribution<double> noise(0.0, 7.0);
    std::map<std::uint32_t, std::uint64_t> counts;
    for (std::size_t yarn = 0; yarn < 6; ++yarn) {
        for (int i = 0; i < static_cast<int>(200000 * shares[yarn]); ++i) {
            const double light = 0.93 + 0.12 * (i % 100) / 100.0;
            const auto value = [&](int v) { return static_cast<std::uint32_t>(std::clamp(v * light + noise(random), 0.0, 255.0)); };
            ++counts[value(yarns[yarn].r) << 16 | value(yarns[yarn].g) << 8 | value(yarns[yarn].b)];
        }
    }
    std::vector<ColorCount> colors;
    for (const auto& [key, pixels] : counts)
        colors.push_back({{static_cast<std::uint8_t>(key >> 16), static_cast<std::uint8_t>(key >> 8 & 0xFF), static_cast<std::uint8_t>(key & 0xFF), 255}, pixels});
    QuantizeRequest request;
    request.count = 6;
    request.method = QuantizeMethod::Distinct;
    const std::vector<Rgba8> found = quantize(colors, request);
    ASSERT_EQ(found.size(), 6U);
    for (const Rgba8 yarn : yarns) {
        const bool isThere = std::any_of(found.begin(), found.end(), [&](Rgba8 c) { return deltaE2000(toLab(c), toLab(yarn)) < 5.0; });
        EXPECT_TRUE(isThere) << toHex(yarn);
    }
    // Colours to be kept stay as they are and take what looks like them.
    request.locked = {{30, 40, 84, 255}};
    const std::vector<Rgba8> kept = quantize(colors, request);
    ASSERT_EQ(kept.size(), 6U);
    EXPECT_EQ(kept[0], request.locked[0]);
    EXPECT_EQ(std::count_if(kept.begin(), kept.end(), [&](Rgba8 c) { return deltaE2000(toLab(c), toLab(yarns[1])) < 8.0; }), 1);
}
