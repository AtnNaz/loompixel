#pragma once

#include "colors/Color.h"
#include "core/Geometry.h"
#include "document/Document.h"
#include "tools/BrushStamp.h"

#include <functional>
#include <memory>
#include <optional>
#include <string_view>

namespace loom {

enum class ToolId { Pencil, Eraser, ColorPicker, Hand };

struct ToolSettings {
    Rgba8 color = kBlack;
    BrushTip tip;
};

enum class ToolRefusal { LayerHidden, LayerLocked, NoLayer };

/// What a tool may reach while it runs. Lives as long as one interaction.
struct ToolContext {
    Document& document;
    ToolSettings settings;
    std::function<void(Rgba8)> colorPicked;
    std::function<void(ToolRefusal)> refused;
};

/// Turns pointer positions, in canvas pixels, into document edits. An instance
/// handles one press-drag-release and is then thrown away.
class ToolInteraction {
public:
    virtual ~ToolInteraction() = default;
    virtual void moveTo(Point pixel) = 0;
    virtual void finish() = 0;
    virtual void cancel() = 0;
};

/// Starts the tool at `pixel`. Null when the tool cannot act there (the reason
/// has then been reported through context.refused) or does not edit documents.
[[nodiscard]] std::unique_ptr<ToolInteraction> beginInteraction(ToolId tool, ToolContext context, Point pixel);

[[nodiscard]] constexpr bool usesBrushTip(ToolId tool) { return tool == ToolId::Pencil || tool == ToolId::Eraser; }

/// Topmost visible, not fully transparent pixel, looking down through the
/// layers. Stored layer values are returned as they are, ignoring opacity.
[[nodiscard]] std::optional<Rgba8> pickColor(const DocumentState& state, Point pixel);

} // namespace loom
