#pragma once

#include "document/DocumentState.h"

#include <array>
#include <chrono>
#include <cstdint>
#include <memory>
#include <unordered_map>
#include <vector>

namespace loom {

inline constexpr int kRenderTileSize = 256;
/// Level 7 reduces the largest canvas (32768) to one render tile.
inline constexpr int kMaxPyramidLevel = 7;

/// Level L holds the design reduced by 2^L; (x, y) counts render tiles there.
struct RenderTileKey {
    int level = 0;
    int x = 0;
    int y = 0;
    friend constexpr bool operator==(const RenderTileKey&, const RenderTileKey&) = default;
};

struct RenderTileKeyHash {
    std::size_t operator()(const RenderTileKey& key) const noexcept
    {
        std::uint64_t h = (static_cast<std::uint64_t>(static_cast<std::uint32_t>(key.x)) << 32)
            ^ static_cast<std::uint32_t>(key.y) ^ (static_cast<std::uint64_t>(key.level) << 58);
        h *= 0x9E3779B97F4A7C15ULL;
        return static_cast<std::size_t>(h ^ (h >> 32));
    }
};

using RenderTileBuffer = std::array<Rgba8, static_cast<std::size_t>(kRenderTileSize) * kRenderTileSize>;

/// Cache of flattened, premultiplied image tiles at power-of-two reductions.
///
/// Both the GPU and the CPU viewport draw from it, so it is the only place
/// where layers are blended for display. After an edit only the touched region
/// of the cached tiles is recomputed, and only once those tiles are visible.
class TilePyramid {
public:
    using Clock = std::chrono::steady_clock;

    /// Cached tiles beyond this count are dropped, least recently used first,
    /// except those needed by the current frame.
    explicit TilePyramid(std::size_t capacity = 1024) : m_capacity(capacity) {}

    /// The state must outlive the pyramid or be replaced before it goes away.
    void setSource(const DocumentState* state);
    /// Continues with another state that differs from the current one only in
    /// regions the caller invalidates.
    void replaceSource(const DocumentState* state) { m_state = state; }
    [[nodiscard]] const DocumentState* source() const { return m_state; }

    void invalidate(const Rect& canvasRegion);
    void invalidateAll();

    [[nodiscard]] Size levelSize(int level) const;

    /// Brings the given tiles, all of one level, up to date in parallel. Stops
    /// starting new work at the deadline and returns false if any remain; call
    /// again on the next frame to continue. Always makes some progress.
    bool prepare(const std::vector<RenderTileKey>& keys, Clock::time_point deadline);

    /// Null until the tile has been prepared once.
    [[nodiscard]] const RenderTileBuffer* find(const RenderTileKey& key) const;

    /// Region of the tile, in tile pixels, recomputed since the last call for
    /// this key. Lets the single GPU presenter upload only what changed.
    [[nodiscard]] Rect takeUpdatedRegion(const RenderTileKey& key);

    [[nodiscard]] std::size_t cachedTileCount() const { return m_tiles.size(); }

private:
    struct Entry {
        std::unique_ptr<RenderTileBuffer> pixels;
        Rect stale;   ///< tile pixels that no longer match the document
        Rect updated; ///< tile pixels recomputed since takeUpdatedRegion()
        std::uint64_t lastUsed = 0;
    };

    void renderRegion(const RenderTileKey& key, const Rect& region, RenderTileBuffer& out) const;
    void evict();

    const DocumentState* m_state = nullptr;
    std::unordered_map<RenderTileKey, Entry, RenderTileKeyHash> m_tiles;
    std::size_t m_capacity;
    std::uint64_t m_frame = 0;
};

} // namespace loom
