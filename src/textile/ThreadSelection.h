#pragma once

#include "core/Geometry.h"
#include "core/Result.h"
#include "document/DocumentState.h"
#include "operations/Operation.h"
#include "textile/TextileData.h"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace loom {

/// A line of the design whose threads bring too few colours. Lines are rows for
/// wefts and columns for warps.
struct MissingYarn {
    bool warp = false;
    int system = 0;
    int line = 0;  ///< first of `lines` neighbouring ones that lack the same yarn
    int lines = 1;
    Rgba8 yarn;    ///< needed there, but not brought in
    int first = 0; ///< first design pixel of the line that needs it
    friend bool operator==(const MissingYarn&, const MissingYarn&) = default;
};

/// Colours for all threads of the systems that the rules name.
struct ThreadSelection {
    struct System {
        bool warp = false;
        int index = 0;
        std::vector<ThreadGroup> colors;
    };
    std::vector<System> systems;
    std::vector<MissingYarn> missing; ///< more yarns needed in a line than the system has threads there
    std::uint64_t missingCount = 0;   ///< lines, listed or not
};

/// Chooses the yarn of every pick, or end, from the colours that occur in its row,
/// or column, of the visible design. If the system has several threads in a line,
/// they share the yarns that are needed; if it has too few, the yarns with the most
/// pixels win. A line that needs none goes on with the yarn before it.
[[nodiscard]] Result<ThreadSelection> selectThreads(const DocumentState& state, const TextileData& data,
                                                    const std::vector<YarnRule>& rules, const OperationContext& context = {});

/// Lines in which the threads of `data`, however they were chosen, do not bring a
/// yarn that the rules of `data` ask for.
[[nodiscard]] Result<std::vector<MissingYarn>> findMissingYarns(const DocumentState& state, const TextileData& data,
                                                                const OperationContext& context = {});

/// The thread system that covers most of the face where a weave is used, so that its
/// yarn decides which colour one sees. Of equal ones a weft is taken before a warp.
struct FaceSystem {
    bool warp = false;
    int system = 0;
    friend bool operator==(const FaceSystem&, const FaceSystem&) = default;
};
/// Nothing if the weave does not exist or is too large with these systems.
[[nodiscard]] std::optional<FaceSystem> systemOnFace(const TextileData& data, const std::string& weave);

/// The shortest sequence that repeats to these threads.
[[nodiscard]] std::vector<ThreadGroup> threadGroups(const std::vector<Rgba8>& threads);

/// Gives the threads of some lines of the design another colour. The sequence of
/// the system then covers the whole design.
void setThreadColor(TextileData& data, bool warp, int system, int firstLine, int lastLine, Rgba8 color, Size design);

} // namespace loom
