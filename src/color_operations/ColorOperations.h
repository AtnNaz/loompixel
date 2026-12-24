#pragma once

#include "operations/Operation.h"

namespace loom {

/// Registers replace, swap, map, reduce and merge for pixels, and the commands
/// for the design's palette. All ids start with "colors.".
///
/// How colours match: an opaque colour also stands for partly transparent
/// pixels of the same colour, which keep their transparency. A colour with
/// transparency of its own matches only pixels with exactly that transparency.
void registerColorOperations(OperationRegistry& registry);

} // namespace loom
