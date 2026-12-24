#include "colorways/LabConversion.h"
#include "colorways/ColorIndexMap.h"
#include "colorways/ColorVariations.h"
#include "colorways/Colorway.h"
#include "colorways/ColorwayExport.h"
#include "document/Document.h"
#include "rendering/Compositor.h"

#include <QDir>
#include <QFile>
#include <QImage>
#include <QTemporaryDir>

#include <gtest/gtest.h>

#include <algorithm>
#include <memory>
#include <set>

using namespace loom;
using namespace Qt::StringLiterals;

namespace {

constexpr Rgba8 kRed{200, 30, 40, 255};
constexpr Rgba8 kBlue{20, 60, 180, 255};
constexpr Rgba8 kGreen{10, 140, 60, 255};
constexpr Rgba8 kGold{220, 180, 40, 255};

Rgba8 withAlpha(Rgba8 color, std::uint8_t alpha)
{
    color.a = alpha;
    return color;
}

/// 300 x 200: red with a blue band of 10 rows that starts at row 50.
DocumentState bandDesign()
{
    DocumentState state = DocumentState::create({300, 200}, kRed);
    for (int y = 50; y < 60; ++y)
        state.layers[0].pixels.fillSpan(y, 0, 300, kBlue);
    return state;
}

void addLayer(DocumentState& state, float opacity, Rgba8 color, Rect area)
{
    Layer layer;
    layer.id = state.nextLayerId();
    layer.name = "Extra";
    layer.opacity = opacity;
    layer.pixels = TileGrid(state.size);
    for (int y = area.top(); y < area.bottom(); ++y)
        layer.pixels.fillSpan(y, area.left(), area.right(), color);
    state.layers.push_back(std::move(layer));
}

std::vector<Rgba8> flattened(const DocumentState& state)
{
    std::vector<Rgba8> pixels(static_cast<std::size_t>(state.size.area()));
    compositeStraight(state, Rect::fromSize(state.size), pixels.data(), state.size.width);
    return pixels;
}

std::vector<int> positions(int count)
{
    std::vector<int> result;
    for (int i = 0; i < count; ++i)
        result.push_back(i);
    return result;
}

} // namespace

// ---------------------------------------------------------------- colour maths

TEST(LabConversion, Ciede2000MatchesThePublishedTestData)
{
    using localcolor::Lab;
    // Sharma, Wu, Dalal: "The CIEDE2000 Color-Difference Formula", table 1.
    const struct { Lab a; Lab b; double difference; } cases[] = {
        {{50, 2.6772, -79.7751}, {50, 0, -82.7485}, 2.0425},
        {{50, 3.1571, -77.2803}, {50, 0, -82.7485}, 2.8615},
        {{50, -1.3802, -84.2814}, {50, 0, -82.7485}, 1.0000},
        {{50, 0, 0}, {50, -1, 2}, 2.3669},
        {{50, 2.4900, -0.0010}, {50, -2.4900, 0.0009}, 7.1792},
        {{50, 2.4900, -0.0010}, {50, -2.4900, 0.0011}, 7.2195},
        {{50, -0.0010, 2.4900}, {50, 0.0011, -2.4900}, 4.7461},
        {{50, 2.5, 0}, {50, 0, -2.5}, 4.3065},
        {{50, 2.5, 0}, {73, 25, -18}, 27.1492},
        {{50, 2.5, 0}, {61, -5, 29}, 22.8977},
        {{50, 2.5, 0}, {56, -27, -3}, 31.9030},
        {{50, 2.5, 0}, {58, 24, 15}, 19.4535},
        {{60.2574, -34.0099, 36.2677}, {60.4626, -34.1751, 39.4387}, 1.2644},
        {{61.2901, 3.7196, -5.3901}, {61.4292, 2.2480, -4.9620}, 1.8731},
        {{22.7233, 20.0904, -46.6940}, {23.0331, 14.9730, -42.5619}, 2.0373},
        {{90.8027, -2.0831, 1.4410}, {91.1528, -1.6435, 0.0447}, 1.4441},
        {{6.7747, -0.2908, -2.4247}, {5.8714, -0.0985, -2.2286}, 0.6377},
        {{2.0776, 0.0795, -1.1350}, {0.9033, -0.0636, -0.5514}, 0.9082},
    };
    for (const auto& c : cases) {
        EXPECT_NEAR(localcolor::ciede2000(c.a, c.b), c.difference, 0.00005);
        EXPECT_NEAR(localcolor::ciede2000(c.b, c.a), c.difference, 0.00005);
    }
}

TEST(LabConversion, LabRoundTripIsExactForEightBitColors)
{
    using namespace localcolor;
    for (int r = 0; r < 256; r += 15) {
        for (int g = 0; g < 256; g += 15) {
            for (int b = 0; b < 256; b += 15) {
                const Rgba8 color{static_cast<std::uint8_t>(r), static_cast<std::uint8_t>(g), static_cast<std::uint8_t>(b), 255};
                for (const White white : {White::D65, White::D50})
                    ASSERT_EQ(clampedSrgb(localcolor::toLab(color, white), white), color);
                ASSERT_EQ(reducedToSrgb(localcolor::toLab(color)), color);
            }
        }
    }
    const Lab white = localcolor::toLab(kWhite);
    EXPECT_NEAR(white.l, 100.0, 1e-9);
    EXPECT_NEAR(white.a, 0.0, 1e-9);
    EXPECT_NEAR(white.b, 0.0, 1e-9);
    const Lab red = localcolor::toLab({255, 0, 0, 255});
    EXPECT_NEAR(red.l, 53.24, 0.01);
    EXPECT_NEAR(red.a, 80.09, 0.02);
    EXPECT_NEAR(red.b, 67.20, 0.02);
}

// ------------------------------------------------------------------- ColorMap

TEST(ColorMap, ReplacesExactColorsAndLetsSoftEdgesFollow)
{
    const ColorMap map({{kRed, kGreen}, {kBlue, kBlue}, {kRed, kGold}, {withAlpha(kRed, 7), kWhite}});
    EXPECT_FALSE(map.isIdentity());
    EXPECT_EQ(map(kRed), kGreen); // the first entry counts
    EXPECT_EQ(map(kBlue), kBlue);
    EXPECT_EQ(map({201, 30, 40, 255}), (Rgba8{201, 30, 40, 255})); // no tolerance
    EXPECT_EQ(map(withAlpha(kRed, 128)), withAlpha(kGreen, 128));
    EXPECT_EQ(map(withAlpha(kRed, 7)), kWhite); // listed itself
    EXPECT_EQ(map(withAlpha(kRed, 0)), withAlpha(kRed, 0));

    EXPECT_TRUE(ColorMap().isIdentity());
    EXPECT_EQ(ColorMap()(kRed), kRed);
    EXPECT_TRUE(ColorMap({{kRed, kRed}}).isIdentity());
}

TEST(ColorMap, FindsEveryOneOfManyColors)
{
    std::vector<ColorMapping> mappings;
    for (int i = 0; i < 256; ++i)
        mappings.push_back({{static_cast<std::uint8_t>(i), 0, 0, 255}, {0, static_cast<std::uint8_t>(i), 0, 255}});
    const ColorMap map(mappings);
    for (const ColorMapping& mapping : mappings)
        EXPECT_EQ(map(mapping.from), mapping.to);
    EXPECT_EQ(map({5, 1, 0, 255}), (Rgba8{5, 1, 0, 255}));
}

// ---------------------------------------------------------------- recolouring

TEST(Recolor, SwapsColorsExactlyAndKeepsOtherTilesShared)
{
    const DocumentState before = bandDesign();
    const auto after = recolored(before, ColorMap({{kBlue, kGold}}));
    ASSERT_TRUE(after.ok());
    for (int y = 0; y < 200; ++y) {
        for (const int x : {0, 127, 128, 299})
            ASSERT_EQ(after.value().layers[0].pixels.pixel(x, y), y >= 50 && y < 60 ? kGold : kRed);
    }
    // The second row of tiles has no blue.
    EXPECT_EQ(after.value().layers[0].pixels.tileData({0, 1}), before.layers[0].pixels.tileData({0, 1}));
    EXPECT_NE(after.value().layers[0].pixels.tileData({0, 0}), before.layers[0].pixels.tileData({0, 0}));

    // Exchanging two colours does not map one after the other.
    const auto swapped = recolored(before, ColorMap({{kBlue, kRed}, {kRed, kBlue}}));
    EXPECT_EQ(swapped.value().layers[0].pixels.pixel(5, 55), kRed);
    EXPECT_EQ(swapped.value().layers[0].pixels.pixel(5, 5), kBlue);
}

TEST(Recolor, AFilledCanvasOfTheLargestSizeCostsAFewTiles)
{
    const DocumentState huge = DocumentState::create({kMaxCanvasDimension, kMaxCanvasDimension - 1}, kRed);
    const auto after = recolored(huge, ColorMap({{kRed, kGreen}}));
    ASSERT_TRUE(after.ok());
    EXPECT_EQ(after.value().layers[0].pixels.pixel(30000, 32766), kGreen);
    EXPECT_LE(after.value().layers[0].pixels.uniqueBytes(), 2 * kTileBytes);
}

TEST(Recolor, WhatLiesBeyondTheCanvasDoesNotCount)
{
    DocumentState state = DocumentState::create({100, 100}, kRed);
    auto tile = std::make_shared<Tile>(*state.layers[0].pixels.tile({0, 0}));
    tile->row(5)[120] = kBlue;
    state.layers[0].pixels.setTile({0, 0}, tile);
    const auto after = recolored(state, ColorMap({{kBlue, kGold}}));
    EXPECT_TRUE(compareStates(state, after.value()).isEmpty());
}

TEST(ApplyColorway, ChangesAllUnlockedLayersInOneUndoStep)
{
    OperationRegistry registry;
    registerColorwayOperations(registry);
    DocumentState state = bandDesign();
    addLayer(state, 1.0F, kBlue, {0, 0, 10, 10});
    addLayer(state, 1.0F, kBlue, {20, 0, 10, 10});
    state.layers[1].locked = true;
    state.layers[2].visible = false;
    Document document(state);

    ParamSet parameters;
    parameters.setColors("from", {kBlue});
    parameters.setColors("to", {kGold});
    const auto next = registry.run("colorway.apply", document.snapshot(), parameters);
    ASSERT_TRUE(next.ok()) << next.error().message;
    ASSERT_TRUE(document.apply(next.value(), "Apply Colourway"));
    EXPECT_EQ(document.state().layers[0].pixels.pixel(5, 55), kGold);
    EXPECT_EQ(document.state().layers[1].pixels.pixel(5, 5), kBlue);
    EXPECT_EQ(document.state().layers[2].pixels.pixel(25, 5), kGold);
    EXPECT_TRUE(document.undo());
    EXPECT_EQ(document.state().layers[0].pixels.pixel(5, 55), kBlue);

    Colorway colorway;
    colorway.mappings = {{kBlue, kGold}};
    const auto withLocked = registry.run("colorway.apply", state, colorwayParameters(colorway, true));
    ASSERT_TRUE(withLocked.ok()) << withLocked.error().message;
    EXPECT_EQ(withLocked.value().layers[1].pixels.pixel(5, 5), kGold);
}

TEST(ApplyColorway, RespectsTheSelectionWithoutMixingColors)
{
    OperationRegistry registry;
    registerColorwayOperations(registry);
    DocumentState state = DocumentState::create({300, 200}, kRed);
    MaskGrid mask(state.size);
    for (int y = 0; y < 128; ++y)
        mask.fillSpan(y, 128, 256, 255); // one whole tile
    mask.setPixel(10, 10, 128);
    mask.setPixel(11, 10, 127);
    state.selection = std::make_shared<const MaskGrid>(mask);
    ParamSet parameters;
    parameters.setColors("from", {kRed});
    parameters.setColors("to", {kGreen});
    const auto after = registry.run("colorway.apply", state, parameters);
    ASSERT_TRUE(after.ok());
    const TileGrid& pixels = after.value().layers[0].pixels;
    EXPECT_EQ(pixels.pixel(128, 0), kGreen);
    EXPECT_EQ(pixels.pixel(255, 127), kGreen);
    EXPECT_EQ(pixels.pixel(127, 0), kRed);
    EXPECT_EQ(pixels.pixel(256, 0), kRed);
    EXPECT_EQ(pixels.pixel(128, 128), kRed);
    EXPECT_EQ(pixels.pixel(10, 10), kGreen);
    EXPECT_EQ(pixels.pixel(11, 10), kRed);
}

TEST(ApplyColorway, RefusesUnclearLists)
{
    OperationRegistry registry;
    registerColorwayOperations(registry);
    const auto run = [&](const std::vector<Rgba8>& from, const std::vector<Rgba8>& to) {
        ParamSet parameters;
        parameters.setColors("from", from);
        parameters.setColors("to", to);
        return registry.run("colorway.apply", bandDesign(), parameters);
    };
    EXPECT_FALSE(run({kRed, kBlue}, {kGreen}).ok());
    EXPECT_FALSE(run({kRed, kRed}, {kGreen, kGold}).ok());
    EXPECT_FALSE(run(std::vector<Rgba8>(257, kRed), std::vector<Rgba8>(257, kBlue)).ok());
    EXPECT_TRUE(run({}, {}).ok());

    OperationContext cancelled;
    cancelled.cancelled = [] { return true; };
    const auto result = recolored(bandDesign(), ColorMap({{kRed, kBlue}}), {}, cancelled);
    ASSERT_FALSE(result.ok());
    EXPECT_EQ(result.error().code, ErrorCode::Cancelled);
}

// ------------------------------------------------------------ design's colours

TEST(DesignColors, CountsPixelsOnTheCanvasOnly)
{
    DocumentState state = bandDesign();
    addLayer(state, 0.5F, withAlpha(kBlue, 90), {0, 0, 7, 1});
    const auto found = designColors(state);
    ASSERT_TRUE(found.ok());
    EXPECT_EQ(found.value().distinct, 2U);
    ASSERT_EQ(found.value().colors.size(), 2U);
    EXPECT_EQ(found.value().colors[0], (DesignColor{kRed, 300 * 190}));
    EXPECT_EQ(found.value().colors[1], (DesignColor{kBlue, 300 * 10 + 7})); // soft edges count as their colour

    const auto first = designColors(state, 1);
    EXPECT_EQ(first.value().colors.size(), 1U);
    EXPECT_EQ(first.value().distinct, 2U);
    EXPECT_TRUE(designColors(DocumentState::create({5, 5}, kTransparent)).value().colors.empty());
}

TEST(Colorway, NamesIdsAndUnchangedLists)
{
    DocumentState state = bandDesign();
    EXPECT_EQ(nextColorwayId(state), 1U);
    state.colorways.push_back({1, "Autumn", {}, {}});
    state.colorways.push_back({0xFFFFFFFFFFFFFFFFULL, "Autumn 2", {}, {}});
    EXPECT_EQ(nextColorwayId(state), 3U);
    EXPECT_EQ(freeColorwayName(state, "Autumn"), "Autumn 3");
    EXPECT_EQ(freeColorwayName(state, "Winter"), "Winter");
    EXPECT_EQ(findColorway(state, 2), nullptr);

    const Colorway colorway = unchangedColorway({kRed, kTransparent, kBlue, kRed}, "New");
    EXPECT_EQ(colorway.mappings, (std::vector<ColorMapping>{{kRed, kRed}, {kBlue, kBlue}}));
    std::vector<Rgba8> many;
    for (int i = 0; i < 300; ++i)
        many.push_back({static_cast<std::uint8_t>(i % 256), static_cast<std::uint8_t>(i / 256), 0, 255});
    EXPECT_EQ(unchangedColorway(many, "Many").mappings.size(), kMaxColorwayColors);
}

// ------------------------------------------------------------------ index map

TEST(ColorIndexMap, ShowsExactlyWhatRecoloringTheDesignShows)
{
    DocumentState state = bandDesign();
    state.groups.push_back({9, "Group", true, false, 0.7F});
    addLayer(state, 0.6F, kGreen, {30, 40, 100, 40});
    addLayer(state, 1.0F, withAlpha(kBlue, 100), {90, 20, 150, 60});
    addLayer(state, 1.0F, kBlack, {0, 0, 300, 5});
    state.layers[1].group = 9;
    state.layers[3].visible = false;
    ASSERT_TRUE(isValidState(state));

    const ColorIndexMap map(state, positions(300), positions(200));
    for (const ColorMap& colors : {ColorMap(), ColorMap({{kRed, kGold}, {kBlue, kGreen}, {kGreen, kWhite}})}) {
        const std::vector<Rgba8> table = map.colors(colors);
        const std::vector<Rgba8> expected = flattened(recolored(state, colors).value());
        for (int y = 0; y < 200; ++y) {
            for (int x = 0; x < 300; ++x)
                ASSERT_EQ(table[map.row(y)[x]], expected[static_cast<std::size_t>(y * 300 + x)]) << x << ' ' << y;
        }
    }
}

TEST(ColorIndexMap, AColourwayMayMakeCoveringPixelsTranslucent)
{
    DocumentState state = DocumentState::create({40, 30}, kRed);
    addLayer(state, 1.0F, kBlue, {0, 0, 20, 30});
    const std::vector<ColorMapping> mappings{{kBlue, withAlpha(kGreen, 128)}};
    state.colorways.push_back({1, "Sheer", "", mappings});
    const ColorIndexMap map(state, positions(40), positions(30));
    const std::vector<Rgba8> table = map.colors(ColorMap(mappings));
    const std::vector<Rgba8> expected = flattened(recolored(state, ColorMap(mappings)).value());
    EXPECT_EQ(table[map.row(3)[3]], expected[3 * 40 + 3]);
    EXPECT_EQ(table[map.row(3)[30]], kRed);
}

TEST(ColorIndexMap, SamplesOutsideTheCanvasAreTransparent)
{
    const DocumentState state = DocumentState::create({4, 2}, kRed);
    const ColorIndexMap map(state, {-1, 0, 3, 4}, {1, 2});
    EXPECT_EQ(map.row(0)[0], ColorIndexMap::kOutside);
    EXPECT_EQ(map.row(0)[1], map.row(0)[2]);
    EXPECT_EQ(map.row(0)[3], ColorIndexMap::kOutside);
    EXPECT_EQ(map.row(1)[1], ColorIndexMap::kOutside);
    std::vector<Rgba8> out(2);
    paintIndexMap(map, map.colors({}), 2, out.data(), 2);
    EXPECT_EQ(out[0], (Rgba8{50, 8, 10, 64})); // one of four samples, premultiplied
    EXPECT_EQ(out[1], (Rgba8{50, 8, 10, 64}));

    const ColorIndexMap nothing(state, {-5}, {-5});
    EXPECT_TRUE(nothing.colors({}).empty());
    EXPECT_EQ(evenSamples(4, 2, 1), (std::vector<int>{1, 3}));
    EXPECT_EQ(evenSamples(2, 4, 1), (std::vector<int>{0, 0, 1, 1}));
}

TEST(ColorIndexMap, HandlesManyDistinctColors)
{
    DocumentState state = DocumentState::create({256, 256}, kWhite);
    for (int y = 0; y < 256; ++y) {
        for (int x = 0; x < 256; ++x)
            state.layers[0].pixels.setPixel(x, y, {static_cast<std::uint8_t>(x), static_cast<std::uint8_t>(y), 7, 255});
    }
    const ColorIndexMap map(state, positions(256), positions(256));
    const std::vector<Rgba8> table = map.colors({});
    EXPECT_EQ(table.size(), 65536U);
    for (int y = 0; y < 256; ++y) {
        for (int x = 0; x < 256; ++x)
            ASSERT_EQ(table[map.row(y)[x]], state.layers[0].pixels.pixel(x, y));
    }
}

// ----------------------------------------------------------------- variations

TEST(ColorVariations, AreRepeatableAndDifferent)
{
    const std::vector<ColorMapping> base{{kRed, kRed}, {kBlue, kBlue}, {kGold, kGold}, {kGreen, kGreen}, {kWhite, kWhite}};
    for (const VariationMethod method : {VariationMethod::RotateHue, VariationMethod::ChangeTone, VariationMethod::Permute,
                                         VariationMethod::MatchLightness}) {
        VariationSettings settings;
        settings.method = method;
        settings.count = 6;
        settings.seed = 42;
        for (int i = 0; i < 20; ++i)
            settings.source.push_back({static_cast<std::uint8_t>(i * 12), static_cast<std::uint8_t>(i * 10), 60, 255});
        const auto first = generateVariations(base, settings);
        ASSERT_TRUE(first.ok()) << first.error().message;
        ASSERT_EQ(first.value().size(), 6U);
        EXPECT_EQ(generateVariations(base, settings).value(), first.value());
        settings.seed = 43;
        EXPECT_NE(generateVariations(base, settings).value(), first.value());
        for (std::size_t i = 0; i < first.value().size(); ++i) {
            EXPECT_NE(first.value()[i], base);
            for (std::size_t c = 0; c < base.size(); ++c)
                EXPECT_EQ(first.value()[i][c].from, base[c].from);
            for (std::size_t j = 0; j < i; ++j)
                EXPECT_NE(first.value()[i], first.value()[j]);
        }
    }
}

TEST(ColorVariations, HueRotationKeepsLightnessGreysAndOpacity)
{
    const std::vector<ColorMapping> base{{kRed, withAlpha(kRed, 90)}, {kBlack, kBlack}, {kWhite, {128, 128, 128, 255}}};
    VariationSettings settings;
    settings.count = 5;
    const auto results = generateVariations(base, settings);
    ASSERT_TRUE(results.ok());
    for (const auto& result : results.value()) {
        EXPECT_NEAR(localcolor::toLab(result[0].to).l, localcolor::toLab(kRed).l, 0.5);
        EXPECT_EQ(result[0].to.a, 90);
        EXPECT_EQ(result[1].to, kBlack);
        EXPECT_EQ(result[2].to, (Rgba8{128, 128, 128, 255}));
    }
    EXPECT_FALSE(generateVariations({{kRed, kBlack}}, settings).ok()); // only grey
}

TEST(ColorVariations, PermutationUsesTheSameColorsAndStopsWhenAllAreFound)
{
    VariationSettings settings;
    settings.method = VariationMethod::Permute;
    settings.count = 10;
    const auto two = generateVariations({{kRed, kRed}, {kBlue, kBlue}}, settings);
    ASSERT_TRUE(two.ok());
    EXPECT_EQ(two.value(), (std::vector<std::vector<ColorMapping>>{{{kRed, kBlue}, {kBlue, kRed}}}));
    const auto three = generateVariations({{kRed, kRed}, {kBlue, kBlue}, {kGold, kGold}}, settings);
    EXPECT_EQ(three.value().size(), 5U);
    EXPECT_FALSE(generateVariations({{kRed, kGold}, {kBlue, kGold}}, settings).ok());
}

TEST(ColorVariations, MatchingKeepsTheOrderOfLightness)
{
    VariationSettings settings;
    settings.method = VariationMethod::MatchLightness;
    settings.count = 1;
    const Rgba8 dark{30, 0, 0, 255};
    const Rgba8 middle{0, 120, 0, 255};
    const Rgba8 light{200, 200, 255, 255};
    settings.source = {light, dark, middle};
    const auto result = generateVariations({{kWhite, kWhite}, {kBlack, kBlack}, {kRed, kRed}}, settings);
    ASSERT_TRUE(result.ok());
    EXPECT_EQ(result.value()[0], (std::vector<ColorMapping>{{kWhite, light}, {kBlack, dark}, {kRed, middle}}));
    settings.source.clear();
    EXPECT_FALSE(generateVariations({{kWhite, kWhite}}, settings).ok());
}

TEST(ColorVariations, ToneKeepsColorsWithinTheStrength)
{
    VariationSettings settings;
    settings.method = VariationMethod::ChangeTone;
    settings.strength = 0.0;
    EXPECT_FALSE(generateVariations({{kRed, kRed}}, settings).ok()); // nothing would change
    settings.strength = 1.0;
    settings.count = 8;
    const auto results = generateVariations({{kRed, kRed}, {kWhite, kWhite}, {kBlack, kBlack}}, settings);
    ASSERT_TRUE(results.ok());
    std::set<bool> lighter;
    for (const auto& result : results.value()) {
        EXPECT_EQ(result[1].to, kWhite);
        EXPECT_EQ(result[2].to, kBlack);
        lighter.insert(localcolor::toLab(result[0].to).l > localcolor::toLab(kRed).l);
    }
    EXPECT_EQ(lighter.size(), 2U);
    settings.strength = 1.5;
    EXPECT_FALSE(generateVariations({{kRed, kRed}}, settings).ok());
    settings.strength = 0.5;
    settings.count = 0;
    EXPECT_FALSE(generateVariations({{kRed, kRed}}, settings).ok());
}

// --------------------------------------------------------------------- export

namespace {

ColorwayExport exportRequest(const QString& directory)
{
    ColorwayExport request;
    request.state = bandDesign();
    request.state.colorways.push_back({4, "Night/Day", {}, {{kRed, kBlue}, {kBlue, kGold}}});
    request.state.colorways.push_back({5, "night_day", {}, {{kRed, kGreen}}});
    request.colorways = {5, 4};
    request.originalName = u"Original"_s;
    request.directory = directory;
    request.baseName = u"Kilim: 3?"_s;
    request.contactSheetName = u"colourways"_s;
    request.thumbnailSize = 150;
    return request;
}

} // namespace

TEST(ColorwayExport, WritesExactPicturesUnderSafeNames)
{
    const QTemporaryDir directory;
    const ColorwayExport request = exportRequest(directory.path());
    const QStringList files = colorwayFiles(request);
    const QDir folder(directory.path());
    EXPECT_EQ(files, (QStringList{folder.filePath(u"Kilim_ 3_ - Original.png"_s),
                                  folder.filePath(u"Kilim_ 3_ - night_day.png"_s),
                                  folder.filePath(u"Kilim_ 3_ - Night_Day (2).png"_s),
                                  folder.filePath(u"Kilim_ 3_ - colourways.png"_s)}));
    std::vector<double> progress;
    OperationContext context;
    context.progress = [&](double fraction) { progress.push_back(fraction); };
    const Status status = exportColorways(request, context);
    ASSERT_TRUE(status.ok()) << status.error().message;
    EXPECT_EQ(progress, (std::vector<double>{0.25, 0.5, 0.75, 1.0}));

    const auto pixel = [&](int file, int x, int y) { return QImage(files[file]).pixelColor(x, y); };
    EXPECT_EQ(QImage(files[0]).size(), QSize(300, 200));
    EXPECT_EQ(pixel(0, 9, 9), QColor(kRed.r, kRed.g, kRed.b));
    EXPECT_EQ(pixel(1, 9, 9), QColor(kGreen.r, kGreen.g, kGreen.b));
    EXPECT_EQ(pixel(1, 9, 55), QColor(kBlue.r, kBlue.g, kBlue.b));
    EXPECT_EQ(pixel(2, 9, 55), QColor(kGold.r, kGold.g, kGold.b));
    EXPECT_FALSE(QImage(files[3]).isNull());
    EXPECT_EQ(QDir(directory.path()).entryList(QDir::Files).size(), 4);
}

TEST(ColorwayExport, ContactSheetShowsEveryColorwayInExactColors)
{
    ColorwayExport request = exportRequest({});
    const auto sheet = colorwayContactSheet(request);
    ASSERT_TRUE(sheet.ok()) << sheet.error().message;
    std::set<QRgb> colors;
    for (int y = 0; y < sheet.value().height(); ++y) {
        for (int x = 0; x < sheet.value().width(); ++x)
            colors.insert(sheet.value().pixel(x, y));
    }
    for (const Rgba8 color : {kRed, kBlue, kGreen, kGold})
        EXPECT_TRUE(colors.contains(qRgb(color.r, color.g, color.b)));
    request.thumbnailSize = 10;
    EXPECT_FALSE(colorwayContactSheet(request).ok());
}

TEST(ColorwayExport, ReportsProblems)
{
    const QTemporaryDir directory;
    ColorwayExport request = exportRequest(directory.filePath(u"missing"_s));
    const Status missing = exportColorways(request);
    ASSERT_FALSE(missing.ok());
    EXPECT_EQ(missing.error().code, ErrorCode::WriteFailed);

    request.directory = directory.path();
    OperationContext context;
    context.cancelled = [] { return true; };
    EXPECT_EQ(exportColorways(request, context).error().code, ErrorCode::Cancelled);
    EXPECT_TRUE(QDir(directory.path()).entryList(QDir::Files).isEmpty());

    request.includeOriginal = false;
    request.colorways = {99};
    EXPECT_FALSE(exportColorways(request).ok());
}
