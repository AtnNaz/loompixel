#include "brushes/SoftBrush.h"

#include "brushes/StrokeWalker.h"
#include "curves/CanvasMap.h"
#include "curves/Curve.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <numbers>
#include <utility>
#include <vector>

namespace loom::drawing {
namespace {

class SoftBrushInteraction final : public ToolInteraction {
public:
    SoftBrushInteraction(std::unique_ptr<PixelEdit> edit, const ToolContext& context, const PointerSample& start)
        : m_edit(std::move(edit))
        , m_tip(context.tip)
        , m_ink(context.color)
        , m_opacity(context.options.integer("opacity") / 100.0)
        , m_hardness(context.options.integer("hardness") / 100.0)
        , m_spacing(context.options.integer("spacing") / 100.0)
        , m_roundness(context.options.integer("roundness") / 100.0)
        , m_rotation(Rotation::ofDegrees(context.options.real("rotation")))
        , m_pressureSize(context.options.boolean("pressureSize"))
        , m_pressureOpacity(context.options.boolean("pressureOpacity"))
        , m_map(context.document.state())
        , m_coverage(context.document.size())
        , m_dirty(Rect::fromSize(context.document.size()))
        , m_walker(limitedPosition(start.position), start.pressure, spacingAt(start.pressure))
    {
        dab(m_walker.position(), start.pressure);
        paint();
    }

    void dragged(const PointerSample& sample) override
    {
        m_walker.walk(limitedPosition(sample.position), sample.pressure, [this](PointF position, double pressure) {
            dab(position, pressure);
            return spacingAt(pressure);
        });
        paint();
    }
    void finish() override { m_edit->commit(); }
    void cancel() override { m_edit->cancel(); }

private:
    [[nodiscard]] double sizeAt(double pressure) const
    {
        return std::max(1.0, m_tip.size * (m_pressureSize ? std::clamp(pressure, 0.0, 1.0) : 1.0));
    }
    [[nodiscard]] double spacingAt(double pressure) const { return std::max(0.5, sizeAt(pressure) * m_spacing); }

    /// Raises the stroke's coverage to that of one dab where it is lower.
    void dab(PointF center, double pressure)
    {
        const double strength
            = 255.0 * m_opacity * (m_pressureOpacity ? std::clamp(pressure, 0.0, 1.0) : 1.0);
        // Even a hard tip fades over the one pixel around its edge.
        const double radius = sizeAt(pressure) / 2.0;
        const double outer = radius + 0.5;
        const double inner = m_hardness * std::max(radius - 0.5, 0.0);
        const bool square = m_tip.shape == BrushShape::Square;
        const double reach = std::ceil(square ? outer * std::numbers::sqrt2 : outer);
        const Rect box = Rect::fromEdges(static_cast<int>(std::floor(center.x - reach)),
                                         static_cast<int>(std::floor(center.y - reach)),
                                         static_cast<int>(std::ceil(center.x + reach)),
                                         static_cast<int>(std::ceil(center.y + reach)))
                             .intersected(m_map.clip());
        if (box.isEmpty())
            return;
        m_dab.resize(static_cast<std::size_t>(box.width));
        m_row.resize(m_dab.size());
        for (int y = box.top(); y < box.bottom(); ++y) {
            const double dy = y + 0.5 - center.y;
            for (int x = box.left(); x < box.right(); ++x) {
                const PointF local = m_rotation.applyInverse({x + 0.5 - center.x, dy});
                const double u = std::abs(local.x);
                const double v = std::abs(local.y) / m_roundness;
                const double away = square ? std::max(u, v) : std::sqrt(u * u + v * v);
                const double t = std::clamp((outer - away) / (outer - inner), 0.0, 1.0);
                m_dab[static_cast<std::size_t>(x - box.x)]
                    = static_cast<std::uint8_t>(strength * t * t * (3.0 - 2.0 * t) + 0.5);
            }
            m_map.forSpan(y, box.left(), box.right(), [&](const CanvasMap::Piece& piece) { raise(piece, box.x); });
        }
    }

    void raise(const CanvasMap::Piece& piece, int dabLeft)
    {
        const Rect span{piece.x, piece.y, piece.count, 1};
        m_coverage.readRect(span, m_row.data(), piece.count);
        int first = piece.count;
        int last = -1;
        for (int i = 0; i < piece.count; ++i) {
            const std::uint8_t value = m_dab[static_cast<std::size_t>(piece.worldX + i * piece.worldStep - dabLeft)];
            std::uint8_t& stored = m_row[static_cast<std::size_t>(i)];
            if (value > stored) {
                stored = value;
                first = std::min(first, i);
                last = i;
            }
        }
        if (last >= 0) {
            m_coverage.writeRect(span, m_row.data(), piece.count);
            m_dirty.add(piece.y, piece.x + first, piece.x + last + 1);
        }
    }

    /// Mixes the ink with the original pixels wherever the coverage has grown.
    void paint()
    {
        const Rgba8 solidInk{m_ink.r, m_ink.g, m_ink.b, 255};
        m_dirty.normalize();
        m_dirty.forEach([&](int y, int x0, int x1) {
            const int count = x1 - x0;
            m_covered.resize(static_cast<std::size_t>(count));
            m_mixed.resize(m_covered.size());
            m_coverage.readRect({x0, y, count, 1}, m_covered.data(), count);
            for (int i = 0; i < count; ++i) {
                const auto index = static_cast<std::size_t>(i);
                // Mixing in an opaque ink by its alpha is ordinary source-over.
                m_mixed[index]
                    = mixColors(m_edit->original(x0 + i, y), solidInk, mul255(m_covered[index], m_ink.a));
            }
            m_edit->writeSpan(y, x0, m_mixed.data(), count);
        });
        m_dirty.clear();
        m_edit->flush();
    }

    std::unique_ptr<PixelEdit> m_edit;
    BrushTip m_tip;
    Rgba8 m_ink;
    double m_opacity;
    double m_hardness;
    double m_spacing;
    double m_roundness;
    Rotation m_rotation;
    bool m_pressureSize;
    bool m_pressureOpacity;
    CanvasMap m_map;
    MaskGrid m_coverage; ///< of the whole stroke, per canvas pixel; sparse
    SpanRegion m_dirty;  ///< canvas pixels whose coverage grew since paint()
    StrokeWalker m_walker;
    std::vector<std::uint8_t> m_dab;
    std::vector<std::uint8_t> m_row;
    std::vector<std::uint8_t> m_covered;
    std::vector<Rgba8> m_mixed;
};

} // namespace

ToolDescriptor softBrushTool()
{
    ToolDescriptor tool;
    tool.id = "brush";
    tool.label = "Soft Brush";
    tool.icon = "draw-brush";
    tool.shortcut = "Shift+B";
    tool.hint = "Drag to paint with soft edges. This mixes colours and so adds new ones to the design.";
    tool.group = 10;
    tool.usesTip = true;
    tool.options = {ParamSpec::integer("opacity", "Opacity", 100, 1, 100, " %"),
                    ParamSpec::integer("hardness", "Hardness", 50, 0, 100, " %"),
                    ParamSpec::integer("spacing", "Spacing", 10, 1, 400, " %").withHelp("Distance between dabs, in percent of the size."),
                    ParamSpec::integer("roundness", "Roundness", 100, 5, 100, " %"),
                    ParamSpec::real("rotation", "Rotation", 0.0, -360.0, 360.0, 1, "°"),
                    ParamSpec::boolean("pressureSize", "Pen pressure changes the size", false),
                    ParamSpec::boolean("pressureOpacity", "Pen pressure changes the opacity", false)};
    tool.begin = [](const ToolContext& context, const PointerSample& start) -> std::unique_ptr<ToolInteraction> {
        std::unique_ptr<PixelEdit> edit = beginLayerEdit(context, "Soft Brush");
        if (!edit)
            return nullptr;
        return std::make_unique<SoftBrushInteraction>(std::move(edit), context, start);
    };
    return tool;
}

} // namespace loom::drawing
