// Counting colours, replacing them and reducing their number.

#include "color_operations/ColorCounting.h"
#include "color_operations/ColorOperations.h"
#include "color_operations/ColorReduction.h"
#include "color_operations/ColorTable.h"
#include "color_operations/PixelRemap.h"

#include "TestImages.h"
#include "colors/ColorScience.h"
#include "document/Document.h"
#include "rendering/Compositor.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <map>
#include <memory>
#include <numeric>
#include <random>
#include <string>
#include <utility>
#include <vector>

using namespace loom;

namespace {

constexpr Rgba8 kRed{200, 10, 20, 255};
constexpr Rgba8 kBlue{10, 20, 200, 255};
constexpr Rgba8 kGreen{10, 150, 30, 255};

const OperationRegistry& registry()
{
    static const OperationRegistry instance = [] {
        OperationRegistry r;
        registerColorOperations(r);
        return r;
    }();
    return instance;
}

Result<DocumentState> run(const char* id, const DocumentState& state, const ParamSet& parameters)
{
    return registry().run(id, state, parameters);
}

std::shared_ptr<const MaskGrid> maskOf(Size size, const Rect& rect, std::uint8_t coverage = 255)
{
    auto mask = std::make_shared<MaskGrid>(size);
    for (int y = rect.top(); y < rect.bottom(); ++y)
        mask->fillSpan(y, rect.left(), rect.right(), coverage);
    return mask;
}

void fillRect(TileGrid& grid, const Rect& rect, Rgba8 color)
{
    for (int y = rect.top(); y < rect.bottom(); ++y)
        grid.fillSpan(y, rect.left(), rect.right(), color);
}

/// Colours of one layer, counted the slow way.
std::map<std::string, std::uint64_t> colorsOf(const TileGrid& grid)
{
    std::map<std::string, std::uint64_t> result;
    for (int y = 0; y < grid.size().height; ++y) {
        for (int x = 0; x < grid.size().width; ++x) {
            const Rgba8 pixel = grid.pixel(x, y);
            ++result[pixel.a == 0 ? "transparent" : toHex(pixel)];
        }
    }
    return result;
}

std::map<std::string, std::uint64_t> asMap(const ColorCounts& counts)
{
    std::map<std::string, std::uint64_t> result;
    for (const ColorCount& entry : counts.colors)
        result[toHex(entry.color)] = entry.pixels;
    if (counts.transparent > 0)
        result["transparent"] = counts.transparent;
    return result;
}

/// A smooth picture with thousands of colours.
DocumentState gradient(Size size)
{
    DocumentState state = DocumentState::create(size, kTransparent);
    for (int y = 0; y < size.height; ++y) {
        for (int x = 0; x < size.width; ++x) {
            state.layers[0].pixels.setPixel(x, y, {static_cast<std::uint8_t>(x * 255 / size.width),
                                                   static_cast<std::uint8_t>(y * 255 / size.height),
                                                   static_cast<std::uint8_t>((x + y) % 97), 255});
        }
    }
    return state;
}

} // namespace

TEST(ColorTable, BehavesLikeAMap)
{
    ColorTable<int> table;
    std::map<std::string, int> expected;
    std::mt19937 random(1);
    for (int i = 0; i < 20000; ++i) {
        const Rgba8 color{static_cast<std::uint8_t>(random() % 40), static_cast<std::uint8_t>(random() % 40),
                          static_cast<std::uint8_t>(random() % 7), static_cast<std::uint8_t>(1 + random() % 255)};
        ++table[color];
        ++expected[toHex(color)];
    }
    EXPECT_EQ(table.size(), expected.size());
    std::size_t visited = 0;
    table.forEach([&](Rgba8 color, int count) {
        ++visited;
        EXPECT_EQ(count, expected.at(toHex(color)));
        EXPECT_EQ(*table.find(color), count);
    });
    EXPECT_EQ(visited, expected.size());
    EXPECT_FALSE(table.find({255, 255, 255, 255}));
    table.clear();
    EXPECT_EQ(table.size(), 0U);
    EXPECT_FALSE(table.find({1, 1, 1, 255}));
}

TEST(ColorCounting, CountsTheFlattenedDesignExactly)
{
    const DocumentState state = test::noisyDesign({301, 270});
    const Result<ColorCounts> counts = countColors(state, CountedPixels::Design);
    ASSERT_TRUE(counts);
    TileGrid flattened(state.size);
    std::vector<Rgba8> pixels(static_cast<std::size_t>(state.size.area()));
    compositeStraight(state, Rect::fromSize(state.size), pixels.data(), state.size.width);
    flattened.writeRect(Rect::fromSize(state.size), pixels.data(), state.size.width);
    EXPECT_EQ(asMap(counts.value()), colorsOf(flattened));
    EXPECT_EQ(counts.value().total(), static_cast<std::uint64_t>(state.size.area()));
    EXPECT_TRUE(std::is_sorted(counts.value().colors.begin(), counts.value().colors.end(),
                               [](const ColorCount& x, const ColorCount& y) { return x.pixels > y.pixels; }));
}

TEST(ColorCounting, CountsLayersAndSelections)
{
    DocumentState state = test::noisyDesign({301, 270});
    EXPECT_EQ(asMap(countColors(state, CountedPixels::Layer).value()), colorsOf(state.layers[1].pixels));
    state.activeLayer = 1;
    state.layers[0].visible = false;
    EXPECT_EQ(asMap(countColors(state, CountedPixels::Layer).value()), colorsOf(state.layers[0].pixels));

    DocumentState flat = DocumentState::create({300, 300}, kWhite);
    fillRect(flat.layers[0].pixels, {100, 100, 60, 60}, kRed);
    EXPECT_EQ(countColors(flat, CountedPixels::Selection).value().total(), 90000U) << "nothing selected: everything";
    auto mask = std::make_shared<MaskGrid>(*maskOf(flat.size, {120, 120, 100, 10}));
    mask->fillSpan(200, 0, 50, 127); // less than half selected
    mask->fillSpan(201, 0, 50, 128);
    flat.selection = mask;
    const ColorCounts counts = countColors(flat, CountedPixels::Selection).value();
    EXPECT_EQ(counts.colors, (std::vector<ColorCount>{{kWhite, 650}, {kRed, 400}}));
    EXPECT_EQ(countColors(flat, CountedPixels::Design).value().total(), 90000U);
}

TEST(ColorCounting, LargeGroundsCostNoTime)
{
    DocumentState state = DocumentState::create({32768, 32768}, kWhite);
    state.layers[0].pixels.setPixel(5, 5, kRed);
    std::atomic<int> reports{0};
    OperationContext context;
    context.progress = [&](double) { ++reports; };
    const ColorCounts counts = countColors(state, CountedPixels::Design, context).value();
    EXPECT_EQ(counts.colors, (std::vector<ColorCount>{{kWhite, (std::uint64_t{1} << 30) - 1}, {kRed, 1}}));
    EXPECT_LT(reports, 10) << "each shared tile is counted once";
}

TEST(ColorCounting, StatisticsAddUp)
{
    DocumentState state = DocumentState::create({200, 100}, kWhite);
    fillRect(state.layers[0].pixels, {0, 0, 50, 100}, kRed);
    fillRect(state.layers[0].pixels, {50, 0, 1, 10}, kTransparent);
    const ColorStatistics statistics = analyzeColors(state, CountedPixels::Design).value();
    EXPECT_EQ(statistics.counts.transparent, 10U);
    EXPECT_EQ(statistics.counts.colored, 19990U);
    EXPECT_EQ(statistics.red[200], 5000U);
    EXPECT_EQ(statistics.green[255], 14990U);
    EXPECT_EQ(statistics.lightness[100], 14990U);
    EXPECT_EQ(std::accumulate(statistics.lightness.begin(), statistics.lightness.end(), std::uint64_t{0}), 19990U);
    EXPECT_EQ(statistics.dominant, (std::vector<ColorCount>{{kWhite, 14990}, {kRed, 5000}}));

    const DocumentState noisy = test::noisyDesign({200, 200});
    const ColorStatistics many = analyzeColors(noisy, CountedPixels::Design).value();
    EXPECT_EQ(many.dominant.size(), kDominantColors);
    std::uint64_t grouped = 0;
    for (const ColorCount& entry : many.dominant)
        grouped += entry.pixels;
    EXPECT_EQ(grouped, many.counts.colored);
}

TEST(ColorCounting, CanBeCancelled)
{
    OperationContext context;
    context.cancelled = [] { return true; };
    const Result<ColorStatistics> result = analyzeColors(test::noisyDesign({200, 200}), CountedPixels::Design, context);
    ASSERT_FALSE(result);
    EXPECT_EQ(result.error().code, ErrorCode::Cancelled);
}

TEST(ReplaceColor, ExactReplacementTouchesNothingElse)
{
    DocumentState state = DocumentState::create({600, 300}, kWhite);
    fillRect(state.layers[0].pixels, {130, 10, 100, 100}, kRed);
    state.layers[0].pixels.setPixel(400, 200, {201, 10, 20, 255});
    const Result<DocumentState> result = run("colors.replace", state, {{"from", toHex(kRed)}, {"to", toHex(kBlue)}});
    ASSERT_TRUE(result);
    const TileGrid& after = result.value().layers[0].pixels;
    EXPECT_EQ(colorsOf(after), (std::map<std::string, std::uint64_t>{
                                   {toHex(kWhite), 169999}, {toHex(kBlue), 10000}, {"#C90A14", 1}}));
    EXPECT_EQ(after.tile({0, 0}), state.layers[0].pixels.tile({0, 0})) << "unchanged tiles stay shared";
    EXPECT_EQ(after.tile({3, 1}), state.layers[0].pixels.tile({3, 1}));
}

TEST(ReplaceColor, NothingToReplaceIsNoChange)
{
    Document document(DocumentState::create({300, 300}, kWhite));
    Result<DocumentState> result = run("colors.replace", document.state(), {{"from", toHex(kRed)}, {"to", toHex(kBlue)}});
    ASSERT_TRUE(result);
    EXPECT_FALSE(document.apply(std::move(result).value(), "Replace"));
}

TEST(ReplaceColor, UndoRestoresThePixels)
{
    Document document(DocumentState::create({300, 300}, kWhite));
    ASSERT_TRUE(document.apply(run("colors.replace", document.state(), {{"from", toHex(kWhite)}, {"to", toHex(kBlue)}}).value(), "x"));
    EXPECT_EQ(document.state().layers[0].pixels.pixel(299, 299), kBlue);
    document.undo();
    EXPECT_EQ(document.state().layers[0].pixels.pixel(299, 299), kWhite);
}

TEST(ReplaceColor, ToleranceIsCiede2000)
{
    DocumentState state = DocumentState::create({3, 1}, kRed);
    const Rgba8 near{204, 12, 22, 255};
    const Rgba8 far{230, 60, 40, 255};
    state.layers[0].pixels.setPixel(1, 0, near);
    state.layers[0].pixels.setPixel(2, 0, far);
    const double nearDistance = deltaE2000(toLab(kRed), toLab(near));
    const auto replaced = [&](double tolerance) {
        const DocumentState after
            = run("colors.replace", state, {{"from", toHex(kRed)}, {"to", toHex(kBlue)}, {"tolerance", tolerance}}).value();
        return colorsOf(after.layers[0].pixels)[toHex(kBlue)];
    };
    EXPECT_EQ(replaced(0.0), 1U);
    EXPECT_EQ(replaced(nearDistance * 0.9), 1U);
    EXPECT_EQ(replaced(nearDistance * 1.1), 2U);
    EXPECT_EQ(replaced(50.0), 3U);
}

TEST(ReplaceColor, TransparencyIsHandledSanely)
{
    DocumentState state = DocumentState::create({4, 1}, kTransparent);
    TileGrid& pixels = state.layers[0].pixels;
    pixels.setPixel(0, 0, kRed);
    pixels.setPixel(1, 0, {200, 10, 20, 100});
    pixels.setPixel(2, 0, {200, 10, 20, 50});
    const auto row = [](const DocumentState& s) {
        std::vector<Rgba8> r(4);
        s.layers[0].pixels.readRect({0, 0, 4, 1}, r.data(), 4);
        return r;
    };
    EXPECT_EQ(row(run("colors.replace", state, {{"from", toHex(kRed)}, {"to", toHex(kBlue)}}).value()),
              (std::vector<Rgba8>{kBlue, {10, 20, 200, 100}, {10, 20, 200, 50}, kTransparent}));
    EXPECT_EQ(row(run("colors.replace", state, {{"from", "#C80A1464"}, {"to", toHex(kBlue)}}).value()),
              (std::vector<Rgba8>{kRed, kBlue, {200, 10, 20, 50}, kTransparent}));
    EXPECT_EQ(row(run("colors.replace", state, {{"from", "#00000000"}, {"to", toHex(kBlue)}}).value()),
              (std::vector<Rgba8>{kRed, {200, 10, 20, 100}, {200, 10, 20, 50}, kBlue}));
    EXPECT_EQ(row(run("colors.replace", state, {{"from", toHex(kRed)}, {"to", "#00000000"}}).value()),
              (std::vector<Rgba8>(4, kTransparent)));
}

TEST(ReplaceColor, FillingAHugeEmptyLayerTakesOneTile)
{
    const DocumentState state = DocumentState::create({32768, 32768}, kTransparent);
    const DocumentState after = run("colors.replace", state, {{"from", "#00000000"}, {"to", toHex(kBlue)}}).value();
    EXPECT_EQ(after.layers[0].pixels.pixel(32767, 32767), kBlue);
    EXPECT_EQ(after.layers[0].pixels.uniqueBytes(), kTileBytes);
}

TEST(ReplaceColor, StaysInsideTheSelectionWithoutMixing)
{
    DocumentState state = DocumentState::create({300, 40}, kWhite);
    auto mask = std::make_shared<MaskGrid>(*maskOf(state.size, {100, 5, 80, 10}));
    mask->fillSpan(20, 0, 300, 127);
    mask->fillSpan(21, 0, 300, 128);
    state.selection = mask;
    const DocumentState after = run("colors.replace", state, {{"from", toHex(kWhite)}, {"to", toHex(kRed)}}).value();
    for (int y = 0; y < 40; ++y) {
        for (int x = 0; x < 300; ++x) {
            const bool selected = Rect{100, 5, 80, 10}.contains(Point{x, y}) || y == 21;
            ASSERT_EQ(after.layers[0].pixels.pixel(x, y), selected ? kRed : kWhite);
        }
    }
}

TEST(ReplaceColor, ChoosesLayers)
{
    DocumentState state = DocumentState::create({20, 20}, kWhite);
    for (LayerId id = 2; id <= 4; ++id) {
        Layer layer = state.layers[0];
        layer.id = id;
        state.layers.push_back(layer);
    }
    state.layers[1].visible = false;
    state.layers[2].locked = true;
    ParamSet p{{"from", toHex(kWhite)}, {"to", toHex(kRed)}};
    const auto first = [](const DocumentState& s, std::size_t layer) { return s.layers[layer].pixels.pixel(0, 0); };
    const DocumentState one = run("colors.replace", state, p).value();
    EXPECT_EQ(first(one, 0), kRed);
    EXPECT_EQ(first(one, 3), kWhite);
    p.set("layers", "all");
    const DocumentState all = run("colors.replace", state, p).value();
    EXPECT_EQ(first(all, 0), kRed);
    EXPECT_EQ(first(all, 1), kWhite);
    EXPECT_EQ(first(all, 2), kWhite);
    EXPECT_EQ(first(all, 3), kRed);

    state.activeLayer = 3;
    p.set("layers", "active");
    EXPECT_FALSE(run("colors.replace", state, p)) << "locked";
    state.layers[0].locked = state.layers[3].locked = true;
    p.set("layers", "all");
    EXPECT_FALSE(run("colors.replace", state, p));
}

TEST(ReplaceColor, SeveralAtOnceAndSwapping)
{
    DocumentState state = DocumentState::create({3, 1}, kRed);
    state.layers[0].pixels.setPixel(1, 0, kBlue);
    state.layers[0].pixels.setPixel(2, 0, kGreen);
    ParamSet p;
    p.setColors("from", {kRed, kBlue, kGreen});
    p.setColors("to", {kBlue, kGreen, kRed});
    const TileGrid turned = run("colors.replaceSeveral", state, p).value().layers[0].pixels;
    EXPECT_EQ(turned.pixel(0, 0), kBlue);
    EXPECT_EQ(turned.pixel(1, 0), kGreen);
    EXPECT_EQ(turned.pixel(2, 0), kRed);
    p.setColors("to", {kBlue});
    EXPECT_FALSE(run("colors.replaceSeveral", state, p));

    const TileGrid swapped
        = run("colors.swap", state, {{"first", toHex(kRed)}, {"second", toHex(kGreen)}}).value().layers[0].pixels;
    EXPECT_EQ(swapped.pixel(0, 0), kGreen);
    EXPECT_EQ(swapped.pixel(1, 0), kBlue);
    EXPECT_EQ(swapped.pixel(2, 0), kRed);
}

TEST(MapToPalette, NeverLeavesThePalette)
{
    const DocumentState state = gradient({300, 200});
    const std::vector<Rgba8> palette{kBlack, kWhite, kRed, kBlue, kGreen, {128, 128, 128, 255}};
    for (const char* dithering : {"none", "floydSteinberg", "ordered"}) {
        ParamSet p{{"dithering", std::string(dithering)}};
        p.setColors("palette", palette);
        const DocumentState after = run("colors.mapToPalette", state, p).value();
        const auto colors = colorsOf(after.layers[0].pixels);
        EXPECT_GE(colors.size(), 5U) << dithering;
        for (const auto& [hex, pixels] : colors)
            EXPECT_NE(std::find(palette.begin(), palette.end(), *colorFromHex(hex)), palette.end()) << dithering;
        EXPECT_EQ(run("colors.mapToPalette", state, p).value().layers[0].pixels.pixel(77, 99),
                  after.layers[0].pixels.pixel(77, 99));
        // Mapping again changes nothing: palette colours stay where they are.
        if (std::string(dithering) != "floydSteinberg") {
            const DocumentState again = run("colors.mapToPalette", after, p).value();
            for (int y = 0; y < 2; ++y) {
                for (int x = 0; x < 3; ++x)
                    EXPECT_EQ(again.layers[0].pixels.tile({x, y}), after.layers[0].pixels.tile({x, y}));
            }
        }
    }
}

TEST(MapToPalette, TakesTheMostSimilarColor)
{
    const DocumentState state = gradient({64, 64});
    const std::vector<Rgba8> palette{kBlack, kWhite, kRed, kBlue, kGreen};
    ParamSet p;
    p.setColors("palette", palette);
    const TileGrid after = run("colors.mapToPalette", state, p).value().layers[0].pixels;
    const NearestColor nearest(palette);
    for (int y = 0; y < 64; ++y) {
        for (int x = 0; x < 64; ++x)
            ASSERT_EQ(after.pixel(x, y), palette[nearest.find(state.layers[0].pixels.pixel(x, y))->index]);
    }
}

TEST(MapToPalette, DitheringKeepsTheAverage)
{
    const DocumentState state = DocumentState::create({256, 200}, {64, 64, 64, 255});
    for (const char* dithering : {"floydSteinberg", "ordered"}) {
        ParamSet p{{"dithering", std::string(dithering)}};
        p.setColors("palette", {kBlack, kWhite});
        auto colors = colorsOf(run("colors.mapToPalette", state, p).value().layers[0].pixels);
        EXPECT_NEAR(double(colors[toHex(kWhite)]) / (256 * 200), 64.0 / 255.0, 0.02) << dithering;
    }
}

TEST(MapToPalette, DitheringRespectsSelectionAndTransparency)
{
    DocumentState state = DocumentState::create({300, 300}, {64, 64, 64, 255});
    fillRect(state.layers[0].pixels, {0, 0, 300, 20}, {64, 64, 64, 60});
    fillRect(state.layers[0].pixels, {0, 20, 300, 20}, kTransparent);
    state.selection = maskOf(state.size, {10, 0, 200, 140});
    for (const char* dithering : {"none", "floydSteinberg", "ordered"}) {
        ParamSet p{{"dithering", std::string(dithering)}};
        p.setColors("palette", {kBlack, kWhite});
        const TileGrid after = run("colors.mapToPalette", state, p).value().layers[0].pixels;
        for (int y = 0; y < 300; ++y) {
            for (int x = 0; x < 300; ++x) {
                const Rgba8 before = state.layers[0].pixels.pixel(x, y);
                const Rgba8 pixel = after.pixel(x, y);
                ASSERT_EQ(pixel.a, before.a);
                if (!Rect{10, 0, 200, 140}.contains(Point{x, y}) || before.a == 0)
                    ASSERT_EQ(pixel, before);
                else
                    ASSERT_TRUE(pixel.r == 0 || pixel.r == 255);
            }
        }
        EXPECT_EQ(after.tile({1, 2}), state.layers[0].pixels.tile({1, 2})) << "outside the selection";
        p.set("hardTransparency", ParamValue(true));
        const TileGrid hard = run("colors.mapToPalette", state, p).value().layers[0].pixels;
        EXPECT_EQ(hard.pixel(50, 5), kTransparent);
        EXPECT_EQ(hard.pixel(50, 100).a, 255);
    }
}

TEST(MapToPalette, HugeSolidGroundsStaySmall)
{
    const DocumentState state = DocumentState::create({16384, 1024}, {250, 250, 250, 255});
    for (const char* dithering : {"none", "floydSteinberg", "ordered"}) {
        ParamSet p{{"dithering", std::string(dithering)}, {"removeStrayPixels", true}};
        p.setColors("palette", {kBlack, {250, 250, 250, 255}});
        const DocumentState same = run("colors.mapToPalette", state, p).value();
        EXPECT_EQ(same.layers[0].pixels.tile({50, 3}), state.layers[0].pixels.tile({50, 3})) << dithering;
        p.setColors("palette", {kBlack, kBlue});
        p.set("dithering", "none");
        EXPECT_LE(run("colors.mapToPalette", state, p).value().layers[0].pixels.uniqueBytes(), 2 * kTileBytes);
    }
}

TEST(MapToPalette, RefusesUselessPalettes)
{
    const DocumentState state = DocumentState::create({10, 10}, kWhite);
    EXPECT_FALSE(run("colors.mapToPalette", state, {}));
    ParamSet p{{"method", std::string("palette")}};
    p.setColors("palette", {kBlack, kWhite});
    p.setColors("output", {kRed});
    EXPECT_FALSE(run("colors.reduce", state, p));
}

TEST(StrayPixels, SinglePixelsTakeTheMajority)
{
    DocumentState state = DocumentState::create({300, 300}, kWhite);
    TileGrid& pixels = state.layers[0].pixels;
    pixels.setPixel(127, 50, kRed);  // at a tile border
    pixels.setPixel(0, 0, kRed);     // in the corner of the canvas
    pixels.setPixel(60, 60, kRed);   // a pair by its corners
    pixels.setPixel(61, 61, kRed);
    fillRect(pixels, {200, 200, 50, 1}, kBlue); // a line one pixel wide
    fillRect(pixels, {10, 200, 40, 40}, kTransparent);
    pixels.setPixel(30, 220, kGreen); // alone in the transparent area
    ASSERT_TRUE(removeStrayPixels(pixels, nullptr, {}));
    EXPECT_EQ(pixels.pixel(127, 50), kWhite);
    EXPECT_EQ(pixels.pixel(0, 0), kWhite);
    EXPECT_EQ(pixels.pixel(60, 60), kRed);
    EXPECT_EQ(pixels.pixel(61, 61), kRed);
    EXPECT_EQ(pixels.pixel(200, 200), kBlue);
    EXPECT_EQ(pixels.pixel(249, 200), kBlue);
    EXPECT_EQ(pixels.pixel(30, 220), kGreen);
    EXPECT_EQ(pixels.pixel(10, 200), kTransparent);

    pixels.setPixel(127, 50, kRed);
    ASSERT_TRUE(removeStrayPixels(pixels, maskOf(state.size, {0, 0, 100, 300}).get(), {}));
    EXPECT_EQ(pixels.pixel(127, 50), kRed) << "not selected";
}

TEST(ReduceColors, EveryPresetHoldsItsCount)
{
    const DocumentState state = gradient({200, 160});
    for (const char* method : {"kMeans", "medianCut"}) {
        for (const int count : {2, 4, 8, 16, 32, 64, 128, 256}) {
            const DocumentState after = run("colors.reduce", state, {{"method", std::string(method)}, {"count", std::int64_t{count}}}).value();
            const auto colors = colorsOf(after.layers[0].pixels);
            EXPECT_LE(colors.size(), static_cast<std::size_t>(count)) << method;
            EXPECT_GE(colors.size(), static_cast<std::size_t>(count) * 9 / 10) << method;
            EXPECT_EQ(after.palette.entries.size(), static_cast<std::size_t>(count));
            // By default only colours that were there before.
            const auto before = colorsOf(state.layers[0].pixels);
            for (const auto& [hex, pixels] : colors) {
                EXPECT_TRUE(before.contains(hex));
                EXPECT_TRUE(after.palette.indexOf(*colorFromHex(hex)));
            }
        }
    }
    EXPECT_FALSE(run("colors.reduce", state, {{"count", std::int64_t{1}}}));
    EXPECT_FALSE(run("colors.reduce", state, {{"count", std::int64_t{257}}}));
}

TEST(ReduceColors, DesignWithFewColorsStaysAsItIs)
{
    DocumentState state = DocumentState::create({300, 300}, kWhite);
    fillRect(state.layers[0].pixels, {10, 10, 200, 100}, kRed);
    state.palette = {"Mine", {{kRed, "Madder"}, {kGreen, "Leaf"}}};
    const DocumentState after = run("colors.reduce", state, {{"count", std::int64_t{8}}}).value();
    EXPECT_EQ(colorsOf(after.layers[0].pixels), colorsOf(state.layers[0].pixels));
    ASSERT_EQ(after.palette.entries.size(), 2U);
    EXPECT_EQ(after.palette.entries[0].color, kWhite);
    EXPECT_EQ(after.palette.entries[1], (PaletteEntry{kRed, "Madder"})) << "keeps the name";
    EXPECT_EQ(run("colors.reduce", state, {{"updatePalette", false}}).value().palette, state.palette);
}

TEST(ReduceColors, ExplicitPaletteCanBeWrittenInOtherColors)
{
    DocumentState state = DocumentState::create({2, 1}, {240, 240, 240, 255});
    state.layers[0].pixels.setPixel(1, 0, {190, 20, 20, 255});
    ParamSet p{{"method", std::string("palette")}};
    p.setColors("palette", {kWhite, kRed});
    p.setColors("output", {kBlue, kBlue});
    const DocumentState after = run("colors.reduce", state, p).value();
    EXPECT_EQ(after.layers[0].pixels.pixel(0, 0), kBlue);
    EXPECT_EQ(after.layers[0].pixels.pixel(1, 0), kBlue);
    EXPECT_EQ(after.palette.entries.size(), 1U);
}

TEST(ReduceColors, KeepsChosenColors)
{
    const DocumentState state = gradient({100, 100});
    ParamSet p{{"count", std::int64_t{4}}};
    p.setColors("keep", {{1, 2, 3, 255}});
    EXPECT_EQ(run("colors.reduce", state, p).value().palette.entries[0].color, (Rgba8{1, 2, 3, 255}));
    p.setColors("keep", std::vector<Rgba8>(5, kRed));
    EXPECT_FALSE(run("colors.reduce", state, p));
}

TEST(ReduceColors, TransparentLayerIsNoError)
{
    const DocumentState state = DocumentState::create({100, 100}, kTransparent);
    const Result<DocumentState> after = run("colors.reduce", state, {});
    ASSERT_TRUE(after);
    EXPECT_EQ(after.value().palette, state.palette);
}

TEST(MergeSimilar, FrequentColorsSurvive)
{
    DocumentState state = DocumentState::create({100, 100}, kRed);
    fillRect(state.layers[0].pixels, {0, 0, 10, 10}, {203, 11, 20, 255});
    fillRect(state.layers[0].pixels, {0, 20, 10, 10}, kBlue);
    fillRect(state.layers[0].pixels, {0, 40, 10, 10}, {203, 11, 20, 90});
    state.palette = {"p", {{{203, 11, 20, 255}, "#CB0B14"}, {kRed, "Madder"}, {kBlue, "Indigo"}}};
    const DocumentState after = run("colors.mergeSimilar", state, {{"tolerance", 3.0}}).value();
    EXPECT_EQ(colorsOf(after.layers[0].pixels),
              (std::map<std::string, std::uint64_t>{{toHex(kRed), 9800}, {toHex(kBlue), 100}, {"#C80A145A", 100}}));
    ASSERT_EQ(after.palette.entries.size(), 2U);
    EXPECT_EQ(after.palette.entries[0], (PaletteEntry{kRed, "Madder"}));
    EXPECT_EQ(after.palette.entries[1], (PaletteEntry{kBlue, "Indigo"}));
    const DocumentState pixelsOnly = run("colors.mergeSimilar", state, {{"updatePalette", false}}).value();
    EXPECT_EQ(pixelsOnly.palette, state.palette);
}

TEST(PaletteOperations, PaletteFromDesign)
{
    DocumentState state = DocumentState::create({100, 100}, kWhite);
    fillRect(state.layers[0].pixels, {0, 0, 10, 10}, kRed);
    state.palette = {"p", {{kRed, "Madder"}, {kGreen, "Leaf"}}};
    const Palette fresh = run("colors.paletteFromDesign", state, {}).value().palette;
    ASSERT_EQ(fresh.entries.size(), 2U);
    EXPECT_EQ(fresh.entries[0].color, kWhite);
    EXPECT_EQ(fresh.entries[1], (PaletteEntry{kRed, "Madder"}));
    const Palette joined = run("colors.paletteFromDesign", state, {{"keepExisting", true}}).value().palette;
    ASSERT_EQ(joined.entries.size(), 3U);
    EXPECT_EQ(joined.entries[2].color, kWhite);
    EXPECT_EQ(run("colors.paletteFromDesign", gradient({200, 200}), {{"count", std::int64_t{40}}}).value().palette.entries.size(), 40U);
    EXPECT_FALSE(run("colors.paletteFromDesign", DocumentState::create({9, 9}, kTransparent), {}));
}

TEST(PaletteOperations, SortingByAreaPutsTheGroundFirst)
{
    DocumentState state = DocumentState::create({100, 100}, kWhite);
    fillRect(state.layers[0].pixels, {0, 0, 10, 10}, kRed);
    state.palette = {"p", {{kGreen, "unused"}, {kRed, "motif"}, {kWhite, "ground"}}};
    const Palette sorted = run("colors.sortPalette", state, {{"by", std::string("usage")}}).value().palette;
    EXPECT_EQ(sorted.entries[0].name, "ground");
    EXPECT_EQ(sorted.entries[2].name, "unused");
    state.palette.entries.clear();
    EXPECT_FALSE(run("colors.sortPalette", state, {}));
}

TEST(PaletteOperations, RecoloringTheDesignIsOptional)
{
    DocumentState state = DocumentState::create({20, 20}, kRed);
    state.palette = {"p", {{kRed, "Madder"}, {{128, 128, 128, 255}, "Grey"}}};
    ParamSet p{{"hue", 90.0}};
    const DocumentState only = run("colors.adjustPalette", state, p).value();
    EXPECT_NE(only.palette.entries[0].color, kRed);
    EXPECT_EQ(only.palette.entries[1].color, state.palette.entries[1].color);
    EXPECT_EQ(only.layers[0].pixels.pixel(0, 0), kRed);
    p.set("recolorDesign", ParamValue(true));
    const DocumentState both = run("colors.adjustPalette", state, p).value();
    EXPECT_EQ(both.layers[0].pixels.pixel(0, 0), both.palette.entries[0].color);
    EXPECT_EQ(both.palette.entries[0].name, "Madder");
}

TEST(PaletteOperations, HarmoniseSuggestsTheMostVividColor)
{
    DocumentState state = DocumentState::create({20, 20}, kRed);
    state.palette = {"p", {{{128, 120, 120, 255}, "Grey"}, {kRed, "Madder"}, {kGreen, "Leaf"}}};
    const Operation* operation = registry().find("colors.harmonise");
    ParamSet p = defaultParameters(operation->parameters);
    operation->suggest(state, p);
    EXPECT_TRUE(p.color("base") == kRed || p.color("base") == kGreen);
    p.setColor("base", kRed);
    p.set("scheme", "complementary");
    const Palette after = run("colors.harmonise", state, p).value().palette;
    EXPECT_EQ(after.entries[1].color, kRed) << "already on the scheme";
    const double turned = hueDifference(toLch(kRed).h, toLch(after.entries[2].color).h);
    EXPECT_NEAR(std::abs(turned), 180.0, 2.0);
    p.setColor("base", {90, 90, 90, 255});
    EXPECT_FALSE(run("colors.harmonise", state, p)) << "grey has no hue";
}

TEST(ColorOperations, AllCanBeCancelledAndHaveUniqueIds)
{
    DocumentState state = gradient({200, 200});
    OperationContext context;
    context.cancelled = [] { return true; };
    ParamSet palette{{"dithering", std::string("floydSteinberg")}};
    palette.setColors("palette", {kBlack, kWhite});
    const Result<DocumentState> diffused = registry().run("colors.mapToPalette", state, palette, context);
    ASSERT_FALSE(diffused);
    EXPECT_EQ(diffused.error().code, ErrorCode::Cancelled);
    for (const char* id : {"colors.replace", "colors.reduce", "colors.mergeSimilar", "colors.paletteFromDesign"}) {
        const Result<DocumentState> result = registry().run(id, state, {}, context);
        ASSERT_FALSE(result) << id;
        EXPECT_EQ(result.error().code, ErrorCode::Cancelled) << id;
    }
    EXPECT_EQ(registry().all().size(), 10U);
}
