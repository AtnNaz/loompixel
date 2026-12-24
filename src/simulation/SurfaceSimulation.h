#pragma once

#include "core/Geometry.h"
#include "simulation/DesignSource.h"
#include "simulation/Material.h"
#include "simulation/Relief.h"
#include "simulation/Shading.h"
#include "simulation/WovenCloth.h"

#include <array>
#include <cstddef>
#include <memory>
#include <mutex>
#include <vector>

namespace loom::simulation {

enum class Rendering {
    Flat,     ///< the design itself, without any surface
    Averaged, ///< mean colour and large patches only: fast at any size
    Detailed, ///< every tuft, where tufts can be told apart; else as Averaged
};

/// Pictures of a design made of tufts or yarns, seen from straight above.
///
/// Picture coordinates are pixels of an endless picture: at `scale` pixels per
/// millimetre, pixel (x, y) shows the place ((x + 0.5) / scale, (y + 0.5) / scale)
/// in millimetres from the top-left corner of the design. A pixel looks the same
/// in every rectangle that contains it, on any number of threads.
///
/// All functions may be called from several threads at once.
class SurfaceSimulation {
public:
    /// With a structure the design is its picture, one pixel for each of its places,
    /// and the density must be 1.
    SurfaceSimulation(std::shared_ptr<const DesignSource> design, const Settings& settings, Structure structure = {});

    [[nodiscard]] const Settings& settings() const { return m_geometry.settings; }
    [[nodiscard]] const DesignSource& design() const { return *m_design; }
    /// Distance of tufts or yarns in mm.
    [[nodiscard]] PointF pitch() const { return {m_geometry.pitchX, m_geometry.pitchY}; }

    /// The picture of everything there is.
    [[nodiscard]] Rect pictureArea(double scale) const;
    /// Largest scale render() accepts: a tuft fills about 250 pixels.
    [[nodiscard]] double maximumScale() const;
    /// Whether Detailed draws single tufts at this scale.
    [[nodiscard]] bool showsTufts(double scale) const;

    /// How far beyond its own place a design pixel can change the picture, in mm.
    [[nodiscard]] double influence(double scale) const;

    /// Does the one-off work for this scale now, on all threads. render() would
    /// do it otherwise. Returns false if it was cancelled.
    bool prepare(double scale, Rendering rendering, const CancelCheck& cancelled = {}) const;

    /// Straight-alpha sRGB; transparent beside the carpet. Uses all threads.
    /// Returns false, with unfinished pixels, if it was cancelled.
    bool render(const Rect& picture, double scale, Rendering rendering, Rgba8* dst, std::ptrdiff_t stride,
                const CancelCheck& cancelled = {}) const;

    /// Heights and normals at exactly the pixels of a picture.
    [[nodiscard]] Relief relief(const Rect& picture, double scale) const;

private:
    static constexpr int kTones = 65;
    /// What becomes of a yarn colour, one channel at a time, by its lightness.
    using ToneCurve = std::array<float, kTones>;

    [[nodiscard]] Cells cellsOf(const Rect& area) const;
    /// Heights and loops of a planned carpet for one row of cells.
    void plantTufts(int row, Cells& cells) const;
    /// Makes a surface in neutral light as light as its yarn.
    [[nodiscard]] Exposure exposureFor(double samplesPerTuft) const;
    [[nodiscard]] const std::array<ToneCurve, 9>& toneCurves() const;
    void renderBlock(const Rect& block, double scale, Rendering rendering, Rgba8* dst, std::ptrdiff_t stride) const;
    void renderTufts(const Rect& block, double scale, Rgba8* dst, std::ptrdiff_t stride) const;
    void renderAverages(const Rect& block, double scale, bool flat, Rgba8* dst, std::ptrdiff_t stride) const;

    std::shared_ptr<const DesignSource> m_design;
    Structure m_structure;
    Geometry m_geometry;
    LinearColor m_ground;

    static constexpr std::size_t kExposureLevels = 4;
    mutable std::array<std::once_flag, kExposureLevels> m_exposureOnce;
    mutable std::array<Exposure, kExposureLevels> m_exposures{};
    mutable std::once_flag m_curvesOnce;
    mutable std::array<ToneCurve, 9> m_curves{}; ///< for patch values of -1, 0 and 1 in x and y
};

} // namespace loom::simulation
