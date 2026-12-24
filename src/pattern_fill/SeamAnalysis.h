#pragma once

#include "core/Result.h"
#include "document/DocumentState.h"
#include "operations/Operation.h"

#include <cstddef>
#include <vector>

namespace loom {

/// A stretch of a seam where neighbouring pixels differ more than usual.
struct SeamPlace {
    bool vertical = false; ///< between two columns of repeats; otherwise two rows
    Point worst;           ///< where the difference is largest, in the endless repeat
    int start = 0;         ///< first pixel along the seam
    int length = 0;        ///< pixels along the seam
    double difference = 0; ///< at `worst`, 0..1
};

/// Differences of neighbouring pixels are averaged over short stretches and
/// range from 0 (equal colours) to 1 (black next to white).
struct SeamReport {
    struct Direction {
        double seam = 0;   ///< average along the seams
        double inside = 0; ///< average along lines inside the design
        /// Stretches of a seam above this value are reported.
        double expected = 0;
    };
    Direction vertical;
    Direction horizontal;
    std::vector<SeamPlace> places; ///< worst first
    std::size_t omitted = 0;       ///< further places that are not listed
};

inline constexpr std::size_t kMaxSeamPlaces = 200;

/// Compares the pixels on both sides of every seam of the current arrangement,
/// using all visible layers. A design has edges of its own, so the differences
/// are measured against those between neighbouring pixels inside it: a place is
/// reported when it differs more than the design's own contours usually do.
[[nodiscard]] Result<SeamReport> checkSeams(const DocumentState& state, const OperationContext& context = {});

/// Blends the strips on both sides of every seam into each other: half and half
/// at the seam, fading to nothing after `width` pixels. Works on the active
/// layer within the selection.
struct MatchEdgesOptions {
    int width = 16;
    bool vertical = true;   ///< the seams between columns
    bool horizontal = true; ///< the seams between rows
    /// Mixes the pixels of the two sides in a dither pattern instead of mixing
    /// their colours, so that no new colour appears.
    bool existingColorsOnly = true;
};
[[nodiscard]] Result<DocumentState> matchEdges(DocumentState state, const MatchEdgesOptions& options,
                                               const OperationContext& context = {});

} // namespace loom
