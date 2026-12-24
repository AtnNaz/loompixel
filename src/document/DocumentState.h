#pragma once

#include "colors/Palette.h"
#include "core/Geometry.h"
#include "core/Units.h"
#include "document/DocumentChange.h"
#include "raster/TileGrid.h"
#include "rapport/Rapport.h"
#include "document/SharedText.h"

#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace loom {

/// Largest canvas side, in pixels.
inline constexpr int kMaxCanvasDimension = 32768;

/// Whether the tile tables of all layers together stay within 256 MB. Even an
/// empty layer needs a table entry for every tile.
[[nodiscard]] bool fitsTileBudget(Size canvas, std::size_t layerCount);

using LayerId = std::uint64_t;

using GroupId = std::uint64_t;

enum class BlendMode { Normal };

/// A folder of neighbouring layers. Groups do not nest.
struct LayerGroup {
    GroupId id = 0;
    std::string name;
    bool visible = true;
    bool locked = false;
    float opacity = 1.0F; ///< multiplies the opacity of every member
    friend bool operator==(const LayerGroup&, const LayerGroup&) = default;
};

struct Layer {
    LayerId id = 0;
    std::string name;
    GroupId group = 0; ///< 0: not in a group
    bool visible = true;
    bool locked = false;
    float opacity = 1.0F; ///< 0..1
    BlendMode blendMode = BlendMode::Normal;
    std::map<std::string, std::string> metadata;
    TileGrid pixels;
};

/// Physical description of the design. Horizontal and vertical densities are
/// separate because warp and weft densities usually differ. Changing them never
/// touches the pixels.
struct DesignProperties {
    double pixelsPerInchX = 100.0;
    double pixelsPerInchY = 100.0;
    LengthUnit unit = LengthUnit::Centimeter;
    friend bool operator==(const DesignProperties&, const DesignProperties&) = default;
};

struct DocumentMetadata {
    std::string title;
    std::string author;
    std::string notes;
    std::string createdUtc; ///< ISO 8601
    friend bool operator==(const DocumentMetadata&, const DocumentMetadata&) = default;
};

/// An alternative colouring. The design's own pixels are never changed by it.
struct ColorMapping {
    Rgba8 from;
    Rgba8 to;
    friend bool operator==(const ColorMapping&, const ColorMapping&) = default;
};
struct Colorway {
    std::uint64_t id = 0;
    std::string name;
    std::string notes;
    std::vector<ColorMapping> mappings; ///< colours not listed stay as they are
    friend bool operator==(const Colorway&, const Colorway&) = default;
};

/// Remembers which library motif was used. The pixels are part of the design.
struct MotifReference {
    std::string id; ///< library id (UUID)
    std::string name;
    friend bool operator==(const MotifReference&, const MotifReference&) = default;
};

/// Everything a document contains, as a plain value. Copies share pixel tiles,
/// so a copy is a cheap, immutable snapshot that another thread can save.
struct DocumentState {
    Size size;
    std::vector<Layer> layers; ///< bottom to top; members of a group are adjacent
    std::vector<LayerGroup> groups;
    LayerId activeLayer = 0;
    DesignProperties properties;
    Palette palette;
    DocumentMetadata metadata;
    RapportSettings rapport;
    std::vector<Colorway> colorways;
    std::vector<MotifReference> motifs;
    /// JSON text per module ("production", "textile", ...), saved with the
    /// project. The document model does not interpret it.
    std::map<std::string, SharedText> extensions;

    /// Null: nothing is selected, and edits reach the whole canvas. Otherwise a
    /// mask as large as the canvas. Undoable, but not saved.
    std::shared_ptr<const MaskGrid> selection;

    [[nodiscard]] const Layer* findLayer(LayerId id) const;
    [[nodiscard]] Layer* findLayer(LayerId id);
    [[nodiscard]] LayerId nextLayerId() const;
    [[nodiscard]] const LayerGroup* findGroup(GroupId id) const;
    [[nodiscard]] LayerGroup* findGroup(GroupId id);
    [[nodiscard]] GroupId nextGroupId() const;

    // The layer's own setting combined with that of its group.
    [[nodiscard]] bool isVisible(const Layer& layer) const;
    [[nodiscard]] bool isLocked(const Layer& layer) const;
    [[nodiscard]] float effectiveOpacity(const Layer& layer) const;

    /// A single-layer design. Pass kTransparent for an empty background.
    [[nodiscard]] static DocumentState create(Size size, Rgba8 background);
};

/// What differs between two states. `pixels` covers every pixel whose flattened
/// result may differ. Compares tiles by identity, not by content.
[[nodiscard]] DocumentChange compareStates(const DocumentState& before, const DocumentState& after);

/// Memory that only one of the two states keeps alive, plus their tables.
[[nodiscard]] std::size_t memoryDifference(const DocumentState& a, const DocumentState& b);

} // namespace loom
