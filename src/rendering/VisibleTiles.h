#pragma once

#include "rapport/Rapport.h"
#include "rendering/TilePyramid.h"
#include "rendering/ViewTransform.h"

#include <vector>

namespace loom {

/// One copy of the design on screen and its render tiles that can be seen.
struct VisibleInstance {
    RapportInstance instance;
    Rect shown; ///< world area this copy fills, clipped to the viewport and world
    std::vector<RenderTileKey> tiles;
};

[[nodiscard]] std::vector<VisibleInstance> visibleInstances(const ViewTransform& view, const RapportLayout& layout);

/// The distinct tiles of all copies: what the pyramid has to prepare.
[[nodiscard]] std::vector<RenderTileKey> distinctTiles(const std::vector<VisibleInstance>& instances);

} // namespace loom
