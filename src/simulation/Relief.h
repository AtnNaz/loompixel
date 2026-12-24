#pragma once

#include "core/Geometry.h"
#include "simulation/LinearColor.h"
#include "simulation/Material.h"
#include "simulation/WovenCloth.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace loom::simulation {

/// Height of a place where there is no carpet.
inline constexpr float kNothing = -1.0e6F;

/// The surface seen from above, sampled on a grid: how high it is, how it is
/// turned, which way the fibre runs and what colour the yarn has.
///
/// Sample (x, y) lies at ((x + 0.5) / scale, (y + 0.5) / scale) mm. Sample
/// numbers are global, so two reliefs that overlap agree exactly.
struct Relief {
    Rect area;
    double scale = 1.0; ///< samples per mm
    std::vector<float> height; ///< mm; 0 is about the tip of the pile, the rest is below
    std::vector<float> normalX, normalY;   ///< unit vector; z is positive
    std::vector<float> tangentX, tangentY; ///< along the fibre, unit vector; z is positive
    std::vector<LinearColor> albedo;

    Relief(const Rect& samples, double samplesPerMm);
    [[nodiscard]] std::size_t index(int x, int y) const
    {
        return static_cast<std::size_t>(y - area.y) * static_cast<std::size_t>(area.width)
            + static_cast<std::size_t>(x - area.x);
    }
    /// Sets the normals from differences of height.
    void computeNormals();
};

/// Everything about the construction that is the same for every tuft.
struct Geometry {
    Settings settings;
    Weave weave = Weave::plain();
    const WovenCloth* cloth = nullptr; ///< for FlatWeave: takes the place of `weave`
    double pitchX = 1.0; ///< mm between tufts or yarns
    double pitchY = 1.0;
    float unit = 1.0F;   ///< the smaller pitch, mm
    float depth = 1.0F;  ///< how far down the pile is modelled, mm
    std::array<float, 2> lean{}; ///< sideways mm for each mm of height

    /// How the pile leans away from `lean` at a place given in mm, from the
    /// large patches: each component is between -1 and 1.
    [[nodiscard]] std::array<float, 2> patchAt(double x, double y) const;
    /// For calibration: the same patch value everywhere.
    bool uniformPatch = false;
    std::array<float, 2> patch{};
    /// Sideways mm per mm of height for a patch value of 1.
    [[nodiscard]] float patchStrength() const;
};

[[nodiscard]] Geometry makeGeometry(const Settings& settings, double pixelPitchX, double pixelPitchY);

/// The colours of the tufts, or crossings, in a rectangle of the endless grid.
struct Cells {
    struct Cell {
        LinearColor color;
        bool present = false; ///< false outside the design
        bool loop = false;    ///< among cut pile
        bool bare = false;    ///< the ground shows; no tuft stands here
        float drop = 0.0F;    ///< mm that the tip lies below the highest pile
    };
    Rect area;
    std::vector<Cell> cells;
    bool hasLoops = false; ///< some of them are loops though the carpet has cut pile

    [[nodiscard]] const Cell& at(int x, int y) const
    {
        return cells[static_cast<std::size_t>(y - area.y) * static_cast<std::size_t>(area.width)
                     + static_cast<std::size_t>(x - area.x)];
    }
};

/// Every cell that can show in the given samples.
[[nodiscard]] Rect cellsFor(const Geometry& geometry, const Rect& samples, double samplesPerMm);

/// Fills the relief. `cells` must cover cellsFor().
void buildRelief(const Geometry& geometry, const Cells& cells, Relief& relief);

// The two families of constructions; see buildRelief().
/// Mixed cut and loop pile; each of the two takes only its own tufts.
void drawCutPile(const Geometry& geometry, const Cells& cells, Relief& relief);
void drawLoopPile(const Geometry& geometry, const Cells& cells, Relief& relief);
void drawFlatWeave(const Geometry& geometry, const Cells& cells, Relief& relief);

/// A piece of fibre: a rod with round ends, in mm.
struct Rod {
    // From the end towards the viewer to the one below, relative to an anchor.
    std::array<float, 3> top{};
    std::array<float, 3> bottom{};
    float radius = 0.0F;
    /// Added to the normal, to round off the tuft the fibre belongs to.
    std::array<float, 2> bulge{};
    LinearColor color;
};
/// The place, in mm, that the coordinates of rods refer to, rounded to a sample.
/// Keeping every number relative to it makes the picture independent of `area`.
struct Anchor {
    Anchor(double x, double y, double samplesPerMm);
    int sampleX = 0;
    int sampleY = 0;
    float offsetX = 0.0F; ///< the anchor's position minus that of the sample, in samples
    float offsetY = 0.0F;
};
void drawRod(Relief& relief, const Anchor& anchor, const Rod& rod);

/// How many strands stand for the fibres of a cut tuft that is this many samples wide.
[[nodiscard]] int strandCount(double samplesPerTuft);

} // namespace loom::simulation
