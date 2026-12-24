#pragma once

#include "core/Result.h"
#include "operations/Operation.h"
#include "pattern_fill/FillLayer.h"
#include "pattern_fill/Structures.h"
#include "pattern_fill/Weave.h"
#include "raster/PixelImage.h"

#include <string>
#include <vector>

namespace loom {

// Fills of the active layer within the selection. The ids are stored in macros.
inline constexpr const char* kFillStructureOperation = "fill.structure";
inline constexpr const char* kFillWeaveOperation = "fill.weave";
/// Its parameter "pattern" holds a tile written by encodePattern().
inline constexpr const char* kFillPatternOperation = "fill.pattern";

/// From colour to colour across the area, also with nothing but these colours.
inline constexpr const char* kFillGradientOperation = "fill.gradient";

void registerPatternOperations(OperationRegistry& registry);

/// Where a pattern lies on the design.
struct PatternPlacement {
    Rect area;            ///< what is filled; only repeat counts refer to it
    double angle = 0.0;   ///< clockwise, in degrees
    Point offset;         ///< from the design's top-left corner
    /// How many whole repeats fit into the area's width and height. 0 keeps the
    /// pattern's own size, or its proportions if only the other one is given.
    int countX = 0;
    int countY = 0;
};

/// A structure from the library whose cell is `size` pixels wide and high.
[[nodiscard]] FillPattern structurePattern(Structure structure, std::vector<Rgba8> colors, int size, double weight,
                                           const PatternPlacement& placement);

/// Copies of a tile, every pixel of which covers `scale` x `scale` pixels.
/// Only multiples of 90 degrees are supported. With HalfDrop or Brick every
/// other column or row is moved by half a tile.
[[nodiscard]] FillPattern tilePattern(PixelImage tile, int scale, RapportShift arrangement,
                                      const PatternPlacement& placement);

/// The face of a cloth. Threads take their colours from the lists in turn.
struct WeaveColors {
    std::vector<Rgba8> warp;
    std::vector<Rgba8> weft;
    int endWidth = 1; ///< pixels per end
    int pickHeight = 1;
};
[[nodiscard]] FillPattern weavePattern(Weave weave, WeaveColors colors, Point offset);

/// How the steps between the colours of a gradient are made.
enum class GradientSteps {
    Bands,  ///< one after the other
    Matrix, ///< regular mixed pixels, 8 x 8 levels
    Random, ///< irregular mixed pixels; the same every time
    Smooth, ///< new colours in between
};
struct Gradient {
    std::vector<Rgba8> colors; ///< at least one
    GradientSteps steps = GradientSteps::Matrix;
    bool radial = false; ///< from the middle to the corners
    double angle = 0.0;  ///< clockwise; 0 runs from left to right
    Rect area;
};
[[nodiscard]] FillPattern gradientPattern(Gradient gradient);

/// The weaves offered by name: "plain", "twill21s", "satin5" and so on.
struct NamedWeave {
    std::string id; ///< stable; stored in macros
    std::string label;
    Weave weave;
};
[[nodiscard]] const std::vector<NamedWeave>& weaveLibrary();

} // namespace loom
