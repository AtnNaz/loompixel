#pragma once

#include "colors/Color.h"
#include "core/Geometry.h"
#include "textile/LiftPlan.h"
#include "textile/TextileData.h"

#include <vector>

namespace loom {

/// A cut through the cloth, seen from the side. The threads that are cut appear as
/// circles; those that run along the cut pass over and under them.
///
/// It is a drawing of the structure, not of the real shape: every thread that is cut
/// takes one unit of width and has the radius 1/2, and layers are kept apart.
struct CrossSection {
    struct Cut {
        int thread = 0;
        int system = 0;
        Rgba8 color;
        PointF center; ///< y grows towards the face
    };
    struct Run {
        int thread = 0;
        int system = 0;
        Rgba8 color;
        std::vector<double> heights; ///< above or below every cut thread
    };
    bool alongWeft = true; ///< ends are cut, picks run along; otherwise the other way round
    std::vector<Cut> cuts;
    std::vector<Run> runs;
    double lowest = 0.0; ///< of all thread centres
    double highest = 0.0;
};

/// Cuts `count` threads from `first` on, along one round of threads of the other
/// direction: the one that `along` belongs to. The plan repeats beyond its edges.
[[nodiscard]] CrossSection crossSection(const LiftPlan& plan, const TextileData& data, bool alongWeft, int first, int count,
                                        int along);

} // namespace loom
