#pragma once

#include "document/DocumentState.h"
#include "operations/Operation.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace loom {

/// Most colours one colourway may list.
inline constexpr std::size_t kMaxColorwayColors = 256;

/// The colour table of a colourway, made for looking up every pixel.
///
/// A listed colour is matched exactly. The soft edges of an opaque colour follow
/// it: a pixel of the same red, green and blue takes the new colour and keeps its
/// own opacity, unless that semi-transparent colour is listed itself. Fully
/// transparent pixels never change. If a colour is listed twice, the first counts.
class ColorMap {
public:
    ColorMap() = default;
    explicit ColorMap(const std::vector<ColorMapping>& mappings);

    /// True when no pixel would change.
    [[nodiscard]] bool isIdentity() const { return m_identity; }
    [[nodiscard]] Rgba8 operator()(Rgba8 color) const;

private:
    struct Slot {
        Rgba8 from; ///< fully transparent: the slot is free
        Rgba8 to;
    };
    [[nodiscard]] const Slot* find(Rgba8 color) const;

    std::vector<Slot> m_slots; ///< open addressing; the size is a power of two
    bool m_identity = true;
};

struct RecolorOptions {
    bool includeLocked = true;
    /// Only pixels that are at least half selected; mixing at soft selection
    /// edges would create colours that the colourway does not have.
    bool selectedOnly = false;
};

/// The design with every layer, hidden ones too, recoloured. Tiles without a
/// listed colour stay shared with the original.
[[nodiscard]] Result<DocumentState> recolored(DocumentState state, const ColorMap& map, RecolorOptions options = {},
                                              const OperationContext& context = {});

struct DesignColor {
    Rgba8 color; ///< opaque: opacity is not a property of a design colour
    std::int64_t pixels = 0;
    friend bool operator==(const DesignColor&, const DesignColor&) = default;
};
struct DesignColors {
    std::vector<DesignColor> colors; ///< most used first, at most as many as asked for
    std::size_t distinct = 0;       ///< how many the design has altogether
};

/// Counts the colours in all layers.
[[nodiscard]] Result<DesignColors> designColors(const DocumentState& state, std::size_t limit = kMaxColorwayColors,
                                                const OperationContext& context = {});

/// A colourway that changes nothing yet. Leaves out transparent and repeated
/// colours, and those beyond kMaxColorwayColors.
[[nodiscard]] Colorway unchangedColorway(const std::vector<Rgba8>& colors, std::string name);

[[nodiscard]] std::uint64_t nextColorwayId(const DocumentState& state);
[[nodiscard]] const Colorway* findColorway(const DocumentState& state, std::uint64_t id);
/// `wanted`, with a number added if another colourway has that name.
[[nodiscard]] std::string freeColorwayName(const DocumentState& state, const std::string& wanted);

/// Adds "colorway.apply", which recolours the pixels.
void registerColorwayOperations(OperationRegistry& registry);
[[nodiscard]] ParamSet colorwayParameters(const Colorway& colorway, bool includeLocked);

} // namespace loom
