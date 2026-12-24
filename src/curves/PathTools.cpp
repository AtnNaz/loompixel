#include "curves/ShapeTools.h"

#include "curves/Curve.h"
#include "curves/RegionPainter.h"
#include "curves/Shapes.h"

#include <cmath>
#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace loom::drawing {
namespace {

/// How a finished path is drawn; the same options for all path tools.
struct PathStyle {
    int width = 1;
    bool closed = false;
    std::optional<FillRule> fill;

    explicit PathStyle(const ParamSet& options) : width(options.integer("width")), closed(options.boolean("closed"))
    {
        if (const std::string rule = options.text("fill"); rule != "none")
            fill = rule == "evenodd" ? FillRule::EvenOdd : FillRule::NonZero;
        closed = closed || fill; // only a closed line has an inside
    }
};

std::vector<ParamSpec> pathOptions()
{
    return {ParamSpec::integer("width", "Width", 1, 1, kMaxBrushSize, " px"),
            ParamSpec::boolean("closed", "Close the line", false),
            ParamSpec::choice("fill", "Inside", "none",
                              {{"none", "Leave empty"},
                               {"nonzero", "Fill"},
                               {"evenodd", "Fill, with holes where the line crosses itself"}})
                .withHelp("Filling also closes the line.")};
}

/// Draws a path that consists of smooth runs. Doubled corner pixels are taken
/// out within a run; where two runs meet, the corner stays. `loop`: the only run
/// ends smoothly where it begins.
void drawRuns(SpanRegion& region, const std::vector<std::vector<PointF>>& runs, const PathStyle& style, bool loop)
{
    std::vector<PointF> outline;
    for (const std::vector<PointF>& run : runs) {
        strokePixels(region, thinLine(run, loop), style.width);
        outline.insert(outline.end(), run.begin(), run.end());
    }
    if (style.fill)
        fillPolygon(region, {outline}, *style.fill);
}

PointF pixelCenter(PointF position)
{
    const Point pixel = limitedPixel(position);
    return {pixel.x + 0.5, pixel.y + 0.5};
}

// ----------------------------------------------------------- click by click

/// Bézier path and curve through points. Between clicks it only shows guides
/// and holds no edit, so that undo and saving keep working.
class PathInteraction final : public ToolInteraction {
public:
    PathInteraction(const ToolContext& context, std::string name, bool handles, const PointerSample& start)
        : m_painter(context, std::move(name))
        , m_style(context.options)
        , m_reach(kReach / context.devicePixelsPerPixel)
        , m_hasHandles(handles)
    {
        m_anchors.push_back({pixelCenter(start.position), {}, {}});
        m_press = start.position;
    }

    void pressed(const PointerSample& sample) override
    {
        m_hover.reset();
        if (sample.clicks > 1) {
            m_ending = true; // the first click of the two has set the last point
            return;
        }
        if (m_anchors.size() > 2 && distance(sample.position, m_anchors.front().point) <= m_reach) {
            m_style.closed = true;
            m_ending = true;
            return;
        }
        m_anchors.push_back({constrained(sample, m_anchors.back().point), {}, {}});
        m_press = sample.position;
    }
    void dragged(const PointerSample& sample) override
    {
        if (m_ending)
            return;
        Anchor& anchor = m_anchors.back();
        if (!m_hasHandles) {
            anchor.point = m_anchors.size() > 1 ? constrained(sample, m_anchors[m_anchors.size() - 2].point)
                                                : pixelCenter(sample.position);
            return;
        }
        // A click with a slight movement is still a corner.
        if (distance(sample.position, m_press) <= m_reach / 2.0 && anchor.out == PointF{})
            return;
        const PointF end = constrained(sample, anchor.point);
        anchor.out = {end.x - anchor.point.x, end.y - anchor.point.y};
        if (!sample.alt) // Alt bends only the side that comes next
            anchor.in = {-anchor.out.x, -anchor.out.y};
    }
    void hovered(const PointerSample& sample) override { m_hover = constrained(sample, m_anchors.back().point); }
    bool released(const PointerSample& sample) override
    {
        dragged(sample);
        return m_ending;
    }
    bool removeLast() override
    {
        if (m_anchors.size() < 2)
            return false;
        m_anchors.pop_back();
        return true;
    }
    void finish() override
    {
        if (m_anchors.size() < 2)
            return;
        SpanRegion region = m_painter.newRegion();
        const std::vector<std::vector<PointF>> lines = runs();
        drawRuns(region, lines, m_style,
                 isClosed() && lines.size() == 1 && (!m_hasHandles || m_anchors.front().isSmooth()));
        region.normalize();
        m_painter.commit(region);
    }
    void cancel() override {}
    void optionsChanged(const ParamSet& options) override { m_style = PathStyle(options); }
    void colorChanged(Rgba8 color) override { m_painter.setColor(color); }
    void viewChanged(double devicePixelsPerPixel, const Rect&) override { m_reach = kReach / devicePixelsPerPixel; }

    [[nodiscard]] ToolOverlay overlay() const override
    {
        ToolOverlay overlay;
        for (std::vector<PointF>& run : runs())
            overlay.paths.push_back({std::move(run), false, false});
        for (const Anchor& anchor : m_anchors)
            overlay.handles.push_back(anchor.point);
        const Anchor& last = m_anchors.back();
        if (last.out != PointF{}) {
            const PointF in{last.point.x + last.in.x, last.point.y + last.in.y};
            const PointF out{last.point.x + last.out.x, last.point.y + last.out.y};
            overlay.paths.push_back({{in, last.point, out}, false, true});
            overlay.handles.push_back(in);
            overlay.handles.push_back(out);
        }
        if (m_hover)
            overlay.paths.push_back({{last.point, *m_hover}, false, true});
        return overlay;
    }

private:
    struct Anchor {
        PointF point;
        PointF in;  ///< control point before the anchor, relative to it
        PointF out; ///< control point after it
        [[nodiscard]] bool isSmooth() const { return out != PointF{} && in == PointF{-out.x, -out.y}; }
    };

    /// The pixel under the pointer; with Shift, on a line at 45 degrees from `from`.
    static PointF constrained(const PointerSample& sample, PointF from)
    {
        if (!sample.shift)
            return pixelCenter(sample.position);
        const Point pixel = constrainedTo45(limitedPixel(from), limitedPixel(sample.position));
        return {pixel.x + 0.5, pixel.y + 0.5};
    }

    [[nodiscard]] bool isClosed() const { return m_style.closed && m_anchors.size() > (m_hasHandles ? 1U : 2U); }

    /// The path as polylines, cut at its corners.
    [[nodiscard]] std::vector<std::vector<PointF>> runs() const
    {
        std::vector<std::vector<PointF>> result;
        if (!m_hasHandles) {
            std::vector<PointF> points;
            for (const Anchor& anchor : m_anchors)
                points.push_back(anchor.point);
            result.push_back({points.front()});
            for (const Cubic& part : splineThrough(points, isClosed()))
                flatten(part, kFlatness, result.back());
            return result;
        }
        const std::size_t segments = isClosed() ? m_anchors.size() : m_anchors.size() - 1;
        result.push_back({m_anchors.front().point});
        for (std::size_t i = 0; i < segments; ++i) {
            const Anchor& from = m_anchors[i];
            const Anchor& to = m_anchors[(i + 1) % m_anchors.size()];
            if (i > 0 && !from.isSmooth())
                result.push_back({from.point});
            if (from.out == PointF{} && to.in == PointF{}) {
                result.back().push_back(to.point); // straight
            } else {
                flatten({from.point,
                         {from.point.x + from.out.x, from.point.y + from.out.y},
                         {to.point.x + to.in.x, to.point.y + to.in.y},
                         to.point},
                        kFlatness, result.back());
            }
        }
        return result;
    }

    static constexpr double kReach = 6.0; ///< device pixels

    RegionPainter m_painter;
    PathStyle m_style;
    double m_reach; ///< how close counts as a hit, in design pixels
    bool m_hasHandles;
    bool m_ending = false;
    std::vector<Anchor> m_anchors; ///< never empty
    PointF m_press;
    std::optional<PointF> m_hover;
};

// ----------------------------------------------------------------- freehand

class FreehandLineInteraction final : public ToolInteraction {
public:
    FreehandLineInteraction(const ToolContext& context, std::string name, const PointerSample& start)
        : m_painter(context, std::move(name))
        , m_style(context.options)
        , m_smoothing(context.options.integer("smoothing"))
        , m_region(m_painter.newRegion())
    {
        dragged(start);
    }

    void dragged(const PointerSample& sample) override
    {
        const PointF position = limitedPosition(sample.position);
        if (!m_points.empty() && m_points.back() == position)
            return;
        m_points.push_back(position);
        const bool closed = m_style.closed && m_points.size() > 2;
        // 100 % evens out over 20 pixels to either side.
        m_line = smoothLine(m_points, m_smoothing / 5.0, closed);
        m_region.clear();
        drawRuns(m_region, {m_line}, m_style, closed);
        m_region.normalize();
        m_shown = m_painter.show(m_region);
    }
    void finish() override { m_painter.commit(m_region); }
    void cancel() override { m_painter.cancel(); }
    [[nodiscard]] ToolOverlay overlay() const override
    {
        ToolOverlay overlay;
        if (!m_shown)
            overlay.paths.push_back({m_line, m_style.closed, false});
        return overlay;
    }

private:
    RegionPainter m_painter;
    PathStyle m_style;
    int m_smoothing;
    SpanRegion m_region;
    std::vector<PointF> m_points;
    std::vector<PointF> m_line;
    bool m_shown = true;
};

} // namespace

void registerPathTools(ToolRegistry& registry)
{
    const auto clicked = [](const char* name, bool handles) {
        return [name, handles](const ToolContext& context, const PointerSample& start) -> std::unique_ptr<ToolInteraction> {
            if (!RegionPainter::canDraw(context))
                return nullptr;
            return std::make_unique<PathInteraction>(context, name, handles, start);
        };
    };
    ToolDescriptor path;
    path.id = "path";
    path.label = "Bézier Path";
    path.icon = "draw-path";
    path.shortcut = "P";
    path.hint = "Click for corners, drag for curves. Double-click or press Enter to finish, click the first point to "
                "close the path. Backspace takes back the last point.";
    path.group = 30;
    path.options = pathOptions();
    path.begin = clicked("Bézier Path", true);
    registry.add(std::move(path));

    ToolDescriptor spline;
    spline.id = "spline";
    spline.label = "Curve through Points";
    spline.icon = "draw-spline";
    spline.hint = "Click the points the curve should pass through. Double-click or press Enter to finish, click the "
                  "first point to close the curve. Backspace takes back the last point.";
    spline.group = 30;
    spline.options = pathOptions();
    spline.begin = clicked("Curve through Points", false);
    registry.add(std::move(spline));

    ToolDescriptor freehand;
    freehand.id = "freehand";
    freehand.label = "Smooth Freehand Line";
    freehand.icon = "draw-freehand";
    freehand.hint = "Drag to draw a line. It is evened out while you draw.";
    freehand.group = 30;
    freehand.options = pathOptions();
    freehand.options.insert(freehand.options.begin(),
                            ParamSpec::integer("smoothing", "Smoothing", 30, 0, 100, " %"));
    freehand.begin = [](const ToolContext& context, const PointerSample& start) -> std::unique_ptr<ToolInteraction> {
        if (!RegionPainter::canDraw(context))
            return nullptr;
        return std::make_unique<FreehandLineInteraction>(context, "Smooth Freehand Line", start);
    };
    registry.add(std::move(freehand));
}

} // namespace loom::drawing
