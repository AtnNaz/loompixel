#pragma once

#include "core/Result.h"
#include "pattern_fill/Weave.h"

#include <functional>
#include <string>
#include <string_view>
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

/// How a weave is written down: the first pick as numbers of ends that lie above and
/// below in turn, such as 3 1 1 3, and how far the next pick is moved to the right.
struct WeaveFormula {
    std::vector<int> firstPick; ///< up, down, up, down ...
    int step = 1;               ///< may be negative
    /// The weave runs back again after its last end or pick, which is not doubled.
    bool pointedEnds = false;
    bool pointedPicks = false;
};
/// Reads "3/1 1/3" or "3 1 1 3". Fails with a reason.
[[nodiscard]] Result<std::vector<int>> parseFirstPick(std::string_view text);
/// Fails if a number makes no sense or the weave would have more than 256 threads.
[[nodiscard]] Result<Weave> weaveFrom(const WeaveFormula& formula);

} // namespace loom
