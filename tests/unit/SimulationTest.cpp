#include "colors/ColorScience.h"
#include "core/Parallel.h"
#include "simulation/SurfaceSimulation.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <limits>
#include <memory>
#include <string>
#include <vector>

using namespace loom;
using namespace loom::simulation;

namespace {

constexpr Rgba8 kRed{170, 40, 45, 255};
constexpr Rgba8 kBlue{40, 60, 140, 255};
constexpr Rgba8 kGrey{128, 128, 128, 255};

/// One pixel is one millimetre.
DocumentState design(Size size, Rgba8 color)
{
    DocumentState state = DocumentState::create(size, color);
    state.properties.pixelsPerInchX = 25.4;
    state.properties.pixelsPerInchY = 25.4;
    return state;
}

DocumentState colorfulDesign(Size size)
{
    DocumentState state = design(size, kRed);
    TileGrid& pixels = state.layers.front().pixels;
    for (int y = 0; y < size.height; ++y) {
        for (int x = 0; x < size.width; ++x) {
            if ((x / 5 + y / 3) % 3 == 1)
                pixels.setPixel(x, y, kBlue);
            else if ((x * 7 + y * 13) % 11 == 0)
                pixels.setPixel(x, y, {static_cast<std::uint8_t>(x * 3), static_cast<std::uint8_t>(y * 5), 90, 255});
        }
    }
    return state;
}

SurfaceSimulation simulationOf(DocumentState state, const Settings& settings, bool repeats = false)
{
    return {std::make_shared<const DesignSource>(std::move(state), repeats), settings};
}

Settings settingsOf(Construction construction, const char* material = "wool", const char* weave = "plain")
{
    Settings settings;
    settings.construction = construction;
    settings.material = builtInMaterial(material);
    settings.weave = weave;
    return settings;
}

std::vector<Rgba8> render(const SurfaceSimulation& simulation, const Rect& area, double scale,
                          Rendering rendering = Rendering::Detailed)
{
    std::vector<Rgba8> pixels(static_cast<std::size_t>(area.size().area()));
    EXPECT_TRUE(simulation.render(area, scale, rendering, pixels.data(), area.width));
    return pixels;
}

/// The colour of the light that a surface sends to the eye altogether.
LinearColor meanLight(const std::vector<Rgba8>& pixels)
{
    std::array<double, 3> sum{};
    for (const Rgba8 pixel : pixels) {
        const LinearColor c = toLinear(pixel);
        sum[0] += c.r;
        sum[1] += c.g;
        sum[2] += c.b;
    }
    const double count = static_cast<double>(pixels.size());
    return {static_cast<float>(sum[0] / count), static_cast<float>(sum[1] / count), static_cast<float>(sum[2] / count)};
}

double contrast(const std::vector<Rgba8>& pixels)
{
    const double mean = meanLight(pixels).g;
    double sum = 0.0;
    for (const Rgba8 pixel : pixels)
        sum += std::pow(toLinear(pixel).g - mean, 2.0);
    return std::sqrt(sum / static_cast<double>(pixels.size())) / mean;
}

const std::vector<Settings>& allKinds()
{
    static const std::vector<Settings> kinds = [] {
        std::vector<Settings> result{settingsOf(Construction::CutPile), settingsOf(Construction::CutPile, "silk"),
                                     settingsOf(Construction::LoopPile, "polypropylene"),
                                     settingsOf(Construction::FlatWeave, "cotton"),
                                     settingsOf(Construction::FlatWeave, "viscose", "satin5")};
        // Everything that lets a tuft reach far from its place.
        Settings wild = settingsOf(Construction::CutPile);
        wild.material.lean = 45.0;
        wild.material.fibreNoise = 1.0;
        wild.material.twist = 1.0;
        wild.material.yarnThickness = 1.6;
        wild.material.unevenness = 1.0;
        wild.material.pileHeight = 60.0;
        wild.light.elevation = 10.0;
        wild.pileDirection = 30.0;
        result.push_back(wild);
        wild.construction = Construction::LoopPile;
        result.push_back(wild);
        wild.construction = Construction::FlatWeave;
        result.push_back(wild);
        return result;
    }();
    return kinds;
}

} // namespace

TEST(SimulationTest, PictureDoesNotDependOnTilesOrThreads)
{
    for (const Settings& settings : allKinds()) {
        const SurfaceSimulation simulation = simulationOf(colorfulDesign({40, 30}), settings);
        for (const double scale : {0.4, 1.7, 5.3, 13.0}) {
            SCOPED_TRACE(testing::Message() << "construction " << static_cast<int>(settings.construction) << ", scale " << scale);
            const Rect area{-4, 3, 75, 61};
            const std::vector<Rgba8> whole = render(simulation, area, scale);
            std::vector<Rgba8> tiled(whole.size());
            const int width = 23;
            const int height = 17;
            std::vector<Rect> tiles;
            for (int y = 0; y < area.height; y += height) {
                for (int x = 0; x < area.width; x += width)
                    tiles.push_back(Rect{area.x + x, area.y + y, width, height}.intersected(area));
            }
            // Inside parallelFor() each tile is drawn by a single thread, from a
            // simulation that has prepared nothing yet.
            const SurfaceSimulation fresh = simulationOf(colorfulDesign({40, 30}), settings);
            std::atomic<int> failures{0};
            parallelFor(tiles.size(), [&](std::size_t i) {
                const Rect& tile = tiles[tiles.size() - 1 - i];
                Rgba8* to = tiled.data() + static_cast<std::ptrdiff_t>(tile.y - area.y) * area.width + (tile.x - area.x);
                if (!fresh.render(tile, scale, Rendering::Detailed, to, area.width))
                    ++failures;
            });
            EXPECT_EQ(failures, 0);
            EXPECT_TRUE(whole == tiled);
        }
    }
}

TEST(SimulationTest, ChangesReachNoFurtherThanStated)
{
    DocumentState changed = design({40, 40}, kRed);
    changed.layers.front().pixels.setPixel(20, 20, kWhite);
    for (Settings settings : allKinds()) {
        for (const double density : {0.3, 1.0}) {
            settings.density = density;
            const SurfaceSimulation before = simulationOf(design({40, 40}, kRed), settings);
            const SurfaceSimulation after = simulationOf(changed, settings);
            for (const double scale : {0.5, 5.0}) {
                const Rect all = before.pictureArea(scale);
                const std::vector<Rgba8> first = render(before, all, scale);
                const std::vector<Rgba8> second = render(after, all, scale);
                const double reach = before.influence(scale);
                for (int y = 0; y < all.height; ++y) {
                    for (int x = 0; x < all.width; ++x) {
                        const bool inside = std::abs((x + 0.5) / scale - 20.5) <= reach + 0.5 && std::abs((y + 0.5) / scale - 20.5) <= reach + 0.5;
                        const auto i = static_cast<std::size_t>(y) * static_cast<std::size_t>(all.width) + static_cast<std::size_t>(x);
                        ASSERT_TRUE(inside || first[i] == second[i]) << x << ' ' << y;
                    }
                }
            }
        }
    }
}

TEST(SimulationTest, SeedChangesDetailsButNotTheShade)
{
    Settings settings = settingsOf(Construction::CutPile);
    settings.material.unevenness = 0.0;
    const Rect area{20, 20, 120, 120};
    const std::vector<Rgba8> first = render(simulationOf(design({60, 60}, kRed), settings), area, 5.0);
    settings.seed = 77;
    const std::vector<Rgba8> second = render(simulationOf(design({60, 60}, kRed), settings), area, 5.0);
    EXPECT_FALSE(first == second);
    EXPECT_NEAR(meanLight(first).r, meanLight(second).r, 0.02F * meanLight(first).r);
}

TEST(SimulationTest, OneColourKeepsItsColour)
{
    for (const Construction construction : {Construction::CutPile, Construction::LoopPile, Construction::FlatWeave}) {
        for (const char* material : {"wool", "viscose", "jute"}) {
            Settings settings;
            settings.construction = construction;
            settings.material = builtInMaterial(material);
            for (const Rgba8 color : {kGrey, kRed, kBlue, Rgba8{230, 215, 180, 255}, Rgba8{24, 26, 30, 255}}) {
                SCOPED_TRACE(testing::Message() << material << ' ' << static_cast<int>(construction) << ' ' << toHex(color));
                const SurfaceSimulation simulation = simulationOf(design({120, 120}, color), settings);
                for (const double scale : {0.5, 1.5, 6.0}) {
                    const Rect all = simulation.pictureArea(scale);
                    const int side = std::min(80, all.width - 6);
                    const LinearColor mean = meanLight(render(simulation, {3, 3, side, side}, scale));
                    EXPECT_LT(deltaE2000(toLab(toEncoded(mean, 1.0F)), toLab(color)), 6.0) << "scale " << scale;
                }
            }
        }
    }
}

TEST(SimulationTest, FlatPictureShowsTheDesignExactly)
{
    const DocumentState state = colorfulDesign({20, 10});
    const SurfaceSimulation simulation = simulationOf(state, {});
    const std::vector<Rgba8> picture = render(simulation, {-3, 0, 66, 30}, 3.0, Rendering::Flat);
    for (int y = 0; y < 30; ++y) {
        for (int x = 0; x < 66; ++x) {
            const Rgba8 expected = x < 3 || x >= 63 ? kTransparent : state.layers.front().pixels.pixel((x - 3) / 3, y / 3);
            ASSERT_EQ(picture[static_cast<std::size_t>(y * 66 + x)], expected) << x << ' ' << y;
        }
    }
}

TEST(SimulationTest, LightBrightensTheSideItComesFrom)
{
    for (const Construction construction : {Construction::LoopPile, Construction::FlatWeave}) {
        Settings settings = settingsOf(construction, "cotton");
        settings.light.elevation = 30.0;
        const Rect area{40, 40, 160, 160};
        const double scale = 16.0;
        const auto sides = [&](double azimuth) {
            settings.light.azimuth = azimuth;
            const SurfaceSimulation simulation = simulationOf(design({30, 30}, kGrey), settings);
            const std::vector<Rgba8> picture = render(simulation, area, scale);
            const Relief relief = simulation.relief(area, scale);
            struct {
                double left = 0.0, right = 0.0, upper = 0.0, lower = 0.0;
            } sum, count;
            for (std::size_t i = 0; i < picture.size(); ++i) {
                const double light = toLinear(picture[i]).g;
                const auto add = [&](bool belongs, double& total, double& number) {
                    if (belongs) {
                        total += light;
                        number += 1.0;
                    }
                };
                add(relief.normalX[i] < -0.4F, sum.left, count.left);
                add(relief.normalX[i] > 0.4F, sum.right, count.right);
                add(relief.normalY[i] < -0.4F, sum.upper, count.upper);
                add(relief.normalY[i] > 0.4F, sum.lower, count.lower);
            }
            EXPECT_GT(std::min({count.left, count.right, count.upper, count.lower}), 200.0);
            return std::array<double, 2>{(sum.left / count.left) / (sum.right / count.right),
                                         (sum.upper / count.upper) / (sum.lower / count.lower)};
        };
        EXPECT_GT(sides(270.0)[0], 1.3); // from the left
        EXPECT_LT(sides(90.0)[0], 1.0 / 1.3);
        EXPECT_GT(sides(0.0)[1], 1.3); // from the top
        EXPECT_LT(sides(180.0)[1], 1.0 / 1.3);
    }
}

TEST(SimulationTest, LowLightShowsMoreRelief)
{
    for (const Construction construction : {Construction::CutPile, Construction::LoopPile, Construction::FlatWeave}) {
        Settings settings = settingsOf(construction);
        settings.material.colorVariation = 0.0;
        settings.light.elevation = 80.0;
        const Rect area{40, 40, 160, 160};
        const double high = contrast(render(simulationOf(design({30, 30}, kGrey), settings), area, 12.0));
        settings.light.elevation = 20.0;
        const double low = contrast(render(simulationOf(design({30, 30}, kGrey), settings), area, 12.0));
        EXPECT_GT(low, high * 1.2) << static_cast<int>(construction);
    }
}

TEST(SimulationTest, PileDirectionChangesTheShade)
{
    for (const Construction construction : {Construction::CutPile, Construction::LoopPile}) {
        Settings settings = settingsOf(construction, "viscose");
        settings.light.azimuth = 0.0;
        settings.material.unevenness = 0.0;
        const auto shade = [&](double direction, double lean, double scale) {
            settings.pileDirection = direction;
            settings.material.lean = lean;
            const SurfaceSimulation simulation = simulationOf(design({200, 200}, kGrey), settings);
            return meanLight(render(simulation, {10, 10, 80, 80}, scale)).g;
        };
        const bool cut = construction == Construction::CutPile;
        for (const double scale : {0.5, 6.0}) { // from averages and from single tufts
            const float away = shade(180.0, 25.0, scale);
            const float towards = shade(0.0, 25.0, scale);
            // Pile that points away shows the light its side; pile that points
            // towards it turns its back. Loops are bound at both ends.
            EXPECT_GT(away, (cut ? 1.08F : 1.02F) * towards) << static_cast<int>(construction) << ' ' << scale;
            // Upright pile looks the same from everywhere.
            EXPECT_NEAR(shade(180.0, 0.0, scale), shade(0.0, 0.0, scale), 0.01F);
        }
    }
}

TEST(SimulationTest, StrongerLightIsBrighterAndNoneIsBlack)
{
    Settings settings = settingsOf(Construction::CutPile);
    const auto shade = [&](double intensity, double ambient) {
        settings.light.intensity = intensity;
        settings.light.ambient = ambient;
        return meanLight(render(simulationOf(design({30, 30}, kGrey), settings), {20, 20, 60, 60}, 4.0)).g;
    };
    EXPECT_GT(shade(1.4, 0.4), shade(1.0, 0.4) * 1.1F);
    EXPECT_GT(shade(1.0, 0.6), shade(1.0, 0.4) * 1.03F);
    EXPECT_EQ(shade(0.0, 0.0), 0.0F);
}

TEST(SimulationTest, HeightsStayWithinTheConstruction)
{
    for (const Settings& settings : allKinds()) {
        const SurfaceSimulation simulation = simulationOf(design({20, 20}, kGrey), settings);
        const Rect area{0, 0, 200, 200};
        const Relief relief = simulation.relief(area, 10.0);
        const auto [low, high] = std::minmax_element(relief.height.begin(), relief.height.end());
        EXPECT_GT(*high - *low, 0.2F) << "the surface has a relief";
        EXPECT_GT(*low, -4.0F) << "no holes";
        EXPECT_LT(*high, 1.0F);
        for (std::size_t i = 0; i < relief.height.size(); ++i) {
            const float nx = relief.normalX[i];
            const float ny = relief.normalY[i];
            ASSERT_LE(nx * nx + ny * ny, 1.0001F);
            const float tx = relief.tangentX[i];
            const float ty = relief.tangentY[i];
            ASSERT_LE(tx * tx + ty * ty, 1.0001F);
        }
    }
}

TEST(SimulationTest, NothingLiesBesideTheCarpet)
{
    for (const Settings& settings : allKinds()) {
        const SurfaceSimulation simulation = simulationOf(design({12, 12}, kGrey), settings);
        const Relief relief = simulation.relief({-80, 0, 40, 40}, 8.0); // 5 mm away
        EXPECT_EQ(*std::max_element(relief.height.begin(), relief.height.end()), kNothing);
        const std::vector<Rgba8> picture = render(simulation, {-80, 0, 40, 40}, 8.0);
        EXPECT_TRUE(std::all_of(picture.begin(), picture.end(), [](Rgba8 c) { return c == kTransparent; }));
        const std::vector<Rgba8> inside = render(simulation, {30, 30, 30, 30}, 8.0);
        EXPECT_TRUE(std::all_of(inside.begin(), inside.end(), [](Rgba8 c) { return c.a == 255; }));
    }
}

TEST(SimulationTest, FlatWeaveFollowsItsDraft)
{
    for (const ParamChoice& choice : weaveChoices()) {
        SCOPED_TRACE(choice.id);
        Settings settings = settingsOf(Construction::FlatWeave, "cotton", choice.id.c_str());
        settings.material.twist = 0.0;
        settings.material.fibreNoise = 0.0;
        settings.warpFollowsDesign = false;
        settings.warpColor = kRed;
        const SurfaceSimulation simulation = simulationOf(design({16, 16}, kBlue), settings);
        const Weave weave = weaveFor(choice.id);
        const double scale = 9.0;
        const Relief relief = simulation.relief({0, 0, 144, 144}, scale);
        for (int pick = 0; pick < 16; ++pick) {
            for (int end = 0; end < 16; ++end) {
                const std::size_t middle = relief.index(end * 9 + 4, pick * 9 + 4);
                const bool warp = weave.isWarpUp(end, pick);
                // The thread on the face runs the right way and has its colour.
                ASSERT_GT(std::abs(warp ? relief.tangentY[middle] : relief.tangentX[middle]), 0.99F);
                ASSERT_GT(warp ? relief.albedo[middle].r : relief.albedo[middle].b, warp ? relief.albedo[middle].b : relief.albedo[middle].r);
                // It is highest there, and lower where it dives below the next.
                const bool dives = weave.isWarpUp(end + (warp ? 0 : 1), pick + (warp ? 1 : 0)) != warp;
                if (dives && end < 15 && pick < 15) {
                    const std::size_t edge = warp ? relief.index(end * 9 + 4, pick * 9 + 8) : relief.index(end * 9 + 8, pick * 9 + 4);
                    ASSERT_GT(relief.height[middle], relief.height[edge] + 0.05F);
                }
            }
        }
    }
    EXPECT_EQ(weaveFor("nonsense"), Weave::plain());
}

TEST(SimulationTest, PileOfNeighboursMeetsAtColourBorders)
{
    DocumentState state = design({24, 24}, kRed);
    for (int y = 0; y < 24; ++y)
        state.layers.front().pixels.fillSpan(y, 12, 24, kBlue);
    const SurfaceSimulation simulation = simulationOf(state, settingsOf(Construction::CutPile));
    const Relief relief = simulation.relief({0, 40, 240, 160}, 10.0);
    const auto blueShare = [&](int column) {
        int blue = 0;
        for (int y = 40; y < 200; ++y) {
            const LinearColor& c = relief.albedo[relief.index(column, y)];
            blue += c.b > c.r ? 1 : 0;
        }
        return blue / 160.0;
    };
    // Some fibres cross the line at 120 in both directions, but not far.
    EXPECT_GT(blueShare(119), 0.05);
    EXPECT_LT(blueShare(119), 0.95);
    EXPECT_LT(blueShare(120), 1.0);
    EXPECT_EQ(blueShare(100), 0.0);
    EXPECT_EQ(blueShare(140), 1.0);
}

TEST(SimulationTest, AveragedPictureMatchesReducedDetail)
{
    constexpr int kFactor = 4;
    for (const Settings& settings : allKinds()) {
        SCOPED_TRACE(testing::Message() << settings.material.id << ' ' << static_cast<int>(settings.construction));
        DocumentState state = design({160, 160}, kRed);
        for (int y = 0; y < 160; ++y)
            state.layers.front().pixels.fillSpan(y, y / 2, 40 + y / 2, y < 80 ? kBlue : kGrey);
        const SurfaceSimulation simulation = simulationOf(state, settings);
        const double coarse = 0.6;
        ASSERT_FALSE(simulation.showsTufts(coarse));
        ASSERT_TRUE(simulation.showsTufts(coarse * kFactor));
        const Rect area{8, 8, 80, 80};
        const std::vector<Rgba8> averaged = render(simulation, area, coarse);
        const std::vector<Rgba8> detail
            = render(simulation, {area.x * kFactor, area.y * kFactor, area.width * kFactor, area.height * kFactor}, coarse * kFactor);
        double difference = 0.0;
        double bias = 0.0;
        for (int y = 0; y < area.height; ++y) {
            for (int x = 0; x < area.width; ++x) {
                double sum = 0.0;
                for (int k = 0; k < kFactor * kFactor; ++k)
                    sum += toLinear(detail[static_cast<std::size_t>((y * kFactor + k / kFactor) * area.width * kFactor + x * kFactor + k % kFactor)]).r;
                const int reduced = encode(static_cast<float>(sum / (kFactor * kFactor)));
                const int shown = averaged[static_cast<std::size_t>(y * area.width + x)].r;
                difference += std::abs(reduced - shown);
                bias += reduced - shown;
            }
        }
        EXPECT_LT(difference / static_cast<double>(area.size().area()), 9.0);
        EXPECT_LT(std::abs(bias) / static_cast<double>(area.size().area()), 3.5);
    }
}

TEST(SimulationTest, FineStructuresDoNotCauseMoire)
{
    DocumentState state = design({400, 400}, kWhite);
    for (int y = 0; y < 400; ++y) {
        for (int x = y % 2; x < 400; x += 2)
            state.layers.front().pixels.setPixel(x, y, kBlack);
    }
    Settings settings = settingsOf(Construction::CutPile);
    settings.material.unevenness = 0.0;
    const SurfaceSimulation simulation = simulationOf(state, settings);
    for (const double scale : {0.03, 0.1, 0.23, 0.37}) {
        const Rect all = simulation.pictureArea(scale);
        const std::vector<Rgba8> picture = render(simulation, {1, 1, all.width - 2, all.height - 2}, scale);
        EXPECT_LT(contrast(picture), 0.06) << scale;
    }
    // The grid of tufts itself must not beat with the grid of pixels either.
    const SurfaceSimulation plain = simulationOf(design({400, 400}, kGrey), settingsOf(Construction::LoopPile, "silk"));
    const std::vector<Rgba8> picture = render(plain, {20, 20, 200, 200}, 1.27);
    EXPECT_LT(contrast(picture), 0.12);
}

TEST(SimulationTest, CoarseAveragesAgreeWithThePixels)
{
    DocumentState state = colorfulDesign({150, 110});
    state.rapport.preview = true;
    state.rapport.shiftMode = RapportShift::HalfDrop;
    state.rapport.mirrorX = true;
    state.rapport.mirrorY = true;
    const DesignSource source(state, true);
    const Rect extent = source.extent();
    ASSERT_EQ(extent.size(), (Size{450, 330}));
    const PointF step{17.3, 19.1};
    const Rect cells = Rect::fromEdges(static_cast<int>(std::floor(extent.left() / step.x)) - 1, static_cast<int>(std::floor(extent.top() / step.y)) - 1,
                                       static_cast<int>(std::ceil(extent.right() / step.x)) + 1, static_cast<int>(std::ceil(extent.bottom() / step.y)) + 1);
    std::vector<DesignSource::Average> averages(static_cast<std::size_t>(cells.size().area()));
    source.averages(cells, step, {}, averages.data());
    std::vector<Rgba8> world(static_cast<std::size_t>(extent.size().area()));
    source.read(extent, world.data());
    const RapportLayout layout(state.rapport, state.size);
    for (int i = 0; i < 40; ++i) { // the picture is that of the rapport preview
        const Point p{extent.x + (i * 97) % extent.width, extent.y + (i * 61) % extent.height};
        const Point pixel = layout.locate(p).pixel;
        EXPECT_EQ(world[static_cast<std::size_t>(p.y - extent.y) * static_cast<std::size_t>(extent.width) + static_cast<std::size_t>(p.x - extent.x)],
                  state.layers.front().pixels.pixel(pixel.x, pixel.y));
    }
    double covered = 0.0;
    for (int row = 0; row < cells.height; ++row) {
        for (int column = 0; column < cells.width; ++column) {
            const DesignSource::Average& average = averages[static_cast<std::size_t>(row * cells.width + column)];
            covered += static_cast<double>(average.coverage) * step.x * step.y;
            const Rect area = Rect::fromEdges(static_cast<int>(std::lround((cells.x + column) * step.x)), static_cast<int>(std::lround((cells.y + row) * step.y)),
                                              static_cast<int>(std::lround((cells.x + column + 1) * step.x)), static_cast<int>(std::lround((cells.y + row + 1) * step.y)))
                                  .intersected(extent);
            if (area.size().area() < 200)
                continue;
            double red = 0.0;
            for (int y = area.top(); y < area.bottom(); ++y) {
                for (int x = area.left(); x < area.right(); ++x)
                    red += toLinear(world[static_cast<std::size_t>(y - extent.y) * static_cast<std::size_t>(extent.width) + static_cast<std::size_t>(x - extent.x)]).r;
            }
            EXPECT_NEAR(average.color.r / average.coverage, red / static_cast<double>(area.size().area()), 0.06);
        }
    }
    EXPECT_NEAR(covered, static_cast<double>(extent.size().area()), 1.0);
}

TEST(SimulationTest, TransparentAreasShowTheGround)
{
    Settings settings;
    settings.ground = kBlue;
    const SurfaceSimulation simulation = simulationOf(design({200, 200}, kTransparent), settings);
    for (const double scale : {0.05, 0.5, 5.0}) {
        const LinearColor mean = meanLight(render(simulation, {2, 2, 6, 6}, scale));
        EXPECT_GT(mean.b, mean.r * 3.0F) << scale;
    }
}

TEST(SimulationTest, DensityMakesTuftsCoverSeveralPixels)
{
    Settings settings;
    settings.density = 0.25;
    const SurfaceSimulation coarse = simulationOf(design({40, 40}, kRed), settings);
    EXPECT_DOUBLE_EQ(coarse.pitch().x, 4.0);
    EXPECT_EQ(coarse.pictureArea(2.0), (Rect{0, 0, 80, 80}));
    settings.density = 2.0;
    EXPECT_DOUBLE_EQ(simulationOf(design({40, 40}, kRed), settings).pitch().y, 0.5);
}

TEST(SimulationTest, UnequalDensitiesKeepThePhysicalShape)
{
    DocumentState state = design({50, 50}, kRed);
    state.properties.pixelsPerInchX = 12.7; // 2 mm
    const SurfaceSimulation simulation = simulationOf(state, {});
    EXPECT_EQ(simulation.pictureArea(3.0), (Rect{0, 0, 300, 150}));
}

TEST(SimulationTest, ExtremePropertiesAreHarmless)
{
    for (const double density : {1.0e-9, 1.0e12}) {
        DocumentState state = design({30, 30}, kRed);
        state.properties.pixelsPerInchX = density;
        Settings settings;
        settings.density = std::numeric_limits<double>::quiet_NaN();
        settings.material.pileHeight = std::numeric_limits<double>::infinity();
        settings.light.elevation = -50.0;
        const SurfaceSimulation simulation = simulationOf(state, settings);
        EXPECT_DOUBLE_EQ(simulation.settings().density, 1.0);
        EXPECT_DOUBLE_EQ(simulation.settings().light.elevation, 10.0);
        EXPECT_TRUE(std::isfinite(simulation.settings().material.pileHeight));
        const double scale = simulation.maximumScale();
        EXPECT_GT(scale, 0.0);
        (void)render(simulation, {0, 0, 16, 16}, scale);
        (void)render(simulation, {0, 0, 16, 16}, scale / 1000.0);
    }
}

TEST(SimulationTest, CanBeCancelled)
{
    const SurfaceSimulation simulation = simulationOf(design({4000, 4000}, kRed), {});
    std::vector<Rgba8> pixels(400 * 400);
    std::atomic<int> calls{0};
    EXPECT_FALSE(simulation.render({0, 0, 400, 400}, 3.0, Rendering::Detailed, pixels.data(), 400, [&] { return ++calls > 2; }));
    EXPECT_FALSE(simulation.prepare(0.01, Rendering::Averaged, [] { return true; }));
    EXPECT_TRUE(simulation.prepare(0.01, Rendering::Averaged)) << "a cancelled preparation can be repeated";
}

TEST(SimulationMaterialTest, PresetsFitTheirDescriptions)
{
    for (const Material& material : builtInMaterials()) {
        const Result<Material> same = materialFrom(toParameters(material), material.id, material.name);
        ASSERT_TRUE(same) << material.id;
        EXPECT_EQ(same.value(), material);
        Settings settings;
        settings.material = material;
        EXPECT_EQ(sanitized(settings), settings);
    }
    EXPECT_EQ(builtInMaterial("silk").name, "Silk-like");
    EXPECT_EQ(builtInMaterial("unknown").id, "wool");
}

TEST(SimulationMaterialTest, RejectsValuesOutOfRange)
{
    EXPECT_FALSE(materialFrom({{"pileHeight", 500.0}}, "x", "X"));
    EXPECT_FALSE(materialFrom({{"sheen", std::string("much")}}, "x", "X"));
    EXPECT_FALSE(materialFrom({{"colour", 1.0}}, "x", "X"));
    const Result<Material> partial = materialFrom({{"twist", 0.9}}, "x", "X");
    ASSERT_TRUE(partial);
    EXPECT_DOUBLE_EQ(partial.value().twist, 0.9);
}

TEST(SimulationMaterialTest, SettingsSurviveTheirForms)
{
    Settings settings;
    settings.construction = Construction::FlatWeave;
    settings.weave = "satin8";
    settings.density = 0.5;
    settings.pileDirection = 45.0;
    settings.warpFollowsDesign = false;
    settings.warpColor = kBlue;
    settings.ground = kRed;
    settings.seed = 9;
    settings.light = {10.0, 20.0, 1.5, 0.3};
    const Result<ParamSet> construction = validate(constructionParameters(), constructionValues(settings));
    const Result<ParamSet> light = validate(lightParameters(), toParameters(settings.light));
    ASSERT_TRUE(construction && light);
    Settings copy;
    applyConstruction(construction.value(), copy);
    copy.light = lightFrom(light.value());
    EXPECT_EQ(copy, settings);
}
