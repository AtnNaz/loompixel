#pragma once

#include "core/Result.h"
#include "document/DocumentState.h"
#include "operations/Operation.h"
#include "rapport/Rapport.h"

#include <optional>

namespace loom {

/// How far neighbours are displaced against each other, reduced to one period.
/// At most one of the two is not 0.
struct RepeatShift {
    int perColumn = 0; ///< each column lies this much lower than the one before
    int perRow = 0;    ///< each row lies this much further to the right
    friend bool operator==(const RepeatShift&, const RepeatShift&) = default;
};
[[nodiscard]] RepeatShift repeatShift(const RapportSettings& settings, Size design);

/// Every layer and the selection seen through a window into the endless repeat:
/// pixel (0, 0) of the result is the repeat's pixel at window.x, window.y. The
/// repeat itself, the palette and everything else stay as they are.
[[nodiscard]] Result<DocumentState> renderRepeat(const DocumentState& state, const RapportSettings& settings,
                                                 const Rect& window, const OperationContext& context);

/// Along which directions the design can be moved inside its repeat without
/// losing a part of it. A mirrored repeat shows its other half elsewhere.
struct MovableAxes {
    bool x = false;
    bool y = false;
};
[[nodiscard]] MovableAxes movableAxes(const RapportSettings& settings, Size design);

/// Moves the seams: what was at `offset` in the endless repeat becomes the
/// top-left corner. The endless repeat keeps its look, and the opposite offset
/// restores every pixel. A half-drop of an odd height cannot be exactly a half;
/// the design is then moved as if every column were displaced by the same step.
[[nodiscard]] Result<DocumentState> offsetInRepeat(const DocumentState& state, Point offset,
                                                   const OperationContext& context = {});

/// The arrangement with which a design made of columns x rows repeats goes on
/// exactly as before, or nothing when no arrangement can express it.
[[nodiscard]] std::optional<RapportSettings> tiledArrangement(const RapportSettings& settings, Size design, int columns,
                                                              int rows);

/// Bakes columns x rows repeats into a larger design, starting with the design
/// itself in the top-left corner. Fails beyond the canvas limits.
[[nodiscard]] Result<DocumentState> tileDesign(const DocumentState& state, int columns, int rows,
                                               const OperationContext& context = {});

} // namespace loom
