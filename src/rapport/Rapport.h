#pragma once

#include "core/Geometry.h"

#include <optional>
#include <vector>

namespace loom {

/// How neighbouring repeats are displaced. Only one direction can shift: with
/// both, the repeats would overlap or leave gaps.
enum class RapportShift {
    None,     ///< straight repeat
    Columns,  ///< each column is moved down by `shift` pixels against the last
    Rows,     ///< each row is moved right by `shift` pixels against the last
    HalfDrop, ///< Columns, by half the height
    Brick,    ///< Rows, by half the width
};

struct RapportSettings {
    bool preview = false;       ///< show the repeats around the design
    bool drawAcross = false;    ///< strokes continue on the opposite edge
    bool showBoundaries = true; ///< outline every repeat
    RapportShift shiftMode = RapportShift::None;
    int shift = 0;        ///< pixels, for Columns and Rows
    bool mirrorX = false; ///< every other column is mirrored left to right
    bool mirrorY = false; ///< every other row is mirrored top to bottom
    int repeatsX = 3;     ///< shown in the preview, 1..kMaxRepeats
    int repeatsY = 3;
    friend bool operator==(const RapportSettings&, const RapportSettings&) = default;

    static constexpr int kMaxRepeats = 99;

    /// These settings with the viewing options (preview, repeat counts, outlines,
    /// drawing across) of `other`. The rest defines the design and is undoable.
    [[nodiscard]] RapportSettings withViewOf(const RapportSettings& other) const
    {
        RapportSettings result = *this;
        result.preview = other.preview;
        result.drawAcross = other.drawAcross;
        result.showBoundaries = other.showBoundaries;
        result.repeatsX = other.repeatsX;
        result.repeatsY = other.repeatsY;
        return result;
    }
};

/// One copy of the design in the endless repeat. Column 0, row 0 is the design
/// itself, at world position (0, 0).
struct RapportInstance {
    int column = 0;
    int row = 0;
    Point origin; ///< world position of its top-left corner
    bool mirrorX = false;
    bool mirrorY = false;
    friend bool operator==(const RapportInstance&, const RapportInstance&) = default;
};

/// Geometry of a repeat. "World" coordinates are design pixels that go on beyond
/// the edges of the design. Never copies pixels.
class RapportLayout {
public:
    struct Hit {
        RapportInstance instance;
        Point pixel; ///< inside the design
    };

    RapportLayout() = default;
    RapportLayout(const RapportSettings& settings, Size design);

    /// A layout that shows only the design itself.
    [[nodiscard]] static RapportLayout single(Size design);

    [[nodiscard]] Size design() const { return m_design; }
    [[nodiscard]] RapportInstance instance(int column, int row) const;

    /// The world area shown in the preview; just the design when it is off.
    [[nodiscard]] Rect extent() const { return m_extent; }
    /// Every repeat that intersects the given part of extent().
    [[nodiscard]] std::vector<RapportInstance> instancesIn(const Rect& world) const;

    /// The design pixel shown at any world position, inside extent() or not.
    [[nodiscard]] Hit locate(Point world) const;

    /// World rectangles showing the given part of the design, one per repeat,
    /// clipped to extent().
    [[nodiscard]] std::vector<Rect> project(const Rect& designRegion) const;

private:
    [[nodiscard]] int columnShift(int column) const; ///< downward
    [[nodiscard]] int rowShift(int row) const;       ///< to the right

    RapportSettings m_settings;
    Size m_design;
    Rect m_extent;
};

} // namespace loom
