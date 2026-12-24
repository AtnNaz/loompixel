#include "colors/ColorScience.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

namespace loom {
namespace {

constexpr double kDegrees = 180.0 / std::numbers::pi;

// IEC 61966-2-1 primaries to XYZ. The white point is the sum of each row, so
// that greys come out with a and b of exactly zero.
constexpr double kToXyz[3][3] = {{0.4124564, 0.3575761, 0.1804375},
                                 {0.2126729, 0.7151522, 0.0721750},
                                 {0.0193339, 0.1191920, 0.9503041}};
constexpr double kWhite3[3] = {kToXyz[0][0] + kToXyz[0][1] + kToXyz[0][2], kToXyz[1][0] + kToXyz[1][1] + kToXyz[1][2],
                               kToXyz[2][0] + kToXyz[2][1] + kToXyz[2][2]};
constexpr double kEpsilon = 216.0 / 24389.0;
constexpr double kKappa = 24389.0 / 27.0;

double decode(double v) { return v <= 0.04045 ? v / 12.92 : std::pow((v + 0.055) / 1.055, 2.4); }
double encode(double v) { return v <= 0.0031308 ? v * 12.92 : 1.055 * std::pow(v, 1.0 / 2.4) - 0.055; }

const std::array<double, 256>& decodeTable()
{
    static const std::array<double, 256> table = [] {
        std::array<double, 256> t{};
        for (std::size_t i = 0; i < t.size(); ++i)
            t[i] = decode(static_cast<double>(i) / 255.0);
        return t;
    }();
    return table;
}

double labCurve(double t) { return t > kEpsilon ? std::cbrt(t) : (kKappa * t + 16.0) / 116.0; }
double inverseLabCurve(double f) { return f * f * f > kEpsilon ? f * f * f : (116.0 * f - 16.0) / kKappa; }

using Vector3 = std::array<double, 3>;

/// Linear light, outside 0..1 for colours that sRGB cannot show.
Vector3 toLinear(const Lab& lab)
{
    const double fy = (lab.l + 16.0) / 116.0;
    const Vector3 xyz{inverseLabCurve(fy + lab.a / 500.0) * kWhite3[0], inverseLabCurve(fy) * kWhite3[1],
                      inverseLabCurve(fy - lab.b / 200.0) * kWhite3[2]};
    // Inverse of kToXyz, computed once to the same precision.
    static const std::array<Vector3, 3> inverse = [] {
        const auto& m = kToXyz;
        const auto minor = [&](int r0, int c0, int r1, int c1) { return m[r0][c0] * m[r1][c1] - m[r0][c1] * m[r1][c0]; };
        const double det = m[0][0] * minor(1, 1, 2, 2) - m[0][1] * minor(1, 0, 2, 2) + m[0][2] * minor(1, 0, 2, 1);
        return std::array<Vector3, 3>{
            Vector3{minor(1, 1, 2, 2) / det, -minor(0, 1, 2, 2) / det, minor(0, 1, 1, 2) / det},
            Vector3{-minor(1, 0, 2, 2) / det, minor(0, 0, 2, 2) / det, -minor(0, 0, 1, 2) / det},
            Vector3{minor(1, 0, 2, 1) / det, -minor(0, 0, 2, 1) / det, minor(0, 0, 1, 1) / det}};
    }();
    Vector3 rgb{};
    for (std::size_t i = 0; i < 3; ++i)
        rgb[i] = inverse[i][0] * xyz[0] + inverse[i][1] * xyz[1] + inverse[i][2] * xyz[2];
    return rgb;
}

bool inGamut(const Vector3& rgb)
{
    // Half an 8-bit step of tolerance in the dark, where steps are smallest.
    constexpr double margin = 1.0e-4;
    return std::all_of(rgb.begin(), rgb.end(), [](double v) { return v >= -margin && v <= 1.0 + margin; });
}

double pow7(double v)
{
    const double squared = v * v;
    return squared * squared * squared * v;
}

} // namespace

Lab toLab(Rgba8 color)
{
    const std::array<double, 256>& table = decodeTable();
    const double rgb[3] = {table[color.r], table[color.g], table[color.b]};
    double f[3];
    for (int i = 0; i < 3; ++i)
        f[i] = labCurve((kToXyz[i][0] * rgb[0] + kToXyz[i][1] * rgb[1] + kToXyz[i][2] * rgb[2]) / kWhite3[i]);
    if (color.r == color.g && color.g == color.b)
        return {116.0 * f[1] - 16.0, 0.0, 0.0}; // free of rounding noise, which would give greys a hue
    return {116.0 * f[1] - 16.0, 500.0 * (f[0] - f[1]), 200.0 * (f[1] - f[2])};
}

Lab toLab(const Lch& color)
{
    return {color.l, color.c * std::cos(color.h / kDegrees), color.c * std::sin(color.h / kDegrees)};
}

Lch toLch(const Lab& color)
{
    const double chroma = std::hypot(color.a, color.b);
    return {color.l, chroma, chroma > 0.0 ? normalizedHue(std::atan2(color.b, color.a) * kDegrees) : 0.0};
}

Rgba8 fromLab(const Lab& color, std::uint8_t alpha)
{
    if (color.l <= 0.0)
        return {0, 0, 0, alpha};
    if (color.l >= 100.0)
        return {255, 255, 255, alpha};
    Vector3 rgb = toLinear(color);
    if (!inGamut(rgb)) {
        double low = 0.0; // a grey is always possible
        double high = 1.0;
        for (int i = 0; i < 20; ++i) {
            const double middle = (low + high) / 2.0;
            const Vector3 candidate = toLinear({color.l, color.a * middle, color.b * middle});
            if (inGamut(candidate))
                low = middle;
            else
                high = middle;
        }
        rgb = toLinear({color.l, color.a * low, color.b * low});
    }
    const auto byte = [](double linear) {
        return static_cast<std::uint8_t>(std::lround(std::clamp(encode(linear), 0.0, 1.0) * 255.0));
    };
    return {byte(rgb[0]), byte(rgb[1]), byte(rgb[2]), alpha};
}

double normalizedHue(double degrees)
{
    const double hue = std::fmod(degrees, 360.0);
    const double positive = hue < 0.0 ? hue + 360.0 : hue;
    return positive >= 360.0 ? 0.0 : positive; // -1e-20 + 360 rounds to 360
}

double hueDifference(double from, double to)
{
    const double difference = normalizedHue(to - from);
    return difference > 180.0 ? difference - 360.0 : difference;
}

double deltaE76(const Lab& x, const Lab& y)
{
    const double l = x.l - y.l;
    const double a = x.a - y.a;
    const double b = x.b - y.b;
    return std::sqrt(l * l + a * a + b * b);
}

// Sharma, Wu, Dalal: The CIEDE2000 Color-Difference Formula (2005).
double deltaE2000(const Lab& x, const Lab& y)
{
    constexpr double pow7of25 = 6103515625.0;
    const double meanC = (std::sqrt(x.a * x.a + x.b * x.b) + std::sqrt(y.a * y.a + y.b * y.b)) / 2.0;
    const double meanC7 = pow7(meanC);
    const double g = 0.5 * (1.0 - std::sqrt(meanC7 / (meanC7 + pow7of25)));
    const double a1 = (1.0 + g) * x.a;
    const double a2 = (1.0 + g) * y.a;
    const double c1 = std::sqrt(a1 * a1 + x.b * x.b);
    const double c2 = std::sqrt(a2 * a2 + y.b * y.b);

    double deltaHue = 0.0; // the angle, degrees
    double hueSum = 0.0;
    if (c1 * c2 != 0.0) {
        const double h1 = normalizedHue(std::atan2(x.b, a1) * kDegrees);
        const double h2 = normalizedHue(std::atan2(y.b, a2) * kDegrees);
        deltaHue = h2 - h1;
        hueSum = h1 + h2;
        if (std::abs(deltaHue) > 180.0)
            hueSum += hueSum < 360.0 ? 360.0 : -360.0;
        if (deltaHue > 180.0)
            deltaHue -= 360.0;
        else if (deltaHue < -180.0)
            deltaHue += 360.0;
    } else {
        // One colour is grey: the mean hue is that of the other one.
        hueSum = 2.0 * (c1 > 0.0 ? normalizedHue(std::atan2(x.b, a1) * kDegrees)
                                 : (c2 > 0.0 ? normalizedHue(std::atan2(y.b, a2) * kDegrees) : 0.0));
    }

    const double dL = y.l - x.l;
    const double dC = c2 - c1;
    const double dH = 2.0 * std::sqrt(c1 * c2) * std::sin(deltaHue / 2.0 / kDegrees);
    const double meanL = (x.l + y.l) / 2.0;
    const double meanChroma = (c1 + c2) / 2.0;
    const double meanHue = hueSum / 2.0;
    const auto cosine = [](double degrees) { return std::cos(degrees / kDegrees); };
    const double t = 1.0 - 0.17 * cosine(meanHue - 30.0) + 0.24 * cosine(2.0 * meanHue)
        + 0.32 * cosine(3.0 * meanHue + 6.0) - 0.20 * cosine(4.0 * meanHue - 63.0);
    const double offset = (meanHue - 275.0) / 25.0;
    const double rotation = 30.0 * std::exp(-offset * offset);
    const double chroma7 = pow7(meanChroma);
    const double rc = 2.0 * std::sqrt(chroma7 / (chroma7 + pow7of25));
    const double fromMiddle = (meanL - 50.0) * (meanL - 50.0);
    const double l = dL / (1.0 + 0.015 * fromMiddle / std::sqrt(20.0 + fromMiddle));
    const double c = dC / (1.0 + 0.045 * meanChroma);
    const double h = dH / (1.0 + 0.015 * meanChroma * t);
    const double rt = -std::sin(2.0 * rotation / kDegrees) * rc;
    return std::sqrt(std::max(0.0, l * l + c * c + h * h + rt * c * h));
}

NearestColor::NearestColor(const std::vector<Rgba8>& colors)
{
    m_entries.reserve(colors.size());
    for (std::size_t i = 0; i < colors.size(); ++i)
        m_entries.push_back({toLab(colors[i]), i});
    std::stable_sort(m_entries.begin(), m_entries.end(), [](const Entry& x, const Entry& y) { return x.lab.l < y.lab.l; });
}

void NearestColor::add(const Lab& color)
{
    const auto at = std::upper_bound(m_entries.begin(), m_entries.end(), color.l,
                                     [](double l, const Entry& e) { return l < e.lab.l; });
    m_entries.insert(at, {color, m_entries.size()});
}

std::optional<NearestColor::Match> NearestColor::find(const Lab& color, double limit) const
{
    // The lightness weight is at most 1.747 (at L 0 and 100) and the other
    // terms are never negative together. So a difference in lightness alone
    // already bounds the result from below, and most candidates drop out.
    constexpr double maxLightnessWeight = 1.75;
    std::optional<Match> best;
    double bound = limit;
    const auto tooFar = [&](const Entry& entry) {
        return std::abs(entry.lab.l - color.l) / maxLightnessWeight > bound;
    };
    const auto consider = [&](const Entry& entry) {
        const double deltaE = deltaE2000(color, entry.lab);
        if (deltaE < bound || (deltaE == bound && (!best || entry.index < best->index))) {
            best = Match{entry.index, deltaE};
            bound = deltaE;
        }
    };
    auto above = std::lower_bound(m_entries.begin(), m_entries.end(), color.l,
                                  [](const Entry& e, double l) { return e.lab.l < l; });
    auto below = above;
    // Nearest lightness first, alternating, so that the bound shrinks quickly.
    bool more = true;
    while (more) {
        more = false;
        if (above != m_entries.end() && !tooFar(*above)) {
            consider(*above++);
            more = true;
        }
        if (below != m_entries.begin() && !tooFar(*(below - 1))) {
            consider(*--below);
            more = true;
        }
    }
    return best;
}

} // namespace loom
