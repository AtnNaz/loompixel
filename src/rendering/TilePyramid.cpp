#include "rendering/TilePyramid.h"

#include "core/Parallel.h"
#include "rendering/Compositor.h"

#include <algorithm>
#include <atomic>

namespace loom {
namespace {

constexpr Rect kWholeTile{0, 0, kRenderTileSize, kRenderTileSize};

int ceilShift(int value, int shift) { return (value + (1 << shift) - 1) >> shift; }

Rgba8 average(Rgba8 a, Rgba8 b, Rgba8 c, Rgba8 d)
{
    return {static_cast<std::uint8_t>((a.r + b.r + c.r + d.r + 2) >> 2),
            static_cast<std::uint8_t>((a.g + b.g + c.g + d.g + 2) >> 2),
            static_cast<std::uint8_t>((a.b + b.b + c.b + d.b + 2) >> 2),
            static_cast<std::uint8_t>((a.a + b.a + c.a + d.a + 2) >> 2)};
}

} // namespace

void TilePyramid::setSource(const DocumentState* state)
{
    m_state = state;
    invalidateAll();
}

void TilePyramid::invalidateAll() { m_tiles.clear(); }

void TilePyramid::invalidate(const Rect& canvasRegion)
{
    if (!m_state)
        return;
    const Rect region = canvasRegion.intersected(Rect::fromSize(m_state->size));
    if (region.isEmpty())
        return;
    for (auto& [key, entry] : m_tiles) {
        const Rect atLevel = Rect::fromEdges(region.left() >> key.level, region.top() >> key.level,
                                             ceilShift(region.right(), key.level), ceilShift(region.bottom(), key.level));
        const Rect inTile
            = atLevel.translated(-key.x * kRenderTileSize, -key.y * kRenderTileSize).intersected(kWholeTile);
        entry.stale = entry.stale.united(inTile);
    }
}

Size TilePyramid::levelSize(int level) const
{
    if (!m_state)
        return {};
    return {ceilShift(m_state->size.width, level), ceilShift(m_state->size.height, level)};
}

bool TilePyramid::prepare(const std::vector<RenderTileKey>& keys, Clock::time_point deadline)
{
    ++m_frame;
    if (!m_state)
        return true;

    struct Work {
        RenderTileKey key;
        Entry* entry;
    };
    std::vector<Work> work;
    for (const RenderTileKey& key : keys) {
        Entry& entry = m_tiles[key]; // node-based map: pointers stay valid
        entry.lastUsed = m_frame;
        if (!entry.pixels)
            entry.stale = kWholeTile;
        if (!entry.stale.isEmpty())
            work.push_back({key, &entry});
    }

    std::atomic<bool> complete{true};
    parallelFor(work.size(), [&](std::size_t i) {
        if (i != 0 && Clock::now() >= deadline) {
            complete = false;
            return;
        }
        Entry& entry = *work[i].entry;
        std::unique_ptr<RenderTileBuffer> fresh;
        if (!entry.pixels)
            fresh = std::make_unique<RenderTileBuffer>();
        renderRegion(work[i].key, entry.stale, fresh ? *fresh : *entry.pixels);
        if (fresh)
            entry.pixels = std::move(fresh);
        entry.updated = entry.updated.united(entry.stale);
        entry.stale = {};
    });

    evict();
    return complete;
}

const RenderTileBuffer* TilePyramid::find(const RenderTileKey& key) const
{
    const auto it = m_tiles.find(key);
    return it == m_tiles.end() ? nullptr : it->second.pixels.get();
}

Rect TilePyramid::takeUpdatedRegion(const RenderTileKey& key)
{
    const auto it = m_tiles.find(key);
    return it == m_tiles.end() ? Rect{} : std::exchange(it->second.updated, Rect{});
}

/// Runs on worker threads. It writes only to `out` and reads only cached tiles
/// of finer levels, which prepare() never modifies in the same call.
void TilePyramid::renderRegion(const RenderTileKey& key, const Rect& region, RenderTileBuffer& out) const
{
    if (key.level == 0) {
        Rgba8* target = out.data() + region.y * kRenderTileSize + region.x;
        compositeStraight(*m_state, region.translated(key.x * kRenderTileSize, key.y * kRenderTileSize), target,
                          kRenderTileSize);
        for (int y = 0; y < region.height; ++y)
            premultiply(target + y * kRenderTileSize, static_cast<std::size_t>(region.width));
        return;
    }

    constexpr int half = kRenderTileSize / 2;
    const Size childLevel = levelSize(key.level - 1);
    std::unique_ptr<RenderTileBuffer> scratch;

    for (int quadrant = 0; quadrant < 4; ++quadrant) {
        const int qx = quadrant % 2;
        const int qy = quadrant / 2;
        const Rect part = region.intersected({qx * half, qy * half, half, half});
        if (part.isEmpty())
            continue;

        const RenderTileKey childKey{key.level - 1, key.x * 2 + qx, key.y * 2 + qy};
        // Last valid pixel of the child tile. Repeating it past the canvas edge
        // keeps the outermost reduced pixels from fading out.
        const int lastX = std::min(kRenderTileSize, childLevel.width - childKey.x * kRenderTileSize) - 1;
        const int lastY = std::min(kRenderTileSize, childLevel.height - childKey.y * kRenderTileSize) - 1;
        if (lastX < 0 || lastY < 0) {
            for (int y = part.top(); y < part.bottom(); ++y)
                std::fill_n(out.data() + y * kRenderTileSize + part.x, part.width, kTransparent);
            continue;
        }

        const Rect needed{(part.x - qx * half) * 2, (part.y - qy * half) * 2, part.width * 2, part.height * 2};
        const RenderTileBuffer* child = nullptr;
        if (const auto it = m_tiles.find(childKey);
            it != m_tiles.end() && it->second.pixels && it->second.stale.intersected(needed).isEmpty()) {
            child = it->second.pixels.get();
        } else {
            if (!scratch)
                scratch = std::make_unique<RenderTileBuffer>();
            renderRegion(childKey, needed, *scratch);
            child = scratch.get();
        }

        for (int y = part.top(); y < part.bottom(); ++y) {
            const int cy0 = std::min((y - qy * half) * 2, lastY);
            const int cy1 = std::min(cy0 + 1, lastY);
            const Rgba8* row0 = child->data() + cy0 * kRenderTileSize;
            const Rgba8* row1 = child->data() + cy1 * kRenderTileSize;
            Rgba8* target = out.data() + y * kRenderTileSize;
            for (int x = part.left(); x < part.right(); ++x) {
                const int cx0 = std::min((x - qx * half) * 2, lastX);
                const int cx1 = std::min(cx0 + 1, lastX);
                target[x] = average(row0[cx0], row0[cx1], row1[cx0], row1[cx1]);
            }
        }
    }
}

void TilePyramid::evict()
{
    if (m_tiles.size() <= m_capacity)
        return;
    std::vector<std::pair<std::uint64_t, RenderTileKey>> candidates;
    for (const auto& [key, entry] : m_tiles) {
        if (entry.lastUsed != m_frame)
            candidates.emplace_back(entry.lastUsed, key);
    }
    std::sort(candidates.begin(), candidates.end(),
              [](const auto& a, const auto& b) { return a.first < b.first; });
    // Go a little below the limit so eviction does not run on every frame.
    const std::size_t target = m_capacity - m_capacity / 8;
    for (const auto& [frame, key] : candidates) {
        if (m_tiles.size() <= target)
            break;
        m_tiles.erase(key);
    }
}

} // namespace loom
