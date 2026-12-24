#include "colorways/ColorIndexMap.h"

#include "core/Parallel.h"
#include "rendering/Compositor.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <string>
#include <unordered_map>

namespace loom {
namespace {

constexpr int kBand = 32;

constexpr char32_t packed(Rgba8 c)
{
    // All fully transparent pixels look the same.
    return c.a == 0 ? U'\0'
                    : static_cast<char32_t>(std::uint32_t{c.r} | std::uint32_t{c.g} << 8U | std::uint32_t{c.b} << 16U
                                            | std::uint32_t{c.a} << 24U);
}

constexpr Rgba8 unpacked(char32_t value)
{
    const auto v = static_cast<std::uint32_t>(value);
    return {static_cast<std::uint8_t>(v & 255U), static_cast<std::uint8_t>(v >> 8U & 255U),
            static_cast<std::uint8_t>(v >> 16U & 255U), static_cast<std::uint8_t>(v >> 24U & 255U)};
}

Size sizeForCount(std::size_t count)
{
    return {kTileSize, static_cast<int>((count + kTileSize - 1) / kTileSize)};
}

} // namespace

ColorIndexMap::ColorIndexMap(const DocumentState& state, const std::vector<int>& columns, const std::vector<int>& rows)
    : m_width(static_cast<int>(columns.size())), m_height(static_cast<int>(rows.size()))
{
    m_indices.resize(columns.size() * rows.size(), kOutside);

    // Unless a colourway makes a colour translucent: then the layers below show.
    const bool staysOpaque = std::ranges::none_of(state.colorways, [](const Colorway& colorway) {
        return std::ranges::any_of(colorway.mappings, [](const ColorMapping& m) { return m.to.a != 255; });
    });
    std::vector<const Layer*> layers;
    std::vector<bool> covers; // an opaque pixel of this layer hides those below
    for (const Layer& layer : state.layers) {
        if (!state.isVisible(layer) || std::lround(std::clamp(state.effectiveOpacity(layer), 0.0F, 1.0F) * 255.0F) == 0)
            continue;
        layers.push_back(&layer);
        covers.push_back(staysOpaque && layer.blendMode == BlendMode::Normal && state.effectiveOpacity(layer) >= 1.0F);
    }

    // One letter per layer. Each band collects its own combinations, and the
    // numbers are made common afterwards.
    using Combinations = std::unordered_map<std::u32string, std::uint32_t>;
    std::vector<std::vector<std::u32string>> found(static_cast<std::size_t>((m_height + kBand - 1) / kBand));
    parallelFor(found.size(), [&](std::size_t band) {
        Combinations numbers;
        std::u32string current(layers.size(), U'\0');
        std::u32string previous;
        std::uint32_t previousNumber = kOutside;
        const int last = std::min(m_height, (static_cast<int>(band) + 1) * kBand);
        for (int y = static_cast<int>(band) * kBand; y < last; ++y) {
            const int canvasY = rows[static_cast<std::size_t>(y)];
            if (canvasY < 0 || canvasY >= state.size.height)
                continue;
            std::uint32_t* out = m_indices.data() + static_cast<std::ptrdiff_t>(y) * m_width;
            for (std::size_t x = 0; x < columns.size(); ++x) {
                const int canvasX = columns[x];
                if (canvasX < 0 || canvasX >= state.size.width)
                    continue;
                std::fill(current.begin(), current.end(), U'\0');
                for (std::size_t i = layers.size(); i-- > 0;) {
                    const Tile* tile = layers[i]->pixels.tileData({canvasX / kTileSize, canvasY / kTileSize});
                    if (!tile)
                        continue;
                    const Rgba8 pixel = tile->row(canvasY % kTileSize)[canvasX % kTileSize];
                    current[i] = packed(pixel);
                    if (pixel.a == 255 && covers[i])
                        break;
                }
                if (previousNumber == kOutside || current != previous) {
                    const auto [entry, isNew] = numbers.try_emplace(current, static_cast<std::uint32_t>(numbers.size()));
                    if (isNew)
                        found[band].push_back(current);
                    previous = current;
                    previousNumber = entry->second;
                }
                out[x] = previousNumber;
            }
        }
    });

    Combinations numbers;
    std::vector<const std::u32string*> all;
    std::vector<std::vector<std::uint32_t>> common(found.size());
    for (std::size_t band = 0; band < found.size(); ++band) {
        for (const std::u32string& combination : found[band]) {
            const auto [entry, isNew] = numbers.try_emplace(combination, static_cast<std::uint32_t>(numbers.size()));
            if (isNew)
                all.push_back(&entry->first); // keys of an unordered_map stay in place
            common[band].push_back(entry->second);
        }
    }
    parallelFor(found.size(), [&](std::size_t band) {
        const auto width = static_cast<std::ptrdiff_t>(m_width);
        std::uint32_t* index = m_indices.data() + static_cast<std::ptrdiff_t>(band) * kBand * width;
        const std::uint32_t* end
            = m_indices.data() + std::min<std::ptrdiff_t>(m_height, (static_cast<std::ptrdiff_t>(band) + 1) * kBand) * width;
        for (; index != end; ++index) {
            if (*index != kOutside)
                *index = common[band][*index];
        }
    });

    m_count = all.size();
    if (m_count == 0)
        return;
    m_combinations.size = sizeForCount(m_count);
    m_combinations.groups = state.groups;
    for (std::size_t i = 0; i < layers.size(); ++i) {
        std::vector<Rgba8> pixels(static_cast<std::size_t>(m_combinations.size.area()));
        for (std::size_t n = 0; n < m_count; ++n)
            pixels[n] = unpacked((*all[n])[i]);
        const Layer& original = *layers[i];
        Layer layer;
        layer.id = original.id;
        layer.group = original.group;
        layer.opacity = original.opacity;
        layer.blendMode = original.blendMode;
        layer.pixels = TileGrid(m_combinations.size);
        layer.pixels.writeRect(layer.pixels.bounds(), pixels.data(), kTileSize);
        m_combinations.layers.push_back(std::move(layer));
    }
}

std::vector<Rgba8> ColorIndexMap::colors(const ColorMap& map) const
{
    std::vector<Rgba8> table(static_cast<std::size_t>(m_combinations.size.area()));
    if (table.empty())
        return table;
    // Cannot fail: nothing cancels it.
    const Result<DocumentState> state = recolored(m_combinations, map);
    compositeStraight(state ? state.value() : m_combinations, Rect::fromSize(m_combinations.size), table.data(), kTileSize);
    table.resize(m_count);
    return table;
}

std::vector<int> evenSamples(int length, int outputSize, int perPixel)
{
    const std::int64_t count = std::int64_t{outputSize} * perPixel;
    std::vector<int> positions;
    positions.reserve(static_cast<std::size_t>(count));
    for (std::int64_t i = 0; i < count; ++i)
        positions.push_back(static_cast<int>((2 * i + 1) * length / (2 * count)));
    return positions;
}

void paintIndexMap(const ColorIndexMap& map, const std::vector<Rgba8>& colors, int perPixel, Rgba8* dst,
                   std::ptrdiff_t stride)
{
    std::vector<Rgba8> table = colors;
    premultiply(table.data(), table.size());
    const int width = map.width() / perPixel;
    const int height = map.height() / perPixel;
    const auto samples = static_cast<unsigned>(perPixel * perPixel);
    parallelFor(static_cast<std::size_t>((height + kBand - 1) / kBand), [&](std::size_t band) {
        const int last = std::min(height, (static_cast<int>(band) + 1) * kBand);
        for (int y = static_cast<int>(band) * kBand; y < last; ++y) {
            Rgba8* out = dst + y * stride;
            if (perPixel == 1) {
                const std::uint32_t* index = map.row(y);
                for (int x = 0; x < width; ++x)
                    out[x] = index[x] == ColorIndexMap::kOutside ? kTransparent : table[index[x]];
                continue;
            }
            for (int x = 0; x < width; ++x) {
                unsigned sum[4] = {};
                for (int sy = 0; sy < perPixel; ++sy) {
                    const std::uint32_t* index = map.row(y * perPixel + sy) + static_cast<std::ptrdiff_t>(x) * perPixel;
                    for (int sx = 0; sx < perPixel; ++sx) {
                        if (index[sx] == ColorIndexMap::kOutside)
                            continue;
                        const Rgba8 c = table[index[sx]];
                        sum[0] += c.r;
                        sum[1] += c.g;
                        sum[2] += c.b;
                        sum[3] += c.a;
                    }
                }
                const auto mean = [samples](unsigned v) { return static_cast<std::uint8_t>((v + samples / 2) / samples); };
                out[x] = {mean(sum[0]), mean(sum[1]), mean(sum[2]), mean(sum[3])};
            }
        }
    });
}

} // namespace loom
