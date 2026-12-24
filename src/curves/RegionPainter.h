#pragma once

#include "curves/CanvasMap.h"
#include "curves/SpanRegion.h"
#include "tools/Tool.h"

#include <memory>
#include <string>

namespace loom::drawing {

/// Draws a region of pixels that is replaced again and again while a shape is
/// being dragged, and turns the last one into a single undo step.
class RegionPainter {
public:
    RegionPainter(const ToolContext& context, std::string name);

    /// Checks that the current layer can be drawn on, and tells the user if not.
    [[nodiscard]] static bool canDraw(const ToolContext& context);

    /// An empty region of world pixels to draw in.
    [[nodiscard]] SpanRegion newRegion() const { return SpanRegion(m_map.clip()); }
    /// Shows the region in place of the previous one. Very large regions are
    /// not drawn before commit(), to keep dragging fluent; returns false then.
    bool show(const SpanRegion& region);
    /// Draws the region for good.
    void commit(const SpanRegion& region);
    void cancel();
    void setColor(Rgba8 color) { m_context.color = color; }

private:
    ToolContext m_context;
    std::string m_name;
    CanvasMap m_map;
    std::unique_ptr<PixelEdit> m_edit;
};

} // namespace loom::drawing
