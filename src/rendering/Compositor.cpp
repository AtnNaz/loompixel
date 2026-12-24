#include "rendering/Compositor.h"

#include <algorithm>
#include <cmath>

namespace loom {
namespace {

/// Source-over with straight alpha on both sides.
Rgba8 blendNormal(Rgba8 below, Rgba8 above, unsigned opacity)
{
    const unsigned alpha = mul255(above.a, opacity);
    if (alpha == 0)
        return below;
    if (alpha == 255 || below.a == 0)
        return {above.r, above.g, above.b, static_cast<std::uint8_t>(alpha)};

    const unsigned belowWeight = (255 - alpha) * below.a; // scaled by 255
    const unsigned aboveWeight = alpha * 255;
    const unsigned total = aboveWeight + belowWeight;
    const auto mix = [&](unsigned a, unsigned b) {
        return static_cast<std::uint8_t>((a * aboveWeight + b * belowWeight + total / 2) / total);
    };
    return {mix(above.r, below.r), mix(above.g, below.g), mix(above.b, below.b),
            static_cast<std::uint8_t>((total + 127) / 255)};
}

void blendRow(Rgba8* dst, const Rgba8* src, int count, BlendMode mode, unsigned opacity)
{
    switch (mode) {
    case BlendMode::Normal:
        for (int i = 0; i < count; ++i)
            dst[i] = blendNormal(dst[i], src[i], opacity);
        break;
    }
}

} // namespace

void compositeStraight(const DocumentState& state, const Rect& rect, Rgba8* dst, std::ptrdiff_t stride)
{
    if (rect.isEmpty())
        return;
    bool first = true;
    for (const Layer& layer : state.layers) {
        const auto opacity = static_cast<unsigned>(std::lround(std::clamp(state.effectiveOpacity(layer), 0.0F, 1.0F) * 255.0F));
        if (!state.isVisible(layer) || opacity == 0)
            continue;
        if (first && opacity == 255) {
            layer.pixels.readRect(rect, dst, stride);
            first = false;
            continue;
        }
        if (first) {
            for (int y = 0; y < rect.height; ++y)
                std::fill_n(dst + y * stride, rect.width, kTransparent);
            first = false;
        }
        const Rect inside = rect.intersected(layer.pixels.bounds());
        if (inside.isEmpty())
            continue;
        for (int ty = inside.top() / kTileSize; ty <= (inside.bottom() - 1) / kTileSize; ++ty) {
            for (int tx = inside.left() / kTileSize; tx <= (inside.right() - 1) / kTileSize; ++tx) {
                const Tile* tile = layer.pixels.tileData({tx, ty});
                if (!tile)
                    continue;
                const Rect part = inside.intersected({tx * kTileSize, ty * kTileSize, kTileSize, kTileSize});
                for (int y = part.top(); y < part.bottom(); ++y) {
                    blendRow(dst + (y - rect.y) * stride + (part.x - rect.x),
                             tile->row(y % kTileSize) + part.x % kTileSize, part.width, layer.blendMode, opacity);
                }
            }
        }
    }
    if (first) {
        for (int y = 0; y < rect.height; ++y)
            std::fill_n(dst + y * stride, rect.width, kTransparent);
    }
}

void premultiply(Rgba8* pixels, std::size_t count)
{
    for (std::size_t i = 0; i < count; ++i)
        pixels[i] = premultiplied(pixels[i]);
}

} // namespace loom
