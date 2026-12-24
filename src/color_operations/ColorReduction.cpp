#include "color_operations/ColorReduction.h"

#include "color_operations/ColorCounting.h"
#include "color_operations/ColorTable.h"
#include "color_operations/PixelRemap.h"
#include "colors/ColorScience.h"
#include "core/Parallel.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <utility>

namespace loom {
namespace {

constexpr std::size_t kChunk = 1024;

Rgba8 opaque(Rgba8 color) { return {color.r, color.g, color.b, 255}; }

std::uint8_t hardened(std::uint8_t alpha) { return alpha < 128 ? std::uint8_t{0} : std::uint8_t{255}; }

/// Computes value(colour) for every counted colour in parallel.
template <typename Value, typename Function>
ColorTable<Value> tabulate(const std::vector<ColorCount>& colors, const Function& value, const OperationContext& context)
{
    std::vector<Value> values(colors.size());
    parallelFor((colors.size() + kChunk - 1) / kChunk, [&](std::size_t task) {
        if (context.isCancelled())
            return;
        const std::size_t end = std::min(colors.size(), (task + 1) * kChunk);
        for (std::size_t i = task * kChunk; i < end; ++i)
            values[i] = value(colors[i].color);
    });
    ColorTable<Value> table;
    table.reserve(colors.size());
    for (std::size_t i = 0; i < colors.size(); ++i)
        table[colors[i].color] = values[i];
    return table;
}

/// Two palette colours and how many of 64 positions get the second one.
struct Blend {
    std::uint16_t first = 0;
    std::uint16_t second = 0;
    std::uint8_t level = 0;
};

/// The 8 x 8 Bayer matrix: 0..63, each once.
constexpr int bayer(int x, int y)
{
    int value = 0;
    for (int bit = 0; bit < 3; ++bit) {
        const int bx = x >> bit & 1;
        const int by = y >> bit & 1;
        value = value * 4 + ((bx ^ by) * 2 + by);
    }
    return value;
}

class BlendFinder {
public:
    explicit BlendFinder(const std::vector<Rgba8>& palette) : m_palette(palette), m_nearest(palette) {}

    /// The nearest colour, and the partner whose mixture comes closest to the
    /// wanted colour. Partners far apart look noisy and are held back.
    [[nodiscard]] Blend operator()(Rgba8 color) const
    {
        constexpr double noisePenalty = 0.1;
        const std::size_t first = m_nearest.find(color)->index;
        Blend blend{static_cast<std::uint16_t>(first), static_cast<std::uint16_t>(first), 0};
        const Rgba8 near = m_palette[first];
        const double wanted[3] = {double(color.r) - near.r, double(color.g) - near.g, double(color.b) - near.b};
        double best = wanted[0] * wanted[0] + wanted[1] * wanted[1] + wanted[2] * wanted[2];
        for (std::size_t i = 0; i < m_palette.size() && best > 0.0; ++i) {
            const Rgba8 other = m_palette[i];
            const double step[3] = {double(other.r) - near.r, double(other.g) - near.g, double(other.b) - near.b};
            const double length = step[0] * step[0] + step[1] * step[1] + step[2] * step[2];
            if (length <= 0.0)
                continue;
            const double share = std::clamp((wanted[0] * step[0] + wanted[1] * step[1] + wanted[2] * step[2]) / length, 0.0, 1.0);
            double error = noisePenalty * share * (1.0 - share) * length;
            for (int axis = 0; axis < 3; ++axis) {
                const double rest = wanted[axis] - share * step[axis];
                error += rest * rest;
            }
            if (error < best) {
                best = error;
                blend.second = static_cast<std::uint16_t>(i);
                blend.level = static_cast<std::uint8_t>(std::lround(share * 64.0));
            }
        }
        return blend;
    }

private:
    const std::vector<Rgba8>& m_palette;
    NearestColor m_nearest;
};

/// Palette lookup for error diffusion, which asks for a different colour at
/// almost every pixel: looks up cells of 4 x 4 x 4 colours at once. Palette
/// colours themselves are always found exactly.
class CoarseNearest {
public:
    explicit CoarseNearest(const std::vector<Rgba8>& palette) : m_nearest(palette), m_cells(kCells, kUnknown)
    {
        for (std::size_t i = palette.size(); i-- > 0;)
            m_exact[opaque(palette[i])] = static_cast<std::uint16_t>(i);
    }
    [[nodiscard]] std::size_t find(Rgba8 color)
    {
        if (const std::uint16_t* index = m_exact.find(opaque(color)))
            return *index;
        std::uint16_t& cell = m_cells[static_cast<std::size_t>((color.r >> 2) << 12 | (color.g >> 2) << 6 | color.b >> 2)];
        if (cell == kUnknown) {
            const auto middle = [](std::uint8_t v) { return static_cast<std::uint8_t>((v & 0xFC) | 2); };
            cell = static_cast<std::uint16_t>(m_nearest.find({middle(color.r), middle(color.g), middle(color.b), 255})->index);
        }
        return cell;
    }

private:
    static constexpr std::size_t kCells = std::size_t{1} << 18;
    static constexpr std::uint16_t kUnknown = std::numeric_limits<std::uint16_t>::max();
    NearestColor m_nearest;
    std::vector<std::uint16_t> m_cells;
    ColorTable<std::uint16_t> m_exact;
};

/// Floyd-Steinberg error diffusion, every other row from right to left. Errors
/// do not cross pixels that are transparent or not selected.
bool diffuse(TileGrid& grid, const MaskGrid* selection, const Rect& bounds, const PaletteMapping& mapping,
             const std::vector<Rgba8>& output, const OperationContext& context, double progressFrom, double progressTo)
{
    using Error3 = std::array<float, 3>;
    const int width = grid.size().width;
    CoarseNearest nearest(mapping.palette);
    std::vector<Error3> current(static_cast<std::size_t>(width) + 2);
    std::vector<Error3> next(current.size());
    std::vector<Rgba8> strip;
    std::vector<std::uint8_t> mask(static_cast<std::size_t>(width));
    const TileGrid source = grid;
    StripWriter writer(grid);

    for (int tileRow = bounds.top() / kTileSize; tileRow <= (bounds.bottom() - 1) / kTileSize; ++tileRow) {
        if (context.isCancelled())
            return false;
        context.report(progressFrom + (progressTo - progressFrom) * tileRow / source.rows());
        const int top = tileRow * kTileSize;
        const int height = std::min(kTileSize, source.size().height - top);
        strip.resize(static_cast<std::size_t>(width) * static_cast<std::size_t>(height));
        source.readRect({0, top, width, height}, strip.data(), width);
        for (int y = std::max(top, bounds.top()); y < std::min(top + height, bounds.bottom()); ++y) {
            Rgba8* row = strip.data() + static_cast<std::ptrdiff_t>(y - top) * width;
            if (selection)
                selection->readRect({0, y, width, 1}, mask.data(), width);
            const int step = y % 2 == 0 ? 1 : -1;
            for (int i = bounds.left(); i < bounds.right(); ++i) {
                const int x = step > 0 ? i : bounds.right() - 1 - (i - bounds.left());
                Rgba8& pixel = row[x];
                if (pixel.a == 0 || (selection && mask[static_cast<std::size_t>(x)] < kSelectedCoverage))
                    continue;
                // One more element on each side saves checks at the ends.
                const auto at = static_cast<std::size_t>(x + 1);
                const Error3 wanted{std::clamp(pixel.r + current[at][0], 0.0F, 255.0F),
                                    std::clamp(pixel.g + current[at][1], 0.0F, 255.0F),
                                    std::clamp(pixel.b + current[at][2], 0.0F, 255.0F)};
                const std::size_t index = nearest.find({static_cast<std::uint8_t>(wanted[0] + 0.5F),
                                                        static_cast<std::uint8_t>(wanted[1] + 0.5F),
                                                        static_cast<std::uint8_t>(wanted[2] + 0.5F), 255});
                const Rgba8 chosen = mapping.palette[index];
                const Error3 error{wanted[0] - float(chosen.r), wanted[1] - float(chosen.g), wanted[2] - float(chosen.b)};
                const auto ahead = static_cast<std::size_t>(x + 1 + step);
                const auto behind = static_cast<std::size_t>(x + 1 - step);
                for (std::size_t c = 0; c < 3; ++c) {
                    current[ahead][c] += error[c] * (7.0F / 16.0F);
                    next[behind][c] += error[c] * (3.0F / 16.0F);
                    next[at][c] += error[c] * (5.0F / 16.0F);
                    next[ahead][c] += error[c] * (1.0F / 16.0F);
                }
                const std::uint8_t alpha = mapping.hardTransparency ? hardened(pixel.a) : pixel.a;
                pixel = alpha == 0 ? kTransparent : Rgba8{output[index].r, output[index].g, output[index].b, alpha};
            }
            current.swap(next);
            std::fill(next.begin(), next.end(), Error3{});
        }
        writer.write(tileRow, strip);
    }
    return true;
}

} // namespace

Result<std::vector<LayerId>> layersToRecolor(const DocumentState& state, bool allLayers)
{
    std::vector<LayerId> layers;
    if (!allLayers) {
        if (const std::optional<std::string> problem = activeLayerProblem(state))
            return Error{ErrorCode::InvalidArgument, *problem};
        layers.push_back(state.activeLayer);
        return layers;
    }
    for (const Layer& layer : state.layers) {
        if (state.isVisible(layer) && !state.isLocked(layer))
            layers.push_back(layer.id);
    }
    if (layers.empty())
        return Error{ErrorCode::InvalidArgument, "All layers are hidden or locked."};
    return layers;
}

Result<DocumentState> recolorLayers(DocumentState state, const std::vector<LayerId>& layers,
                                    const std::function<Rgba8(Rgba8)>& change, const OperationContext& context,
                                    Rgba8 transparentBecomes)
{
    const Result<ColorCounts> counts = countLayerColors(state, layers, false, context);
    if (!counts)
        return counts.error();
    const ColorTable<Rgba8> table = tabulate<Rgba8>(counts.value().colors, change, context);
    const bool changes = transparentBecomes.a != 0
        || std::any_of(counts.value().colors.begin(), counts.value().colors.end(),
                       [&](const ColorCount& c) { return *table.find(c.color) != c.color; });
    if (context.isCancelled())
        return cancelledError();
    if (!changes)
        return state;

    const RowChange row = [&](Rgba8* pixels, int count, int, int) {
        Rgba8 last = kTransparent;
        Rgba8 replacement = kTransparent;
        for (int x = 0; x < count; ++x) {
            if (pixels[x].a == 0) {
                if (transparentBecomes.a != 0)
                    pixels[x] = transparentBecomes;
                continue;
            }
            if (pixels[x] != last) {
                last = pixels[x];
                // Pixels beyond the edge of the canvas have not been counted.
                const Rgba8* found = table.find(last);
                replacement = !found ? last : (found->a == 0 ? kTransparent : *found);
            }
            pixels[x] = replacement;
        }
    };
    for (std::size_t i = 0; i < layers.size(); ++i) {
        const double share = 0.7 / double(layers.size());
        if (!remapPixels(state.findLayer(layers[i])->pixels, state.selection.get(), row, context,
                         0.3 + share * double(i), 0.3 + share * double(i + 1)))
            return cancelledError();
    }
    return state;
}

Result<DocumentState> mapToPalette(DocumentState state, const std::vector<LayerId>& layers,
                                   const PaletteMapping& mapping, const OperationContext& context)
{
    if (mapping.palette.empty())
        return Error{ErrorCode::InvalidArgument, "The palette is empty."};
    if (mapping.palette.size() > kMaxMappingColors)
        return Error{ErrorCode::InvalidArgument, "The palette has more than 4096 colours."};
    if (!mapping.output.empty() && mapping.output.size() != mapping.palette.size())
        return Error{ErrorCode::InvalidArgument, "Both lists of colours must have the same length."};
    const std::vector<Rgba8>& output = mapping.output.empty() ? mapping.palette : mapping.output;
    const MaskGrid* selection = state.selection.get();

    const auto finished = [&](Rgba8 before, Rgba8 color) {
        const std::uint8_t alpha = mapping.hardTransparency ? hardened(before.a) : before.a;
        return alpha == 0 ? kTransparent : Rgba8{color.r, color.g, color.b, alpha};
    };
    RowChange row;
    ColorTable<Rgba8> plain;
    ColorTable<Blend> blends;
    if (mapping.dithering != Dithering::FloydSteinberg) {
        const Result<ColorCounts> counts = countLayerColors(state, layers, true, context);
        if (!counts)
            return counts.error();
        if (mapping.dithering == Dithering::None) {
            const NearestColor nearest(mapping.palette);
            plain = tabulate<Rgba8>(counts.value().colors,
                                    [&](Rgba8 color) { return output[nearest.find(color)->index]; }, context);
            row = [&](Rgba8* pixels, int count, int, int) {
                Rgba8 last = kTransparent;
                Rgba8 replacement = kTransparent;
                for (int x = 0; x < count; ++x) {
                    if (pixels[x].a == 0)
                        continue;
                    if (const Rgba8 color = opaque(pixels[x]); color != last) {
                        last = color;
                        const Rgba8* found = plain.find(color);
                        replacement = found ? *found : color;
                    }
                    pixels[x] = finished(pixels[x], replacement);
                }
            };
        } else {
            blends = tabulate<Blend>(counts.value().colors, BlendFinder(mapping.palette), context);
            row = [&](Rgba8* pixels, int count, int left, int y) {
                for (int x = 0; x < count; ++x) {
                    const Blend* blend = pixels[x].a == 0 ? nullptr : blends.find(opaque(pixels[x]));
                    if (blend)
                        pixels[x] = finished(pixels[x], output[bayer((left + x) & 7, y & 7) < blend->level ? blend->second : blend->first]);
                }
            };
        }
        if (context.isCancelled())
            return cancelledError();
    }

    const Rect bounds = selectionBounds(state);
    if (bounds.isEmpty())
        return state;
    for (std::size_t i = 0; i < layers.size(); ++i) {
        TileGrid& pixels = state.findLayer(layers[i])->pixels;
        const double from = 0.3 + 0.7 * double(i) / double(layers.size());
        const double to = 0.3 + 0.7 * double(i + 1) / double(layers.size());
        const bool done = row ? remapPixels(pixels, selection, row, context, from, to)
                              : diffuse(pixels, selection, bounds, mapping, output, context, from, to);
        if (!done)
            return cancelledError();
        if (mapping.removeStrayPixels && mapping.dithering == Dithering::None
            && !removeStrayPixels(pixels, selection, context))
            return cancelledError();
    }
    return state;
}

} // namespace loom
