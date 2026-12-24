#pragma once

#include "core/Geometry.h"
#include "simulation/LinearColor.h"

#include <cstdint>
#include <memory>
#include <vector>

namespace loom::simulation {

/// How a certain yarn looks; everything unknown is left to the Material.
struct YarnLook {
    float width = 0.0F; ///< mm; 0: as wide as the space for the thread
    /// Tangent of the angle between fibres and yarn; positive for a Z twist. Used if
    /// `hasTwist`.
    float slope = 0.0F;
    bool hasTwist = false;
    /// The surface along the yarn (columns) and across it (rows). As a factor for the
    /// colour of the thread, so that dyed threads can have it too. May be empty.
    std::vector<LinearColor> texture;
    int columns = 0;
    int rows = 0;
    float length = 1.0F; ///< mm that the columns stand for
};

/// A cloth whose threads are planned one by one. The face is divided into cells, in
/// which one end and one pick, the uppermost ones of their direction, can be seen.
/// The plan is repeated in both directions without end.
class WovenCloth {
public:
    struct Thread {
        bool visible = false; ///< it lies above the other one
        std::uint32_t number = 0; ///< tells threads apart that follow each other in a line of cells
        LinearColor color;
        const YarnLook* yarn = nullptr;
    };

    WovenCloth() = default;
    WovenCloth(const WovenCloth&) = delete;
    WovenCloth& operator=(const WovenCloth&) = delete;
    virtual ~WovenCloth() = default;

    [[nodiscard]] virtual Size cells() const = 0; ///< of one repeat
    /// May be called from several threads at once, for any cell of the endless cloth.
    [[nodiscard]] virtual Thread end(int column, int row) const = 0;
    [[nodiscard]] virtual Thread pick(int column, int row) const = 0;
};

/// A pile carpet whose tufts are planned one by one, repeated without end.
class TuftedCarpet {
public:
    struct Tuft {
        float height = 0.0F; ///< mm above the ground; 0: that of the Material
        bool loop = false;
    };

    TuftedCarpet() = default;
    TuftedCarpet(const TuftedCarpet&) = delete;
    TuftedCarpet& operator=(const TuftedCarpet&) = delete;
    virtual ~TuftedCarpet() = default;

    [[nodiscard]] virtual float highest() const = 0; ///< of the heights that are given
    [[nodiscard]] virtual bool hasLoops() const = 0;
    /// Tufts of one line of cells. May be called from several threads at once.
    virtual void tufts(int column, int row, int count, Tuft* dst) const = 0;
};

/// What the simulation follows instead of its own regular construction.
struct Structure {
    std::shared_ptr<const WovenCloth> cloth;
    std::shared_ptr<const TuftedCarpet> carpet;
};

} // namespace loom::simulation
