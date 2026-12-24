#pragma once

#include <optional>
#include <string_view>

namespace loom {

enum class LengthUnit { Millimeter, Centimeter, Meter, Inch };

[[nodiscard]] constexpr double millimetersPerUnit(LengthUnit unit)
{
    switch (unit) {
    case LengthUnit::Millimeter: return 1.0;
    case LengthUnit::Centimeter: return 10.0;
    case LengthUnit::Meter: return 1000.0;
    case LengthUnit::Inch: return 25.4;
    }
    return 1.0;
}

[[nodiscard]] constexpr double convertLength(double value, LengthUnit from, LengthUnit to)
{
    return from == to ? value : value * millimetersPerUnit(from) / millimetersPerUnit(to);
}

/// Physical length covered by `pixels` at the given density.
[[nodiscard]] constexpr double pixelsToLength(double pixels, double pixelsPerInch, LengthUnit unit)
{
    return convertLength(pixels / pixelsPerInch, LengthUnit::Inch, unit);
}

[[nodiscard]] constexpr double lengthToPixels(double length, double pixelsPerInch, LengthUnit unit)
{
    return convertLength(length, unit, LengthUnit::Inch) * pixelsPerInch;
}

/// Stable identifiers: these strings are written to project files.
[[nodiscard]] constexpr std::string_view unitSymbol(LengthUnit unit)
{
    switch (unit) {
    case LengthUnit::Millimeter: return "mm";
    case LengthUnit::Centimeter: return "cm";
    case LengthUnit::Meter: return "m";
    case LengthUnit::Inch: return "in";
    }
    return "mm";
}

[[nodiscard]] constexpr std::optional<LengthUnit> unitFromSymbol(std::string_view symbol)
{
    for (LengthUnit unit : {LengthUnit::Millimeter, LengthUnit::Centimeter, LengthUnit::Meter, LengthUnit::Inch}) {
        if (unitSymbol(unit) == symbol)
            return unit;
    }
    return std::nullopt;
}

} // namespace loom
