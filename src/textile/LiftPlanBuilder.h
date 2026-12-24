#pragma once

#include "core/Geometry.h"
#include "core/Result.h"
#include "document/DocumentState.h"
#include "operations/Operation.h"
#include "textile/LiftPlan.h"
#include "textile/TextileData.h"

#include <cstdint>
#include <optional>
#include <vector>

namespace loom {

/// How the pixels of the design were turned into weaves.
struct WeaveUse {
    /// Pixels per TextileData::assignments entry.
    std::vector<std::uint64_t> assigned;
    std::uint64_t transparent = 0;
    /// Pixels with a colour that has no assignment. They get the ground weave.
    std::uint64_t unassigned = 0;
    std::optional<Point> firstUnassigned; ///< in design pixels
    friend bool operator==(const WeaveUse&, const WeaveUse&) = default;
};

struct WovenPlan {
    LiftPlan plan;
    WeaveUse use;
};

/// The area-wise origin needs a list of areas; designs with more horizontal runs
/// of one colour than this are refused then.
inline constexpr std::size_t kMaxAreaRuns = std::size_t{1} << 24;

/// Replaces the visible colours of the design by their weaves. Colours must
/// match exactly. An unknown weave id counts as the ground weave, and an unknown
/// ground weave as plain weave; checkPlan() reports both.
[[nodiscard]] Result<WovenPlan> buildLiftPlan(const DocumentState& state, const TextileData& data,
                                              const OperationContext& context = {});

} // namespace loom
