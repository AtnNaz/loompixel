#include "selection/Selection.h"

#include "rapport/Rapport.h"
#include "selection/ColorSelection.h"
#include "selection/Mask.h"
#include "selection/MaskTiles.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <memory>
#include <numbers>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace loom {
namespace {

using namespace selection;

/// The keys held at the first press choose the mode; without any, the options
/// do. Shift pressed later, or let go and pressed again, constrains the shape.
MaskMode modeFor(const ToolContext& context, const PointerSample& start)
{
    if (start.shift && start.alt)
        return MaskMode::Intersect;
    if (start.shift)
        return MaskMode::Add;
    if (start.alt)
        return MaskMode::Subtract;
    return maskModeFromId(context.options.text("mode"));
}

/// Common part of all selection tools: the mode, moving the outline, and one
/// undo step at the end.
class SelectionInteraction : public ToolInteraction {
public:
    SelectionInteraction(ToolContext context, const PointerSample& start, const char* name)
        : m_context(std::move(context))
        , m_start(start)
        , m_name(name)
        , m_mode(modeFor(m_context, start))
        , m_shiftReleased(!start.shift)
    {
        const std::shared_ptr<const MaskGrid>& selected = m_context.document.state().selection;
        const Point p = start.pixel();
        // From half coverage on, a pixel is inside the outline that is shown.
        if (m_mode == MaskMode::Replace && !start.control && selected && selected->pixel(p.x, p.y) >= 128)
            m_grabbed = normalized(selected);
    }

    void dragged(const PointerSample& sample) final
    {
        m_shiftReleased = m_shiftReleased || !sample.shift;
        // A hand that shakes during a click must not start a drag.
        const double distance = std::max(std::abs(sample.position.x - m_start.position.x),
                                         std::abs(sample.position.y - m_start.position.y));
        m_travelled = m_travelled || distance * m_context.devicePixelsPerPixel >= 3.0;
        if (!m_grabbed) {
            trace(sample);
        } else if (m_travelled) {
            const Point from = m_start.pixel();
            const Point to = sample.pixel();
            const Point offset{to.x - from.x, to.y - from.y};
            if (offset == m_offset)
                return;
            m_offset = offset;
            DocumentState shown = m_context.document.snapshot();
            shown.selection = moved(m_grabbed, m_offset);
            m_context.document.setPreview(std::move(shown));
        }
    }
    bool released(const PointerSample& sample) final
    {
        dragged(sample);
        if (m_grabbed && m_travelled)
            return true;
        if (std::exchange(m_grabbed, nullptr))
            trace(m_start); // it was a click after all
        return traced();
    }
    void finish() final
    {
        if (m_grabbed) {
            if (m_travelled)
                store(moved(m_grabbed, m_offset), "Move Selection");
        } else if (const std::optional<MaskPtr> shape = result()) {
            store(combine(normalized(m_context.document.state().selection), *shape, m_mode), m_name);
        }
    }
    void cancel() final { m_context.document.clearPreview(); }
    [[nodiscard]] ToolOverlay overlay() const final { return m_grabbed ? ToolOverlay{} : outline(); }

protected:
    /// The pointer moved with the button down.
    virtual void trace(const PointerSample& sample) = 0;
    /// The button was let go; true when the shape is complete.
    virtual bool traced() { return true; }
    /// The new shape. Null selects nothing; no value leaves everything as it is.
    [[nodiscard]] virtual std::optional<MaskPtr> result() const = 0;
    [[nodiscard]] virtual ToolOverlay outline() const { return {}; }

    /// A click on its own takes the selection away.
    [[nodiscard]] std::optional<MaskPtr> clickResult() const
    {
        return m_mode == MaskMode::Replace ? std::optional<MaskPtr>(MaskPtr()) : std::nullopt;
    }
    [[nodiscard]] const ToolContext& context() const { return m_context; }
    [[nodiscard]] const PointerSample& start() const { return m_start; }
    [[nodiscard]] Size canvas() const { return m_context.document.size(); }
    [[nodiscard]] bool travelled() const { return m_travelled; }
    [[nodiscard]] bool antialias() const { return m_context.options.boolean("antialias"); }
    [[nodiscard]] bool isConstrained(const PointerSample& sample)
    {
        m_shiftReleased = m_shiftReleased || !sample.shift;
        return sample.shift && m_shiftReleased;
    }

private:
    void store(MaskPtr mask, const char* name)
    {
        Document& document = m_context.document;
        document.clearPreview();
        if (sameMask(document.state().selection, mask))
            return;
        DocumentState next = document.snapshot();
        next.selection = std::move(mask);
        document.apply(std::move(next), name);
    }

    ToolContext m_context;
    PointerSample m_start;
    const char* m_name;
    MaskMode m_mode;
    MaskPtr m_grabbed; ///< the selection, while its outline is held
    Point m_offset;
    bool m_travelled = false;
    bool m_shiftReleased;
};

/// From the first pixel to the last, both included.
Rect boxBetween(Point from, Point to, bool square)
{
    if (square) {
        const int side = std::max(std::abs(to.x - from.x), std::abs(to.y - from.y));
        to = {to.x < from.x ? from.x - side : from.x + side, to.y < from.y ? from.y - side : from.y + side};
    }
    return Rect::fromEdges(std::min(from.x, to.x), std::min(from.y, to.y), std::max(from.x, to.x) + 1,
                           std::max(from.y, to.y) + 1);
}

class BoxInteraction final : public SelectionInteraction {
public:
    BoxInteraction(ToolContext context, const PointerSample& start, bool isRound)
        : SelectionInteraction(std::move(context), start, isRound ? "Ellipse Selection" : "Rectangle Selection")
        , m_round(isRound)
        , m_box(boxBetween(start.pixel(), start.pixel(), false))
    {
    }

protected:
    void trace(const PointerSample& sample) override
    {
        m_box = boxBetween(start().pixel(), sample.pixel(), isConstrained(sample));
    }
    std::optional<MaskPtr> result() const override
    {
        if (!travelled())
            return clickResult();
        return m_round ? ellipse(canvas(), m_box, antialias()) : rectangle(canvas(), m_box);
    }
    ToolOverlay outline() const override
    {
        if (!travelled())
            return {};
        ToolOverlay::Path path;
        path.closed = true;
        path.dashed = true;
        if (m_round) {
            constexpr int kSteps = 120;
            for (int i = 0; i < kSteps; ++i) {
                const double angle = 2.0 * std::numbers::pi * i / kSteps;
                path.points.push_back({m_box.x + m_box.width * (1.0 + std::cos(angle)) / 2.0,
                                       m_box.y + m_box.height * (1.0 + std::sin(angle)) / 2.0});
            }
        } else {
            const double left = m_box.left();
            const double top = m_box.top();
            const double right = m_box.right();
            const double bottom = m_box.bottom();
            path.points = {{left, top}, {right, top}, {right, bottom}, {left, bottom}};
        }
        ToolOverlay overlay;
        overlay.paths.push_back(std::move(path));
        return overlay;
    }

private:
    bool m_round;
    Rect m_box;
};

ToolOverlay::Path straightLine(PointF from, PointF to)
{
    ToolOverlay::Path path;
    path.points = {from, to};
    path.dashed = true;
    return path;
}

class LassoInteraction final : public SelectionInteraction {
public:
    LassoInteraction(ToolContext context, const PointerSample& start)
        : SelectionInteraction(std::move(context), start, "Lasso Selection"), m_points{start.position}
    {
    }

protected:
    void trace(const PointerSample& sample) override
    {
        if (sample.position != m_points.back())
            m_points.push_back(sample.position);
    }
    std::optional<MaskPtr> result() const override
    {
        return travelled() ? polygon(canvas(), m_points, antialias()) : clickResult();
    }
    ToolOverlay outline() const override
    {
        ToolOverlay overlay;
        ToolOverlay::Path path;
        path.points = m_points;
        overlay.paths.push_back(std::move(path));
        overlay.paths.push_back(straightLine(m_points.back(), m_points.front()));
        return overlay;
    }

private:
    std::vector<PointF> m_points;
};

class PolygonInteraction final : public SelectionInteraction {
public:
    PolygonInteraction(ToolContext context, const PointerSample& start)
        : SelectionInteraction(std::move(context), start, "Polygon Selection"), m_points{start.position}
    {
    }

    void pressed(const PointerSample& sample) override
    {
        m_hover.reset();
        const bool closes = sample.clicks >= 2 || isAtFirstPoint(sample.position);
        if (closes && m_points.size() >= 3)
            m_closing = true;
        else if (sample.clicks < 2) // the first press of the double click has set the point
            m_points.push_back(constrained(sample, m_points.back()));
    }
    void hovered(const PointerSample& sample) override { m_hover = constrained(sample, m_points.back()); }
    bool removeLast() override
    {
        m_points.pop_back();
        return !m_points.empty();
    }

protected:
    void trace(const PointerSample& sample) override
    {
        if (!m_closing)
            m_points.back() = m_points.size() < 2 ? sample.position : constrained(sample, m_points[m_points.size() - 2]);
    }
    bool traced() override { return m_closing; }
    std::optional<MaskPtr> result() const override
    {
        if (m_points.size() < 3)
            return std::nullopt;
        return polygon(canvas(), m_points, antialias());
    }
    ToolOverlay outline() const override
    {
        ToolOverlay overlay;
        ToolOverlay::Path path;
        path.points = m_points;
        if (m_hover)
            path.points.push_back(*m_hover);
        if (path.points.size() >= 3)
            overlay.paths.push_back(straightLine(path.points.back(), path.points.front()));
        overlay.paths.push_back(std::move(path));
        overlay.handles = m_points;
        return overlay;
    }

    void viewChanged(double devicePixelsPerPixel, const Rect&) override { m_zoom = devicePixelsPerPixel; }

private:
    [[nodiscard]] bool isAtFirstPoint(PointF p) const
    {
        const PointF& first = m_points.front();
        return m_points.size() >= 3
            && std::hypot(p.x - first.x, p.y - first.y) * m_zoom <= 6.0;
    }
    /// With Shift, on the nearest line at a multiple of 45 degrees.
    PointF constrained(const PointerSample& sample, PointF from)
    {
        if (!isConstrained(sample))
            return sample.position;
        const double dx = sample.position.x - from.x;
        const double dy = sample.position.y - from.y;
        if (std::abs(dx) > 2.0 * std::abs(dy))
            return {sample.position.x, from.y};
        if (std::abs(dy) > 2.0 * std::abs(dx))
            return {from.x, sample.position.y};
        const double length = std::max(std::abs(dx), std::abs(dy));
        return {from.x + std::copysign(length, dx), from.y + std::copysign(length, dy)};
    }

    std::vector<PointF> m_points;
    std::optional<PointF> m_hover;
    double m_zoom = context().devicePixelsPerPixel;
    bool m_closing = false;
};

class WandInteraction final : public SelectionInteraction {
public:
    WandInteraction(ToolContext context, const PointerSample& start)
        : SelectionInteraction(std::move(context), start, "Magic Wand")
    {
    }

protected:
    void trace(const PointerSample&) override {}
    std::optional<MaskPtr> result() const override
    {
        const DocumentState& state = context().document.state();
        // In the repeat preview, the copies stand for the design.
        const RapportLayout layout(state.rapport, state.size);
        if (!layout.extent().contains(start().pixel()))
            return clickResult();
        const Point pixel = layout.locate(start().pixel()).pixel;
        const ParamSet& options = context().options;
        ColorMatch match;
        match.allLayers = options.text("layers") == "all";
        match.tolerance = options.integer("tolerance");
        match.color = sampledColor(state, pixel, match.allLayers);
        return options.boolean("contiguous") ? connectedByColor(state, match, pixel, options.boolean("diagonal"))
                                             : byColor(state, match);
    }
};

ToolDescriptor selectionTool(const char* id, const char* label, const char* shortcut, const char* hint)
{
    ToolDescriptor tool;
    tool.id = id;
    tool.label = label;
    tool.icon = id;
    tool.shortcut = shortcut;
    tool.hint = hint;
    tool.group = 50;
    tool.options.push_back(maskModeParameter());
    return tool;
}

ParamSpec antialiasParameter()
{
    return ParamSpec::boolean("antialias", "Soft edge (antialias)", false)
        .withHelp("Changing pixels through a soft edge mixes colours and so creates new ones.");
}

} // namespace

void registerSelectionTools(ToolRegistry& registry)
{
    ToolDescriptor box = selectionTool(
        "select-rectangle", "Rectangle Selection", "M",
        "Drag to select; click to deselect. Shift, Alt or both held at the start add, subtract or intersect; Shift "
        "pressed later makes a square. Drag inside the selection to move its outline.");
    box.begin = [](ToolContext context, const PointerSample& start) -> std::unique_ptr<ToolInteraction> {
        return std::make_unique<BoxInteraction>(std::move(context), start, false);
    };
    registry.add(std::move(box));

    ToolDescriptor oval = selectionTool(
        "select-ellipse", "Ellipse Selection", "Shift+M",
        "Drag to select; click to deselect. Shift, Alt or both held at the start add, subtract or intersect; Shift "
        "pressed later makes a circle. Drag inside the selection to move its outline.");
    oval.options.push_back(antialiasParameter());
    oval.begin = [](ToolContext context, const PointerSample& start) -> std::unique_ptr<ToolInteraction> {
        return std::make_unique<BoxInteraction>(std::move(context), start, true);
    };
    registry.add(std::move(oval));

    ToolDescriptor lasso = selectionTool(
        "select-lasso", "Lasso", "Q",
        "Draw around the pixels to select; click to deselect. Shift, Alt or both held at the start add, subtract or "
        "intersect. Drag inside the selection to move its outline.");
    lasso.options.push_back(antialiasParameter());
    lasso.begin = [](ToolContext context, const PointerSample& start) -> std::unique_ptr<ToolInteraction> {
        return std::make_unique<LassoInteraction>(std::move(context), start);
    };
    registry.add(std::move(lasso));

    ToolDescriptor corners = selectionTool(
        "select-polygon", "Polygon Selection", "Shift+Q",
        "Click to set corners. Enter, a double click or the first corner closes; Backspace goes back. Shift, Alt or "
        "both held at the start add, subtract or intersect; Shift pressed later keeps to 45 degree steps.");
    corners.options.push_back(antialiasParameter());
    corners.begin = [](ToolContext context, const PointerSample& start) -> std::unique_ptr<ToolInteraction> {
        return std::make_unique<PolygonInteraction>(std::move(context), start);
    };
    registry.add(std::move(corners));

    ToolDescriptor wand = selectionTool(
        "select-wand", "Magic Wand", "W",
        "Click to select pixels of similar colour. Shift, Alt or both add, subtract or intersect. Drag inside the "
        "selection to move its outline.");
    wand.options.push_back(ParamSpec::integer("tolerance", "Tolerance", 0, 0, 255)
                               .withHelp("Largest difference in the red, green, blue or alpha value. 0 selects "
                                         "exactly the colour under the pointer."));
    wand.options.push_back(ParamSpec::boolean("contiguous", "Connected pixels only", true));
    wand.options.push_back(ParamSpec::boolean("diagonal", "Connect across corners", false)
                               .withHelp("Pixels that touch only at a corner count as connected."));
    wand.options.push_back(sampledLayersParameter());
    wand.begin = [](ToolContext context, const PointerSample& start) -> std::unique_ptr<ToolInteraction> {
        return std::make_unique<WandInteraction>(std::move(context), start);
    };
    registry.add(std::move(wand));
}

} // namespace loom
