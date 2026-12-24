#pragma once

#include "document/DocumentState.h"
#include "rapport/Rapport.h"
#include "simulation/LinearColor.h"

#include <cstddef>
#include <functional>
#include <mutex>
#include <vector>

namespace loom::simulation {

using CancelCheck = std::function<bool()>;

/// The flattened design, with its repeats, as the simulation reads it. Pixels
/// are flattened when they are needed, so a large design costs no copy. "World"
/// coordinates are those of RapportLayout.
class DesignSource {
public:
    /// The design alone, or everything the rapport preview shows.
    DesignSource(DocumentState design, bool withRepeats);
    DesignSource(const DesignSource&) = delete;
    DesignSource& operator=(const DesignSource&) = delete;

    /// The part of the world that is covered.
    [[nodiscard]] Rect extent() const { return m_layout.extent(); }
    /// Every place in the world that shows the given part of the design.
    [[nodiscard]] std::vector<Rect> project(const Rect& design) const { return m_layout.project(design); }
    // Size of a design pixel in millimetres.
    [[nodiscard]] double pitchX() const { return m_pitchX; }
    [[nodiscard]] double pitchY() const { return m_pitchY; }

    /// Straight alpha. The part outside extent() becomes transparent.
    void read(const Rect& world, Rgba8* dst) const;

    /// Mean of an area: colour multiplied by how much of the area is covered.
    struct Average {
        LinearColor color;
        float coverage = 0.0F;
    };
    /// Averages the cells of a regular grid whose cell (i, j) covers the world
    /// from i * step to (i + 1) * step. The result for a cell does not depend on
    /// which others are asked for. Transparent pixels show `ground`.
    void averages(const Rect& cells, PointF step, LinearColor ground, Average* dst) const;

    /// Prepares averages() for coarse grids, which takes a moment for a large
    /// design; averages() does it by itself otherwise. Uses all threads. Returns
    /// false if it was cancelled.
    bool prepareAverages(PointF step, const CancelCheck& cancelled = {}) const;

private:
    [[nodiscard]] static bool isCoarse(PointF step);
    void averagesOfPixels(const Rect& cells, PointF step, LinearColor ground, Average* dst) const;
    void averagesOfReduced(const Rect& cells, PointF step, LinearColor ground, Average* dst) const;

    DocumentState m_design;
    RapportLayout m_layout;
    double m_pitchX = 1.0;
    double m_pitchY = 1.0;

    struct Level { // the design with averaged pixels
        int cell = 0; ///< side of a cell in design pixels
        Size size;
        std::vector<std::uint16_t> data; ///< r, g, b (multiplied by alpha) and alpha
    };
    mutable std::mutex m_mutex;
    mutable std::vector<Level> m_levels; ///< empty until needed; then constant
};

} // namespace loom::simulation
