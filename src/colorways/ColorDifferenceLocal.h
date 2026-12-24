#pragma once

// Stand-in for the shared colour science module. Include it only from .cpp files.

#include "colors/Color.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <numbers>

namespace loom::localcolor {
namespace {

struct Lab {
    double l = 0.0; ///< 0..100
    double a = 0.0;
    double b = 0.0;
};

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

/// CIEDE2000 with kL = kC = kH = 1, after Sharma, Wu and Dalal (2005).
[[maybe_unused]] inline double ciede2000(const Lab& first, const Lab& second)
{
    constexpr double kDegrees = std::numbers::pi / 180.0;
    const auto pow7 = [](double v) { return v * v * v * v * v * v * v; };
    constexpr double k25To7 = 6103515625.0;
    const double meanC = (std::hypot(first.a, first.b) + std::hypot(second.a, second.b)) / 2.0;
    const double g = 0.5 * (1.0 - std::sqrt(pow7(meanC) / (pow7(meanC) + k25To7)));
    const double a1 = first.a * (1.0 + g);
    const double a2 = second.a * (1.0 + g);
    const double c1 = std::hypot(a1, first.b);
    const double c2 = std::hypot(a2, second.b);
    const auto hue = [](double a, double b) {
        if (a == 0.0 && b == 0.0)
            return 0.0;
        const double angle = std::atan2(b, a) / kDegrees;
        return angle < 0.0 ? angle + 360.0 : angle;
    };
    const double h1 = hue(a1, first.b);
    const double h2 = hue(a2, second.b);

    const bool bothColoured = c1 * c2 != 0.0;
    double hueStep = bothColoured ? h2 - h1 : 0.0;
    if (hueStep > 180.0)
        hueStep -= 360.0;
    else if (hueStep < -180.0)
        hueStep += 360.0;
    const double deltaL = second.l - first.l;
    const double deltaC = c2 - c1;
    const double deltaH = 2.0 * std::sqrt(c1 * c2) * std::sin(hueStep / 2.0 * kDegrees);

    const double meanL = (first.l + second.l) / 2.0;
    const double meanChroma = (c1 + c2) / 2.0;
    double meanHue = h1 + h2;
    if (bothColoured) {
        if (std::abs(h1 - h2) > 180.0)
            meanHue += meanHue < 360.0 ? 360.0 : -360.0;
        meanHue /= 2.0;
    }
    const double t = 1.0 - 0.17 * std::cos((meanHue - 30.0) * kDegrees) + 0.24 * std::cos(2.0 * meanHue * kDegrees)
        + 0.32 * std::cos((3.0 * meanHue + 6.0) * kDegrees) - 0.20 * std::cos((4.0 * meanHue - 63.0) * kDegrees);
    const double distance = (meanHue - 275.0) / 25.0;
    const double rotation = -std::sin(60.0 * std::exp(-distance * distance) * kDegrees) * 2.0
        * std::sqrt(pow7(meanChroma) / (pow7(meanChroma) + k25To7));
    const double offset = (meanL - 50.0) * (meanL - 50.0);
    const double lightness = deltaL / (1.0 + 0.015 * offset / std::sqrt(20.0 + offset));
    const double chroma = deltaC / (1.0 + 0.045 * meanChroma);
    const double hueTerm = deltaH / (1.0 + 0.015 * meanChroma * t);
    return std::sqrt(std::max(0.0,
                              lightness * lightness + chroma * chroma + hueTerm * hueTerm + rotation * chroma * hueTerm));
}

} // namespace
} // namespace loom::localcolor
