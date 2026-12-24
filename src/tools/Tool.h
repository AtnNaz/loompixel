#pragma once

#include "colors/Color.h"
#include "core/Geometry.h"
#include "document/Document.h"
#include "operations/Parameters.h"
#include "raster/PixelImage.h"
#include "tools/BrushStamp.h"

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace loom {

enum class ToolRefusal { LayerHidden, LayerLocked, NoLayer, NothingSelected, NoMotif, NoPattern };

/// One position of the mouse or pen.
struct PointerSample {
    PointF position; ///< design coordinates; whole numbers are pixel corners
    double pressure = 1.0; ///< 0..1; always 1 for a mouse
    bool shift = false;
    bool alt = false;
    bool control = false; ///< Command on macOS
    int clicks = 1;       ///< 2 for the second press of a double click

    /// The design pixel under the pointer; may lie outside the canvas.
    [[nodiscard]] Point pixel() const;
};

/// What a running tool may use. Copied into the interaction.
struct ToolContext {
    Document& document;
    Rgba8 color = kBlack;
    BrushTip tip;
    ParamSet options;      ///< values for ToolDescriptor::options
    PixelImagePtr motif;   ///< the motif chosen in the library, or null
    PixelImagePtr pattern; ///< the current pattern tile, or null
    double devicePixelsPerPixel = 1.0; ///< for hit-testing handles

    std::function<void(Rgba8)> colorPicked;
    std::function<void(ToolRefusal)> refused;
    /// Call when overlay() changed without a pointer event.
    std::function<void()> overlayChanged;
};

/// Guides drawn above the canvas in screen-sharp lines, in design coordinates.
struct ToolOverlay {
    struct Path {
        std::vector<PointF> points;
        bool closed = false;
        bool dashed = false;
    };
    std::vector<Path> paths;
    std::vector<PointF> handles; ///< small squares
    [[nodiscard]] bool isEmpty() const { return paths.empty() && handles.empty(); }
};

/// A running use of a tool, from the first press until it finishes.
///
/// A drag tool ends with its first release. A tool that takes several clicks
/// (polygon, Bézier, free transform) returns false from released() and goes on;
/// Enter, a tool change or a save then calls finish(), Escape calls cancel().
/// Such a tool must not hold a PixelEdit between clicks, because that blocks
/// undo: show progress with overlay() or Document::setPreview().
class ToolInteraction {
public:
    virtual ~ToolInteraction() = default;
    /// A further press, while the interaction goes on.
    virtual void pressed(const PointerSample&) {}
    virtual void dragged(const PointerSample&) = 0;
    /// The pointer moved with no button down.
    virtual void hovered(const PointerSample&) {}
    /// Returns true when the interaction is complete; finish() is called next.
    virtual bool released(const PointerSample& sample)
    {
        dragged(sample);
        return true;
    }
    /// The user changed the tool's options while the interaction goes on.
    virtual void optionsChanged(const ParamSet&) {}
    /// The drawing colour changed while the interaction goes on.
    virtual void colorChanged(Rgba8) {}
    /// Called at the start, and when the user zooms or scrolls. `visible` is the
    /// part of the design on screen; previews need not be computed beyond it.
    virtual void viewChanged(double /*devicePixelsPerPixel*/, const Rect& /*visible*/) {}
    /// Backspace. Returns false when there is nothing to take back.
    virtual bool removeLast() { return false; }
    virtual void finish() = 0;
    virtual void cancel() = 0;
    [[nodiscard]] virtual ToolOverlay overlay() const { return {}; }
};

/// A tool as the tool bar, the options panel and the canvas see it.
struct ToolDescriptor {
    std::string id; ///< stable, such as "pencil"
    std::string label;
    std::string icon;     ///< name in assets/icons
    std::string shortcut; ///< portable key sequence, such as "B"
    std::string hint;     ///< one sentence for the options panel and status bar
    int group = 0;        ///< tools of one group stand together in the tool bar
    bool usesTip = false; ///< shows size and shape, and the brush outline
    std::vector<ParamSpec> options;

    /// Starts the tool. Null when it cannot act (context.refused tells why).
    /// Empty for the hand, which the canvas handles itself.
    std::function<std::unique_ptr<ToolInteraction>(ToolContext, const PointerSample&)> begin;
    /// Optional: starts without a press as soon as the tool is chosen (free
    /// transform). Null when there is nothing to do.
    std::function<std::unique_ptr<ToolInteraction>(ToolContext)> activate;
};

class ToolRegistry {
public:
    void add(ToolDescriptor tool);
    [[nodiscard]] const ToolDescriptor* find(const std::string& id) const;
    [[nodiscard]] const std::vector<ToolDescriptor>& all() const { return m_tools; }

private:
    std::vector<ToolDescriptor> m_tools;
};

/// Pencil, eraser, colour picker and hand.
void registerBasicTools(ToolRegistry& registry);

/// Opens an edit on the active layer, or reports through context.refused why
/// that is not possible and returns null.
[[nodiscard]] std::unique_ptr<PixelEdit> beginLayerEdit(const ToolContext& context, const std::string& undoName);

/// Topmost visible, not fully transparent pixel, looking down through the
/// layers. Stored layer values are returned as they are, ignoring opacity.
[[nodiscard]] std::optional<Rgba8> pickColor(const DocumentState& state, Point pixel);

/// Calls visit(point) for every pixel of a line, without the start point.
template <typename Visit>
void traceLine(Point from, Point to, const Visit& visit)
{
    const int dx = to.x > from.x ? to.x - from.x : from.x - to.x;
    const int dy = to.y > from.y ? from.y - to.y : to.y - from.y; // negative
    const int stepX = from.x < to.x ? 1 : -1;
    const int stepY = from.y < to.y ? 1 : -1;
    int error = dx + dy;
    while (from != to) {
        const int doubled = 2 * error;
        if (doubled >= dy) {
            error += dy;
            from.x += stepX;
        }
        if (doubled <= dx) {
            error += dx;
            from.y += stepY;
        }
        visit(from);
    }
}

} // namespace loom
