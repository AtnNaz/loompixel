#pragma once

#include "colors/Palette.h"
#include "core/Geometry.h"
#include "core/Units.h"
#include "raster/TileGrid.h"

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace loom {

/// Largest canvas side, in pixels.
inline constexpr int kMaxCanvasDimension = 32768;

/// Whether the tile tables of all layers together stay within 256 MB. Even an
/// empty layer needs a table entry for every tile.
[[nodiscard]] bool fitsTileBudget(Size canvas, std::size_t layerCount);

using LayerId = std::uint64_t;

enum class BlendMode { Normal };

struct Layer {
    LayerId id = 0;
    std::string name;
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

/// Everything a document contains, as a plain value. Copies share pixel tiles,
/// so a copy is a cheap, immutable snapshot that another thread can save.
struct DocumentState {
    Size size;
    std::vector<Layer> layers; ///< bottom to top
    LayerId activeLayer = 0;
    DesignProperties properties;
    Palette palette;
    DocumentMetadata metadata;

    [[nodiscard]] const Layer* findLayer(LayerId id) const;
    [[nodiscard]] Layer* findLayer(LayerId id);
    [[nodiscard]] LayerId nextLayerId() const;

    /// A single-layer design. Pass kTransparent for an empty background.
    [[nodiscard]] static DocumentState create(Size size, Rgba8 background);
};

} // namespace loom
