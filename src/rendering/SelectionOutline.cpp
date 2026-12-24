#include "rendering/SelectionOutline.h"

#include "core/Parallel.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace loom {

void renderSelectionOutline(const MaskGrid& selection, const ViewTransform& view, Rgba8* frame, std::ptrdiff_t stride)
{
    const Size viewport = view.viewport();
    if (viewport.isEmpty())
        return;
    const Point origin = view.origin();
    // Mask column under each device column, and one extra before the first.
    std::vector<int> columns(static_cast<std::size_t>(viewport.width) + 1);
    for (int x = -1; x < viewport.width; ++x)
        columns[static_cast<std::size_t>(x + 1)] = static_cast<int>(std::floor((x + 0.5 - origin.x) / view.zoom()));

    const auto readRow = [&](int deviceY, std::vector<char>& selected) {
        const int y = static_cast<int>(std::floor((deviceY + 0.5 - origin.y) / view.zoom()));
        selected.assign(columns.size(), 0);
        if (y < 0 || y >= selection.size().height)
            return;
        for (std::size_t i = 0; i < columns.size(); ++i)
            selected[i] = selection.pixel(columns[i], y) >= 128;
    };
    constexpr int kRows = 32;
    parallelFor(static_cast<std::size_t>((viewport.height + kRows - 1) / kRows), [&](std::size_t task) {
        const int first = static_cast<int>(task) * kRows;
        std::vector<char> above;
        std::vector<char> current;
        readRow(first - 1, above);
        for (int y = first; y < std::min(viewport.height, first + kRows); ++y) {
            readRow(y, current);
            Rgba8* out = frame + y * stride;
            for (int x = 0; x < viewport.width; ++x) {
                const auto i = static_cast<std::size_t>(x) + 1;
                const bool edge = current[i] != current[i - 1] || current[i] != above[i];
                out[x] = !edge ? kTransparent : ((x + y) & 7) < 4 ? kBlack : kWhite;
            }
            std::swap(above, current);
        }
    });
}

} // namespace loom
