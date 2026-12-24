#include "tools/BrushStamp.h"

#include <algorithm>

namespace loom {

BrushStamp::BrushStamp(BrushTip tip)
{
    const int size = std::clamp(tip.size, 1, kMaxBrushSize);
    const int origin = -(size / 2);
    m_bounds = {origin, origin, size, size};

    for (int row = 0; row < size; ++row) {
        int inset = 0;
        if (tip.shape == BrushShape::Round && size > 1) {
            // A pixel belongs to the disc when its centre is inside a circle of
            // diameter `size`. In half-pixel units that is dx² + dy² < size² - 1;
            // the -1 trims the lone corner pixels small discs would keep.
            const int dy = 2 * row + 1 - size;
            const int limit = size * size - 1;
            while (inset < size) {
                const int dx = 2 * inset + 1 - size;
                if (dx * dx + dy * dy < limit)
                    break;
                ++inset;
            }
        }
        if (2 * inset < size)
            m_runs.push_back({origin + row, origin + inset, origin + size - inset});
    }
}

} // namespace loom
