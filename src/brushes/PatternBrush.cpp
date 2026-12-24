#include "brushes/PatternBrush.h"

#include "curves/CanvasMap.h"
#include "curves/Curve.h"

#include <cmath>
#include <cstddef>
#include <memory>
#include <utility>
#include <vector>

namespace loom::drawing {
namespace {

/// Hard-edged: takes pattern pixels as they are, so it adds no new colours.
class PatternBrushInteraction final : public ToolInteraction {
public:
    PatternBrushInteraction(std::unique_ptr<PixelEdit> edit, const ToolContext& context, const PointerSample& start)
        : m_edit(std::move(edit))
        , m_pattern(context.pattern)
        , m_stamp(context.tip)
        , m_map(context.document.state())
        , m_region(m_map.clip())
        , m_last(limitedPixel(start.position))
        , m_followsCanvas(context.options.text("align") == "canvas")
        , m_scale(context.options.real("scale") / 100.0)
        , m_rotation(Rotation::ofDegrees(context.options.real("rotation")))
        , m_origin{context.options.integer("offsetX"), context.options.integer("offsetY")}
    {
        if (!m_followsCanvas) {
            m_origin.x += m_last.x;
            m_origin.y += m_last.y;
        }
        m_region.add(m_stamp, m_last);
        paint();
    }

    void dragged(const PointerSample& sample) override
    {
        const Point target = limitedPixel(sample.position);
        traceLine(m_last, target, [this](Point p) { m_region.add(m_stamp, p); });
        m_last = target;
        paint();
    }
    void finish() override { m_edit->commit(); }
    void cancel() override { m_edit->cancel(); }

private:
    [[nodiscard]] Rgba8 patternAt(int x, int y) const
    {
        const PointF p = m_rotation.applyInverse({x + 0.5 - m_origin.x, y + 0.5 - m_origin.y});
        const auto wrapped = [&](double v, int period) {
            const double rest = std::fmod(std::floor(v / m_scale), period);
            return static_cast<int>(rest < 0.0 ? rest + period : rest);
        };
        return m_pattern->row(wrapped(p.y, m_pattern->size.height))[wrapped(p.x, m_pattern->size.width)];
    }

    void paint()
    {
        m_region.normalize();
        m_region.forEach([this](int y, int x0, int x1) {
            m_map.forSpan(y, x0, x1, [this, y](const CanvasMap::Piece& piece) {
                m_colors.resize(static_cast<std::size_t>(piece.count));
                for (int i = 0; i < piece.count; ++i) {
                    // In a repeat a canvas pixel has many world positions. The
                    // pattern that belongs to the canvas is the same at all.
                    m_colors[static_cast<std::size_t>(i)]
                        = m_followsCanvas ? patternAt(piece.x + i, piece.y)
                                          : patternAt(piece.worldX + i * piece.worldStep, y);
                }
                writeOpaque(piece);
            });
        });
        m_region.clear();
        m_edit->flush();
    }

    /// Leaves the design as it is under fully transparent pattern pixels.
    void writeOpaque(const CanvasMap::Piece& piece)
    {
        for (int i = 0; i < piece.count;) {
            const int from = i;
            while (i < piece.count && m_colors[static_cast<std::size_t>(i)].a != 0)
                ++i;
            if (i > from)
                m_edit->writeSpan(piece.y, piece.x + from, m_colors.data() + from, i - from);
            else
                ++i;
        }
    }

    std::unique_ptr<PixelEdit> m_edit;
    PixelImagePtr m_pattern;
    BrushStamp m_stamp;
    CanvasMap m_map;
    SpanRegion m_region;
    Point m_last;
    bool m_followsCanvas;
    double m_scale;
    Rotation m_rotation;
    Point m_origin; ///< where the pattern's top left corner lies
    std::vector<Rgba8> m_colors;
};

} // namespace

ToolDescriptor patternBrushTool()
{
    ToolDescriptor tool;
    tool.id = "pattern-brush";
    tool.label = "Pattern Brush";
    tool.icon = "draw-pattern-brush";
    tool.hint = "Drag to paint with the current pattern.";
    tool.group = 10;
    tool.usesTip = true;
    tool.options = {ParamSpec::choice("align", "Align to", "canvas", {{"canvas", "Canvas"}, {"stroke", "Start of the stroke"}}),
                    ParamSpec::real("scale", "Scale", 100.0, 5.0, 3200.0, 1, " %"),
                    ParamSpec::real("rotation", "Rotation", 0.0, -360.0, 360.0, 1, "°"),
                    ParamSpec::integer("offsetX", "Offset across", 0, -32768, 32768, " px"),
                    ParamSpec::integer("offsetY", "Offset down", 0, -32768, 32768, " px")};
    tool.begin = [](const ToolContext& context, const PointerSample& start) -> std::unique_ptr<ToolInteraction> {
        if (!context.pattern || context.pattern->isEmpty()) {
            if (context.refused)
                context.refused(ToolRefusal::NoPattern);
            return nullptr;
        }
        std::unique_ptr<PixelEdit> edit = beginLayerEdit(context, "Pattern Brush");
        if (!edit)
            return nullptr;
        return std::make_unique<PatternBrushInteraction>(std::move(edit), context, start);
    };
    return tool;
}

} // namespace loom::drawing
