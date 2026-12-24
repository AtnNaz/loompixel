#pragma once

#include "document/DocumentState.h"
#include "simulation/PlannedCloth.h"
#include "simulation/SurfaceSimulation.h"

#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace loom::ui {

/// What the simulated surface is made of.
enum class SimulatedAs {
    Settings,    ///< the regular construction of the settings
    ClothFace,   ///< woven with the lift plan, all thread systems and the yarns of the design
    ClothBack,
    CarpetUpper, ///< with the frames of the pile carpet
    CarpetLower,
};

/// What is simulated: a snapshot of a design, perhaps with its repeats, perhaps
/// in the colours of a colourway. Recolouring or weaving a large design takes a
/// while, so it is done when the first picture is drawn, which is never on the UI
/// thread.
class SimulationDesign {
public:
    SimulationDesign(DocumentState design, bool withRepeats, std::vector<ColorMapping> colorway = {}, SimulatedAs as = SimulatedAs::Settings);

    /// Whether a design can be simulated this way; if not, `why` says why.
    [[nodiscard]] static bool isPossible(const DocumentState& design, SimulatedAs as, std::string* why = nullptr);

    /// For sizes and places. Its colours are those of the design itself.
    [[nodiscard]] std::shared_ptr<const simulation::SurfaceSimulation> outline(const simulation::Settings& settings) const;

    /// For pictures. Null if it was cancelled or failed; failure() then says why, or
    /// nothing if memory ran out. May be called from any thread.
    [[nodiscard]] std::shared_ptr<const simulation::SurfaceSimulation>
    simulation(const simulation::Settings& settings, const simulation::CancelCheck& cancelled) const;

    [[nodiscard]] std::string failure() const;
    /// Tufts that are left out because no frame has their yarn; known after a picture.
    [[nodiscard]] std::uint64_t missingTufts() const;

    [[nodiscard]] SimulatedAs simulatedAs() const { return m_as; }

private:
    /// The settings with everything that the design itself decides.
    [[nodiscard]] simulation::Settings adapted(simulation::Settings settings) const;
    [[nodiscard]] Result<DocumentState> prepared(const OperationContext& context) const;

    DocumentState m_design;
    bool m_withRepeats;
    std::vector<ColorMapping> m_colorway;
    SimulatedAs m_as;
    bool m_loops = false; ///< the pile of the carpet
    std::shared_ptr<const simulation::DesignSource> m_plain;

    mutable std::mutex m_mutex;
    mutable std::shared_ptr<const simulation::DesignSource> m_colored; ///< null until needed
    mutable simulation::Structure m_structure;
    mutable std::string m_failure;
    mutable std::uint64_t m_missing = 0;
    /// The last one, as it keeps what it has measured of its material.
    mutable std::shared_ptr<const simulation::SurfaceSimulation> m_last;
};

} // namespace loom::ui
