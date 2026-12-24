#pragma once

// Lab conversion beyond colors/ColorScience.h: the D50 white of Adobe files, and
// whether sRGB can show a colour. Include it only from .cpp files.

#include "colors/ColorScience.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace loom::localcolor {
namespace {

using loom::Lab;

/// Reference white of the Lab values. D50 is what Adobe files use.
enum class White { D65, D50 };

using Matrix = std::array<std::array<double, 3>, 3>;
using Vector = std::array<double, 3>;

/// Linear sRGB to XYZ. Each row sums to the reference white.
inline constexpr Matrix kSrgbToXyzD65{
    {{0.4124564, 0.3575761, 0.1804375}, {0.2126729, 0.7151522, 0.0721750}, {0.0193339, 0.1191920, 0.9503041}}};
inline constexpr Matrix kSrgbToXyzD50{
    {{0.4360747, 0.3850649, 0.1430804}, {0.2225045, 0.7168786, 0.0606169}, {0.0139322, 0.0971045, 0.7141733}}};

[[maybe_unused]] constexpr Matrix inverse(const Matrix& m)
{
    const auto cofactor = [&m](std::size_t r0, std::size_t c0, std::size_t r1, std::size_t c1) {
        return m[r0][c0] * m[r1][c1] - m[r0][c1] * m[r1][c0];
    };
    const double determinant = m[0][0] * cofactor(1, 1, 2, 2) - m[0][1] * cofactor(1, 0, 2, 2) + m[0][2] * cofactor(1, 0, 2, 1);
    return {{{cofactor(1, 1, 2, 2) / determinant, -cofactor(0, 1, 2, 2) / determinant, cofactor(0, 1, 1, 2) / determinant},
             {-cofactor(1, 0, 2, 2) / determinant, cofactor(0, 0, 2, 2) / determinant, -cofactor(0, 0, 1, 2) / determinant},
             {cofactor(1, 0, 2, 1) / determinant, -cofactor(0, 0, 2, 1) / determinant, cofactor(0, 0, 1, 1) / determinant}}};
}

[[maybe_unused]] constexpr Vector multiply(const Matrix& m, const Vector& v)
{
    return {m[0][0] * v[0] + m[0][1] * v[1] + m[0][2] * v[2], m[1][0] * v[0] + m[1][1] * v[1] + m[1][2] * v[2],
            m[2][0] * v[0] + m[2][1] * v[1] + m[2][2] * v[2]};
}

[[maybe_unused]] inline const Matrix& toXyzMatrix(White white)
{
    return white == White::D50 ? kSrgbToXyzD50 : kSrgbToXyzD65;
}

/// Ignores alpha.
[[maybe_unused]] inline Lab toLab(Rgba8 color, White white = White::D65)
{
    const auto linear = [](std::uint8_t channel) {
        const double v = channel / 255.0;
        return v <= 0.04045 ? v / 12.92 : std::pow((v + 0.055) / 1.055, 2.4);
    };
    const auto f = [](double t) {
        constexpr double kEpsilon = 216.0 / 24389.0;
        constexpr double kKappa = 24389.0 / 27.0;
        return t > kEpsilon ? std::cbrt(t) : (kKappa * t + 16.0) / 116.0;
    };
    const Matrix& m = toXyzMatrix(white);
    const Vector xyz = multiply(m, {linear(color.r), linear(color.g), linear(color.b)});
    const Vector reference = multiply(m, {1.0, 1.0, 1.0});
    const double fx = f(xyz[0] / reference[0]);
    const double fy = f(xyz[1] / reference[1]);
    const double fz = f(xyz[2] / reference[2]);
    return {116.0 * fy - 16.0, 500.0 * (fx - fy), 200.0 * (fy - fz)};
}

/// Encoded sRGB values, below 0 or above 1 when sRGB does not have the colour.
[[maybe_unused]] inline Vector toSrgb(const Lab& lab, White white = White::D65)
{
    const auto cubed = [](double t) {
        const double cube = t * t * t;
        return cube > 216.0 / 24389.0 ? cube : (116.0 * t - 16.0) * 27.0 / 24389.0;
    };
    const auto encoded = [](double v) {
        return v <= 0.0031308 ? v * 12.92 : 1.055 * std::pow(v, 1.0 / 2.4) - 0.055;
    };
    const Matrix& m = toXyzMatrix(white);
    const Vector reference = multiply(m, {1.0, 1.0, 1.0});
    const double fy = (lab.l + 16.0) / 116.0;
    const Vector linear = multiply(inverse(m), {cubed(fy + lab.a / 500.0) * reference[0], cubed(fy) * reference[1],
                                                cubed(fy - lab.b / 200.0) * reference[2]});
    return {encoded(linear[0]), encoded(linear[1]), encoded(linear[2])};
}

/// Allows for half a step of 8-bit rounding.
[[maybe_unused]] inline bool isInSrgb(const Lab& lab, White white = White::D65)
{
    const Vector rgb = toSrgb(lab, white);
    return std::all_of(rgb.begin(), rgb.end(), [](double v) { return v >= -0.5 / 255.0 && v <= 1.0 + 0.5 / 255.0; });
}

/// The opaque colour, with every channel cut to what sRGB can hold.
[[maybe_unused]] inline Rgba8 clampedSrgb(const Lab& lab, White white = White::D65)
{
    const Vector rgb = toSrgb(lab, white);
    const auto byte = [](double v) { return static_cast<std::uint8_t>(std::lround(std::clamp(v, 0.0, 1.0) * 255.0)); };
    return {byte(rgb[0]), byte(rgb[1]), byte(rgb[2]), 255};
}

/// Lowers the chroma until sRGB has the colour. Keeps lightness and hue, which
/// clamping would change.
[[maybe_unused]] inline Rgba8 reducedToSrgb(Lab lab)
{
    lab.l = std::clamp(lab.l, 0.0, 100.0);
    if (isInSrgb(lab))
        return clampedSrgb(lab);
    double inside = 0.0;
    double outside = 1.0;
    for (int step = 0; step < 24; ++step) {
        const double middle = (inside + outside) / 2.0;
        (isInSrgb({lab.l, lab.a * middle, lab.b * middle}) ? inside : outside) = middle;
    }
    return clampedSrgb({lab.l, lab.a * inside, lab.b * inside});
}

[[maybe_unused]] inline double ciede2000(const Lab& first, const Lab& second) { return deltaE2000(first, second); }

} // namespace
} // namespace loom::localcolor
