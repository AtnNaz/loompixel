#pragma once

#include "core/Result.h"
#include "document/DocumentState.h"
#include "operations/Operation.h"
#include "raster/PixelImage.h"

#include <optional>
#include <string>

namespace loom {

// Merging blends exactly like the canvas. The picture stays the same to the last
// bit, with one exception: merging down two layers that are both translucent at
// a pixel while there is something below them. 8-bit pixels cannot hold that
// intermediate result exactly; the difference is at most a few levels.
//
// The lower layer keeps its place, name and entries, gets an opacity of 100 %,
// and becomes active. If it is in a group with an opacity, that opacity moves
// into the members first, because a merged layer can be denser than the group.

[[nodiscard]] std::optional<std::string> mergeDownProblem(const DocumentState& state);
/// Merges the active layer into the one below it.
[[nodiscard]] Result<DocumentState> mergeDown(DocumentState state, const OperationContext& context = {});

[[nodiscard]] std::optional<std::string> mergeVisibleProblem(const DocumentState& state);
/// Merges all visible layers into the lowest of them. Hidden layers stay.
[[nodiscard]] Result<DocumentState> mergeVisible(DocumentState state, const OperationContext& context = {});

[[nodiscard]] std::optional<std::string> flattenProblem(const DocumentState& state);
/// Leaves a single layer outside of groups. Hidden layers are discarded, and
/// transparent areas stay transparent.
[[nodiscard]] Result<DocumentState> flatten(DocumentState state, const OperationContext& context = {});

[[nodiscard]] std::optional<std::string> layerFromSelectionProblem(const DocumentState& state, bool cut);
/// Copies the selected part of the active layer to a new layer above it, and
/// removes it from the active layer if `cut` is set. Soft selection edges become
/// translucent pixels.
[[nodiscard]] Result<DocumentState> layerFromSelection(DocumentState state, bool cut,
                                                       const OperationContext& context = {});

/// The layer reduced (or enlarged) to fit into `bounds`, keeping its shape.
/// Reads a bounded number of samples per pixel, so the time does not depend on
/// the canvas size. For display only: reducing mixes colours.
[[nodiscard]] PixelImage layerThumbnail(const TileGrid& pixels, Size bounds);

} // namespace loom
