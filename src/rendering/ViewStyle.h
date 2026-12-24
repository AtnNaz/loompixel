#pragma once

#include "colors/Color.h"

namespace loom {

/// Lines every spacingX / spacingY design pixels.
struct GridStyle {
    bool visible = false;
    int spacingX = 1;
    int spacingY = 1;
    Rgba8 color; ///< straight alpha
    friend bool operator==(const GridStyle&, const GridStyle&) = default;

    /// A grid whose lines are closer than this many device pixels would hide
    /// the design, so it is not drawn.
    static constexpr double kMinimumLineDistance = 6.0;
    [[nodiscard]] bool isDrawnAt(double zoom) const
    {
        return visible && spacingX > 0 && spacingY > 0 && spacingX * zoom >= kMinimumLineDistance
            && spacingY * zoom >= kMinimumLineDistance;
    }
};

/// Appearance of everything in the viewport that is not the design itself.
struct ViewStyle {
    Rgba8 workspace{0x2B, 0x2B, 0x2D, 255};
    Rgba8 checkerLight{0xFF, 0xFF, 0xFF, 255};
    Rgba8 checkerDark{0xD6, 0xD6, 0xD6, 255};
    int checkerCell = 8; ///< device pixels
    GridStyle pixelGrid{false, 1, 1, {0x80, 0x80, 0x80, 0x70}};
    GridStyle majorGrid{false, 10, 10, {0x1E, 0x88, 0xE5, 0xB0}};
    friend bool operator==(const ViewStyle&, const ViewStyle&) = default;
};

} // namespace loom
