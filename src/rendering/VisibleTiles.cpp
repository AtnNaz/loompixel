#include "rendering/VisibleTiles.h"

#include <unordered_set>

namespace loom {

std::vector<VisibleInstance> visibleInstances(const ViewTransform& view, const RapportLayout& layout)
{
    std::vector<VisibleInstance> result;
    const Size design = layout.design();
    const Rect visible = view.visibleRect().intersected(layout.extent());
    if (visible.isEmpty() || design.isEmpty())
        return result;
    const int level = view.pyramidLevel();
    const int span = kRenderTileSize << level;
    for (const RapportInstance& instance : layout.instancesIn(visible)) {
        const Rect shown
            = visible.intersected({instance.origin.x, instance.origin.y, design.width, design.height});
        if (shown.isEmpty())
            continue;
        Rect part = shown.translated(-instance.origin.x, -instance.origin.y);
        if (instance.mirrorX)
            part.x = design.width - part.right();
        if (instance.mirrorY)
            part.y = design.height - part.bottom();
        VisibleInstance entry{instance, shown, {}};
        for (int y = part.top() / span; y <= (part.bottom() - 1) / span; ++y) {
            for (int x = part.left() / span; x <= (part.right() - 1) / span; ++x)
                entry.tiles.push_back({level, x, y});
        }
        result.push_back(std::move(entry));
    }
    return result;
}

std::vector<RenderTileKey> distinctTiles(const std::vector<VisibleInstance>& instances)
{
    std::vector<RenderTileKey> keys;
    std::unordered_set<RenderTileKey, RenderTileKeyHash> seen;
    for (const VisibleInstance& instance : instances) {
        for (const RenderTileKey& key : instance.tiles) {
            if (seen.insert(key).second)
                keys.push_back(key);
        }
    }
    return keys;
}

} // namespace loom
