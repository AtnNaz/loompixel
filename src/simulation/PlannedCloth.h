#pragma once

#include "core/Result.h"
#include "document/DocumentState.h"
#include "operations/Operation.h"
#include "simulation/WovenCloth.h"
#include "textile/ClothView.h"
#include "textile/PileCarpet.h"
#include "textile/TextileData.h"
#include "textile/Yarns.h"

#include <cstdint>
#include <functional>

namespace loom::simulation {

/// A design as it leaves the loom: a picture with one pixel for every place that a
/// thread or tuft can show, and the threads behind it.
struct WovenDesign {
    DocumentState picture; ///< with the size and resolution of the cloth, without repeats
    Structure structure;
    std::uint64_t missing = 0; ///< tufts for which no frame has the yarn; they are left out
};

/// The most places a cloth may have here; each takes four bytes and more.
inline constexpr std::int64_t kMaxWovenCells = 120'000'000;

/// Changes the colours of threads, for colourways.
using Recoloring = std::function<Rgba8(Rgba8)>;

/// How many places the cloth or the carpet has. Quick.
[[nodiscard]] Size wovenSize(Size design, const TextileData& data);
[[nodiscard]] Size wovenSize(Size design, const PileCarpet& carpet);
[[nodiscard]] bool canWeave(Size places);
/// An empty picture of this many places, as large as the design in reality. Its
/// repeats go straight on, as they do on the loom.
[[nodiscard]] DocumentState emptyWoven(const DocumentState& design, Size places);

/// Weaves the design with its lift plan, all its thread systems and the yarns that its
/// threads are linked to.
[[nodiscard]] Result<WovenDesign> weaveDesign(const DocumentState& design, const TextileData& data, const YarnSet& yarns, ClothSide side,
                                              const Recoloring& recoloring = {}, const OperationContext& context = {});

/// The tufts of a pile carpet in the colours of the yarns that its frames really have.
/// Places without pile are transparent.
[[nodiscard]] Result<WovenDesign> weaveCarpet(const DocumentState& design, const PileCarpet& carpet, bool lower, const Recoloring& recoloring = {},
                                              const OperationContext& context = {});

} // namespace loom::simulation
