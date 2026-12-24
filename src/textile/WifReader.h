#pragma once

#include "colors/Color.h"
#include "core/Result.h"
#include "document/DocumentState.h"
#include "operations/Operation.h"
#include "pattern_fill/Weave.h"
#include "textile/LiftPlan.h"
#include "textile/TextileData.h"

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace loom {

/// A draft from a Weaving Information File. End 1 of the file is the left end of the
/// plan, pick 1 its top row, as WifExporter writes them.
struct WifDraft {
    std::string title;   ///< as in the file; the character set is not known
    std::string program; ///< that wrote the file
    int shafts = 0;
    int treadles = 0;
    LiftPlan plan;
    std::vector<Rgba8> warp; ///< colour of every end
    std::vector<Rgba8> weft;
    std::optional<double> endsPerCm;
    std::optional<double> picksPerCm;
    struct Note {
        std::string text; ///< with %1 for the number
        std::size_t count = 0;
    };
    std::vector<Note> notes; ///< what was missing or had to be assumed
};

inline constexpr std::size_t kMaxWifBytes = 32U * 1024 * 1024;

/// Untrusted text. Fails with a reason if the file has no complete draft.
[[nodiscard]] Result<WifDraft> readWif(std::string_view text, const OperationContext& context = {});

/// The smallest repeat of a plan; nothing if it is larger than a weave of a design may be.
[[nodiscard]] std::optional<Weave> repeatOf(const LiftPlan& plan);

/// A design with one pixel for every crossing: one colour where the end lies on top
/// and another one where the pick does, with the threads and densities of the draft.
struct WifDesign {
    DocumentState state; ///< without the weaving data, which has to be stored in it
    TextileData data;
};
[[nodiscard]] Result<WifDesign> designOf(const WifDraft& draft, const OperationContext& context = {});

} // namespace loom
