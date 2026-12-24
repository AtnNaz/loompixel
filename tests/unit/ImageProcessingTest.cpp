#include "image_processing/ImageOperations.h"

#include "operations/Operation.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <memory>
#include <numbers>
#include <set>
#include <string>
#include <tuple>
#include <vector>

using namespace loom;

namespace {

constexpr Rgba8 kRed{200, 10, 20, 255};
constexpr Rgba8 kGreen{10, 160, 40, 255};
constexpr Rgba8 kBlue{20, 30, 180, 255};

const OperationRegistry& registry()
{
    static const OperationRegistry instance = [] {
        OperationRegistry r;
        registerImageOperations(r);
        return r;
    }();
    return instance;
}

Result<DocumentState> tryRun(const std::string& id, const DocumentState& state, const ParamSet& values = {},
                             const OperationContext& context = {})
{
    return registry().run(id, state, values, context);
}

DocumentState run(const std::string& id, const DocumentState& state, const ParamSet& values = {})
{
    Result<DocumentState> result = tryRun(id, state, values);
    EXPECT_TRUE(result.ok()) << id << ": " << (result.ok() ? "" : result.error().message);
    return result.ok() ? std::move(result).value() : state;
}

const TileGrid& pixels(const DocumentState& state) { return state.findLayer(state.activeLayer)->pixels; }
Rgba8 at(const DocumentState& state, int x, int y) { return pixels(state).pixel(x, y); }

/// One-layer design whose pixel (x, y) is paint(x, y).
template <typename Paint>
DocumentState paint(Size size, const Paint& color)
{
    DocumentState state = DocumentState::create(size, kTransparent);
    std::vector<Rgba8> row(static_cast<std::size_t>(size.width));
    for (int y = 0; y < size.height; ++y) {
        for (int x = 0; x < size.width; ++x)
            row[static_cast<std::size_t>(x)] = color(x, y);
        state.layers[0].pixels.writeRect({0, y, size.width, 1}, row.data(), size.width);
    }
    return state;
}

std::uint32_t noise(int x, int y)
{
    std::uint32_t v = static_cast<std::uint32_t>(x) * 374761393U + static_cast<std::uint32_t>(y) * 668265263U;
    v = (v ^ (v >> 13U)) * 1274126177U;
    return v ^ (v >> 16U);
}

/// Shapes, noise and transparency of every degree.
Rgba8 photoColor(int x, int y)
{
    const std::uint32_t n = noise(x, y);
    const int base = (x / 40 + y / 30) % 2 == 0 ? 60 : 180;
    const auto channel = [&](unsigned shift) {
        return static_cast<std::uint8_t>(base + static_cast<int>((n >> shift) % 41U) - 20 + (x + y) % 17);
    };
    std::uint8_t alpha = 255;
    if ((x / 90 + y / 70) % 4 == 1)
        alpha = static_cast<std::uint8_t>(n >> 24U);
    if ((x / 90 + y / 70) % 4 == 2 && (n & 7U) == 0)
        alpha = 0;
    return alpha == 0 ? kTransparent : Rgba8{channel(0), channel(5), channel(11), alpha};
}

/// Few colours, with specks of several sizes.
Rgba8 designColor(int x, int y)
{
    if (noise(x / 2, y) % 9U == 0)
        return (noise(x, y) & 1U) != 0 ? kGreen : kTransparent;
    const int dx = x % 60 - 30;
    const int dy = y % 60 - 30;
    return dx * dx + dy * dy < 400 ? kRed : kWhite;
}

std::shared_ptr<const MaskGrid> maskOf(Size size, const Rect& rect, std::uint8_t coverage = 255)
{
    auto mask = std::make_shared<MaskGrid>(size);
    for (int y = rect.top(); y < rect.bottom(); ++y)
        mask->fillSpan(y, rect.left(), rect.right(), coverage);
    return mask;
}

using Key = std::tuple<int, int, int, int>;
Key key(Rgba8 c) { return c.a == 0 ? Key{} : Key{c.r, c.g, c.b, c.a}; }
std::set<Key> colorsOf(const DocumentState& state)
{
    std::set<Key> colors;
    for (int y = 0; y < state.size.height; ++y) {
        for (int x = 0; x < state.size.width; ++x)
            colors.insert(key(at(state, x, y)));
    }
    return colors;
}

bool sharesAllTiles(const TileGrid& a, const TileGrid& b)
{
    for (int y = 0; y < a.rows(); ++y) {
        for (int x = 0; x < a.columns(); ++x) {
            if (a.tileData({x, y}) != b.tileData({x, y}))
                return false;
        }
    }
    return true;
}

/// First difference within `area`, where b is moved by `offset`; or "".
std::string firstDifference(const TileGrid& a, const TileGrid& b, const Rect& area, Point offset = {})
{
    for (int y = area.top(); y < area.bottom(); ++y) {
        for (int x = area.left(); x < area.right(); ++x) {
            if (key(a.pixel(x, y)) != key(b.pixel(x - offset.x, y - offset.y)))
                return "at " + std::to_string(x) + ", " + std::to_string(y) + ": " + toHex(a.pixel(x, y)) + " and "
                    + toHex(b.pixel(x - offset.x, y - offset.y));
        }
    }
    return {};
}

struct Case {
    std::string id;
    ParamSet values;
    int reach = 0; ///< how far a pixel can influence others
};

/// Everything that works in blocks on photos, with settings that do something.
std::vector<Case> photoCases()
{
    return {{"image.brightnessContrast", {{"brightness", std::int64_t{10}}, {"contrast", std::int64_t{30}}}},
            {"image.levels", {{"black", std::int64_t{30}}, {"white", std::int64_t{200}}, {"gamma", 1.4}}},
            {"image.colorCorrection", {{"temperature", std::int64_t{40}}, {"hue", std::int64_t{70}}}},
            {"image.greyscale", {}},
            {"image.invert", {}},
            {"image.median", {{"radius", std::int64_t{2}}}, 2},
            {"image.median", {{"radius", std::int64_t{5}}}, 5},
            {"image.bilateral", {{"radius", std::int64_t{4}}, {"tolerance", 40.0}}, 4},
            {"image.nonLocalMeans", {{"strength", 20.0}, {"search", std::int64_t{5}}}, 8},
            {"image.smooth", {{"method", std::string("gaussian")}, {"radius", std::int64_t{9}}}, 9},
            {"image.smooth", {{"method", std::string("box")}, {"radius", std::int64_t{40}}}, 40},
            {"image.sharpen", {{"amount", std::int64_t{180}}, {"radius", std::int64_t{4}}}, 4},
            {"image.threshold", {{"method", std::string("fixed")}}},
            {"image.threshold", {{"method", std::string("adaptive")}, {"radius", std::int64_t{12}}}, 12},
            {"image.edgeStrength", {}, 1},
            {"image.majority", {{"radius", std::int64_t{2}}, {"passes", std::int64_t{2}}}, 4}};
}

std::string nameOf(const Case& c)
{
    std::string name = c.id;
    for (const auto& [id, value] : c.values.values()) {
        if (const std::string* text = std::get_if<std::string>(&value))
            name += " " + *text;
        if (const std::int64_t* number = std::get_if<std::int64_t>(&value))
            name += " " + id + "=" + std::to_string(*number);
    }
    return name;
}

} // namespace

// ------------------------------------------------------- rules for all of them

TEST(ImageProcessing, DefaultsAreValidAndIdsAreStable)
{
    std::set<std::string> ids;
    for (const Operation& operation : registry().all()) {
        ids.insert(operation.id);
        EXPECT_TRUE(validate(operation.parameters, defaultParameters(operation.parameters)).ok()) << operation.id;
    }
    EXPECT_EQ(ids,
              (std::set<std::string>{
                  "image.autoContrast", "image.bilateral", "image.brightnessContrast", "image.colorCorrection",
                  "image.cropToContent", "image.cutOut", "image.edges", "image.edgeStrength", "image.greyscale",
                  "image.invert", "image.levels", "image.majority", "image.median", "image.nonLocalMeans",
                  "image.outlines", "image.removeBackground", "image.removeSpecks", "image.sharpen", "image.smooth",
                  "image.straighten", "image.threshold"}));
}

TEST(ImageProcessing, NeutralSettingsChangeNothing)
{
    const DocumentState state = paint({300, 200}, photoColor);
    const std::vector<Case> cases{
        {"image.brightnessContrast", {}},
        {"image.levels", {}},
        {"image.colorCorrection", {}},
        {"image.bilateral", {{"tolerance", 0.0}}},
        {"image.nonLocalMeans", {{"strength", 0.0}}},
        {"image.smooth", {{"radius", std::int64_t{0}}}},
        {"image.sharpen", {{"amount", std::int64_t{0}}}},
        {"image.removeSpecks", {{"size", std::int64_t{1}}}},
        {"image.straighten", {{"automatic", false}, {"angle", 0.0}}},
    };
    for (const Case& c : cases)
        EXPECT_TRUE(sharesAllTiles(pixels(run(c.id, state, c.values)), pixels(state))) << c.id;
}

TEST(ImageProcessing, EvenAreasStayAsTheyAre)
{
    // Averages of equal values are that value, at every transparency.
    const DocumentState state = paint({300, 200}, [](int x, int) { return x < 150 ? kBlue : Rgba8{250, 3, 77, 90}; });
    for (const Case& c : photoCases()) {
        if (c.reach == 0 || c.id == "image.threshold" || c.id == "image.edgeStrength")
            continue;
        const DocumentState result = run(c.id, state, c.values);
        EXPECT_EQ(firstDifference(pixels(state), pixels(result), {0, 0, 150 - c.reach, 200}), "") << nameOf(c);
        EXPECT_EQ(firstDifference(pixels(state), pixels(result), {150 + c.reach, 0, 150 - c.reach, 200}), "")
            << nameOf(c);
    }
}

TEST(ImageProcessing, ResultsDoNotDependOnTheDivisionIntoBlocks)
{
    // The same picture in another place meets the borders of blocks elsewhere.
    constexpr Point kOffset{37, 91};
    const Size size{760, 700};
    const DocumentState first = paint(size, photoColor);
    const DocumentState second
        = paint(size, [&](int x, int y) { return photoColor(x + kOffset.x, y + kOffset.y); });
    for (const Case& c : photoCases()) {
        const Rect common = Rect::fromEdges(kOffset.x + c.reach, kOffset.y + c.reach, size.width - c.reach,
                                            size.height - c.reach);
        EXPECT_EQ(firstDifference(pixels(run(c.id, first, c.values)), pixels(run(c.id, second, c.values)), common,
                                  kOffset),
                  "")
            << nameOf(c);
    }
    const DocumentState design = paint(size, designColor);
    const DocumentState moved = paint(size, [&](int x, int y) { return designColor(x + kOffset.x, y + kOffset.y); });
    for (const Case& c : {Case{"image.removeSpecks", {{"size", std::int64_t{7}}}, 60},
                          Case{"image.outlines", {{"width", std::int64_t{4}}}, 5}}) {
        const Rect common = Rect::fromEdges(kOffset.x + c.reach, kOffset.y + c.reach, size.width - c.reach,
                                            size.height - c.reach);
        EXPECT_EQ(firstDifference(pixels(run(c.id, design, c.values)), pixels(run(c.id, moved, c.values)), common,
                                  kOffset),
                  "")
            << nameOf(c);
    }
}

TEST(ImageProcessing, OnlySelectedPixelsChange)
{
    const Size size{500, 420};
    const Rect selected{110, 90, 230, 201};
    const DocumentState whole = paint(size, photoColor);
    DocumentState state = whole;
    state.selection = maskOf(size, selected);
    std::vector<Case> cases = photoCases();
    cases.back().values.set("passes", 1); // a second pass sees neighbours that a selection protects
    const std::size_t local = cases.size();
    cases.push_back({"image.autoContrast", {{"clip", 5.0}}});
    cases.push_back({"image.threshold", {{"method", std::string("otsu")}}});
    cases.push_back({"image.edges", {}});
    cases.push_back({"image.removeSpecks", {}});
    cases.push_back({"image.removeBackground", {{"background", std::string("color")}, {"tolerance", std::int64_t{80}}}});
    cases.push_back({"image.straighten", {{"automatic", false}, {"angle", 11.0}}});
    for (std::size_t i = 0; i < cases.size(); ++i) {
        const Case& c = cases[i];
        const DocumentState result = run(c.id, state, c.values);
        EXPECT_FALSE(sharesAllTiles(pixels(result), pixels(state))) << nameOf(c);
        for (const Rect& outside : {Rect{0, 0, 500, 90}, Rect{0, 291, 500, 129}, Rect{0, 90, 110, 201},
                                    Rect{340, 90, 160, 201}})
            EXPECT_EQ(firstDifference(pixels(state), pixels(result), outside), "") << nameOf(c);
        // What is next to the selection still counts, as without a selection.
        if (i < local)
            EXPECT_EQ(firstDifference(pixels(run(c.id, whole, c.values)), pixels(result), selected), "") << nameOf(c);
    }
}

TEST(ImageProcessing, SoftSelectionsAreMixedAsInFilterActiveLayer)
{
    const Size size{300, 260};
    DocumentState state = paint(size, photoColor);
    auto mask = std::make_shared<MaskGrid>(size);
    for (int y = 20; y < 240; ++y) {
        for (int x = 30; x < 290; ++x)
            mask->setPixel(x, y, static_cast<std::uint8_t>((x * 3 + y) % 256));
    }
    state.selection = mask;
    const auto expected = filterActiveLayer(state, 0, [](PixelImage& image) {
        for (Rgba8& c : image.pixels) {
            if (c.a != 0)
                c = {static_cast<std::uint8_t>(255 - c.r), static_cast<std::uint8_t>(255 - c.g),
                     static_cast<std::uint8_t>(255 - c.b), c.a};
        }
        return okStatus();
    });
    ASSERT_TRUE(expected.ok());
    EXPECT_EQ(firstDifference(pixels(expected.value()), pixels(run("image.invert", state)), {0, 0, 300, 260}), "");

    // The block filters use another path; compare one with its own hard result.
    DocumentState hard = state;
    hard.selection = nullptr;
    const DocumentState smooth = run("image.smooth", hard);
    const DocumentState soft = run("image.smooth", state);
    for (int y = 0; y < size.height; y += 7) {
        for (int x = 0; x < size.width; ++x)
            ASSERT_EQ(key(at(soft, x, y)), key(mixColors(at(state, x, y), at(smooth, x, y), mask->pixel(x, y))));
    }
}

TEST(ImageProcessing, HugeEvenCanvasStaysSmallInMemory)
{
    DocumentState state = DocumentState::create({kMaxCanvasDimension, kMaxCanvasDimension}, kWhite);
    state.layers[0].pixels.fillSpan(5000, 5000, 5100, kBlack);
    for (const char* id : {"image.invert", "image.greyscale", "image.threshold", "image.autoContrast"}) {
        const DocumentState result = run(id, state);
        EXPECT_LE(pixels(result).uniqueBytes(), 4 * kTileBytes) << id;
    }
    EXPECT_EQ(at(run("image.invert", state), 5050, 5000), kWhite);
    EXPECT_EQ(at(run("image.invert", state), 30000, 30000), kBlack);
    // Where the whole area is needed at once, there is a limit and a way out.
    const auto edges = tryRun("image.edges", state);
    ASSERT_FALSE(edges.ok());
    EXPECT_EQ(edges.error().code, ErrorCode::LimitExceeded);
    state.selection = maskOf(state.size, {4900, 4900, 300, 200});
    EXPECT_EQ(at(run("image.edges", state), 5050, 4950), kWhite);
}

TEST(ImageProcessing, CancellingStopsWithoutAResult)
{
    const DocumentState state = paint({600, 600}, photoColor);
    std::atomic<int> reports{0};
    OperationContext context;
    context.progress = [&](double fraction) {
        EXPECT_GE(fraction, 0.0);
        EXPECT_LE(fraction, 1.0);
        ++reports;
    };
    context.cancelled = [&] { return reports > 0; };
    for (const Case& c : {Case{"image.invert", {}}, Case{"image.median", {}},
                          Case{"image.nonLocalMeans", {{"search", std::int64_t{3}}}}, Case{"image.removeSpecks", {}},
                          Case{"image.edges", {}}, Case{"image.autoContrast", {}},
                          Case{"image.removeBackground", {{"background", std::string("color")}}},
                          Case{"image.cropToContent", {}}}) {
        reports = 0;
        const auto result = tryRun(c.id, state, c.values, context);
        ASSERT_FALSE(result.ok()) << c.id;
        EXPECT_EQ(result.error().code, ErrorCode::Cancelled) << c.id;
    }
}

TEST(ImageProcessing, LockedAndHiddenLayersAreRefused)
{
    DocumentState state = DocumentState::create({30, 30}, kWhite);
    state.layers[0].locked = true;
    EXPECT_FALSE(tryRun("image.invert", state).ok());
    EXPECT_FALSE(tryRun("image.median", state).ok());
    EXPECT_TRUE(tryRun("image.outlines", state).ok()) << "adds a layer and leaves the locked one alone";
    state.layers[0].locked = false;
    state.layers[0].visible = false;
    EXPECT_FALSE(tryRun("image.invert", state).ok());
}

TEST(ImageProcessing, EmptyLayersAndTinyDesignsWork)
{
    for (const Size size : {Size{1, 1}, Size{200, 1}, Size{3, 150}}) {
        for (const Rgba8 fill : {kTransparent, kRed}) {
            const DocumentState state = DocumentState::create(size, fill);
            for (const Case& c : photoCases()) {
                const DocumentState result = run(c.id, state, c.values);
                if (fill == kTransparent && c.id != "image.edgeStrength")
                    EXPECT_EQ(colorsOf(result), (std::set<Key>{Key{}})) << nameOf(c);
            }
            run("image.edges", state);
            run("image.removeSpecks", state);
            run("image.outlines", state);
            run("image.autoContrast", state);
        }
    }
}

// --------------------------------------------------------------- adjustments

TEST(ImageAdjustments, HaveExactValues)
{
    const DocumentState state = paint({4, 1}, [](int x, int) {
        return std::vector<Rgba8>{{10, 100, 240, 255}, {0, 128, 255, 40}, {77, 77, 77, 255}, kTransparent}
            [static_cast<std::size_t>(x)];
    });
    const DocumentState inverted = run("image.invert", state);
    EXPECT_EQ(at(inverted, 0, 0), (Rgba8{245, 155, 15, 255}));
    EXPECT_EQ(at(inverted, 1, 0), (Rgba8{255, 127, 0, 40}));
    EXPECT_EQ(at(inverted, 3, 0), kTransparent);
    EXPECT_TRUE(firstDifference(pixels(run("image.invert", inverted)), pixels(state), {0, 0, 4, 1}).empty());

    EXPECT_EQ(at(run("image.greyscale", state), 0, 0), (Rgba8{89, 89, 89, 255})); // 2.99 + 58.7 + 27.36
    EXPECT_EQ(at(run("image.greyscale", state), 2, 0), (Rgba8{77, 77, 77, 255}));
    EXPECT_EQ(at(run("image.greyscale", state, {{"method", std::string("average")}}), 0, 0),
              (Rgba8{117, 117, 117, 255}));
    EXPECT_EQ(at(run("image.greyscale", state, {{"method", std::string("lightness")}}), 0, 0),
              (Rgba8{125, 125, 125, 255}));

    const DocumentState levels
        = run("image.levels", state, {{"black", std::int64_t{50}}, {"white", std::int64_t{150}}});
    EXPECT_EQ(at(levels, 0, 0), (Rgba8{0, 128, 255, 255}));
    const DocumentState onlyBlue = run("image.levels", state,
                                       {{"black", std::int64_t{50}}, {"white", std::int64_t{150}},
                                        {"channel", std::string("blue")}});
    EXPECT_EQ(at(onlyBlue, 0, 0), (Rgba8{10, 100, 255, 255}));
    EXPECT_EQ(at(run("image.levels", state, {{"gamma", 2.0}}), 1, 0), (Rgba8{0, 181, 255, 40}));
    EXPECT_FALSE(tryRun("image.levels", state, {{"black", std::int64_t{200}}, {"white", std::int64_t{100}}}).ok());

    const DocumentState flat = run("image.brightnessContrast", state, {{"contrast", std::int64_t{-100}}});
    EXPECT_EQ(at(flat, 0, 0), (Rgba8{128, 128, 128, 255}));
    EXPECT_EQ(at(run("image.brightnessContrast", state, {{"brightness", std::int64_t{20}}}), 0, 0),
              (Rgba8{61, 151, 255, 255}));
}

TEST(ImageAdjustments, ColourCorrectionKeepsWhatItShould)
{
    const DocumentState state = paint({2, 1}, [](int x, int) { return x == 0 ? Rgba8{120, 120, 120, 255} : kRed; });
    const DocumentState hue = run("image.colorCorrection", state, {{"hue", std::int64_t{120}}});
    EXPECT_EQ(at(hue, 0, 0), (Rgba8{120, 120, 120, 255})) << "greys have no hue";
    EXPECT_GT(at(hue, 1, 0).g, at(hue, 1, 0).r) << "red moves towards green";
    const Rgba8 pale = at(run("image.colorCorrection", state, {{"saturation", std::int64_t{-100}}}), 1, 0);
    EXPECT_EQ(pale.r, pale.g);
    EXPECT_EQ(pale.g, pale.b);
    const Rgba8 warm = at(run("image.colorCorrection", state, {{"temperature", std::int64_t{50}}}), 0, 0);
    EXPECT_GT(warm.r, 120);
    EXPECT_LT(warm.b, 120);
    EXPECT_NEAR(0.213 * warm.r + 0.715 * warm.g + 0.072 * warm.b, 120, 1) << "keeps the brightness";
    EXPECT_LT(at(run("image.colorCorrection", state, {{"tint", std::int64_t{50}}}), 0, 0).g, 120);
}

TEST(ImageAdjustments, AutomaticContrastUsesTheSelectedPixels)
{
    DocumentState state = paint({200, 200}, [](int x, int y) {
        const auto v = static_cast<std::uint8_t>(y < 100 ? 100 + x / 4 : x);
        return Rgba8{v, static_cast<std::uint8_t>(v / 2), v, 255};
    });
    state.selection = maskOf(state.size, {0, 0, 200, 100});
    const DocumentState channels
        = run("image.autoContrast", state, {{"mode", std::string("channels")}, {"clip", 0.0}});
    EXPECT_EQ(at(channels, 0, 0), kBlack);
    EXPECT_EQ(at(channels, 199, 0), kWhite);
    EXPECT_EQ(at(channels, 199, 150), at(state, 199, 150));
    const DocumentState even = DocumentState::create({50, 50}, kRed);
    EXPECT_TRUE(sharesAllTiles(pixels(run("image.autoContrast", even)), pixels(even)));
}

// ------------------------------------------------------------------ threshold

TEST(ImageThreshold, GivesExactlyTheChosenColours)
{
    const DocumentState state = paint({400, 300}, photoColor);
    ParamSet values;
    values.setColor("dark", kRed);
    values.setColor("light", kGreen);
    for (const char* method : {"fixed", "otsu", "adaptive"}) {
        values.set("method", method);
        EXPECT_EQ(colorsOf(run("image.threshold", state, values)), (std::set<Key>{Key{}, key(kRed), key(kGreen)}))
            << method;
    }
}

TEST(ImageThreshold, LevelsSeparateWhereTheyShould)
{
    const DocumentState ramp = paint({256, 1}, [](int x, int) {
        const auto v = static_cast<std::uint8_t>(x);
        return Rgba8{v, v, v, 255};
    });
    const DocumentState fixed
        = run("image.threshold", ramp, {{"method", std::string("fixed")}, {"level", std::int64_t{70}}});
    for (int x = 0; x < 256; ++x)
        ASSERT_EQ(at(fixed, x, 0), x < 70 ? kBlack : kWhite);

    // Two uneven groups, 20..29 and 90..109: any level between them is right.
    const DocumentState groups = paint({300, 100}, [](int x, int y) {
        const auto v = static_cast<std::uint8_t>(x < 60 ? 20 + noise(x, y) % 10 : 90 + noise(x, y) % 20);
        return Rgba8{v, v, v, 255};
    });
    const DocumentState otsu = run("image.threshold", groups);
    for (int y = 0; y < 100; ++y) {
        for (int x = 0; x < 300; ++x)
            ASSERT_EQ(at(otsu, x, y), x < 60 ? kBlack : kWhite);
    }
    // Lines on paper that gets darker than the lines were at the other end.
    const DocumentState uneven = paint({400, 60}, [](int x, int) {
        const auto v = static_cast<std::uint8_t>(250 - x / 2 - (x % 20 == 0 ? 40 : 0));
        return Rgba8{v, v, v, 255};
    });
    const DocumentState adaptive = run("image.threshold", uneven, {{"method", std::string("adaptive")}});
    for (int x = 0; x < 400; ++x)
        ASSERT_EQ(at(adaptive, x, 30), x % 20 == 0 ? kBlack : kWhite) << x;
}

// -------------------------------------------------------------------- filters

TEST(ImageFilters, MedianHasOneResultWithAndWithoutTransparency)
{
    // One transparent pixel sends the whole block through the other algorithm.
    const auto opaque = [](int x, int y) {
        Rgba8 c = photoColor(x, y);
        c.a = 255;
        return c;
    };
    const DocumentState first = paint({250, 250}, opaque);
    DocumentState second = first;
    second.layers[0].pixels.setPixel(10, 10, kTransparent);
    for (const int radius : {1, 2, 3, 9}) {
        const ParamSet values{{"radius", std::int64_t{radius}}};
        EXPECT_EQ(firstDifference(pixels(run("image.median", first, values)),
                                  pixels(run("image.median", second, values)), {40, 40, 210, 210}),
                  "")
            << radius;
    }
}

TEST(ImageFilters, MedianRemovesStrayPixelsAndKeepsEdges)
{
    const DocumentState state = paint({60, 40}, [](int x, int y) {
        return x == 10 && y == 10 ? kBlack : x < 30 ? kWhite : kRed;
    });
    const DocumentState result = run("image.median", state);
    EXPECT_EQ(at(result, 10, 10), kWhite);
    for (int x = 0; x < 60; ++x)
        ASSERT_EQ(at(result, x, 20), x < 30 ? kWhite : kRed);
}

TEST(ImageFilters, NoiseReductionReducesNoiseAndKeepsEdges)
{
    const auto clean = [](int x) { return x < 100 ? 60 : 190; };
    const DocumentState state = paint({200, 120}, [&](int x, int y) {
        const auto v = static_cast<std::uint8_t>(clean(x) + static_cast<int>(noise(x, y) % 25U) - 12);
        return Rgba8{v, v, v, 255};
    });
    const auto error = [&](const DocumentState& s) {
        double sum = 0.0;
        for (int y = 0; y < 120; ++y) {
            for (int x = 0; x < 200; ++x)
                sum += std::pow(at(s, x, y).r - clean(x), 2.0);
        }
        return std::sqrt(sum / (200.0 * 120.0));
    };
    const double before = error(state);
    EXPECT_LT(error(run("image.bilateral", state, {{"tolerance", 40.0}})), before / 3);
    EXPECT_LT(error(run("image.nonLocalMeans", state, {{"strength", 15.0}})), before / 3);
    EXPECT_LT(error(run("image.median", state, {{"radius", std::int64_t{2}}})), before / 2);
}

TEST(ImageFilters, TransparentPixelsDoNotBleedIn)
{
    // Red next to transparent pixels that are green underneath.
    const DocumentState state = paint({100, 60}, [](int x, int) { return x < 50 ? kRed : Rgba8{0, 255, 0, 0}; });
    for (const Case& c : {Case{"image.smooth", {}}, Case{"image.smooth", {{"method", std::string("box")}}},
                          Case{"image.sharpen", {}}, Case{"image.bilateral", {}}, Case{"image.nonLocalMeans", {}},
                          Case{"image.median", {}}}) {
        const DocumentState result = run(c.id, state, c.values);
        for (int x = 0; x < 100; ++x) {
            const Rgba8 color = at(result, x, 30);
            if (color.a == 0)
                continue;
            ASSERT_NEAR(color.r, kRed.r, 1) << nameOf(c) << " " << x;
            ASSERT_NEAR(color.g, kRed.g, 1) << nameOf(c) << " " << x;
            if (c.id != "image.smooth")
                ASSERT_EQ(color.a, x < 50 ? 255 : 0) << nameOf(c) << " " << x;
        }
    }
    const DocumentState smooth = run("image.smooth", state);
    EXPECT_GT(at(smooth, 50, 30).a, 60);
    EXPECT_LT(at(smooth, 49, 30).a, 195);
    EXPECT_EQ(at(smooth, 0, 0), kRed) << "the edge of the canvas does not fade";
}

TEST(ImageFilters, BoxIsAnExactMean)
{
    const DocumentState state = paint({9, 9}, [](int x, int y) { return x == 4 && y == 4 ? kWhite : kBlack; });
    const DocumentState result
        = run("image.smooth", state, {{"method", std::string("box")}, {"radius", std::int64_t{1}}});
    for (int y = 0; y < 9; ++y) {
        for (int x = 0; x < 9; ++x) {
            const int expected = std::abs(x - 4) <= 1 && std::abs(y - 4) <= 1 ? 28 : 0; // 255 / 9
            ASSERT_EQ(at(result, x, y).r, expected);
        }
    }
}

TEST(ImageFilters, SharpenRaisesTheContrastOfEdgesOnly)
{
    const DocumentState state = paint({80, 20}, [](int x, int) {
        const auto v = static_cast<std::uint8_t>(x < 40 ? 100 : 150);
        return Rgba8{v, v, v, 255};
    });
    const DocumentState result = run("image.sharpen", state);
    EXPECT_LT(at(result, 39, 10).r, 100);
    EXPECT_GT(at(result, 40, 10).r, 150);
    EXPECT_EQ(at(result, 20, 10).r, 100);
    EXPECT_TRUE(sharesAllTiles(pixels(run("image.sharpen", state, {{"threshold", std::int64_t{60}}})), pixels(state)));
}

// ------------------------------------------------------------------- clean-up

TEST(ImageCleanUp, SpecksDisappearByTheirExactSize)
{
    // Squares of 1, 4, 9 and 16 pixels, one across the corner of four tiles,
    // and a thin slanting line.
    const std::vector<Rect> squares{{10, 10, 1, 1}, {20, 10, 2, 2}, {126, 126, 3, 3}, {50, 10, 4, 4}};
    const DocumentState state = paint({300, 300}, [&](int x, int y) {
        for (const Rect& r : squares) {
            if (r.contains(Point{x, y}))
                return kRed;
        }
        return x == y - 100 && x > 100 && x < 150 ? kBlue : kWhite;
    });
    for (const int size : {1, 2, 4, 5, 9, 10, 16, 17}) {
        const DocumentState result = run("image.removeSpecks", state, {{"size", std::int64_t{size}}});
        for (const Rect& r : squares)
            EXPECT_EQ(at(result, r.x, r.y), r.width * r.height < size ? kWhite : kRed) << size << " " << r.width;
        EXPECT_EQ(at(result, 120, 220), kBlue) << "connected over corners: 49 pixels";
    }
}

TEST(ImageCleanUp, SpecksInsideSpecksAreResolvedAndNoColourIsNew)
{
    const DocumentState nested = paint({60, 60}, [](int x, int y) {
        const int d = std::max(std::abs(x - 30), std::abs(y - 30));
        return d == 0 ? kBlue : d <= 1 ? kGreen : d <= 2 ? kRed : kWhite;
    });
    EXPECT_EQ(colorsOf(run("image.removeSpecks", nested, {{"size", std::int64_t{20}}})),
              (std::set<Key>{key(kWhite)}));

    const DocumentState state = paint({300, 300}, designColor);
    for (const Case& c : {Case{"image.removeSpecks", {{"size", std::int64_t{12}}}}, Case{"image.majority", {}},
                          Case{"image.majority", {{"radius", std::int64_t{3}}, {"passes", std::int64_t{4}}}}}) {
        const std::set<Key> before = colorsOf(state);
        const std::set<Key> after = colorsOf(run(c.id, state, c.values));
        EXPECT_TRUE(std::includes(before.begin(), before.end(), after.begin(), after.end())) << nameOf(c);
    }
}

TEST(ImageCleanUp, MajorityTakesTheMostFrequentNeighbour)
{
    // One blue pixel with six red and two white neighbours.
    const DocumentState state = paint({30, 30}, [](int x, int y) {
        return x == 10 && y == 10 ? kBlue : x == 9 && y <= 10 ? kWhite : kRed;
    });
    const DocumentState result = run("image.majority", state);
    EXPECT_EQ(at(result, 10, 10), kRed);
    EXPECT_EQ(at(result, 20, 20), kRed);
    // In a tie a pixel keeps its colour, also at the edge of the canvas.
    const DocumentState halves = paint({30, 2}, [](int x, int) { return x < 15 ? kRed : kWhite; });
    EXPECT_TRUE(sharesAllTiles(pixels(run("image.majority", halves)), pixels(halves)));
}

// ---------------------------------------------------------- edges and outlines

TEST(ImageEdges, CannyDrawsOneLineInTheChosenColours)
{
    const DocumentState state = paint({200, 200}, [](int x, int) { return x < 100 ? kBlack : kWhite; });
    ParamSet values;
    values.setColor("line", kRed);
    values.setColor("background", kTransparent);
    const DocumentState result = run("image.edges", state, values);
    EXPECT_EQ(colorsOf(result), (std::set<Key>{Key{}, key(kRed)}));
    for (int y = 0; y < 200; ++y) {
        int count = 0;
        for (int x = 0; x < 200; ++x) {
            if (at(result, x, y) == kRed) {
                ++count;
                ASSERT_NEAR(x, 99.5, 1);
            }
        }
        ASSERT_EQ(count, 1) << y;
    }
}

TEST(ImageEdges, StrengthIsProportionalToTheStep)
{
    const DocumentState state = paint({60, 20}, [](int x, int) {
        const auto v = static_cast<std::uint8_t>(x < 20 ? 0 : x < 40 ? 100 : 255);
        return Rgba8{v, v, v, 255};
    });
    const DocumentState result = run("image.edgeStrength", state);
    EXPECT_EQ(at(result, 10, 10), kWhite);
    EXPECT_EQ(at(result, 19, 10), (Rgba8{155, 155, 155, 255}));
    EXPECT_EQ(at(result, 40, 10), (Rgba8{100, 100, 100, 255}));
}

TEST(ImageEdges, OutlinesAreOnePixelWideOnTheDarkerSide)
{
    const Rect square{100, 110, 50, 40}; // across tile borders
    DocumentState state
        = paint({200, 200}, [&](int x, int y) { return square.contains(Point{x, y}) ? kRed : kWhite; });
    state.groups.push_back({7, "G", true, false, 1.0F});
    state.layers[0].group = 7;
    const Rect inner{101, 111, 48, 38};
    for (const char* source : {"colors", "threshold"}) {
        ParamSet values{{"source", std::string(source)}, {"level", std::int64_t{200}}};
        values.setColor("line", kBlue);
        const DocumentState result = run("image.outlines", state, values);
        ASSERT_EQ(result.layers.size(), 2U);
        EXPECT_EQ(result.activeLayer, result.layers[1].id);
        EXPECT_EQ(result.layers[1].group, 7U);
        EXPECT_TRUE(sharesAllTiles(result.layers[0].pixels, state.layers[0].pixels));
        for (int y = 0; y < 200; ++y) {
            for (int x = 0; x < 200; ++x) {
                const Point p{x, y};
                ASSERT_EQ(at(result, x, y), square.contains(p) && !inner.contains(p) ? kBlue : kTransparent)
                    << source << " " << x << " " << y;
            }
        }
    }
}

TEST(ImageEdges, OutlinesHaveTheRequestedWidth)
{
    const DocumentState state = paint({200, 60}, [](int x, int) { return x < 90 ? kWhite : kBlack; });
    for (const int width : {1, 2, 3, 8, 50}) {
        const DocumentState result = run("image.outlines", state, {{"width", std::int64_t{width}}});
        int count = 0;
        for (int x = 0; x < 200; ++x) {
            if (at(result, x, 30) == kBlack)
                ++count;
        }
        EXPECT_EQ(count, width);
        EXPECT_EQ(at(result, 90, 30), kBlack);
    }
    DocumentState selected = state;
    selected.selection = maskOf(state.size, {0, 10, 200, 10});
    const DocumentState part = run("image.outlines", selected);
    EXPECT_EQ(at(part, 90, 9), kTransparent);
    EXPECT_EQ(at(part, 90, 10), kBlack);
    EXPECT_EQ(at(part, 90, 20), kTransparent);
}

// ------------------------------------------------------------------ background

TEST(ImageBackground, IsRemovedOnlyWhereItReachesTheEdge)
{
    // A ring whose hole has the colour of the background, larger than a tile.
    const auto inRing = [](int x, int y) {
        const double r = std::hypot(x - 200, y - 200);
        return r >= 140 && r < 150;
    };
    const DocumentState state = paint({400, 400}, [&](int x, int y) {
        const auto v = static_cast<std::uint8_t>(240 + noise(x, y) % 9U);
        return inRing(x, y) ? kRed : Rgba8{v, v, v, 255};
    });
    const DocumentState result = run("image.removeBackground", state);
    const DocumentState everywhere = run("image.removeBackground", state, {{"contiguous", false}});
    for (int y = 0; y < 400; ++y) {
        for (int x = 0; x < 400; ++x) {
            const bool outside = std::hypot(x - 200, y - 200) >= 150;
            ASSERT_EQ(key(at(result, x, y)), outside ? Key{} : key(at(state, x, y))) << x << " " << y;
            ASSERT_EQ(at(everywhere, x, y), inRing(x, y) ? kRed : kTransparent);
        }
    }
    const auto again = tryRun("image.removeBackground", result);
    ASSERT_FALSE(again.ok()) << "the edge is transparent already";
    EXPECT_EQ(again.error().code, ErrorCode::InvalidArgument);
}

TEST(ImageBackground, FollowsNarrowPathsThroughManyTiles)
{
    // Floors with gaps at alternating ends and one entrance at the top. The
    // floor in row 399 has no gap, so everything below it is closed off.
    const DocumentState state = paint({500, 500}, [](int x, int y) {
        if (x == 0 || x == 499 || y == 499 || (y == 0 && x != 250))
            return kBlack;
        const bool gap = (y / 20) % 2 == 0 ? x < 3 : x >= 497;
        return y % 20 == 19 && (!gap || y == 399) ? kBlack : kWhite;
    });
    const DocumentState result = run("image.removeBackground", state,
                                     {{"background", std::string("color")}, {"tolerance", std::int64_t{0}}});
    // Reference: a plain flood fill over the whole canvas.
    std::vector<char> reached(500 * 500, 0);
    std::vector<Point> open;
    const auto visit = [&](int x, int y) {
        if (x < 0 || y < 0 || x >= 500 || y >= 500 || at(state, x, y) != kWhite)
            return;
        char& mark = reached[static_cast<std::size_t>(y * 500 + x)];
        if (mark == 0) {
            mark = 1;
            open.push_back({x, y});
        }
    };
    for (int i = 0; i < 500; ++i) {
        visit(i, 0);
        visit(i, 499);
        visit(0, i);
        visit(499, i);
    }
    while (!open.empty()) {
        const Point p = open.back();
        open.pop_back();
        visit(p.x - 1, p.y);
        visit(p.x + 1, p.y);
        visit(p.x, p.y - 1);
        visit(p.x, p.y + 1);
    }
    int kept = 0;
    for (int y = 0; y < 500; ++y) {
        for (int x = 0; x < 500; ++x) {
            const bool gone = reached[static_cast<std::size_t>(y * 500 + x)] != 0;
            ASSERT_EQ(at(result, x, y), gone ? kTransparent : at(state, x, y)) << x << " " << y;
            kept += at(result, x, y) == kWhite ? 1 : 0;
        }
    }
    EXPECT_EQ(kept, 498 * (4 * 19 + 19) + 4 * 2);
}

TEST(ImageBackground, StartsFromTheEdgeOfTheSelection)
{
    DocumentState state = paint({300, 300}, [](int x, int y) {
        return Rect{140, 140, 20, 20}.contains(Point{x, y}) ? kRed : Rect{50, 50, 200, 200}.contains(Point{x, y}) ? kGreen : kBlack;
    });
    state.selection = maskOf(state.size, {100, 100, 100, 100});
    const DocumentState result = run("image.removeBackground", state);
    EXPECT_EQ(at(result, 110, 110), kTransparent);
    EXPECT_EQ(at(result, 150, 150), kRed);
    EXPECT_EQ(at(result, 99, 150), kGreen);
    EXPECT_EQ(at(result, 10, 10), kBlack);
}

TEST(ImageBackground, CutOutFindsTheObjectAndRepeatsExactly)
{
    const auto inside = [](int x, int y) { return std::hypot(x - 100, y - 90) < 35; };
    DocumentState state = paint({200, 180}, [&](int x, int y) {
        const auto n = static_cast<int>(noise(x, y) % 21U) - 10;
        return inside(x, y) ? Rgba8{static_cast<std::uint8_t>(200 + n), 60, static_cast<std::uint8_t>(40 + n), 255}
                            : Rgba8{static_cast<std::uint8_t>(60 + n), static_cast<std::uint8_t>(120 + n), 90, 255};
    });
    EXPECT_FALSE(tryRun("image.cutOut", state).ok()) << "needs a selection";
    state.selection = maskOf(state.size, Rect::fromSize(state.size));
    EXPECT_FALSE(tryRun("image.cutOut", state).ok()) << "needs some background outside";

    state.selection = maskOf(state.size, {50, 40, 100, 100});
    const DocumentState result = run("image.cutOut", state);
    ASSERT_EQ(result.layers.size(), 2U);
    int wrong = 0;
    for (int y = 0; y < 180; ++y) {
        for (int x = 0; x < 200; ++x) {
            const Rgba8 c = at(result, x, y);
            wrong += (c.a != 0) != inside(x, y) ? 1 : 0;
            if (c.a != 0)
                ASSERT_EQ(c, at(state, x, y));
        }
    }
    EXPECT_LT(wrong, 40);
    EXPECT_EQ(firstDifference(pixels(run("image.cutOut", state)), pixels(result), {0, 0, 200, 180}), "");

    const DocumentState cleared = run("image.cutOut", state, {{"result", std::string("clear")}});
    EXPECT_EQ(cleared.layers.size(), 1U);
    EXPECT_EQ(at(cleared, 55, 45), kTransparent);
    EXPECT_EQ(firstDifference(pixels(cleared), pixels(state), {0, 0, 200, 40}), "");
    EXPECT_EQ(firstDifference(pixels(cleared), pixels(state), {150, 0, 50, 180}), "");
    EXPECT_EQ(at(cleared, 100, 90), at(state, 100, 90));

    DocumentState large = DocumentState::create({9000, 9000}, kWhite);
    large.selection = maskOf(large.size, {100, 100, 8000, 8000});
    const auto refused = tryRun("image.cutOut", large);
    ASSERT_FALSE(refused.ok());
    EXPECT_EQ(refused.error().code, ErrorCode::LimitExceeded);
}

TEST(ImageBackground, CutOutOfALargeAreaFollowsTheObjectPixelByPixel)
{
    // Large enough to be separated at reduced size first.
    const auto distance = [](int x, int y) { return std::hypot(x - 450, (y - 330) * 1.5) - 230.0; };
    DocumentState state = paint({900, 700}, [&](int x, int y) {
        const auto n = static_cast<std::uint8_t>(noise(x, y) % 16U);
        return distance(x, y) < 0 ? Rgba8{static_cast<std::uint8_t>(190 + n), 60, n, 255}
                                  : Rgba8{n, static_cast<std::uint8_t>(110 + n), 160, 255};
    });
    for (const Rect& selected : {Rect{150, 100, 600, 480}, Rect{0, 0, 900, 698}}) {
        state.selection = maskOf(state.size, selected);
        const DocumentState result = run("image.cutOut", state);
        for (int y = 0; y < 700; ++y) {
            for (int x = 0; x < 900; ++x) {
                if (std::abs(distance(x, y)) > 2.0)
                    ASSERT_EQ(at(result, x, y).a != 0, distance(x, y) < 0) << x << " " << y;
            }
        }
    }
}

TEST(ImageBackground, CropsAllLayersToTheContent)
{
    DocumentState state = paint({300, 280}, [](int x, int y) {
        const auto v = static_cast<std::uint8_t>(245 + noise(x, y) % 6U);
        return Rect{60, 70, 90, 100}.contains(Point{x, y}) ? kRed : x == 250 && y == 3 ? kBlack : Rgba8{v, v, v, 255};
    });
    Layer upper;
    upper.id = 2;
    upper.pixels = TileGrid(state.size);
    upper.pixels.setPixel(40, 100, kBlue);
    state.layers.push_back(upper);
    state.selection = maskOf(state.size, Rect::fromSize(state.size));

    const DocumentState exact = run("image.cropToContent", state);
    EXPECT_EQ(exact.size, (Size{211, 167})) << "40..250 x 3..169: the dust counts";
    DocumentState result = run("image.cropToContent", state, {{"least", std::int64_t{2}}});
    EXPECT_EQ(result.size, (Size{90, 100})) << "single pixels do not count";
    EXPECT_EQ(at(result, 0, 0), kRed);
    EXPECT_EQ(at(result, 89, 99), kRed);
    EXPECT_EQ(result.selection->size(), result.size);
    EXPECT_EQ(result.layers[1].pixels.size(), result.size);
    result = run("image.cropToContent", state, {{"least", std::int64_t{2}}, {"border", std::int64_t{65}}});
    EXPECT_EQ(result.size, (Size{215, 230})) << "the border ends at the canvas";

    EXPECT_FALSE(tryRun("image.cropToContent", DocumentState::create({50, 50}, kWhite)).ok());
    EXPECT_TRUE(registry().find("image.cropToContent")->destructive);
}

// ------------------------------------------------------------------ straighten

namespace {

/// Stripes and a frame, turned clockwise by `degrees` around the middle.
DocumentState skewedScan(Size size, double degrees, bool stripes = true)
{
    const double c = std::cos(degrees * std::numbers::pi / 180.0);
    const double s = std::sin(degrees * std::numbers::pi / 180.0);
    return paint(size, [&](int x, int y) {
        const double dx = x + 0.5 - size.width / 2.0;
        const double dy = y + 0.5 - size.height / 2.0;
        const double u = c * dx + s * dy;
        const double v = -s * dx + c * dy;
        const bool inside = std::abs(u) < size.width * 0.35 && std::abs(v) < size.height * 0.35;
        const bool dark = inside && (!stripes || std::fmod(v + 1000.0, 40.0) < 12.0);
        const auto value = static_cast<std::uint8_t>((dark ? 50 : 220) + noise(x, y) % 20U);
        return Rgba8{value, value, value, 255};
    });
}

} // namespace

TEST(ImageStraighten, FindsTheAngleOfAScan)
{
    for (const double skew : {-12.3, -3.0, -0.4, 1.7, 6.5, 14.0}) {
        for (const bool stripes : {true, false}) {
            const DocumentState scan = skewedScan({900, 700}, skew, stripes);
            const DocumentState result = run("image.straighten", scan);
            // Where the frame or the stripes start must not vary along a line.
            const auto topAt = [&](int x) {
                int y = 100;
                while (y < 600 && at(result, x, y).r > 135)
                    ++y;
                return y;
            };
            EXPECT_NEAR(topAt(170), topAt(730), 1) << skew << (stripes ? " stripes" : " frame");
        }
    }
}

TEST(ImageStraighten, SaysWhenThereIsNothingToGoBy)
{
    const auto random = [](int x, int y) {
        const auto v = static_cast<std::uint8_t>(noise(x, y));
        return Rgba8{v, v, v, 255};
    };
    const auto disc = [](int x, int y) { return std::hypot(x - 150, y - 150) < 100 ? kBlack : kWhite; };
    EXPECT_FALSE(tryRun("image.straighten", paint({400, 300}, random)).ok());
    EXPECT_FALSE(tryRun("image.straighten", paint({300, 300}, disc)).ok());
    EXPECT_FALSE(tryRun("image.straighten", DocumentState::create({300, 300}, kWhite)).ok());
    EXPECT_FALSE(tryRun("image.straighten", DocumentState::create({3, 3}, kWhite)).ok());
}

TEST(ImageStraighten, TurnsClockwiseAroundTheMiddle)
{
    const DocumentState state = paint({201, 201}, [](int x, int y) {
        return std::abs(x - 180) <= 2 && std::abs(y - 100) <= 2 ? kRed : kWhite;
    });
    ParamSet values{{"automatic", false}, {"angle", 30.0}, {"sampling", std::string("exact")}};
    values.setColor("fill", kGreen);
    const DocumentState result = run("image.straighten", state, values);
    EXPECT_EQ(at(result, 169, 140), kRed); // 80 x (cos 30°, sin 30°) from the middle
    EXPECT_EQ(at(result, 0, 0), kGreen);
    EXPECT_EQ(at(result, 100, 100), kWhite);
    EXPECT_EQ(colorsOf(result), (std::set<Key>{key(kRed), key(kWhite), key(kGreen)}));
    // The smooth way there and back stays close to the original.
    const DocumentState photo = skewedScan({300, 300}, 0.0, false);
    const DocumentState back = run("image.straighten",
                                   run("image.straighten", photo, {{"automatic", false}, {"angle", 7.0}}),
                                   {{"automatic", false}, {"angle", -7.0}});
    EXPECT_NEAR(at(back, 150, 150).r, 60, 15);
    EXPECT_NEAR(at(back, 40, 150).r, 230, 15);
}
