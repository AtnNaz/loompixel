#include "core/Geometry.h"
#include "core/Parallel.h"
#include "core/Units.h"

#include <gtest/gtest.h>

#include <atomic>
#include <stdexcept>
#include <thread>
#include <vector>

using namespace loom;

TEST(Geometry, IntersectionAndUnion)
{
    const Rect a{0, 0, 10, 10};
    const Rect b{5, 6, 10, 10};
    EXPECT_EQ(a.intersected(b), (Rect{5, 6, 5, 4}));
    EXPECT_EQ(a.united(b), (Rect{0, 0, 15, 16}));
    EXPECT_TRUE(a.intersected({10, 0, 5, 5}).isEmpty());
    EXPECT_EQ(a.united(Rect{}), a);
    EXPECT_EQ(Rect{}.united(a), a);
}

TEST(Geometry, FloorDivisionRoundsDown)
{
    EXPECT_EQ(floorDiv(7, 4), 1);
    EXPECT_EQ(floorDiv(-1, 4), -1);
    EXPECT_EQ(floorDiv(-4, 4), -1);
    EXPECT_EQ(floorDiv(-5, 4), -2);
}

TEST(Units, ConvertsBetweenPixelsAndLengths)
{
    EXPECT_DOUBLE_EQ(pixelsToLength(254, 254, LengthUnit::Millimeter), 25.4);
    EXPECT_DOUBLE_EQ(pixelsToLength(1000, 100, LengthUnit::Inch), 10.0);
    EXPECT_NEAR(pixelsToLength(1000, 100, LengthUnit::Meter), 0.254, 1e-12);
    for (const LengthUnit unit :
         {LengthUnit::Millimeter, LengthUnit::Centimeter, LengthUnit::Meter, LengthUnit::Inch}) {
        EXPECT_NEAR(lengthToPixels(pixelsToLength(1234, 73.5, unit), 73.5, unit), 1234, 1e-9);
        EXPECT_EQ(unitFromSymbol(unitSymbol(unit)), unit);
    }
    EXPECT_FALSE(unitFromSymbol("furlong"));
}

TEST(Parallel, VisitsEveryIndexOnce)
{
    std::vector<std::atomic<int>> visits(10007);
    parallelFor(visits.size(), [&](std::size_t i) { ++visits[i]; });
    for (const auto& count : visits)
        ASSERT_EQ(count, 1);
}

TEST(Parallel, SupportsNestedAndConcurrentCalls)
{
    std::atomic<int> total{0};
    std::vector<std::thread> callers;
    for (int t = 0; t < 4; ++t) {
        callers.emplace_back([&] {
            for (int round = 0; round < 50; ++round)
                parallelFor(8, [&](std::size_t) { parallelFor(4, [&](std::size_t) { ++total; }); });
        });
    }
    for (std::thread& caller : callers)
        caller.join();
    EXPECT_EQ(total, 4 * 50 * 8 * 4);
}

TEST(Parallel, RethrowsAndStaysUsable)
{
    EXPECT_THROW(parallelFor(100, [](std::size_t i) { if (i == 37) throw std::runtime_error("x"); }),
                 std::runtime_error);
    std::atomic<int> count{0};
    parallelFor(100, [&](std::size_t) { ++count; });
    EXPECT_EQ(count, 100);
}
