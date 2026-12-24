#pragma once

#include "core/Geometry.h"
#include "core/Result.h"
#include "pattern_fill/Weave.h"

#include <cstddef>
#include <functional>
#include <string>
#include <vector>

namespace loom {

/// How the ends of one warp system cross the picks of one weft system.
struct Crossing {
    enum class Kind {
        WarpAbove, ///< every end over every pick
        WarpBelow, ///< every end under every pick
        Weave      ///< as a base weave says, counted in the threads of these two systems only
    };
    Kind kind = Kind::WarpBelow;
    std::string weave; ///< id of the base weave, for Kind::Weave
    int shiftEnds = 0; ///< moves the base weave to the right
    int shiftPicks = 0; ///< and down
    bool inverted = false; ///< the marks of the base weave mean "warp down"
    friend bool operator==(const Crossing&, const Crossing&) = default;
};

/// The structure of a cloth with several warp or weft systems, put together from
/// one base weave for every pair of a warp and a weft system. That covers double
/// cloth, extra warp and extra weft. A binding between two layers is the crossing
/// of the end system of one with the pick system of the other, given as a sparse
/// weave instead of "above" or "below".
///
/// All marks are seen from the face, also those of layers on the back.
struct CompoundWeave {
    std::string id;
    std::string name;
    int warps = 1;
    int wefts = 1;
    std::vector<Crossing> crossings{Crossing{}}; ///< warps x wefts, one warp system after another

    [[nodiscard]] const Crossing& at(int warp, int weft) const { return crossings[index(warp, weft)]; }
    [[nodiscard]] Crossing& at(int warp, int weft) { return crossings[index(warp, weft)]; }
    friend bool operator==(const CompoundWeave&, const CompoundWeave&) = default;

private:
    [[nodiscard]] std::size_t index(int warp, int weft) const
    {
        return static_cast<std::size_t>(warp) * static_cast<std::size_t>(wefts) + static_cast<std::size_t>(weft);
    }
};

/// In which order the threads of the systems follow one another: {0, 0, 1} puts
/// two threads of the first system next to one of the second. Repeats without end.
using SystemOrder = std::vector<int>;

/// Threads of a system in one round of the order.
[[nodiscard]] int threadsOfSystem(const SystemOrder& order, int system);
/// Number of a thread within its own system, counted from the first thread on.
[[nodiscard]] int numberInSystem(const SystemOrder& order, int thread);

using FindWeave = std::function<const Weave*(const std::string& id)>;

/// How large the draft of composeWeave() is; fails in the same cases. Quick.
[[nodiscard]] Result<Size> composedSize(const CompoundWeave& compound, const SystemOrder& warpOrder, const SystemOrder& weftOrder,
                                        const FindWeave& find);
/// The draft of all threads together. Fails if a base weave is missing or the
/// repeat of all of them together is longer than a Weave can be.
[[nodiscard]] Result<Weave> composeWeave(const CompoundWeave& compound, const SystemOrder& warpOrder,
                                         const SystemOrder& weftOrder, const FindWeave& find);

/// The base weave of every pair of systems in a draft of all threads, in the
/// order of CompoundWeave::crossings and reduced to their smallest repeats.
[[nodiscard]] Result<std::vector<Weave>> decomposeWeave(const Weave& draft, const SystemOrder& warpOrder,
                                                        const SystemOrder& weftOrder);

/// Two cloths woven at the same time, one above the other.
struct DoubleCloth {
    int faceWarp = 0;
    int faceWeft = 0;
    int backWarp = 1;
    int backWeft = 1;
    std::string faceWeave = "plain";
    std::string backWeave = "plain"; ///< as seen from the face
    /// Points at which an end of the back is lifted over a pick of the face. Empty: none.
    std::string backEndsUp;
    /// Points at which an end of the face is left under a pick of the back. Empty: none.
    std::string faceEndsDown;
    int stitchShiftEnds = 0;
    int stitchShiftPicks = 0;
};
/// Systems that take no part lie behind both cloths: further warps below all
/// picks, further wefts below all ends that take part.
[[nodiscard]] CompoundWeave doubleCloth(const DoubleCloth& cloth, int warps, int wefts);

} // namespace loom
