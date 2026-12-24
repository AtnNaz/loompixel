#include "raster/TileGrid.h"

#include <gtest/gtest.h>

#include <random>
#include <vector>

using namespace loom;

namespace {
constexpr Rgba8 kRed{200, 10, 20, 255};
constexpr Rgba8 kBlue{10, 20, 200, 128};
} // namespace

TEST(TileGrid, StartsTransparentAndEmpty)
{
    const TileGrid grid({300, 200});
    EXPECT_EQ(grid.columns(), 3);
    EXPECT_EQ(grid.rows(), 2);
    EXPECT_EQ(grid.pixel(299, 199), kTransparent);
    EXPECT_EQ(grid.uniqueBytes(), 0u);
}

TEST(TileGrid, IgnoresAccessOutsideTheBounds)
{
    TileGrid grid({300, 200});
    for (const Point p : {Point{-1, 0}, Point{0, -1}, Point{300, 0}, Point{0, 200}, Point{310, 210}}) {
        grid.setPixel(p.x, p.y, kRed);
        EXPECT_EQ(grid.pixel(p.x, p.y), kTransparent);
    }
    EXPECT_EQ(grid.uniqueBytes(), 0u);
    grid.fillSpan(5, -1000, 1000, kRed);
    EXPECT_EQ(grid.pixel(0, 5), kRed);
    EXPECT_EQ(grid.pixel(299, 5), kRed);
}

TEST(TileGrid, FillSharesOneTile)
{
    TileGrid grid({4096, 4096});
    grid.fill(kRed);
    EXPECT_EQ(grid.uniqueBytes(), kTileBytes);
    grid.setPixel(0, 0, kBlue);
    EXPECT_EQ(grid.uniqueBytes(), 2 * kTileBytes);
    EXPECT_EQ(grid.pixel(1, 0), kRed);
    EXPECT_EQ(grid.pixel(128, 0), kRed);
}

TEST(TileGrid, CopiesAreIndependent)
{
    TileGrid original({256, 256});
    original.fill(kRed);
    const TileGrid copy = original;
    original.setPixel(10, 10, kBlue);
    EXPECT_EQ(copy.pixel(10, 10), kRed);
    EXPECT_EQ(original.pixel(10, 10), kBlue);
    EXPECT_EQ(original.tileData({1, 1}), copy.tileData({1, 1})) << "untouched tiles stay shared";
}

TEST(TileGrid, WritingTheSameValueDoesNotCopy)
{
    TileGrid original({128, 128});
    original.fill(kRed);
    const TileGrid copy = original;
    original.fillSpan(3, 0, 128, kRed);
    EXPECT_EQ(original.tileData({0, 0}), copy.tileData({0, 0}));
}

TEST(TileGrid, RectRoundTripAcrossTiles)
{
    TileGrid grid({300, 300});
    const Rect rect{100, 120, 150, 40};
    std::vector<Rgba8> pixels(static_cast<std::size_t>(rect.width * rect.height));
    std::mt19937 random(1);
    for (Rgba8& p : pixels)
        p = {static_cast<std::uint8_t>(random()), static_cast<std::uint8_t>(random()), 3, 255};
    grid.writeRect(rect, pixels.data(), rect.width);
    std::vector<Rgba8> back(pixels.size());
    grid.readRect(rect, back.data(), rect.width);
    EXPECT_EQ(back, pixels);
    EXPECT_EQ(grid.pixel(99, 120), kTransparent);
    EXPECT_EQ(grid.pixel(250, 120), kTransparent);
}

TEST(TileGrid, ReadingOutsideGivesTransparentPixels)
{
    TileGrid grid({10, 10});
    grid.fill(kRed);
    std::vector<Rgba8> out(20 * 20, kBlue);
    grid.readRect({-5, -5, 20, 20}, out.data(), 20);
    EXPECT_EQ(out[0], kTransparent);
    EXPECT_EQ(out[5 * 20 + 5], kRed);
    EXPECT_EQ(out[14 * 20 + 14], kRed);
    EXPECT_EQ(out[15 * 20 + 15], kTransparent);
}

TEST(TileGrid, WritingTransparencyKeepsTheGridSparse)
{
    TileGrid grid({300, 300});
    const std::vector<Rgba8> blank(300 * 300, kTransparent);
    grid.writeRect({0, 0, 300, 300}, blank.data(), 300);
    EXPECT_EQ(grid.uniqueBytes(), 0u);
}

TEST(TileGrid, ResizeMovesContentForEveryOffset)
{
    TileGrid grid({200, 150});
    grid.fill(kRed);
    grid.setPixel(0, 0, kBlue);
    grid.setPixel(199, 149, kBlue);
    for (const Point offset : {Point{0, 0}, Point{128, 128}, Point{-128, 0}, Point{37, -20}, Point{-50, 61}}) {
        const TileGrid moved = grid.resized({400, 300}, offset);
        for (int y = 0; y < 300; y += 7) {
            for (int x = 0; x < 400; x += 5) {
                ASSERT_EQ(moved.pixel(x, y), grid.pixel(x - offset.x, y - offset.y))
                    << x << "," << y << " offset " << offset.x << "," << offset.y;
            }
        }
        EXPECT_EQ(moved.pixel(199 + offset.x, 149 + offset.y), kBlue);
    }
}

TEST(TileGrid, CroppedPixelsDoNotReturnWhenEnlarging)
{
    TileGrid grid({256, 256});
    grid.fill(kRed);
    const TileGrid enlarged = grid.resized({100, 100}, {0, 0}).resized({256, 256}, {0, 0});
    EXPECT_EQ(enlarged.pixel(99, 99), kRed);
    EXPECT_EQ(enlarged.pixel(100, 99), kTransparent);
    EXPECT_EQ(enlarged.pixel(200, 200), kTransparent);
}

TEST(TileGrid, AlignedResizeSharesTiles)
{
    TileGrid grid({512, 512});
    grid.fill(kRed);
    grid.setPixel(300, 300, kBlue);
    const TileGrid moved = grid.resized({1024, 1024}, {256, 256});
    EXPECT_EQ(moved.tileData({4, 4}), grid.tileData({2, 2}));
}
