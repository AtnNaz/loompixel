// Weaves, pattern fills, pattern text, seams and repeats.

#include "document/Document.h"
#include "pattern_fill/PatternOperations.h"
#include "pattern_fill/PatternTile.h"
#include "pattern_fill/RapportOperations.h"
#include "pattern_fill/RepeatFinder.h"
#include "pattern_fill/RepeatRender.h"
#include "pattern_fill/SeamAnalysis.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <tuple>
#include <vector>

using namespace loom;

namespace {

constexpr Rgba8 kRed{200, 10, 20, 255};
constexpr Rgba8 kBlue{10, 20, 200, 255};

/// Every pixel has its own colour.
Rgba8 unique(int x, int y)
{
    const int n = y * 512 + x + 1;
    return {static_cast<std::uint8_t>(n), static_cast<std::uint8_t>(n >> 8), static_cast<std::uint8_t>(n >> 16), 255};
}

template <typename Color>
DocumentState paint(Size size, const Color& color)
{
    DocumentState state = DocumentState::create(size, kTransparent);
    for (int y = 0; y < size.height; ++y) {
        for (int x = 0; x < size.width; ++x)
            state.layers[0].pixels.setPixel(x, y, color(x, y));
    }
    return state;
}

std::vector<Rgba8> pixels(const DocumentState& state, std::size_t layer = 0)
{
    std::vector<Rgba8> out(static_cast<std::size_t>(state.size.area()));
    state.layers[layer].pixels.readRect(Rect::fromSize(state.size), out.data(), state.size.width);
    return out;
}

Rgba8 repeatPixel(const DocumentState& state, int x, int y)
{
    const Point p = RapportLayout(state.rapport, state.size).locate({x, y}).pixel;
    return state.layers[0].pixels.pixel(p.x, p.y);
}

std::shared_ptr<const MaskGrid> maskOf(Size size, const Rect& rect, std::uint8_t coverage = 255)
{
    auto mask = std::make_shared<MaskGrid>(size);
    for (int y = rect.top(); y < rect.bottom(); ++y)
        mask->fillSpan(y, rect.left(), rect.right(), coverage);
    return mask;
}

std::set<std::uint32_t> colorsOf(const std::vector<Rgba8>& list)
{
    std::set<std::uint32_t> result;
    for (const Rgba8 c : list)
        result.insert(std::uint32_t{c.r} << 24 | std::uint32_t{c.g} << 16 | std::uint32_t{c.b} << 8 | c.a);
    return result;
}

OperationRegistry registry()
{
    OperationRegistry result;
    registerRapportOperations(result);
    registerPatternOperations(result);
    return result;
}

RapportSettings arranged(RapportShift mode, int shift = 0, bool mirrorX = false, bool mirrorY = false)
{
    RapportSettings settings;
    settings.shiftMode = mode;
    settings.shift = shift;
    settings.mirrorX = mirrorX;
    settings.mirrorY = mirrorY;
    return settings;
}

std::vector<RapportSettings> manyArrangements()
{
    std::vector<RapportSettings> list;
    for (const bool mirrorX : {false, true}) {
        for (const bool mirrorY : {false, true}) {
            list.push_back(arranged(RapportShift::None, 0, mirrorX, mirrorY));
            list.push_back(arranged(RapportShift::HalfDrop, 0, mirrorX, mirrorY));
            list.push_back(arranged(RapportShift::Brick, 0, mirrorX, mirrorY));
            for (const int shift : {-3, 5, 8, 12}) {
                list.push_back(arranged(RapportShift::Columns, shift, mirrorX, mirrorY));
                list.push_back(arranged(RapportShift::Rows, shift, mirrorX, mirrorY));
            }
        }
    }
    return list;
}

} // namespace

// -------------------------------------------------------------------- weave

TEST(Weave, BasicWeavesHaveTheirDrafts)
{
    EXPECT_EQ(Weave::plain().toText(), "10/01");
    EXPECT_EQ(Weave::twill(2, 2, TwillLine::Z).toText(), "1100/1001/0011/0110");
    EXPECT_EQ(Weave::twill(2, 2, TwillLine::S).toText(), "1100/0110/0011/1001");
    EXPECT_EQ(Weave::twill(3, 1, TwillLine::S).toText(), "1110/0111/1011/1101");
    EXPECT_EQ(Weave::twill(2, 1, TwillLine::Z).toText(), "110/101/011");
    EXPECT_EQ(Weave::satin(5, 2, false).value().toText(), "10000/00100/00001/01000/00010");
    EXPECT_EQ(Weave::satin(5, 2, true).value(), Weave::satin(5, 2, false).value().inverted());
    EXPECT_EQ(Weave::basket(2).toText(), "1100/1100/0011/0011");
    EXPECT_FALSE(Weave::satin(6, 2, true).ok());
    EXPECT_FALSE(Weave::satin(6, 5, true).ok()) << "that is a twill";
    EXPECT_FALSE(Weave::satin(4, 2, true).ok());
}

TEST(Weave, ReadsDraftsStrictly)
{
    const auto weave = Weave::fromText(" 1 0 1 1/\r\n0100\n");
    ASSERT_TRUE(weave.ok());
    EXPECT_EQ(weave.value().ends(), 4);
    EXPECT_EQ(weave.value().picks(), 2);
    EXPECT_TRUE(weave.value().isWarpUp(-1, -2)) << "repeats without end";
    EXPECT_FALSE(weave.value().isWarpUp(5, 2));
    EXPECT_EQ(Weave::fromText(weave.value().toText()).value(), weave.value());
    for (const char* bad : {"", "/", "10/1", "12/01", "10;01", "x"})
        EXPECT_FALSE(Weave::fromText(bad).ok()) << bad;
    EXPECT_FALSE(Weave::fromText(std::string(5000, '1')).ok());
    EXPECT_FALSE(Weave::create(2, 2, {1, 0, 1}).ok());
    EXPECT_FALSE(Weave::create(0, 2, {}).ok());
}

TEST(Weave, FloatsRunAcrossTheRepeat)
{
    const FloatAnalysis plain = Weave::plain().analyseFloats();
    EXPECT_EQ(std::tuple(plain.warpFace, plain.warpBack, plain.weftFace, plain.weftBack), std::tuple(1, 1, 1, 1));
    const FloatAnalysis twill = Weave::twill(3, 1, TwillLine::Z).analyseFloats();
    EXPECT_EQ(std::tuple(twill.warpFace, twill.warpBack, twill.weftFace, twill.weftBack), std::tuple(3, 1, 1, 3));
    EXPECT_DOUBLE_EQ(twill.warpShare, 0.75);
    const FloatAnalysis satin = Weave::satin(8, 3, false).value().analyseFloats();
    EXPECT_EQ(std::tuple(satin.warpFace, satin.warpBack, satin.weftFace), std::tuple(1, 7, 7));
    EXPECT_EQ(satin.looseEnds + satin.loosePicks, 0);

    // End 1 is never bound. End 0 floats over the lower edge of the draft.
    const Weave weave = Weave::fromText("11/01/11").value();
    const FloatAnalysis loose = weave.analyseFloats();
    EXPECT_EQ(loose.looseEnds, 1);
    EXPECT_EQ(loose.loosePicks, 2);
    EXPECT_EQ(loose.warpFace, 2);
    const std::vector<Float> found = weave.floatsLongerThan(1);
    ASSERT_EQ(found.size(), 4u);
    EXPECT_EQ(found[0], (Float{true, true, 0, 2, 2}));
    EXPECT_EQ(found[1], (Float{true, true, 1, 0, 3}));
    EXPECT_EQ(found[2], (Float{false, false, 0, 0, 2}));
}

TEST(Weave, ReducesToTheSmallestRepeat)
{
    EXPECT_EQ(Weave::fromText("1010/0101/1010/0101").value().reduced(), Weave::plain());
    EXPECT_EQ(Weave::fromText("111/111").value().reduced().toText(), "1");
    EXPECT_EQ(Weave::twill(2, 1, TwillLine::S).reduced(), Weave::twill(2, 1, TwillLine::S));
    EXPECT_EQ(Weave::fromText("110").value().reduced().ends(), 3);
}

// -------------------------------------------------------------------- fills

TEST(PatternFill, StripesAndChecksAreExact)
{
    const OperationRegistry operations = registry();
    const DocumentState state = DocumentState::create({300, 140}, kWhite);
    ParamSet values{{"structure", std::string("stripes")}, {"size", std::int64_t{6}}};
    values.setColors("colors", {kRed, kBlue, kBlack});
    auto result = operations.run(kFillStructureOperation, state, values);
    ASSERT_TRUE(result.ok());
    const Rgba8 colors[] = {kRed, kBlue, kBlack};
    for (int x = 0; x < 300; ++x)
        ASSERT_EQ(result.value().layers[0].pixels.pixel(x, 139), colors[x % 6 / 2]);

    values.set("angle", 90.0); // stripes now lie, still pixel by pixel
    result = operations.run(kFillStructureOperation, state, values);
    for (int y = 0; y < 140; ++y)
        ASSERT_EQ(result.value().layers[0].pixels.pixel(7, y), colors[y % 6 / 2]);
    values.set("angle", -90.0);
    result = operations.run(kFillStructureOperation, state, values);
    for (int y = 0; y < 140; ++y)
        ASSERT_EQ(result.value().layers[0].pixels.pixel(7, y), colors[2 - y % 6 / 2]);

    values = {{"structure", std::string("checks")}, {"size", std::int64_t{8}}, {"offsetX", std::int64_t{1}}};
    values.setColors("colors", {kWhite, kBlack});
    result = operations.run(kFillStructureOperation, state, values);
    for (int y = 0; y < 140; ++y) {
        for (int x = 0; x < 300; ++x) {
            const bool dark = ((x + 7) % 8 / 4 + y % 8 / 4) % 2 != 0;
            ASSERT_EQ(result.value().layers[0].pixels.pixel(x, y), dark ? kBlack : kWhite);
        }
    }
}

TEST(PatternFill, StructuresUseOnlyTheirColorsAndRepeatSeamlessly)
{
    const std::vector<Rgba8> colors{kWhite, kRed, kBlue};
    for (const StructureInfo& info : structureLibrary()) {
        for (const double angle : {0.0, 90.0, 27.5}) {
            PatternPlacement placement;
            placement.area = {0, 0, 97, 60};
            placement.angle = angle;
            placement.countX = 5;
            placement.countY = 3;
            const DocumentState filled
                = fillActiveLayer(DocumentState::create({97, 60}, kTransparent),
                                  structurePattern(info.structure, colors, 1, 0.4, placement), true)
                      .value();
            const std::vector<Rgba8> all = pixels(filled);
            const std::set<std::uint32_t> used = colorsOf(all);
            const std::set<std::uint32_t> allowed = colorsOf(colors);
            EXPECT_TRUE(std::includes(allowed.begin(), allowed.end(), used.begin(), used.end())) << info.id;
            EXPECT_GE(used.size(), 2u) << info.id;
            if (angle == 0.0) {
                // The next copy of the area goes on with the same pixels.
                const FillPattern pattern = structurePattern(info.structure, colors, 1, 0.4, placement);
                std::vector<Rgba8> next(97);
                for (int y = 0; y < 60; ++y) {
                    pattern.row(97, y - 60, 97, next.data());
                    ASSERT_TRUE(std::equal(next.begin(), next.end(), all.begin() + std::ptrdiff_t{97} * y)) << info.id;
                }
            }
        }
        for (const int count : {1, 2, 5}) {
            for (double v = 0.0; v < 1.0; v += 0.05) {
                for (double u = 0.0; u < 1.0; u += 0.05) {
                    for (const double weight : {0.01, 1.0}) {
                        const int color = structureColor(info.structure, u, v, weight, count);
                        ASSERT_TRUE(color >= 0 && color < count) << info.id;
                    }
                }
            }
        }
    }
}

TEST(PatternFill, RespectsSelectionTransparencyAndLocks)
{
    DocumentState state = DocumentState::create({300, 300}, kWhite);
    state.selection = maskOf(state.size, {100, 110, 60, 40});
    state.selection = [&] {
        MaskGrid mask = *state.selection;
        mask.setPixel(120, 120, 128);
        return std::make_shared<const MaskGrid>(std::move(mask));
    }();
    PixelImage tile({2, 1});
    tile.pixels = {kRed, kTransparent};
    const OperationRegistry operations = registry();
    ParamSet values;
    values.set("pattern", encodePattern(tile).value());
    const auto kept = operations.run(kFillPatternOperation, state, values);
    ASSERT_TRUE(kept.ok());
    values.set("keep", ParamValue(false));
    const auto cleared = operations.run(kFillPatternOperation, state, values);
    for (int y = 0; y < 300; ++y) {
        for (int x = 0; x < 300; ++x) {
            if (x == 120 && y == 120)
                continue;
            const bool inside = Rect{100, 110, 60, 40}.contains(Point{x, y});
            ASSERT_EQ(kept.value().layers[0].pixels.pixel(x, y), inside && x % 2 == 0 ? kRed : kWhite);
            ASSERT_EQ(cleared.value().layers[0].pixels.pixel(x, y),
                      !inside ? kWhite : (x % 2 == 0 ? kRed : kTransparent));
        }
    }
    EXPECT_EQ(kept.value().layers[0].pixels.pixel(120, 120), mixColors(kWhite, kRed, 128));
    // Tiles without any selected pixel are not even copied.
    EXPECT_EQ(kept.value().layers[0].pixels.tileData({2, 2}), state.layers[0].pixels.tileData({2, 2}));

    state.layers[0].locked = true;
    EXPECT_FALSE(operations.run(kFillPatternOperation, state, values).ok());
}

TEST(PatternFill, LargeRegularFillsShareTheirTiles)
{
    PatternPlacement placement;
    const DocumentState filled
        = fillActiveLayer(DocumentState::create({32768, 32768}, kWhite),
                          structurePattern(Structure::Checks, {kRed, kBlue}, 24, 0.5, placement), true)
              .value();
    // The pattern meets the tiles in 3 x 3 different ways.
    EXPECT_EQ(filled.layers[0].pixels.uniqueBytes(), 9 * kTileBytes);
    EXPECT_EQ(filled.layers[0].pixels.pixel(32767, 32767), (32767 % 24 / 12) * 2 % 2 == 0 ? kRed : kBlue);
}

TEST(PatternFill, WeavesColorThreads)
{
    const OperationRegistry operations = registry();
    ParamSet values{{"weave", std::string("custom")},
                    {"draft", std::string("110/001")},
                    {"endWidth", std::int64_t{2}},
                    {"pickHeight", std::int64_t{3}},
                    {"offsetY", std::int64_t{1}}};
    values.setColors("warp", {kRed, kBlue});
    values.setColors("weft", {kWhite, kBlack, kTransparent});
    values.set("keep", ParamValue(false));
    const DocumentState state = DocumentState::create({150, 140}, kWhite);
    const auto result = operations.run(kFillWeaveOperation, state, values);
    ASSERT_TRUE(result.ok());
    const Rgba8 warp[] = {kRed, kBlue};
    const Rgba8 weft[] = {kWhite, kBlack, kTransparent};
    const bool draft[2][3] = {{true, true, false}, {false, false, true}};
    for (int y = 0; y < 140; ++y) {
        for (int x = 0; x < 150; ++x) {
            const int end = x / 2;
            const int pick = (y - 1 + 18) / 3 - 6; // floor
            const int row = (pick + 6) % 6; // colours and draft repeat after six
            ASSERT_EQ(result.value().layers[0].pixels.pixel(x, y),
                      draft[row % 2][end % 3] ? warp[end % 2] : weft[row % 3])
                << x << ' ' << y;
        }
    }
    values.set("draft", "11/0");
    EXPECT_FALSE(operations.run(kFillWeaveOperation, state, values).ok());
    values.set("weave", "satin8"); // the draft is not used then
    EXPECT_TRUE(operations.run(kFillWeaveOperation, state, values).ok());
    values.setColors("warp", {});
    EXPECT_FALSE(operations.run(kFillWeaveOperation, state, values).ok());
}

TEST(PatternFill, TilesScaleTurnAndAlternateWithoutNewColors)
{
    PixelImage tile({3, 2});
    for (int i = 0; i < 6; ++i)
        tile.pixels[static_cast<std::size_t>(i)] = unique(i, 0);
    const auto fill = [&](int scale, RapportShift shift, const PatternPlacement& placement) {
        return fillActiveLayer(DocumentState::create({140, 60}, kWhite), tilePattern(tile, scale, shift, placement), true)
            .value()
            .layers[0]
            .pixels;
    };
    PatternPlacement placement;
    placement.offset = {-5, 7};
    const TileGrid scaled = fill(4, RapportShift::None, placement);
    const TileGrid dropped = fill(1, RapportShift::HalfDrop, {});
    const TileGrid bricks = fill(1, RapportShift::Brick, {});
    placement = {};
    placement.angle = 90;
    const TileGrid turned = fill(1, RapportShift::None, placement);
    for (int y = 0; y < 60; ++y) {
        for (int x = 0; x < 140; ++x) {
            ASSERT_EQ(scaled.pixel(x, y), tile.at((x + 5) / 4 % 3, (y - 7 + 80) / 4 % 2));
            ASSERT_EQ(dropped.pixel(x, y), tile.at(x % 3, (y + x / 3 % 2) % 2));
            ASSERT_EQ(bricks.pixel(x, y), tile.at((x + (y / 2 % 2) * 2) % 3, y % 2));
            // Clockwise: the tile's left column is at the top, its first row on the right.
            ASSERT_EQ(turned.pixel(x, y), tile.at(y % 3, 1 - x % 2));
        }
    }
    // Three whole repeats across; the height keeps the proportions.
    placement = {};
    placement.area = {0, 0, 140, 60};
    placement.countX = 3;
    const TileGrid counted = fill(1, RapportShift::None, placement);
    for (int x = 0; x < 140; ++x)
        ASSERT_EQ(counted.pixel(x, 0), tile.at((2 * x + 1) * 9 / 280 % 3, 0));
}

// ------------------------------------------------------------- pattern text

TEST(PatternText, RoundTrips)
{
    PixelImage few({200, 3}, kRed);
    few.row(1)[7] = kTransparent;
    few.row(2)[199] = {1, 2, 3, 4};
    const std::string text = encodePattern(few).value();
    EXPECT_TRUE(text.starts_with("LP1;200x3;C80A14FF,00000000,01020304;"));
    EXPECT_EQ(decodePattern(text).value(), few);

    PixelImage many({40, 30}); // more colours than a palette holds
    for (int y = 0; y < 30; ++y) {
        for (int x = 0; x < 40; ++x)
            many.row(y)[x] = unique(x, y);
    }
    EXPECT_EQ(decodePattern(encodePattern(many).value()).value(), many);
    PixelImage exactly256({256, 1});
    for (int x = 0; x < 256; ++x)
        exactly256.row(0)[x] = unique(x, 0);
    EXPECT_EQ(decodePattern(encodePattern(exactly256).value()).value(), exactly256);
    EXPECT_EQ(decodePattern(encodePattern(PixelImage({1, 1}, kBlue)).value()).value(), PixelImage({1, 1}, kBlue));
    EXPECT_EQ(decodePattern(encodePattern(PixelImage({1024, 1024}, kBlue)).value()).value().size, (Size{1024, 1024}));
    EXPECT_FALSE(encodePattern(PixelImage()).ok());
    EXPECT_FALSE(encodePattern(PixelImage({2049, 1})).ok());
    EXPECT_FALSE(encodePattern(PixelImage({1025, 1024})).ok());
}

TEST(PatternText, RejectsEverythingElse)
{
    // Two red pixels: colour 0, length 2 - 1. The bytes 00 01 are "AAE=".
    ASSERT_EQ(decodePattern("LP1;2x1;C80A14FF;AAE=").value(), PixelImage({2, 1}, kRed));
    for (const char* bad : {
             "", "x", "LP2;2x1;C80A14FF;AAE=", "LP1;2x1;C80A14FF", "LP1;2x1;C80A14FF;AAE=;", "LP1;2x1;C80A14FF;",
             "LP1;02x1;C80A14FF;AAE=", "LP1;+2x1;C80A14FF;AAE=", "LP1;2x;C80A14FF;AAE=", "LP1;2;C80A14FF;AAE=",
             "LP1;-2x1;C80A14FF;AAE=", "LP1;0x1;C80A14FF;AAE=", "LP1;99999999999x1;C80A14FF;AAE=",
             "LP1;2048x2048;C80A14FF;AAE=", // too large, whatever follows
             "LP1;1x1;C80A14FF;AAE=", "LP1;3x1;C80A14FF;AAE=", // too many and too few pixels
             "LP1;2x1;c80a14ff;AAE=", "LP1;2x1;C80A14;AAE=", "LP1;2x1;C80A14FF,;AAE=", "LP1;2x1;C80A14FFC80A14FF;AAE=",
             "LP1;2x1;C80A14FF;AAE", "LP1;2x1;C80A14FF;AAF=", "LP1;2x1;C80A14FF;A?E=", "LP1;2x1;C80A14FF;=AE=",
             "LP1;2x1;C80A14FF;AQE=", // colour 1 of one
             "LP1;2x1;C80A14FF;AA==", // no length
             "LP1;2x1;C80A14FF;AIEA", // the length 1 with a leading zero
             "LP1;2x1;C80A14FF;AIGAgIAB", // a length out of all bounds
             "LP1;2x1;;AAE=", // half a colour
         })
        EXPECT_FALSE(decodePattern(bad).ok()) << bad;
}

TEST(PatternText, DefinesAPatternFromWhatIsVisible)
{
    DocumentState state = paint({200, 150}, unique);
    Layer top = state.layers[0];
    top.id = 2;
    top.pixels.fill(kTransparent);
    top.pixels.setPixel(131, 71, kRed);
    state.layers.push_back(top);
    state.selection = maskOf(state.size, {130, 70, 4, 3});
    const PixelImage tile = patternFromDesign(state).value();
    ASSERT_EQ(tile.size, (Size{4, 3}));
    EXPECT_EQ(tile.at(0, 0), unique(130, 70));
    EXPECT_EQ(tile.at(3, 2), unique(133, 72));
    EXPECT_EQ(tile.at(1, 1), kRed);

    auto round = std::make_shared<MaskGrid>(*state.selection);
    round->setPixel(130, 70, 100);
    round->setPixel(133, 70, 200);
    state.selection = round;
    EXPECT_EQ(patternFromDesign(state).value().at(0, 0), kTransparent);
    EXPECT_EQ(patternFromDesign(state).value().at(3, 0), unique(133, 70));

    state.selection = std::make_shared<MaskGrid>(state.size);
    EXPECT_FALSE(patternFromDesign(state).ok());
    EXPECT_FALSE(patternFromDesign(DocumentState::create({3000, 10}, kWhite)).ok());
}

// ------------------------------------------------------------------ repeats

TEST(Repeat, OffsetKeepsTheEndlessRepeatAndIsReversible)
{
    for (const Size size : {Size{16, 20}, Size{15, 20}, Size{16, 21}}) {
        DocumentState state = paint(size, unique);
        state.selection = maskOf(size, {1, 2, 3, 4});
        for (const RapportSettings& settings : manyArrangements()) {
            state.rapport = settings;
            const MovableAxes axes = movableAxes(settings, size);
            for (Point offset : {Point{size.width / 2, size.height / 2}, Point{3, -45}, Point{-1, 0}}) {
                if (!axes.x)
                    offset.x = 0;
                if (!axes.y)
                    offset.y = 0;
                const DocumentState moved = offsetInRepeat(state, offset).value();
                ASSERT_EQ(moved.rapport, state.rapport);
                const DocumentState back = offsetInRepeat(moved, {-offset.x, -offset.y}).value();
                ASSERT_EQ(pixels(back), pixels(state));
                ASSERT_EQ(selectionBounds(back), (Rect{1, 2, 3, 4}));
                const bool uneven = (settings.shiftMode == RapportShift::HalfDrop && size.height % 2 != 0)
                    || (settings.shiftMode == RapportShift::Brick && size.width % 2 != 0);
                if (uneven)
                    continue; // cannot be exact, see offsetInRepeat()
                for (int y = -50; y < 50; ++y) {
                    for (int x = -50; x < 50; ++x)
                        ASSERT_EQ(repeatPixel(moved, x, y), repeatPixel(state, x + offset.x, y + offset.y));
                }
            }
        }
    }
}

TEST(Repeat, SeamsMoveToTheMiddleAndBack)
{
    const OperationRegistry operations = registry();
    DocumentState state = paint({301, 150}, unique);
    state.rapport = arranged(RapportShift::HalfDrop);
    const DocumentState centred = operations.run(kSeamsToCentreOperation, state, {}).value();
    EXPECT_EQ(centred.layers[0].pixels.pixel(0, 0), unique(150, 75));
    EXPECT_EQ(centred.layers[0].pixels.pixel(150, 74), unique(300, 149)) << "the corner is in the middle";
    EXPECT_EQ(centred.layers[0].pixels.pixel(151, 75), unique(0, 75)) << "the next column is half a height lower";
    EXPECT_EQ(pixels(operations.run(kSeamsToEdgesOperation, centred, {}).value()), pixels(state));

    state.rapport = arranged(RapportShift::None, 0, true, true);
    EXPECT_FALSE(operations.run(kSeamsToCentreOperation, state, {}).ok());
    state.rapport.mirrorY = false; // moves in the direction that is not mirrored
    EXPECT_EQ(operations.run(kSeamsToCentreOperation, state, {}).value().layers[0].pixels.pixel(4, 0), unique(4, 75));
    EXPECT_FALSE(operations.run(kOffsetOperation, state, {{"x", std::int64_t{1}}}).ok());
}

TEST(Repeat, OffsetKeepsFlatAreasShared)
{
    DocumentState state = DocumentState::create({32768, 32768}, kWhite);
    state.layers[0].pixels.setPixel(5, 5, kRed);
    const DocumentState moved = offsetInRepeat(state, {16384 + 3, 16384 + 3}).value();
    EXPECT_EQ(moved.layers[0].pixels.pixel(16386, 16386), kRed);
    EXPECT_LE(moved.layers[0].pixels.uniqueBytes(), 5 * kTileBytes);
}

TEST(Repeat, TilingShowsTheArrangement)
{
    for (const Size size : {Size{16, 20}, Size{15, 21}}) {
        DocumentState state = paint(size, unique);
        for (const RapportSettings& settings : manyArrangements()) {
            state.rapport = settings;
            for (const Size count : {Size{1, 1}, Size{2, 1}, Size{1, 2}, Size{3, 1}, Size{1, 3}, Size{2, 2}, Size{3, 2},
                                     Size{3, 5}, Size{4, 3}}) {
                const DocumentState tiled = tileDesign(state, count.width, count.height).value();
                ASSERT_EQ(tiled.size, (Size{size.width * count.width, size.height * count.height}));
                for (int y = 0; y < tiled.size.height; ++y) {
                    for (int x = 0; x < tiled.size.width; ++x)
                        ASSERT_EQ(tiled.layers[0].pixels.pixel(x, y), repeatPixel(state, x, y));
                }
                // The arrangement of the result goes on exactly like before.
                if (!tiledArrangement(settings, size, count.width, count.height))
                    continue;
                for (int y = -tiled.size.height; y < 3 * tiled.size.height; y += 3) {
                    for (int x = -tiled.size.width; x < 3 * tiled.size.width; x += 2)
                        ASSERT_EQ(repeatPixel(tiled, x, y), repeatPixel(state, x, y))
                            << static_cast<int>(settings.shiftMode) << ' ' << settings.shift << ' ' << settings.mirrorX
                            << settings.mirrorY << ' ' << count.width << 'x' << count.height;
                }
            }
        }
    }
    EXPECT_EQ(tiledArrangement(arranged(RapportShift::HalfDrop), {16, 20}, 2, 2)->shiftMode, RapportShift::None);
    EXPECT_EQ(tiledArrangement(arranged(RapportShift::HalfDrop), {16, 20}, 3, 1)->shiftMode, RapportShift::HalfDrop);
    EXPECT_EQ(tiledArrangement(arranged(RapportShift::Columns, 5), {16, 20}, 3, 1)->shift, 15);
}

TEST(Repeat, TilingKeepsLayersAndLimits)
{
    DocumentState state = paint({100, 90}, unique);
    Layer hidden = state.layers[0];
    hidden.id = 2;
    hidden.name = "Hidden";
    hidden.visible = false;
    hidden.pixels.fill(kBlue);
    state.layers.push_back(hidden);
    state.selection = maskOf(state.size, {0, 0, 5, 5});
    const OperationRegistry operations = registry();
    Document document(state);
    const auto tiled = operations.run(kTileDesignOperation, document.snapshot(),
                                      {{"columns", std::int64_t{3}}, {"rows", std::int64_t{2}}});
    ASSERT_TRUE(tiled.ok());
    ASSERT_TRUE(document.apply(tiled.value(), "Tile into Design"));
    EXPECT_EQ(document.size(), (Size{300, 180}));
    EXPECT_FALSE(document.state().selection);
    EXPECT_EQ(document.state().layers[1].name, "Hidden");
    EXPECT_FALSE(document.state().layers[1].visible);
    EXPECT_EQ(document.state().layers[1].pixels.pixel(299, 179), kBlue);
    ASSERT_TRUE(document.undo());
    EXPECT_EQ(pixels(document.state()), pixels(state));
    EXPECT_TRUE(document.state().selection);

    EXPECT_FALSE(operations.run(kTileDesignOperation, state, {{"columns", std::int64_t{328}}}).ok());
    EXPECT_TRUE(tileDesign(state, 327, 1).ok());
    // Many repeats need the memory of the ways they meet the tiles, no more.
    const DocumentState large = tileDesign(paint({128, 256}, unique), 256, 128).value();
    EXPECT_EQ(large.size, (Size{32768, 32768}));
    EXPECT_EQ(large.layers[0].pixels.uniqueBytes(), 2 * kTileBytes);
}

TEST(Repeat, CanBeCancelled)
{
    const DocumentState state = paint({300, 300}, unique);
    OperationContext context;
    context.cancelled = [] { return true; };
    EXPECT_EQ(tileDesign(state, 2, 2, context).error().code, ErrorCode::Cancelled);
    EXPECT_EQ(findSmallestRepeat(state, context).error().code, ErrorCode::Cancelled);
    EXPECT_EQ(checkSeams(state, context).error().code, ErrorCode::Cancelled);
    PatternPlacement placement;
    EXPECT_EQ(fillActiveLayer(state, structurePattern(Structure::Dots, {kRed, kBlue}, 9, 0.5, placement), true, context)
                  .error()
                  .code,
              ErrorCode::Cancelled);
}

TEST(SmallestRepeat, FindsExactPeriods)
{
    const auto find = [](const DocumentState& state) { return findSmallestRepeat(state).value(); };
    const auto small = [](int x, int y) { return unique(x % 25, y % 40); };
    DocumentState state = paint({200, 160}, small);
    EXPECT_EQ(find(state).size, (Size{25, 40}));
    EXPECT_TRUE(find(state).keepsLook);
    EXPECT_EQ(find(paint({210, 160}, small)).size, (Size{25, 40})) << "a scan rarely ends at a repeat";
    EXPECT_FALSE(find(paint({210, 160}, small)).keepsLook);
    EXPECT_EQ(find(paint({49, 40}, small)).size, (Size{49, 40})) << "not even two repeats";
    EXPECT_EQ(find(DocumentState::create({300, 200}, kWhite)).size, (Size{1, 1}));

    DocumentState flawed = state; // one wrong pixel
    flawed.layers[0].pixels.setPixel(133, 77, kRed);
    EXPECT_EQ(find(flawed).size, state.size);
    DocumentState layered = state;
    layered.layers.push_back(paint({200, 160}, [](int x, int y) { return unique(x % 50, y % 80); }).layers[0]);
    layered.layers[1].id = 2;
    layered.layers[1].visible = false;
    EXPECT_EQ(find(layered).size, (Size{50, 80})) << "hidden layers count, too";

    state.rapport = arranged(RapportShift::Columns, 80);
    EXPECT_TRUE(find(state).keepsLook) << "two small repeats further down";
    state.rapport = arranged(RapportShift::Columns, 50);
    EXPECT_FALSE(find(state).keepsLook);
    state.rapport = arranged(RapportShift::None, 0, true);
    EXPECT_FALSE(find(state).keepsLook);
}

TEST(SmallestRepeat, CropsAndRecognisesAHalfDrop)
{
    const OperationRegistry operations = registry();
    DocumentState state = paint({200, 160}, [](int x, int y) { return unique(x % 25, (y + x / 25 % 2 * 20) % 40); });
    const SmallestRepeat found = findSmallestRepeat(state).value();
    EXPECT_EQ(found.size, (Size{25, 40}));
    EXPECT_EQ(found.arrangement, RapportShift::HalfDrop);
    state.rapport.preview = true;
    const DocumentState cropped = operations.run(kCropToRepeatOperation, state, {}).value();
    ASSERT_EQ(cropped.size, (Size{25, 40}));
    EXPECT_TRUE(isValidState(cropped));
    EXPECT_TRUE(cropped.rapport.preview);
    for (int y = -30; y < 200; ++y) {
        for (int x = -30; x < 250; ++x)
            ASSERT_EQ(repeatPixel(cropped, x, y), repeatPixel(state, x, y));
    }
    EXPECT_FALSE(operations.run(kCropToRepeatOperation, cropped, {}).ok());
}

// -------------------------------------------------------------------- seams

TEST(Seams, AContinuousRepeatPasses)
{
    DocumentState state = paint({96, 64}, [](int x, int y) { return (x + y) % 32 < 16 ? kRed : kBlue; });
    const SeamReport report = checkSeams(state).value();
    EXPECT_TRUE(report.places.empty());
    EXPECT_NEAR(report.vertical.seam, report.vertical.inside, 0.05);
    state.rapport = arranged(RapportShift::Columns, 32);
    EXPECT_TRUE(checkSeams(state).value().places.empty());
    state.rapport = arranged(RapportShift::Columns, 16); // stripes meet the wrong colour
    const SeamReport broken = checkSeams(state).value();
    ASSERT_EQ(broken.places.size(), 1u);
    EXPECT_TRUE(broken.places[0].vertical);
    EXPECT_EQ(broken.places[0].length, 64);
    EXPECT_GT(broken.vertical.seam, 0.5);
    EXPECT_TRUE(checkSeams(DocumentState::create({1, 1}, kWhite)).value().places.empty());
}

TEST(Seams, FindsWhereAMotifIsCut)
{
    // A bar that leaves on the right at y 100..131 and does not come back.
    DocumentState state = paint({300, 256}, [](int x, int y) { return x >= 250 && y >= 100 && y < 132 ? kBlack : kWhite; });
    SeamReport report = checkSeams(state).value();
    ASSERT_EQ(report.places.size(), 1u);
    const SeamPlace place = report.places[0];
    EXPECT_TRUE(place.vertical);
    EXPECT_EQ(place.worst.x, 300);
    EXPECT_TRUE(place.worst.y >= 100 && place.worst.y < 132) << place.worst.y;
    EXPECT_DOUBLE_EQ(place.difference, 1.0);

    // Mirrored, the bar meets its own mirror image.
    state.rapport = arranged(RapportShift::None, 0, true);
    report = checkSeams(state).value();
    EXPECT_TRUE(report.places.empty());
    EXPECT_EQ(report.vertical.seam, 0.0);
    // Mirrored and dropped, it is cut again, on both kinds of seams.
    state.rapport = arranged(RapportShift::Columns, 64, true);
    EXPECT_FALSE(checkSeams(state).value().places.empty());
}

TEST(Seams, MatchingMakesBothSidesEqual)
{
    const DocumentState design = paint({97, 80}, unique);
    for (const bool existing : {true, false}) {
        for (const RapportSettings& settings : {arranged(RapportShift::None), arranged(RapportShift::Columns, 13),
                                                arranged(RapportShift::Rows, -20), arranged(RapportShift::HalfDrop)}) {
            DocumentState state = design;
            state.rapport = settings;
            const DocumentState matched = matchEdges(state, {10, true, true, existing}).value();
            // The offset seam is exact, and so are both when none is offset.
            if (settings.shiftMode != RapportShift::Rows) {
                for (int y = 0; y < 80; ++y)
                    ASSERT_EQ(repeatPixel(matched, 96, y), repeatPixel(matched, 97, y)) << y;
            }
            if (settings.shiftMode == RapportShift::Rows || settings.shiftMode == RapportShift::None) {
                for (int x = 0; x < 97; ++x)
                    ASSERT_EQ(repeatPixel(matched, x, 79), repeatPixel(matched, x, 80)) << x;
            }
            for (int y = 10; y < 70; ++y) {
                for (int x = 10; x < 87; ++x)
                    ASSERT_EQ(matched.layers[0].pixels.pixel(x, y), unique(x, y)) << "outside the strips";
            }
            const std::set<std::uint32_t> before = colorsOf(pixels(state));
            const std::set<std::uint32_t> after = colorsOf(pixels(matched));
            EXPECT_EQ(std::includes(before.begin(), before.end(), after.begin(), after.end()), existing);
            EXPECT_NE(pixels(matched), pixels(state));
        }
    }
}

TEST(Seams, MatchingRespectsSelectionAndRefusesWhatItCannotDo)
{
    DocumentState state = paint({60, 60}, unique);
    state.selection = maskOf(state.size, {0, 0, 60, 20});
    const DocumentState matched = matchEdges(state, {8, true, false, true}).value();
    for (int y = 20; y < 60; ++y) {
        for (int x = 0; x < 60; ++x)
            ASSERT_EQ(matched.layers[0].pixels.pixel(x, y), unique(x, y));
    }
    for (int y = 0; y < 20; ++y)
        ASSERT_EQ(matched.layers[0].pixels.pixel(0, y), matched.layers[0].pixels.pixel(59, y));

    state.selection = nullptr;
    EXPECT_TRUE(matchEdges(state, {5000, true, true, true}).ok()) << "limited to half the design";
    state.rapport = arranged(RapportShift::None, 0, true, true);
    EXPECT_EQ(pixels(matchEdges(state, {8, true, true, false}).value()), pixels(state)) << "mirrored edges match already";
    state.rapport = arranged(RapportShift::HalfDrop, 0, true);
    EXPECT_FALSE(matchEdges(state, {8, true, true, true}).ok());
    state.rapport = {};
    state.layers[0].visible = false;
    EXPECT_FALSE(matchEdges(state, {8, true, true, true}).ok());
}

TEST(Gradient, MixesOnlyTheGivenColours)
{
    using namespace loom;
    const Rect area{0, 0, 256, 64};
    const auto share = [&](GradientSteps steps, int left, int right) {
        const FillPattern pattern = gradientPattern({{kBlack, kWhite}, steps, false, 0.0, area});
        int white = 0;
        std::vector<Rgba8> row(256);
        for (int y = 0; y < 64; ++y) {
            pattern.row(0, y, 256, row.data());
            for (int x = left; x < right; ++x) {
                EXPECT_TRUE(row[static_cast<std::size_t>(x)] == kBlack || row[static_cast<std::size_t>(x)] == kWhite);
                white += row[static_cast<std::size_t>(x)] == kWhite ? 1 : 0;
            }
        }
        return white / (64.0 * (right - left));
    };
    for (const GradientSteps steps : {GradientSteps::Matrix, GradientSteps::Random}) {
        EXPECT_NEAR(share(steps, 0, 32), 1.0 / 16.0, 0.03);
        EXPECT_NEAR(share(steps, 112, 144), 0.5, 0.03);
        EXPECT_NEAR(share(steps, 224, 256), 15.0 / 16.0, 0.03);
    }
    EXPECT_EQ(share(GradientSteps::Bands, 0, 128), 0.0);
    EXPECT_EQ(share(GradientSteps::Bands, 128, 256), 1.0);
    // Three colours from top to bottom, and from the middle outwards.
    std::vector<Rgba8> pixel(1);
    const Rgba8 red{200, 0, 0, 255};
    const FillPattern down = gradientPattern({{kBlack, red, kWhite}, GradientSteps::Smooth, false, 90.0, {0, 0, 9, 101}});
    down.row(4, 0, 1, pixel.data());
    EXPECT_LE(pixel[0].r, 3);
    down.row(4, 50, 1, pixel.data());
    EXPECT_EQ(pixel[0], red);
    const FillPattern round = gradientPattern({{kBlack, kWhite}, GradientSteps::Bands, true, 0.0, {0, 0, 100, 100}});
    round.row(50, 50, 1, pixel.data());
    EXPECT_EQ(pixel[0], kBlack);
    round.row(0, 0, 1, pixel.data());
    EXPECT_EQ(pixel[0], kWhite);
}
