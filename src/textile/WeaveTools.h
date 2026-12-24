#pragma once

#include "pattern_fill/Weave.h"

#include <functional>
#include <string>
#include <vector>

namespace loom {

/// A structure offered in the weave library.
struct WeavePreset {
    std::string id; ///< stable; stored in projects
    std::string label;
    std::string group; ///< heading in the library
    Weave weave;
};
/// The weaves of weaveLibrary() and further ones, grouped by kind.
[[nodiscard]] const std::vector<WeavePreset>& weavePresets();
[[nodiscard]] const WeavePreset* findWeavePreset(const std::string& id);

/// Builds a draft from a rule. The size must be allowed for a Weave.
[[nodiscard]] Weave makeWeave(int ends, int picks, const std::function<bool(int end, int pick)>& isWarpUp);

[[nodiscard]] Weave withMark(const Weave& weave, int end, int pick, bool warpUp);
/// Moves the marks to the right and down; what leaves comes in on the other side.
[[nodiscard]] Weave shifted(const Weave& weave, int ends, int picks);
/// Turns an S twill into a Z twill and the other way round.
[[nodiscard]] Weave mirroredEnds(const Weave& weave);
[[nodiscard]] Weave mirroredPicks(const Weave& weave);
/// The marks turned clockwise by 90 degrees. Ends and picks change places.
[[nodiscard]] Weave rotated(const Weave& weave);
/// Another repeat size. Marks keep their place; new cells are weft up.
[[nodiscard]] Weave resized(const Weave& weave, int ends, int picks);

} // namespace loom
