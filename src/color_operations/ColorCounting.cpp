#include "color_operations/ColorCounting.h"

#include "color_operations/ColorTable.h"
#include "color_operations/PixelRemap.h"
#include "colors/ColorScience.h"
#include "core/Parallel.h"
#include "rendering/Compositor.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <compare>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <utility>

namespace loom {
namespace {

/// A worker hands its table over when it has this many colours, which bounds
/// the memory of all workers together.
constexpr std::size_t kLocalColors = std::size_t{1} << 18;

/// The joint result is split so that workers seldom wait for each other.
constexpr std::size_t kShards = 32;

std::size_t shardOf(Rgba8 c) { return static_cast<std::size_t>(c.r + c.g * 5 + c.b * 11 + c.a) % kShards; }

struct Shard {
    std::mutex mutex;
    ColorTable<std::uint64_t> table;
};

/// Most frequent first; the colour decides between equal ones.
bool moreFrequent(const ColorCount& x, const ColorCount& y)
{
    const auto key = [](Rgba8 c) {
        return static_cast<std::uint32_t>(c.r) << 24 | static_cast<std::uint32_t>(c.g) << 16
            | static_cast<std::uint32_t>(c.b) << 8 | static_cast<std::uint32_t>(c.a);
    };
    return x.pixels != y.pixels ? x.pixels > y.pixels : key(x.color) < key(y.color);
}

struct Tally {
    ColorTable<std::uint64_t> table;
    std::uint64_t transparent = 0;
};

void countRow(Tally& tally, const Rgba8* row, const std::uint8_t* mask, int count, std::uint64_t times, bool ignoreAlpha)
{
    for (int x = 0; x < count;) {
        if (mask && mask[x] < kSelectedCoverage) {
            ++x;
            continue;
        }
        const Rgba8 color = row[x];
        int end = x + 1;
        while (end < count && row[end] == color && (!mask || mask[end] >= kSelectedCoverage))
            ++end;
        const std::uint64_t pixels = static_cast<std::uint64_t>(end - x) * times;
        if (color.a == 0)
            tally.transparent += pixels;
        else
            tally.table[ignoreAlpha ? Rgba8{color.r, color.g, color.b, 255} : color] += pixels;
        x = end;
    }
}

/// Pixels to count: either one stored tile, or a place where layers blend.
struct Job {
    const Tile* tile = nullptr;
    const MaskGrid::Tile* mask = nullptr;
    int width = 0;
    int height = 0;
    std::optional<Point> blended;
    std::uint64_t times = 1;
};

/// Collects jobs, joining places that share a tile.
class JobList {
public:
    explicit JobList(const DocumentState& state, bool selectedOnly)
        : m_size(state.size), m_selection(selectedOnly ? state.selection.get() : nullptr)
    {
    }

    /// Calls add(tile position) for every tile that has something selected.
    template <typename Visitor>
    void forEachTile(const Visitor& visit)
    {
        for (int y = 0; y * kTileSize < m_size.height; ++y) {
            for (int x = 0; x * kTileSize < m_size.width; ++x) {
                if (!m_selection || m_selection->tileData({x, y}))
                    visit(TileCoord{x, y});
            }
        }
    }
    void addTile(TileCoord at, const Tile* tile)
    {
        const Job job = jobAt(at, tile);
        const auto [entry, isNew] = m_known.try_emplace(Key{tile, job.mask, job.width, job.height}, m_jobs.size());
        if (isNew)
            m_jobs.push_back(job);
        else
            ++m_jobs[entry->second].times;
    }
    void addBlended(TileCoord at)
    {
        Job job = jobAt(at, nullptr);
        job.blended = Point{at.x * kTileSize, at.y * kTileSize};
        m_jobs.push_back(job);
    }
    [[nodiscard]] const std::vector<Job>& jobs() const { return m_jobs; }

private:
    struct Key {
        const Tile* tile = nullptr;
        const MaskGrid::Tile* mask = nullptr;
        int width = 0;
        int height = 0;
        auto operator<=>(const Key&) const = default;
    };
    [[nodiscard]] Job jobAt(TileCoord at, const Tile* tile) const
    {
        Job job;
        job.tile = tile;
        job.mask = m_selection ? m_selection->tileData(at) : nullptr;
        job.width = std::min(kTileSize, m_size.width - at.x * kTileSize);
        job.height = std::min(kTileSize, m_size.height - at.y * kTileSize);
        return job;
    }

    Size m_size;
    const MaskGrid* m_selection;
    std::map<Key, std::size_t> m_known;
    std::vector<Job> m_jobs;
};

Result<ColorCounts> count(const DocumentState& state, const std::vector<Job>& jobs, bool ignoreAlpha,
                          const OperationContext& context)
{
    std::vector<Shard> shards(kShards);
    std::atomic<std::uint64_t> transparent{0};
    std::atomic<std::size_t> handedOver{0};
    std::atomic<bool> tooMany{false};
    const auto handOver = [&](Tally& tally) {
        std::vector<std::vector<ColorCount>> parts(kShards);
        tally.table.forEach([&](Rgba8 color, std::uint64_t pixels) { parts[shardOf(color)].push_back({color, pixels}); });
        for (std::size_t i = 0; i < kShards; ++i) {
            Shard& shard = shards[i];
            const std::lock_guard lock(shard.mutex);
            const std::size_t before = shard.table.size();
            for (const ColorCount& entry : parts[i])
                shard.table[entry.color] += entry.pixels;
            if (handedOver.fetch_add(shard.table.size() - before) + shard.table.size() - before > kMaxCountedColors)
                tooMany = true;
        }
        transparent += std::exchange(tally.transparent, 0);
        tally.table.clear();
    };

    std::mutex mutex;
    std::vector<std::unique_ptr<Tally>> idle; // guarded by mutex
    ProgressCounter progress(context, jobs.size());
    parallelFor(jobs.size(), [&](std::size_t index) {
        if (tooMany || context.isCancelled())
            return;
        std::unique_ptr<Tally> tally;
        {
            const std::lock_guard lock(mutex);
            if (!idle.empty()) {
                tally = std::move(idle.back());
                idle.pop_back();
            }
        }
        if (!tally)
            tally = std::make_unique<Tally>();

        const Job& job = jobs[index];
        std::vector<Rgba8> blended;
        if (job.blended) {
            blended.resize(static_cast<std::size_t>(job.width) * static_cast<std::size_t>(job.height));
            compositeStraight(state, {job.blended->x, job.blended->y, job.width, job.height}, blended.data(), job.width);
        }
        static constexpr Rgba8 empty[kTileSize]{};
        for (int y = 0; y < job.height; ++y) {
            const Rgba8* row = job.blended ? blended.data() + static_cast<std::ptrdiff_t>(y) * job.width
                                           : (job.tile ? job.tile->row(y) : empty);
            countRow(*tally, row, job.mask ? job.mask->row(y) : nullptr, job.width, job.times, ignoreAlpha);
        }

        if (tally->table.size() > kLocalColors)
            handOver(*tally);
        {
            const std::lock_guard lock(mutex);
            idle.push_back(std::move(tally));
        }
        progress.step();
    });
    if (context.isCancelled())
        return cancelledError();
    parallelFor(idle.size(), [&](std::size_t i) { handOver(*idle[i]); });
    if (tooMany)
        return Error{ErrorCode::LimitExceeded, "The design has more than 16 million different colours."};

    // Sort each shard and merge them pairwise: a parallel merge sort.
    std::vector<std::vector<ColorCount>> parts(kShards);
    parallelFor(kShards, [&](std::size_t i) {
        parts[i].reserve(shards[i].table.size());
        shards[i].table.forEach([&](Rgba8 color, std::uint64_t pixels) { parts[i].push_back({color, pixels}); });
        shards[i].table = {};
        std::sort(parts[i].begin(), parts[i].end(), moreFrequent);
    });
    while (parts.size() > 1) {
        std::vector<std::vector<ColorCount>> merged(parts.size() / 2);
        parallelFor(merged.size(), [&](std::size_t i) {
            std::vector<ColorCount>& left = parts[2 * i];
            std::vector<ColorCount>& right = parts[2 * i + 1];
            merged[i].resize(left.size() + right.size());
            std::merge(left.begin(), left.end(), right.begin(), right.end(), merged[i].begin(), moreFrequent);
            left = {};
            right = {};
        });
        parts = std::move(merged);
    }

    ColorCounts counts;
    counts.colors = std::move(parts.front());
    counts.transparent = transparent;
    for (const ColorCount& entry : counts.colors)
        counts.colored += entry.pixels;
    return counts;
}

} // namespace

Result<ColorCounts> countColors(const DocumentState& state, CountedPixels source, const OperationContext& context)
{
    if (source == CountedPixels::Layer) {
        const Layer* layer = state.findLayer(state.activeLayer);
        if (!layer)
            return Error{ErrorCode::InvalidArgument, "The design has no layer to work on."};
        JobList list(state, false);
        list.forEachTile([&](TileCoord at) { list.addTile(at, layer->pixels.tileData(at)); });
        return count(state, list.jobs(), false, context);
    }
    std::vector<std::pair<const Layer*, long>> shown;
    for (const Layer& layer : state.layers) {
        const long opacity = std::lround(std::clamp(state.effectiveOpacity(layer), 0.0F, 1.0F) * 255.0F);
        if (state.isVisible(layer) && opacity > 0)
            shown.emplace_back(&layer, opacity);
    }
    JobList list(state, source == CountedPixels::Selection);
    list.forEachTile([&](TileCoord at) {
        // Blend only where more than one layer has pixels.
        const Tile* only = nullptr;
        bool blend = false;
        for (const auto& [layer, opacity] : shown) {
            const Tile* tile = layer->pixels.tileData(at);
            blend = blend || (tile && (only || opacity != 255));
            only = tile ? tile : only;
        }
        if (blend)
            list.addBlended(at);
        else
            list.addTile(at, only);
    });
    return count(state, list.jobs(), false, context);
}

Result<ColorCounts> countLayerColors(const DocumentState& state, const std::vector<LayerId>& layers, bool ignoreAlpha,
                                     const OperationContext& context)
{
    JobList list(state, true);
    for (const LayerId id : layers) {
        if (const Layer* layer = state.findLayer(id))
            list.forEachTile([&](TileCoord at) { list.addTile(at, layer->pixels.tileData(at)); });
    }
    return count(state, list.jobs(), ignoreAlpha, context);
}

Result<ColorStatistics> analyzeColors(const DocumentState& state, CountedPixels source, const OperationContext& context)
{
    Result<ColorCounts> counted = countColors(state, source, context);
    if (!counted)
        return counted.error();
    ColorStatistics statistics;
    statistics.counts = std::move(counted).value();
    const std::vector<ColorCount>& colors = statistics.counts.colors;

    std::vector<std::uint8_t> lightness(colors.size());
    constexpr std::size_t chunk = 8192;
    parallelFor((colors.size() + chunk - 1) / chunk, [&](std::size_t task) {
        const std::size_t end = std::min(colors.size(), (task + 1) * chunk);
        for (std::size_t i = task * chunk; i < end; ++i)
            lightness[i] = static_cast<std::uint8_t>(std::lround(std::clamp(toLab(colors[i].color).l, 0.0, 100.0)));
    });
    for (std::size_t i = 0; i < colors.size(); ++i) {
        const Rgba8 color = colors[i].color;
        statistics.red[color.r] += colors[i].pixels;
        statistics.green[color.g] += colors[i].pixels;
        statistics.blue[color.b] += colors[i].pixels;
        statistics.lightness[lightness[i]] += colors[i].pixels;
    }

    QuantizeRequest request;
    request.count = kDominantColors;
    request.cancelled = context.cancelled;
    const std::vector<Rgba8> dominant = quantize(colors, request);
    if (context.isCancelled())
        return cancelledError();
    for (const Rgba8 color : dominant)
        statistics.dominant.push_back({color, 0});
    if (!dominant.empty()) {
        const NearestColor nearest(dominant);
        std::vector<std::size_t> group(colors.size());
        parallelFor((colors.size() + chunk - 1) / chunk, [&](std::size_t task) {
            const std::size_t end = std::min(colors.size(), (task + 1) * chunk);
            for (std::size_t i = task * chunk; i < end; ++i)
                group[i] = nearest.find(colors[i].color)->index;
        });
        for (std::size_t i = 0; i < colors.size(); ++i)
            statistics.dominant[group[i]].pixels += colors[i].pixels;
    }
    std::stable_sort(statistics.dominant.begin(), statistics.dominant.end(),
                     [](const ColorCount& x, const ColorCount& y) { return x.pixels > y.pixels; });
    return statistics;
}

} // namespace loom
