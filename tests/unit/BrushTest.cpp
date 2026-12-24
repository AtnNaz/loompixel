// Soft brush, pattern brush, motif brush, symmetry pencil.

#include "DrawingToolbox.h"

#include "brushes/StrokeWalker.h"

#include <gtest/gtest.h>

#include <cmath>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

using namespace loom;
using loom::test::at;
using loom::test::kInk;
using loom::test::maskOf;
using loom::test::Picture;
using loom::test::Toolbox;

namespace {

ParamSet with(std::initializer_list<std::pair<const std::string, int>> values)
{
    ParamSet set;
    for (const auto& [id, value] : values)
        set.set(id, value);
    return set;
}

bool sameDesign(const Toolbox& a, const Toolbox& b)
{
    for (int y = 0; y < a.document.size().height; ++y) {
        for (int x = 0; x < a.document.size().width; ++x) {
            if (a.pixel(x, y) != b.pixel(x, y))
                return false;
        }
    }
    return true;
}

/// Every pixel has a colour of its own.
PixelImagePtr numbered(Size size)
{
    auto image = std::make_shared<PixelImage>(size);
    for (int y = 0; y < size.height; ++y) {
        for (int x = 0; x < size.width; ++x)
            image->row(y)[x] = {static_cast<std::uint8_t>(10 + x), static_cast<std::uint8_t>(10 + y), 77, 255};
    }
    return image;
}

} // namespace

TEST(StrokeWalker, SpacingDoesNotDependOnTheEvents)
{
    const auto positions = [](const std::vector<double>& events) {
        drawing::StrokeWalker walker({0, 0}, 1.0, 7.0);
        std::vector<double> result;
        for (const double x : events) {
            walker.walk({x, 0}, 1.0, [&](PointF p, double) {
                result.push_back(p.x);
                return 7.0;
            });
        }
        return result;
    };
    std::vector<double> small;
    for (int i = 1; i <= 100; ++i)
        small.push_back(i);
    const std::vector<double> one = positions({100});
    const std::vector<double> many = positions(small);
    ASSERT_EQ(one.size(), 14U);
    ASSERT_EQ(many.size(), 14U);
    for (std::size_t i = 0; i < one.size(); ++i) {
        EXPECT_NEAR(one[i], 7.0 * static_cast<double>(i + 1), 1e-9);
        EXPECT_NEAR(many[i], one[i], 1e-9);
    }
}

// -------------------------------------------------------------- soft brush

TEST(SoftBrush, HardOpaqueCentreIsExactlyTheInk)
{
    Toolbox box(60, 60);
    box.tip = {21, BrushShape::Round};
    box.drag("brush", {at(30, 30)}, with({{"hardness", 100}}));
    EXPECT_EQ(box.pixel(30, 30), kInk);
    EXPECT_EQ(box.pixel(21, 30), kInk);
    EXPECT_EQ(box.pixel(41, 30), kWhite);
    EXPECT_EQ(box.pixel(30, 41), kWhite);
    // Symmetric about the pixel it was centred on.
    for (int y = 0; y < 60; ++y) {
        for (int x = 1; x < 60; ++x)
            ASSERT_EQ(box.pixel(x, y), box.pixel(60 - x, y));
    }
}

TEST(SoftBrush, OverlappingDabsDoNotDarken)
{
    Toolbox box(100, 40);
    box.tip = {20, BrushShape::Round};
    std::vector<PointerSample> toAndFro;
    for (int i = 0; i < 6; ++i)
        toAndFro.push_back(i % 2 == 0 ? at(20, 20) : at(80, 20));
    box.drag("brush", toAndFro, with({{"opacity", 50}, {"hardness", 100}, {"spacing", 5}}));
    const Rgba8 half = mixColors(kWhite, kInk, 128);
    for (int x = 20; x <= 80; ++x)
        ASSERT_EQ(box.pixel(x, 20), half) << x;
    // A second stroke is a second coat.
    box.drag("brush", {at(20, 20), at(80, 20)}, with({{"opacity", 50}, {"hardness", 100}}));
    EXPECT_EQ(box.pixel(50, 20), mixColors(half, kInk, 128));
    ASSERT_TRUE(box.document.undo());
    EXPECT_EQ(box.pixel(50, 20), half);
    ASSERT_TRUE(box.document.undo());
    EXPECT_EQ(box.colorCount(), 1U);
}

TEST(SoftBrush, FadesOutwards)
{
    Toolbox box(80, 80);
    box.tip = {60, BrushShape::Round};
    box.drag("brush", {at(40, 40)}, with({{"hardness", 0}}));
    int previous = box.pixel(40, 40).g;
    EXPECT_EQ(previous, kInk.g);
    for (int x = 41; x < 72; ++x) {
        const int now = box.pixel(x, 40).g;
        EXPECT_GE(now, previous);
        previous = now;
    }
    EXPECT_EQ(previous, 255);
}

TEST(SoftBrush, TipCanBeFlatAndTurned)
{
    Toolbox flat(80, 80);
    flat.tip = {40, BrushShape::Round};
    flat.drag("brush", {at(40, 40)}, with({{"hardness", 100}, {"roundness", 25}}));
    EXPECT_EQ(flat.pixel(55, 40), kInk);
    EXPECT_EQ(flat.pixel(40, 55), kWhite);
    ParamSet turned = with({{"hardness", 100}, {"roundness", 25}});
    turned.set("rotation", 90.0);
    Toolbox upright(80, 80);
    upright.tip = {40, BrushShape::Round};
    upright.drag("brush", {at(40, 40)}, turned);
    for (int y = 0; y < 80; ++y) {
        for (int x = 0; x < 80; ++x)
            ASSERT_EQ(upright.pixel(x, y), flat.pixel(y, x));
    }
}

TEST(SoftBrush, PressureScalesSizeAndOpacity)
{
    PointerSample light = at(40, 40);
    light.pressure = 0.5;
    const auto dab = [&](const char* option) {
        Toolbox box(80, 80);
        box.tip = {40, BrushShape::Round};
        ParamSet options = with({{"hardness", 100}});
        options.set(option, ParamValue(true));
        box.drag("brush", {light}, options);
        return std::pair{box.pixel(40, 40), box.pixel(55, 40)};
    };
    EXPECT_EQ(dab("pressureSize"), (std::pair{kInk, kWhite}));
    const Rgba8 half = mixColors(kWhite, kInk, 128);
    EXPECT_EQ(dab("pressureOpacity"), (std::pair{half, half}));
}

TEST(SoftBrush, SelectionAndRepeat)
{
    DocumentState state = DocumentState::create({100, 60}, kWhite);
    state.selection = maskOf(state.size, {0, 0, 50, 60});
    Toolbox selected(state);
    selected.tip = {20, BrushShape::Round};
    selected.drag("brush", {at(20, 30), at(80, 30)});
    EXPECT_EQ(selected.pixel(49, 30), kInk);
    EXPECT_EQ(selected.pixel(50, 30), kWhite);

    state.selection = nullptr;
    state.rapport.drawAcross = true;
    Toolbox across(state);
    across.tip = {20, BrushShape::Round};
    across.drag("brush", {at(0, 30)}, with({{"opacity", 50}}));
    for (int i = 1; i < 12; ++i)
        EXPECT_EQ(across.pixel(i, 30), across.pixel(100 - i, 30)) << i;
    EXPECT_EQ(across.pixel(0, 30), mixColors(kWhite, kInk, 128));

    // Once round the repeat and on: the strongest coverage counts, not the last.
    Toolbox round(state);
    round.tip = {20, BrushShape::Round};
    round.drag("brush", {at(10, 30), at(110, 36)}, with({{"opacity", 50}, {"hardness", 0}, {"spacing", 5}}));
    Toolbox once(state);
    once.tip = {20, BrushShape::Round};
    once.drag("brush", {at(10, 30)}, with({{"opacity", 50}, {"hardness", 0}, {"spacing", 5}}));
    EXPECT_LE(round.pixel(10, 30).g, once.pixel(10, 30).g);
}

TEST(SoftBrush, TranslucentInkLeavesAnOpaqueDesignOpaque)
{
    Toolbox box(20, 20);
    box.color = {200, 10, 20, 128};
    box.tip = {9, BrushShape::Round};
    box.drag("brush", {at(10, 10)}, with({{"hardness", 100}}));
    EXPECT_EQ(box.pixel(10, 10), mixColors(kWhite, kInk, 128));
}

TEST(SoftBrush, CancelRestores)
{
    Toolbox box(200, 200);
    box.tip = {50, BrushShape::Round};
    const auto stroke = box.begin("brush", at(20, 20));
    stroke->dragged(at(180, 180));
    EXPECT_GT(box.colorCount(), 10U);
    stroke->cancel();
    EXPECT_EQ(box.colorCount(), 1U);
    EXPECT_FALSE(box.document.canUndo());
}

// ----------------------------------------------------------- pattern brush

TEST(PatternBrush, AlignsToTheCanvasOrTheStroke)
{
    const PixelImagePtr pattern = numbered({5, 3});
    Toolbox canvas(40, 30);
    canvas.pattern = pattern;
    canvas.tip = {7, BrushShape::Square};
    canvas.drag("pattern-brush", {at(12, 11), at(30, 20)});
    Toolbox stroke(40, 30);
    stroke.pattern = pattern;
    stroke.tip = {7, BrushShape::Square};
    ParamSet options = with({{"offsetX", 1}});
    options.set("align", "stroke");
    stroke.drag("pattern-brush", {at(12, 11), at(30, 20)}, options);
    int painted = 0;
    for (int y = 0; y < 30; ++y) {
        for (int x = 0; x < 40; ++x) {
            ASSERT_EQ(canvas.pixel(x, y) == kWhite, stroke.pixel(x, y) == kWhite);
            if (canvas.pixel(x, y) == kWhite)
                continue;
            ++painted;
            ASSERT_EQ(canvas.pixel(x, y), pattern->at(x % 5, y % 3));
            ASSERT_EQ(stroke.pixel(x, y), pattern->at((x - 13 + 50) % 5, (y - 11 + 30) % 3));
        }
    }
    EXPECT_GT(painted, 150);
}

TEST(PatternBrush, ScalesAndTurnsWithoutNewColours)
{
    const PixelImagePtr pattern = numbered({4, 3});
    const auto painted = [&](double scale, double rotation) {
        auto box = std::make_unique<Toolbox>(24, 24);
        box->pattern = pattern;
        box->tip = {60, BrushShape::Square};
        ParamSet options;
        options.set("scale", scale);
        options.set("rotation", rotation);
        box->drag("pattern-brush", {at(12, 12)}, options);
        return box;
    };
    const auto doubled = painted(200, 0);
    const auto turned = painted(100, 90);
    for (int y = 0; y < 24; ++y) {
        for (int x = 0; x < 24; ++x) {
            ASSERT_EQ(doubled->pixel(x, y), pattern->at(x / 2 % 4, y / 2 % 3));
            // Turned clockwise: the pattern's rows run downwards, right to left.
            ASSERT_EQ(turned->pixel(x, y), pattern->at(y % 4, (23 - x) % 3));
        }
    }
    EXPECT_LE(painted(137.5, 33)->colorCount(), 12U);
}

TEST(PatternBrush, KeepsTheDesignUnderTransparentPixelsAndNeedsAPattern)
{
    auto pattern = std::make_shared<PixelImage>(Size{2, 1}, kInk);
    pattern->row(0)[1] = kTransparent;
    Toolbox box(6, 1);
    box.pattern = pattern;
    box.tip = {3, BrushShape::Square};
    box.drag("pattern-brush", {at(0, 0), at(5, 0)});
    EXPECT_EQ(box.picture(), (Picture{"#.#.#."}));
    box.pattern = nullptr;
    EXPECT_FALSE(box.begin("pattern-brush", at(1, 0)));
    EXPECT_EQ(box.refusal, ToolRefusal::NoPattern);
}

TEST(PatternBrush, ContinuesAcrossTheRepeat)
{
    const PixelImagePtr pattern = numbered({5, 5});
    DocumentState state = DocumentState::create({20, 20}, kWhite);
    state.rapport.drawAcross = true;
    Toolbox box(state);
    box.pattern = pattern;
    box.tip = {5, BrushShape::Square};
    box.drag("pattern-brush", {at(19, 10)});
    EXPECT_EQ(box.pixel(0, 10), pattern->at(0, 0));
    EXPECT_EQ(box.pixel(1, 10), pattern->at(1, 0));
    EXPECT_EQ(box.pixel(2, 10), kWhite);
    EXPECT_EQ(box.pixel(17, 12), pattern->at(2, 2));
}

// ------------------------------------------------------------- motif brush

TEST(MotifBrush, PlacesExactCopiesAtEvenDistances)
{
    const PixelImagePtr motif = numbered({5, 4});
    Toolbox box(100, 20);
    box.motif = motif;
    box.drag("motif-brush", {at(10, 10), at(33, 10), at(57, 10)}, with({{"spacing", 400}})); // 20 px
    for (int y = 0; y < 20; ++y) {
        for (int x = 0; x < 100; ++x) {
            Rgba8 expected = kWhite;
            for (const int left : {8, 28, 48}) {
                if (const Rgba8 c = motif->at(x - left, y - 8); c.a != 0)
                    expected = c;
            }
            ASSERT_EQ(box.pixel(x, y), expected) << x << ' ' << y;
        }
    }
    ASSERT_TRUE(box.document.undo());
    EXPECT_FALSE(box.document.canUndo());
}

TEST(MotifBrush, TurnsWithTheStroke)
{
    const PixelImagePtr motif = numbered({5, 3});
    ParamSet options = with({{"spacing", 2000}});
    options.set("follow", ParamValue(true));
    Toolbox down(40, 80);
    down.motif = motif;
    down.drag("motif-brush", {at(20, 20), at(20, 21), at(20, 40)}, options);
    // Going down, the motif's right side points down.
    for (int y = 0; y < 5; ++y) {
        for (int x = 0; x < 3; ++x)
            ASSERT_EQ(down.pixel(19 + x, 18 + y), motif->at(y, 2 - x));
    }
    Toolbox click(40, 80);
    click.motif = motif;
    click.drag("motif-brush", {at(20, 20)}, options);
    EXPECT_EQ(click.pixel(18, 19), motif->at(0, 0)) << "a click places it upright";
}

TEST(MotifBrush, SeedDecidesTheVariation)
{
    const auto stroke = [](int seed, int jitter) {
        auto box = std::make_unique<Toolbox>(300, 80);
        box->motif = numbered({9, 7});
        box->drag("motif-brush", {at(20, 40), at(150, 30), at(280, 45)},
                  with({{"seed", seed}, {"jitterPosition", jitter}, {"jitterRotation", jitter}, {"jitterScale", jitter}}));
        return box;
    };
    EXPECT_TRUE(sameDesign(*stroke(5, 50), *stroke(5, 50)));
    EXPECT_FALSE(sameDesign(*stroke(5, 50), *stroke(6, 50)));
    EXPECT_TRUE(sameDesign(*stroke(5, 0), *stroke(6, 0)));
    const auto varied = stroke(5, 50);
    for (int y = 0; y < 80; ++y) {
        for (int x = 0; x < 300; ++x) {
            const Rgba8 c = varied->pixel(x, y);
            ASSERT_TRUE(c == kWhite || (c.b == 77 && c.r < 19 && c.g < 17)) << "only colours of the motif";
        }
    }
}

TEST(MotifBrush, RepeatOverlayAndRefusal)
{
    DocumentState state = DocumentState::create({30, 30}, kWhite);
    state.rapport.drawAcross = true;
    Toolbox box(state);
    EXPECT_FALSE(box.begin("motif-brush", at(5, 5)));
    EXPECT_EQ(box.refusal, ToolRefusal::NoMotif);
    const PixelImagePtr motif = numbered({5, 5});
    box.motif = motif;
    const auto stroke = box.begin("motif-brush", at(0, 0));
    ASSERT_EQ(stroke->overlay().paths.size(), 1U);
    EXPECT_EQ(stroke->overlay().paths[0].points,
              (std::vector<PointF>{{-2, -2}, {3, -2}, {3, 3}, {-2, 3}}));
    stroke->finish();
    EXPECT_EQ(box.pixel(28, 28), motif->at(0, 0));
    EXPECT_EQ(box.pixel(2, 28), motif->at(4, 0));
    EXPECT_EQ(box.pixel(2, 2), motif->at(4, 4));
}

// --------------------------------------------------------- symmetry pencil

TEST(SymmetryPencil, MirrorsToThePixel)
{
    for (const BrushTip tip : {BrushTip{1, BrushShape::Square}, BrushTip{4, BrushShape::Round}, BrushTip{5, BrushShape::Round}}) {
        for (const Size size : {Size{41, 40}, Size{40, 41}}) {
            for (const char* mode : {"vertical", "horizontal", "both"}) {
                Toolbox box(size.width, size.height);
                box.tip = tip;
                ParamSet options;
                options.set("mode", mode);
                box.drag("symmetry-pencil", {at(3, 5), at(17, 9), at(8, 16)}, options);
                const bool leftRight = std::string(mode) != "horizontal";
                const bool topBottom = std::string(mode) != "vertical";
                EXPECT_EQ(box.pixel(3, 5), kInk);
                EXPECT_EQ(box.pixel(size.width - 1 - 3, 5) == kInk, leftRight);
                EXPECT_EQ(box.pixel(3, size.height - 1 - 5) == kInk, topBottom);
                for (int y = 0; y < size.height; ++y) {
                    for (int x = 0; x < size.width; ++x) {
                        if (leftRight)
                            ASSERT_EQ(box.pixel(x, y), box.pixel(size.width - 1 - x, y));
                        if (topBottom)
                            ASSERT_EQ(box.pixel(x, y), box.pixel(x, size.height - 1 - y));
                    }
                }
                EXPECT_EQ(box.colorCount(), 2U);
            }
        }
    }
}

TEST(SymmetryPencil, FourAxesAreExactQuarterTurns)
{
    Toolbox box(61, 61);
    box.tip = {3, BrushShape::Round};
    ParamSet options = with({{"axes", 4}});
    options.set("mode", "rotational");
    box.drag("symmetry-pencil", {at(33, 3), at(50, 20), at(41, 27)}, options);
    for (int y = 0; y < 61; ++y) {
        for (int x = 0; x < 61; ++x)
            ASSERT_EQ(box.pixel(x, y), box.pixel(60 - y, x));
    }
    EXPECT_EQ(box.pixel(57, 33), kInk);
}

TEST(SymmetryPencil, AnyNumberOfAxesWithoutGaps)
{
    ParamSet options = with({{"axes", 6}});
    options.set("mode", "rotational");
    Toolbox box(201, 201);
    const auto stroke = box.begin("symmetry-pencil", at(100, 10), options);
    EXPECT_EQ(stroke->overlay().paths.size(), 6U);
    stroke->dragged(at(100, 90));
    stroke->finish();
    // Six spokes of 81 pixels each; they do not meet in the middle.
    EXPECT_EQ(box.pixel(100, 10), kInk);
    EXPECT_EQ(box.pixel(100, 190), kInk);
    for (int i = 0; i < 6; ++i) {
        const double angle = i * 3.14159265358979 / 3.0;
        for (int r = 12; r < 89; ++r) {
            const double x = 100.5 + r * std::sin(angle);
            const double y = 100.5 - r * std::cos(angle);
            bool found = false;
            for (int dy = -1; dy <= 1; ++dy) {
                for (int dx = -1; dx <= 1; ++dx)
                    found = found || box.pixel(static_cast<int>(x) + dx, static_cast<int>(y) + dy) == kInk;
            }
            ASSERT_TRUE(found) << i << ' ' << r;
        }
    }
    options.set("mirror", ParamValue(true));
    Toolbox mirrored(201, 201);
    mirrored.drag("symmetry-pencil", {at(110, 10), at(120, 40)}, options);
    for (int x = 0; x < 201; ++x)
        ASSERT_EQ(mirrored.pixel(x, 30), mirrored.pixel(200 - x, 30));
}

TEST(SymmetryPencil, CentreSelectionAndRepeat)
{
    DocumentState state = DocumentState::create({40, 20}, kWhite);
    ParamSet options;
    options.set("centerX", 25.0);
    Toolbox moved(state);
    moved.drag("symmetry-pencil", {at(2, 5)}, options);
    EXPECT_EQ(moved.pixel(2, 5), kInk);
    EXPECT_EQ(moved.pixel(17, 5), kInk);
    EXPECT_EQ(moved.inked(), 2);

    state.rapport.drawAcross = true;
    Toolbox across(state);
    options.set("centerX", 0.0);
    across.drag("symmetry-pencil", {at(3, 5)}, options);
    EXPECT_EQ(across.pixel(3, 5), kInk);
    EXPECT_EQ(across.pixel(36, 5), kInk) << "the mirror image lies in the repeat to the left";

    state.selection = maskOf(state.size, {0, 0, 20, 20});
    Toolbox selected(state);
    selected.drag("symmetry-pencil", {at(3, 5)});
    EXPECT_EQ(selected.inked(), 1);
}
