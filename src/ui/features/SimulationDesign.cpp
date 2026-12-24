#include "ui/features/SimulationDesign.h"

#include "colorways/Colorway.h"
#include "production/PileStorage.h"
#include "textile/TextileJson.h"
#include "textile/YarnFiles.h"

#include <utility>

namespace loom::ui {
namespace {

bool isCloth(SimulatedAs as) { return as == SimulatedAs::ClothFace || as == SimulatedAs::ClothBack; }

/// The places of the woven design, or why there are none.
Result<Size> placesOf(const DocumentState& design, SimulatedAs as)
{
    Size places;
    if (isCloth(as)) {
        const Result<TextileData> data = textileDataOf(design);
        if (!data)
            return data.error();
        if (const Result<YarnSet> yarns = yarnsOf(design); !yarns)
            return yarns.error();
        places = simulation::wovenSize(design.size, data.value());
    } else {
        const Result<PileCarpet> carpet = production::pileCarpet(design);
        if (!carpet)
            return carpet.error();
        if (carpet.value().frames.empty())
            return Error{ErrorCode::InvalidArgument, "The carpet has no frames yet."};
        if (as == SimulatedAs::CarpetLower && !carpet.value().faceToFace)
            return Error{ErrorCode::InvalidArgument, "The carpet is not woven face to face."};
        places = simulation::wovenSize(design.size, carpet.value());
    }
    if (!simulation::canWeave(places))
        return Error{ErrorCode::LimitExceeded, "The cloth has too many threads for this simulation."};
    return places;
}

} // namespace

SimulationDesign::SimulationDesign(DocumentState design, bool withRepeats, std::vector<ColorMapping> colorway, SimulatedAs as)
    : m_design(std::move(design)), m_withRepeats(withRepeats), m_colorway(std::move(colorway)), m_as(as)
{
    // The number of repeats is set for the canvas, where they may be switched off.
    m_design.rapport.preview = withRepeats;
    if (m_as != SimulatedAs::Settings) {
        if (const Result<Size> places = placesOf(m_design, m_as)) {
            m_plain = std::make_shared<const simulation::DesignSource>(simulation::emptyWoven(m_design, places.value()), m_withRepeats);
            if (!isCloth(m_as)) {
                if (const Result<PileCarpet> carpet = production::pileCarpet(m_design))
                    m_loops = carpet.value().kind == PileKind::Loop && carpet.value().rules.empty();
            }
            return;
        }
        m_as = SimulatedAs::Settings;
    }
    m_plain = std::make_shared<const simulation::DesignSource>(m_design, m_withRepeats);
    if (ColorMap(m_colorway).isIdentity())
        m_colored = m_plain;
}

bool SimulationDesign::isPossible(const DocumentState& design, SimulatedAs as, std::string* why)
{
    if (as == SimulatedAs::Settings)
        return true;
    const Result<Size> places = placesOf(design, as);
    if (!places && why)
        *why = places.error().message;
    return places.ok();
}

simulation::Settings SimulationDesign::adapted(simulation::Settings settings) const
{
    if (m_as == SimulatedAs::Settings)
        return settings;
    settings.density = 1.0;
    settings.warpFollowsDesign = true;
    settings.construction = isCloth(m_as) ? simulation::Construction::FlatWeave
        : m_loops                         ? simulation::Construction::LoopPile
                                          : simulation::Construction::CutPile;
    return settings;
}

std::shared_ptr<const simulation::SurfaceSimulation> SimulationDesign::outline(const simulation::Settings& settings) const
{
    return std::make_shared<const simulation::SurfaceSimulation>(m_plain, adapted(settings));
}

Result<DocumentState> SimulationDesign::prepared(const OperationContext& context) const
{
    const ColorMap colors(m_colorway);
    if (m_as == SimulatedAs::Settings)
        return recolored(m_design, colors, {}, context);
    // The threads change their colours, not the weaves that belong to the design's.
    const simulation::Recoloring recoloring = colors.isIdentity() ? simulation::Recoloring() : [&colors](Rgba8 color) { return colors(color); };
    Result<simulation::WovenDesign> woven = [&]() -> Result<simulation::WovenDesign> {
        if (isCloth(m_as)) {
            const Result<TextileData> data = textileDataOf(m_design);
            const Result<YarnSet> yarns = yarnsOf(m_design);
            if (!data || !yarns)
                return data ? yarns.error() : data.error();
            return simulation::weaveDesign(m_design, data.value(), yarns.value(),
                                           m_as == SimulatedAs::ClothBack ? ClothSide::Back : ClothSide::Face, recoloring, context);
        }
        const Result<PileCarpet> carpet = production::pileCarpet(m_design);
        if (!carpet)
            return carpet.error();
        return simulation::weaveCarpet(m_design, carpet.value(), m_as == SimulatedAs::CarpetLower, recoloring, context);
    }();
    if (!woven)
        return woven.error();
    m_structure = std::move(woven.value().structure);
    m_missing = woven.value().missing;
    return std::move(woven).value().picture;
}

std::uint64_t SimulationDesign::missingTufts() const
{
    // Asked by the window, which must not wait while a large design is being woven.
    const std::unique_lock lock(m_mutex, std::try_to_lock);
    return lock.owns_lock() ? m_missing : 0;
}

std::string SimulationDesign::failure() const
{
    const std::lock_guard lock(m_mutex);
    return m_failure;
}

std::shared_ptr<const simulation::SurfaceSimulation>
SimulationDesign::simulation(const simulation::Settings& settings, const simulation::CancelCheck& cancelled) const
{
    const simulation::Settings wanted = adapted(settings);
    const std::lock_guard lock(m_mutex);
    if (!m_colored) {
        OperationContext context;
        context.cancelled = cancelled;
        Result<DocumentState> result = prepared(context);
        if (!result) {
            const ErrorCode code = result.error().code;
            m_failure = code == ErrorCode::Cancelled || code == ErrorCode::OutOfMemory ? std::string() : result.error().message;
            return nullptr;
        }
        m_colored = std::make_shared<const simulation::DesignSource>(std::move(result).value(), m_withRepeats);
    }
    if (!m_last || !(m_last->settings() == wanted))
        m_last = std::make_shared<const simulation::SurfaceSimulation>(m_colored, wanted, m_structure);
    return m_last;
}

} // namespace loom::ui
