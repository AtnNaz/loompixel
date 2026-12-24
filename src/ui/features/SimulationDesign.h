#pragma once

#include "document/DocumentState.h"
#include "simulation/SurfaceSimulation.h"

#include <memory>
#include <mutex>
#include <vector>

namespace loom::ui {

/// What is simulated: a snapshot of a design, perhaps with its repeats, perhaps
/// in the colours of a colourway. Recolouring a large design takes a while, so
/// it is done when the first picture is drawn, which is never on the UI thread.
class SimulationDesign {
public:
    SimulationDesign(DocumentState design, bool withRepeats, std::vector<ColorMapping> colorway = {});

    /// For sizes and places. Its colours are those of the design itself.
    [[nodiscard]] std::shared_ptr<const simulation::SurfaceSimulation> outline(const simulation::Settings& settings) const;

    /// For pictures. Null if it was cancelled or memory ran out. May be called
    /// from any thread.
    [[nodiscard]] std::shared_ptr<const simulation::SurfaceSimulation>
    simulation(const simulation::Settings& settings, const simulation::CancelCheck& cancelled) const;

private:
    DocumentState m_design;
    bool m_withRepeats;
    std::vector<ColorMapping> m_colorway;
    std::shared_ptr<const simulation::DesignSource> m_plain;

    mutable std::mutex m_mutex;
    mutable std::shared_ptr<const simulation::DesignSource> m_colored; ///< null until needed
    /// The last one, as it keeps what it has measured of its material.
    mutable std::shared_ptr<const simulation::SurfaceSimulation> m_last;
};

} // namespace loom::ui
