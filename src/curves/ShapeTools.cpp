#include "curves/ShapeTools.h"

#include "curves/RegionPainter.h"
#include "curves/Shapes.h"

#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace loom::drawing {
namespace {

struct Drag {
    Point from;
    Point to;
    bool shift = false;
    bool alt = false;

    [[nodiscard]] Rect box() const { return dragBox(from, to, shift, alt); }
};

/// Adds the pixels of a shape to the region.
using ShapeBuilder = std::function<void(const Drag&, const ParamSet&, SpanRegion&)>;

class ShapeInteraction final : public ToolInteraction {
public:
    ShapeInteraction(const ToolContext& context, const std::string& name, ShapeBuilder build, const PointerSample& start)
        : m_painter(context, name), m_options(context.options), m_build(std::move(build)), m_region(m_painter.newRegion())
    {
        m_drag.from = limitedPixel(start.position);
        dragged(start);
    }

    void dragged(const PointerSample& sample) override
    {
        m_drag.to = limitedPixel(sample.position);
        m_drag.shift = sample.shift;
        m_drag.alt = sample.alt;
        m_region.clear();
        m_build(m_drag, m_options, m_region);
        m_region.normalize();
        m_shown = m_painter.show(m_region);
    }
    void finish() override { m_painter.commit(m_region); }
    void cancel() override { m_painter.cancel(); }
    /// Stands in for the pixels while these are too many to redraw.
    [[nodiscard]] ToolOverlay overlay() const override
    {
        ToolOverlay overlay;
        if (!m_shown) {
            const Rect box = m_drag.box();
            const double left = box.left();
            const double top = box.top();
            const double right = box.right();
            const double bottom = box.bottom();
            overlay.paths.push_back({{{left, top}, {right, top}, {right, bottom}, {left, bottom}}, true, false});
        }
        return overlay;
    }

private:
    RegionPainter m_painter;
    ParamSet m_options;
    ShapeBuilder m_build;
    SpanRegion m_region;
    Drag m_drag;
    bool m_shown = true;
};

void addTool(ToolRegistry& registry, const char* id, const char* label, const char* shortcut, const char* hint,
             std::vector<ParamSpec> options, ShapeBuilder build)
{
    ToolDescriptor tool;
    tool.id = id;
    tool.label = label;
    tool.icon = std::string("draw-") + id;
    tool.shortcut = shortcut;
    tool.hint = hint;
    tool.group = 30;
    tool.options = std::move(options);
    tool.begin = [name = std::string(label), build = std::move(build)](
                     const ToolContext& context, const PointerSample& start) -> std::unique_ptr<ToolInteraction> {
        if (!RegionPainter::canDraw(context))
            return nullptr;
        return std::make_unique<ShapeInteraction>(context, name, build, start);
    };
    registry.add(std::move(tool));
}

} // namespace

void registerShapeTools(ToolRegistry& registry)
{
    const ParamSpec width = ParamSpec::integer("width", "Width", 1, 1, kMaxBrushSize, " px");
    const ParamSpec filled = ParamSpec::boolean("filled", "Filled", false);
    const ParamSpec rotation = ParamSpec::real("rotation", "Rotation", 0.0, -360.0, 360.0, 1, "°");

    addTool(registry, "line", "Line", "U",
            "Drag to draw a straight line. Shift keeps to steps of 45 degrees, Alt draws from the middle.", {width},
            [](const Drag& drag, const ParamSet& options, SpanRegion& region) {
                const Point to = drag.shift ? constrainedTo45(drag.from, drag.to) : drag.to;
                const Point from = drag.alt ? Point{2 * drag.from.x - to.x, 2 * drag.from.y - to.y} : drag.from;
                strokePixels(region, joinPixels({from, to}, false), options.integer("width"));
            });
    addTool(registry, "rectangle", "Rectangle", "",
            "Drag to draw the outline of a rectangle. Shift makes a square, Alt draws from the centre.", {width},
            [](const Drag& drag, const ParamSet& options, SpanRegion& region) {
                addRectangle(region, drag.box(), options.integer("width"));
            });
    addTool(registry, "filled-rectangle", "Filled Rectangle", "",
            "Drag to draw a filled rectangle. Shift makes a square, Alt draws from the centre.", {},
            [](const Drag& drag, const ParamSet&, SpanRegion& region) { addRectangle(region, drag.box(), 0); });
    addTool(registry, "ellipse", "Ellipse", "",
            "Drag to draw the outline of an ellipse. Shift makes a circle, Alt draws from the centre.", {width},
            [](const Drag& drag, const ParamSet& options, SpanRegion& region) {
                addEllipse(region, drag.box(), options.integer("width"));
            });
    addTool(registry, "filled-ellipse", "Filled Ellipse", "",
            "Drag to draw a filled ellipse. Shift makes a circle, Alt draws from the centre.", {},
            [](const Drag& drag, const ParamSet&, SpanRegion& region) { addEllipse(region, drag.box(), 0); });
    addTool(registry, "polygon", "Polygon", "",
            "Drag to draw a polygon. Shift makes it regular, Alt draws from the centre.",
            {ParamSpec::integer("sides", "Sides", 6, 3, 64), rotation, width, filled},
            [](const Drag& drag, const ParamSet& options, SpanRegion& region) {
                addPolygon(region, polygonCorners(drag.box(), options.integer("sides"), options.real("rotation")),
                           options.integer("width"), options.boolean("filled"));
            });
    addTool(registry, "star", "Star", "",
            "Drag to draw a star. Shift makes it regular, Alt draws from the centre.",
            {ParamSpec::integer("points", "Points", 5, 3, 64),
             ParamSpec::integer("inner", "Inner radius", 40, 5, 100, " %"), rotation, width, filled},
            [](const Drag& drag, const ParamSet& options, SpanRegion& region) {
                addPolygon(region,
                           starCorners(drag.box(), options.integer("points"), options.integer("inner") / 100.0,
                                       options.real("rotation")),
                           options.integer("width"), options.boolean("filled"));
            });
}

} // namespace loom::drawing
