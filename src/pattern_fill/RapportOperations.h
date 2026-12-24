#pragma once

#include "operations/Operation.h"

namespace loom {

// Ids of the operations on repeats; they are stored in macros.
inline constexpr const char* kSeamsToCentreOperation = "rapport.seamsToCentre";
inline constexpr const char* kSeamsToEdgesOperation = "rapport.seamsToEdges";
inline constexpr const char* kOffsetOperation = "rapport.offset";
inline constexpr const char* kMatchEdgesOperation = "rapport.matchEdges";
inline constexpr const char* kTileDesignOperation = "rapport.tile";
inline constexpr const char* kCropToRepeatOperation = "rapport.cropToRepeat";

void registerRapportOperations(OperationRegistry& registry);

} // namespace loom
