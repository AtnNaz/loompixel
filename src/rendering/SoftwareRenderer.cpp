#include "rendering/SoftwareRenderer.h"

#include "core/Parallel.h"
#include "rendering/VisibleTiles.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace loom {
namespace {

/// How one device column or row samples the image along its axis.
struct AxisSample {
    int cell = 0;     ///< checkerboard cell
    int tile = 0;     ///< render tile index at the current level
    int first = 0;    ///< texel inside that tile
    int second = 0;   ///< next texel, for filtering
    int fraction = 0; ///< weight of `second`, 0..256
    bool inside = false;
    bool pixelLine = false;
    bool majorLine = false;
};

bool isGridLine(double canvasPosition, int spacing, double zoom)
{
    const double cells = canvasPosition / spacing;
    return (cells - std::floor(cells)) * spacing * zoom < 1.0;
}

/// Position of one copy of the design along one axis, in world pixels.
struct AxisPlacement {
    int start = 0;
    int extent = 0;
    bool mirrored = false;
};

/// Samples for the device pixels [begin, end). Pixels whose centre lies outside
/// [shownBegin, shownEnd) are marked as not inside.
std::vector<AxisSample> sampleAxis(int begin, int end, int origin, const AxisPlacement& placement, int shownBegin,
                                   int shownEnd, const ViewTransform& view, const ViewStyle& style, int pixelSpacing,
                                   int majorSpacing)
{
    const double zoom = view.zoom();
    const int level = view.pyramidLevel();
    const double texelSpan = 1 << level;
    const int levelExtent = (placement.extent + (1 << level) - 1) >> level;
    const bool filter = zoom < 1.0;

    std::vector<AxisSample> samples(static_cast<std::size_t>(std::max(0, end - begin)));
    for (int device = begin; device < end; ++device) {
        AxisSample& s = samples[static_cast<std::size_t>(device - begin)];
        const double world = (device + 0.5 - origin) / zoom;
        if (world < shownBegin || world >= shownEnd)
            continue;
        s.inside = true;
        s.cell = floorDiv(device - origin, style.checkerCell);

        double design = world - placement.start;
        if (placement.mirrored) {
            // Exactly between two pixels the mirrored copy must not run past
            // the last one.
            design = std::min(placement.extent - design, std::nextafter(double(placement.extent), 0.0));
        }
        const double texel = design / texelSpan;
        const int nearest = std::clamp(static_cast<int>(texel), 0, levelExtent - 1);
        s.tile = nearest / kRenderTileSize;
        const int tileStart = s.tile * kRenderTileSize;
        const int lastTexel = std::min(kRenderTileSize, levelExtent - tileStart) - 1;
        if (filter) {
            const double position = texel - 0.5 - tileStart;
            const double base = std::floor(position);
            s.first = std::clamp(static_cast<int>(base), 0, lastTexel);
            s.second = std::clamp(static_cast<int>(base) + 1, 0, lastTexel);
            s.fraction = static_cast<int>(std::lround((position - base) * 256.0));
        } else {
            s.first = s.second = nearest - tileStart;
        }
        s.pixelLine = pixelSpacing > 0 && isGridLine(world, pixelSpacing, zoom);
        s.majorLine = majorSpacing > 0 && isGridLine(world, majorSpacing, zoom);
    }
    return samples;
}

Rgba8 bilinear(const Rgba8* row0, const Rgba8* row1, const AxisSample& x, int fy)
{
    const int fx = x.fraction;
    const auto mix = [&](auto channel) {
        const int top = row0[x.first].*channel * (256 - fx) + row0[x.second].*channel * fx;
        const int bottom = row1[x.first].*channel * (256 - fx) + row1[x.second].*channel * fx;
        return static_cast<std::uint8_t>((top * (256 - fy) + bottom * fy + 32768) >> 16);
    };
    return {mix(&Rgba8::r), mix(&Rgba8::g), mix(&Rgba8::b), mix(&Rgba8::a)};
}

/// `above` premultiplied, over an opaque colour.
Rgba8 over(Rgba8 above, Rgba8 below)
{
    const unsigned rest = 255u - above.a;
    const auto mix = [rest](unsigned a, unsigned b) {
        return static_cast<std::uint8_t>(std::min(255u, a + mul255(b, rest)));
    };
    return {mix(above.r, below.r), mix(above.g, below.g), mix(above.b, below.b), 255};
}

/// Draws one copy of the design into the part of `region` it covers.
void renderInstance(const TilePyramid& pyramid, const ViewTransform& view, Size design, const VisibleInstance& visible,
                    const ViewStyle& style, const Rect& region, Rgba8* frame, std::ptrdiff_t stride)
{
    const Point origin = view.origin();
    const double zoom = view.zoom();
    const RapportInstance& instance = visible.instance;
    const auto clampedDevice = [zoom](int world, int offset, int low, int high) {
        return static_cast<int>(std::clamp(world * zoom + offset, double(low), double(high)));
    };
    const Rect area = Rect::fromEdges(clampedDevice(visible.shown.left(), origin.x, region.left(), region.right()),
                                      clampedDevice(visible.shown.top(), origin.y, region.top(), region.bottom()),
                                      std::min(region.right(), clampedDevice(visible.shown.right(), origin.x, region.left(), region.right()) + 1),
                                      std::min(region.bottom(), clampedDevice(visible.shown.bottom(), origin.y, region.top(), region.bottom()) + 1));
    if (area.isEmpty())
        return;

    const bool pixelGrid = style.pixelGrid.isDrawnAt(zoom);
    const bool majorGrid = style.majorGrid.isDrawnAt(zoom);
    const std::vector<AxisSample> columns
        = sampleAxis(area.left(), area.right(), origin.x, {instance.origin.x, design.width, instance.mirrorX},
                     visible.shown.left(), visible.shown.right(), view, style,
                     pixelGrid ? style.pixelGrid.spacingX : 0, majorGrid ? style.majorGrid.spacingX : 0);
    const std::vector<AxisSample> rows
        = sampleAxis(area.top(), area.bottom(), origin.y, {instance.origin.y, design.height, instance.mirrorY},
                     visible.shown.top(), visible.shown.bottom(), view, style,
                     pixelGrid ? style.pixelGrid.spacingY : 0, majorGrid ? style.majorGrid.spacingY : 0);
    const int level = view.pyramidLevel();
    const bool filter = zoom < 1.0;
    const Rgba8 pixelLine = premultiplied(style.pixelGrid.color);
    const Rgba8 majorLine = premultiplied(style.majorGrid.color);

    constexpr int kRowsPerTask = 16;
    const int tasks = (area.height + kRowsPerTask - 1) / kRowsPerTask;
    parallelFor(static_cast<std::size_t>(tasks), [&](std::size_t task) {
        const int firstRow = static_cast<int>(task) * kRowsPerTask;
        const int lastRow = std::min(area.height, firstRow + kRowsPerTask);
        for (int rowIndex = firstRow; rowIndex < lastRow; ++rowIndex) {
            const AxisSample& y = rows[static_cast<std::size_t>(rowIndex)];
            if (!y.inside)
                continue;
            Rgba8* out = frame + (area.y + rowIndex) * stride + area.x;
            int currentTile = -1;
            const Rgba8* row0 = nullptr;
            const Rgba8* row1 = nullptr;
            for (int column = 0; column < area.width; ++column) {
                const AxisSample& x = columns[static_cast<std::size_t>(column)];
                if (!x.inside)
                    continue;
                if (x.tile != currentTile) {
                    currentTile = x.tile;
                    const RenderTileBuffer* tile = pyramid.find({level, x.tile, y.tile});
                    row0 = tile ? tile->data() + y.first * kRenderTileSize : nullptr;
                    row1 = tile ? tile->data() + y.second * kRenderTileSize : nullptr;
                }
                Rgba8 color = kTransparent;
                if (row0)
                    color = filter ? bilinear(row0, row1, x, y.fraction) : row0[x.first];
                if (color.a != 255)
                    color = over(color, ((x.cell + y.cell) & 1) != 0 ? style.checkerDark : style.checkerLight);
                if (x.majorLine || y.majorLine)
                    color = over(majorLine, color);
                else if (x.pixelLine || y.pixelLine)
                    color = over(pixelLine, color);
                out[column] = color;
            }
        }
    });
}

} // namespace

void renderViewport(const TilePyramid& pyramid, const ViewTransform& view, const RapportLayout& layout,
                    const ViewStyle& style, const Rect& deviceRegion, Rgba8* frame, std::ptrdiff_t stride)
{
    const Rect region = deviceRegion.intersected(Rect::fromSize(view.viewport()));
    if (region.isEmpty())
        return;
    for (int y = region.top(); y < region.bottom(); ++y)
        std::fill_n(frame + y * stride + region.x, region.width, style.workspace);
    for (const VisibleInstance& instance : visibleInstances(view, layout))
        renderInstance(pyramid, view, layout.design(), instance, style, region, frame, stride);
}

} // namespace loom
