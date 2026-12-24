#pragma once

#include "core/Result.h"
#include "document/DocumentState.h"
#include "operations/Operation.h"

namespace loom {

/// The smallest repeat contained in a design. Equal to the design when the
/// design does not repeat anything at least twice.
struct SmallestRepeat {
    Size size;
    /// None, or HalfDrop when columns of half the width alternate in height.
    RapportShift arrangement = RapportShift::None;
    /// Cropping leaves the endless repeat as it is. False when the design ends
    /// in the middle of a small repeat, or is itself mirrored or offset.
    bool keepsLook = true;
};

/// Compares every pixel of every layer exactly, hidden layers included.
[[nodiscard]] Result<SmallestRepeat> findSmallestRepeat(const DocumentState& state,
                                                        const OperationContext& context = {});

/// Crops the design to its smallest repeat and sets the arrangement to match.
/// Fails when there is no smaller one.
[[nodiscard]] Result<DocumentState> cropToSmallestRepeat(DocumentState state, const OperationContext& context = {});

} // namespace loom
