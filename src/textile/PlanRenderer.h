#pragma once

#include "colors/Color.h"
#include "core/Geometry.h"
#include "textile/LiftPlan.h"
#include "textile/TextileData.h"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace loom {

enum class PlanLook {
    Lift, ///< as on point paper: black where the warp is up
    Cloth, ///< the colour of the thread that lies on the face
    Back   ///< of the thread on the back, seen after turning the cloth over from left to right
};

/// Either several pixels per thread or several threads per pixel.
struct PlanScale {
    static constexpr int kMaxPixels = 32;
    static constexpr int kMaxThreads = 64;
    int pixelsPerThread = 1; ///< 1 to 32
    int threadsPerPixel = 1; ///< a power of two up to 64; 1 unless pixelsPerThread is 1

    [[nodiscard]] PlanScale larger() const;
    [[nodiscard]] PlanScale smaller() const;
    /// Size of a whole plan in pixels.
    [[nodiscard]] Size imageSize(int ends, int picks) const;
    /// The largest scale at which the whole plan fits into the room, or the smallest.
    [[nodiscard]] static PlanScale fitting(int ends, int picks, Size room);
    friend bool operator==(const PlanScale&, const PlanScale&) = default;
};

/// Draws parts of a lift plan. A reduced picture shows the exact average of all
/// threads behind a pixel: leaving threads out would make a plain weave look like
/// solid warp.
class PlanRenderer {
public:
    /// Keeps a reference to the plan.
    PlanRenderer(const LiftPlan& plan, const TextileData& data);

    /// Draws `area` of the whole picture; what lies outside becomes transparent.
    void render(PlanLook look, PlanScale scale, const Rect& area, Rgba8* dst, std::ptrdiff_t stride) const;

private:
    struct ColorMask {
        Rgba8 color;
        std::uint64_t ends = 0;
    };
    void renderEnlarged(PlanLook look, int side, const Rect& area, int y, Rgba8* row) const;
    void renderReduced(PlanLook look, int threads, const Rect& area, int y, Rgba8* row) const;

    const LiftPlan& m_plan;
    std::vector<Rgba8> m_warp; ///< per end
    std::vector<Rgba8> m_weft; ///< per pick
    std::vector<std::vector<ColorMask>> m_masks; ///< per block column: the ends of each colour
};

} // namespace loom
