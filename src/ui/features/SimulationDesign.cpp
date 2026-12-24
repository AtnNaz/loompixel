#include "ui/features/SimulationDesign.h"

#include "colorways/Colorway.h"

#include <utility>

namespace loom::ui {

SimulationDesign::SimulationDesign(DocumentState design, bool withRepeats, std::vector<ColorMapping> colorway)
    : m_design(std::move(design)), m_withRepeats(withRepeats), m_colorway(std::move(colorway))
{
    // The number of repeats is set for the canvas, where they may be switched off.
    m_design.rapport.preview = withRepeats;
    m_plain = std::make_shared<const simulation::DesignSource>(m_design, m_withRepeats);
    if (ColorMap(m_colorway).isIdentity())
        m_colored = m_plain;
}

std::shared_ptr<const simulation::SurfaceSimulation> SimulationDesign::outline(const simulation::Settings& settings) const
{
    return std::make_shared<const simulation::SurfaceSimulation>(m_plain, settings);
}

std::shared_ptr<const simulation::SurfaceSimulation>
SimulationDesign::simulation(const simulation::Settings& settings, const simulation::CancelCheck& cancelled) const
{
    const std::lock_guard lock(m_mutex);
    if (!m_colored) {
        OperationContext context;
        context.cancelled = cancelled;
        Result<DocumentState> result = recolored(m_design, ColorMap(m_colorway), {}, context);
        if (!result)
            return nullptr;
        m_colored = std::make_shared<const simulation::DesignSource>(std::move(result).value(), m_withRepeats);
    }
    if (!m_last || !(m_last->settings() == settings))
        m_last = std::make_shared<const simulation::SurfaceSimulation>(m_colored, settings);
    return m_last;
}

} // namespace loom::ui
