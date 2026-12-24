#pragma once

#include <string>
#include <vector>

namespace loom {

/// Geometric structures that repeat in a square cell.
enum class Structure {
    Stripes,
    Checks,
    Diagonal,
    Grid,
    Dots,
    Diamonds,
    Zigzag,
    Waves,
    Bricks,
    Herringbone,
    Basket,
    Scales,
};

struct StructureInfo {
    Structure structure;
    std::string id; ///< stable; stored in macros
    std::string label;
};
[[nodiscard]] const std::vector<StructureInfo>& structureLibrary();

/// The colour number at a position in the cell, with u and v from 0 up to but
/// not including 1, and v downward. `weight` (0..1) is how heavy lines, joints
/// and shapes are; structures made of equal bands ignore it. The result is
/// smaller than `colors`, which must be at least 1. Colour 0 is the ground.
[[nodiscard]] int structureColor(Structure structure, double u, double v, double weight, int colors);

} // namespace loom
