#pragma once

#include "colors/Color.h"

#include <cstddef>
#include <limits>
#include <optional>
#include <vector>

namespace loom {

/// CIELAB, D65 white, 2 degree observer. l is 0..100.
struct Lab {
    double l = 0.0;
    double a = 0.0;
    double b = 0.0;
    friend constexpr bool operator==(const Lab&, const Lab&) = default;
};

/// The same colour by lightness, chroma and hue angle in degrees, 0 <= h < 360.
struct Lch {
    double l = 0.0;
    double c = 0.0;
    double h = 0.0;
    friend constexpr bool operator==(const Lch&, const Lch&) = default;
};

/// Below this chroma a colour looks grey and its hue has no meaning.
inline constexpr double kGreyChroma = 2.0;

/// Takes the colour as sRGB and ignores its alpha.
[[nodiscard]] Lab toLab(Rgba8 color);
[[nodiscard]] Lab toLab(const Lch& color);
[[nodiscard]] Lch toLch(const Lab& color);
[[nodiscard]] inline Lch toLch(Rgba8 color) { return toLch(toLab(color)); }

/// Nearest sRGB colour. One that sRGB cannot show loses chroma until it can;
/// lightness and hue stay.
[[nodiscard]] Rgba8 fromLab(const Lab& color, std::uint8_t alpha = 255);
[[nodiscard]] inline Rgba8 fromLch(const Lch& color, std::uint8_t alpha = 255) { return fromLab(toLab(color), alpha); }

/// Brings any angle into 0 <= h < 360.
[[nodiscard]] double normalizedHue(double degrees);
/// Shortest way from one hue to another, -180 < d <= 180.
[[nodiscard]] double hueDifference(double from, double to);

/// CIE 1976: the distance in Lab.
[[nodiscard]] double deltaE76(const Lab& x, const Lab& y);
/// CIEDE2000 with kL = kC = kH = 1. About 1 is the smallest visible difference.
[[nodiscard]] double deltaE2000(const Lab& x, const Lab& y);

/// Finds the most similar colour of a list by CIEDE2000. Ignores alpha.
class NearestColor {
public:
    struct Match {
        std::size_t index = 0;
        double deltaE = 0.0;
    };

    NearestColor() = default;
    explicit NearestColor(const std::vector<Rgba8>& colors);

    [[nodiscard]] bool isEmpty() const { return m_entries.empty(); }
    /// The lowest index among equally similar colours. Nothing if none is
    /// within `limit`.
    [[nodiscard]] std::optional<Match> find(const Lab& color,
                                            double limit = std::numeric_limits<double>::infinity()) const;
    [[nodiscard]] std::optional<Match> find(Rgba8 color, double limit = std::numeric_limits<double>::infinity()) const
    {
        return find(toLab(color), limit);
    }
    /// Adds a colour with the next index.
    void add(const Lab& color);

private:
    struct Entry {
        Lab lab;
        std::size_t index = 0;
    };
    std::vector<Entry> m_entries; ///< by lightness
};

} // namespace loom
