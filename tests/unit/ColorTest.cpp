#include "colors/Color.h"
#include "colors/Palette.h"

#include <gtest/gtest.h>

#include <cmath>

using namespace loom;

TEST(Color, HexRoundTrip)
{
    EXPECT_EQ(toHex({0x12, 0xAB, 0xFF, 255}), "#12ABFF");
    EXPECT_EQ(toHex({0x12, 0xAB, 0xFF, 0x40}), "#12ABFF40");
    EXPECT_EQ(colorFromHex("#12abff"), (Rgba8{0x12, 0xAB, 0xFF, 255}));
    EXPECT_EQ(colorFromHex("12ABFF40"), (Rgba8{0x12, 0xAB, 0xFF, 0x40}));
}

TEST(Color, RejectsMalformedHex)
{
    for (const char* text : {"", "#", "#FFF", "#GGGGGG", "#1234567", "##123456", "#12345 "})
        EXPECT_FALSE(colorFromHex(text)) << text;
}

TEST(Color, Mul255IsExactlyRounded)
{
    for (unsigned a = 0; a < 256; ++a) {
        for (unsigned b = 0; b < 256; ++b)
            ASSERT_EQ(mul255(a, b), std::lround(a * b / 255.0)) << a << " * " << b;
    }
}

TEST(Palette, FindsColors)
{
    const Palette palette = Palette::defaultPalette();
    ASSERT_FALSE(palette.entries.empty());
    EXPECT_EQ(palette.indexOf(palette.entries[3].color), 3u);
    EXPECT_FALSE(palette.indexOf({1, 2, 3, 4}));
}
