#pragma once

#include "core/Geometry.h"

#include <vector>

namespace loom {

enum class BrushShape { Square, Round };

inline constexpr int kMaxBrushSize = 256;

struct BrushTip {
    int size = 1; ///< 1..kMaxBrushSize
    BrushShape shape = BrushShape::Square;
    friend bool operator==(const BrushTip&, const BrushTip&) = default;
};

/// A hard-edged brush footprint as horizontal runs relative to the cursor
/// pixel. Even sizes extend one pixel further to the upper left.
class BrushStamp {
public:
    struct Run {
        int y = 0;
        int x0 = 0;
        int x1 = 0; ///< exclusive
    };

    explicit BrushStamp(BrushTip tip);

    [[nodiscard]] const std::vector<Run>& runs() const { return m_runs; }
    /// Relative to the cursor pixel.
    [[nodiscard]] Rect bounds() const { return m_bounds; }

private:
    std::vector<Run> m_runs;
    Rect m_bounds;
};

} // namespace loom
