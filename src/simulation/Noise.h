#pragma once

#include <cmath>
#include <cstdint>

namespace loom::simulation {

/// Mixes integers into a well distributed number. Everything random in the
/// simulation is derived from positions this way, so a tuft looks the same
/// whichever tile or thread draws it.
[[nodiscard]] inline std::uint32_t hashOf(std::uint32_t a, std::uint32_t b, std::uint32_t c)
{
    std::uint32_t h = a * 0x9E3779B1U ^ (b * 0x85EBCA77U + 0x27D4EB2FU) ^ (c * 0xC2B2AE3DU + 0x165667B1U);
    h ^= h >> 15U;
    h *= 0x85EBCA77U;
    h ^= h >> 13U;
    h *= 0xC2B2AE3DU;
    h ^= h >> 16U;
    return h;
}

[[nodiscard]] inline std::uint32_t hashOf(int a, int b, std::uint32_t c)
{
    return hashOf(static_cast<std::uint32_t>(a), static_cast<std::uint32_t>(b), c);
}

[[nodiscard]] inline float unitFloat(std::uint32_t hash) { return static_cast<float>(hash >> 8U) * (1.0F / 16777216.0F); }

/// A short stream of random numbers for one tuft or yarn.
class Random {
public:
    explicit Random(std::uint32_t seed) : m_state(seed) {}
    /// 0 <= value < 1
    [[nodiscard]] float unit()
    {
        m_state += 0x9E3779B9U;
        std::uint32_t h = m_state;
        h = (h ^ (h >> 16U)) * 0x21F0AAADU;
        h = (h ^ (h >> 15U)) * 0x735A2D97U;
        return unitFloat(h ^ (h >> 15U));
    }
    /// -1 <= value < 1
    [[nodiscard]] float symmetric() { return unit() * 2.0F - 1.0F; }

private:
    std::uint32_t m_state;
};

/// Smooth noise from -1 to 1 whose features are about one unit wide.
[[nodiscard]] inline float noise1(std::uint32_t seed, double x)
{
    const double cell = std::floor(x);
    const int i = static_cast<int>(cell);
    const float f = static_cast<float>(x - cell);
    const float s = f * f * (3.0F - 2.0F * f);
    const float a = unitFloat(hashOf(i, 0, seed));
    const float b = unitFloat(hashOf(i + 1, 0, seed));
    return (a + (b - a) * s) * 2.0F - 1.0F;
}

[[nodiscard]] inline float noise2(std::uint32_t seed, double x, double y)
{
    const double cellX = std::floor(x);
    const double cellY = std::floor(y);
    const int i = static_cast<int>(cellX);
    const int j = static_cast<int>(cellY);
    const float fx = static_cast<float>(x - cellX);
    const float fy = static_cast<float>(y - cellY);
    const float sx = fx * fx * (3.0F - 2.0F * fx);
    const float sy = fy * fy * (3.0F - 2.0F * fy);
    const float a = unitFloat(hashOf(i, j, seed));
    const float b = unitFloat(hashOf(i + 1, j, seed));
    const float c = unitFloat(hashOf(i, j + 1, seed));
    const float d = unitFloat(hashOf(i + 1, j + 1, seed));
    const float top = a + (b - a) * sx;
    const float bottom = c + (d - c) * sx;
    return (top + (bottom - top) * sy) * 2.0F - 1.0F;
}

} // namespace loom::simulation
