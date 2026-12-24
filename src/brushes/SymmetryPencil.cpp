#include "brushes/SymmetryPencil.h"

#include "curves/CanvasMap.h"
#include "curves/Curve.h"

#include <cmath>
#include <cstddef>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace loom::drawing {
namespace {

/// One copy of the stroke: turned, and mirrored left to right before that.
struct Copy {
    Rotation rotation;
    bool mirrored = false;
    /// Turned by a multiple of 90 degrees: maps pixels to pixels one to one.
    [[nodiscard]] bool isExact() const { return rotation.cosine == 0.0 || rotation.sine == 0.0; }
};

std::vector<Copy> copiesFor(const ParamSet& options)
{
    const std::string mode = options.text("mode");
    const Copy same{};
    const Copy acrossVertical{{}, true};
    const Copy acrossHorizontal{Rotation::ofDegrees(180.0), true};
    if (mode == "vertical")
        return {same, acrossVertical};
    if (mode == "horizontal")
        return {same, acrossHorizontal};
    if (mode == "both")
        return {same, acrossVertical, acrossHorizontal, {Rotation::ofDegrees(180.0), false}};
    std::vector<Copy> copies;
    const int axes = options.integer("axes");
    for (int i = 0; i < axes; ++i) {
        const Rotation turn = Rotation::ofDegrees(360.0 * i / axes);
        copies.push_back({turn, false});
        if (options.boolean("mirror"))
            copies.push_back({turn, true});
    }
    return copies;
}

class SymmetryPencilInteraction final : public ToolInteraction {
public:
    SymmetryPencilInteraction(std::unique_ptr<PixelEdit> edit, const ToolContext& context, const PointerSample& start)
        : m_edit(std::move(edit))
        , m_options(context.options)
        , m_ink(context.color)
        , m_stamp(context.tip)
        , m_anchor(context.tip.size % 2 == 0 ? 0.0 : 0.5)
        , m_canvas(context.document.size())
        , m_region(CanvasMap(context.document.state()).clip())
        , m_copies(copiesFor(context.options))
        , m_last(limitedPixel(start.position))
    {
        // A centre on a pixel edge or in the middle of a pixel mirrors pixels
        // onto pixels.
        const auto halfPixels = [](int size, double percent) { return std::round(2.0 * size * percent / 100.0) / 2.0; };
        m_center = {halfPixels(m_canvas.width, m_options.real("centerX")),
                    halfPixels(m_canvas.height, m_options.real("centerY"))};
        for (const Copy& copy : m_copies) {
            m_lastCopies.push_back(image(copy, m_last));
            m_region.add(m_stamp, m_lastCopies.back());
        }
        paint();
    }

    void dragged(const PointerSample& sample) override
    {
        const Point target = limitedPixel(sample.position);
        for (std::size_t i = 0; i < m_copies.size(); ++i) {
            const Copy& copy = m_copies[i];
            const Point end = image(copy, target);
            if (copy.isExact())
                traceLine(m_last, target, [&](Point p) { m_region.add(m_stamp, image(copy, p)); });
            else // single turned pixels would leave gaps
                traceLine(m_lastCopies[i], end, [&](Point p) { m_region.add(m_stamp, p); });
            m_lastCopies[i] = end;
        }
        m_last = target;
        paint();
    }
    void finish() override { m_edit->commit(); }
    void cancel() override { m_edit->cancel(); }

    [[nodiscard]] ToolOverlay overlay() const override
    {
        ToolOverlay overlay;
        const double width = m_canvas.width;
        const double height = m_canvas.height;
        const std::string mode = m_options.text("mode");
        if (mode == "vertical" || mode == "both")
            overlay.paths.push_back({{{m_center.x, 0.0}, {m_center.x, height}}, false, true});
        if (mode == "horizontal" || mode == "both")
            overlay.paths.push_back({{{0.0, m_center.y}, {width, m_center.y}}, false, true});
        if (mode == "rotational") {
            const int axes = m_options.integer("axes");
            const double length = std::hypot(width, height);
            for (int i = 0; i < axes; ++i) {
                const PointF end = Rotation::ofDegrees(360.0 * i / axes).apply({0.0, -length});
                overlay.paths.push_back({{m_center, {m_center.x + end.x, m_center.y + end.y}}, false, true});
            }
        }
        return overlay;
    }

private:
    /// Where the tip has to be for a copy when the stroke is at `pixel`.
    [[nodiscard]] Point image(const Copy& copy, Point pixel) const
    {
        // The middle of the tip: a pixel's centre for odd sizes, its upper left
        // corner for even ones.
        PointF v{pixel.x + m_anchor - m_center.x, pixel.y + m_anchor - m_center.y};
        if (copy.mirrored)
            v.x = -v.x;
        v = copy.rotation.apply(v);
        const auto toPixel = [this](double middle) { return static_cast<int>(std::floor(middle + 0.5 - m_anchor)); };
        return {toPixel(v.x + m_center.x), toPixel(v.y + m_center.y)};
    }

    void paint()
    {
        m_region.normalize();
        m_region.forEach([this](int y, int x0, int x1) { m_edit->fillSpan(y, x0, x1, m_ink); });
        m_region.clear();
        m_edit->flush();
    }

    std::unique_ptr<PixelEdit> m_edit;
    ParamSet m_options;
    Rgba8 m_ink;
    BrushStamp m_stamp;
    double m_anchor;
    Size m_canvas;
    SpanRegion m_region;
    std::vector<Copy> m_copies;
    std::vector<Point> m_lastCopies; ///< tip position of each copy
    Point m_last;
    PointF m_center;
};

} // namespace

ToolDescriptor symmetryPencilTool()
{
    ToolDescriptor tool;
    tool.id = "symmetry-pencil";
    tool.label = "Symmetry Pencil";
    tool.icon = "draw-symmetry-pencil";
    tool.hint = "Drag to draw hard-edged pixels that are repeated symmetrically. The axes show while you draw.";
    tool.group = 10;
    tool.usesTip = true;
    tool.options = {ParamSpec::choice("mode", "Symmetry", "vertical",
                                      {{"vertical", "Left and right"},
                                       {"horizontal", "Top and bottom"},
                                       {"both", "Both"},
                                       {"rotational", "Around the centre"}}),
                    ParamSpec::integer("axes", "Axes", 6, 2, 32).withHelp("How often the stroke is repeated around the centre."),
                    ParamSpec::boolean("mirror", "Mirror at the axes", false).withHelp("Only around the centre."),
                    ParamSpec::real("centerX", "Centre across", 50.0, 0.0, 100.0, 2, " %"),
                    ParamSpec::real("centerY", "Centre down", 50.0, 0.0, 100.0, 2, " %")};
    tool.begin = [](const ToolContext& context, const PointerSample& start) -> std::unique_ptr<ToolInteraction> {
        std::unique_ptr<PixelEdit> edit = beginLayerEdit(context, "Symmetry Pencil");
        if (!edit)
            return nullptr;
        return std::make_unique<SymmetryPencilInteraction>(std::move(edit), context, start);
    };
    return tool;
}

} // namespace loom::drawing
