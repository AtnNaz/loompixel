#include "brushes/MotifBrush.h"

#include "brushes/StrokeWalker.h"
#include "curves/CanvasMap.h"
#include "curves/Curve.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <numbers>
#include <optional>
#include <utility>
#include <vector>

namespace loom::drawing {
namespace {

/// SplitMix64. The standard library's distributions differ between compilers;
/// a seed has to give the same design everywhere.
class RandomSequence {
public:
    explicit RandomSequence(std::uint64_t seed) : m_state(seed) {}
    /// Evenly distributed in [-1, 1).
    double next()
    {
        m_state += 0x9E3779B97F4A7C15ULL;
        std::uint64_t z = m_state;
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
        z ^= z >> 31;
        return static_cast<double>(z >> 11) / 4503599627370496.0 - 1.0; // 2^52
    }

private:
    std::uint64_t m_state;
};

/// Takes motif pixels as they are (nearest neighbour), so it adds no new colours.
class MotifBrushInteraction final : public ToolInteraction {
public:
    MotifBrushInteraction(std::unique_ptr<PixelEdit> edit, const ToolContext& context, const PointerSample& start)
        : m_edit(std::move(edit))
        , m_motif(context.motif)
        , m_clip(CanvasMap(context.document.state()).clip())
        , m_scale(std::min(context.options.real("scale") / 100.0,
                           double{kMaxCanvasDimension} / std::max(m_motif->size.width, m_motif->size.height)))
        , m_angle(context.options.real("rotation"))
        , m_follows(context.options.boolean("follow"))
        , m_jitterPosition(context.options.integer("jitterPosition") / 100.0)
        , m_jitterRotation(context.options.integer("jitterRotation"))
        , m_jitterScale(context.options.integer("jitterScale") / 100.0)
        , m_random(static_cast<std::uint64_t>(context.options.integer("seed")))
        , m_size(std::max(m_motif->size.width, m_motif->size.height) * m_scale)
        , m_spacing(std::max(1.0, m_size * context.options.integer("spacing") / 100.0))
        , m_walker(limitedPosition(start.position), 1.0, m_spacing)
        , m_trail(m_walker.position())
    {
        // When following the stroke, the first motif waits for a direction.
        if (!m_follows) {
            m_started = true;
            place(m_walker.position());
            m_edit->flush();
        }
    }

    void dragged(const PointerSample& sample) override
    {
        const PointF target = limitedPosition(sample.position);
        if (!m_started) {
            if (distance(m_walker.position(), target) < 2.0)
                return;
            m_started = true;
            turnTowards(target);
            place(m_walker.position());
        }
        m_walker.walk(target, 1.0, [this](PointF position, double) {
            turnTowards(position);
            place(position);
            return m_spacing;
        });
        turnTowards(target);
        m_edit->flush();
    }
    void finish() override
    {
        if (!m_started)
            place(m_walker.position());
        m_edit->commit();
    }
    void cancel() override { m_edit->cancel(); }

    /// The motif's outline at the pointer.
    [[nodiscard]] ToolOverlay overlay() const override
    {
        const Placement now = placement(m_walker.position(), m_angle + m_direction, m_scale);
        const double x = m_motif->size.width * m_scale / 2.0;
        const double y = m_motif->size.height * m_scale / 2.0;
        ToolOverlay::Path outline{{}, true, true};
        for (const PointF corner : {PointF{-x, -y}, PointF{x, -y}, PointF{x, y}, PointF{-x, y}}) {
            const PointF turned = now.rotation.apply(corner);
            outline.points.push_back({now.center.x + turned.x, now.center.y + turned.y});
        }
        ToolOverlay overlay;
        overlay.paths.push_back(std::move(outline));
        return overlay;
    }

private:
    struct Placement {
        PointF center;
        Rotation rotation;
        double halfWidth = 0.0; ///< of the upright box around the turned motif
        double halfHeight = 0.0;
    };

    /// Single pointer events point in all directions. Pulling a point along
    /// behind the pointer, as on a short rope, gives a steady direction.
    void turnTowards(PointF position)
    {
        if (!m_follows)
            return;
        const double away = distance(m_trail, position);
        if (away < 1e-6)
            return;
        const PointF ahead{(position.x - m_trail.x) / away, (position.y - m_trail.y) / away};
        m_direction = std::atan2(ahead.y, ahead.x) * 180.0 / std::numbers::pi;
        const double rope = std::clamp(m_size / 4.0, 2.0, 24.0);
        if (away > rope)
            m_trail = {position.x - ahead.x * rope, position.y - ahead.y * rope};
    }

    [[nodiscard]] Placement placement(PointF center, double angle, double scale) const
    {
        Placement result;
        result.rotation = Rotation::ofDegrees(angle);
        const double width = m_motif->size.width * scale;
        const double height = m_motif->size.height * scale;
        const double c = std::abs(result.rotation.cosine);
        const double s = std::abs(result.rotation.sine);
        result.halfWidth = (width * c + height * s) / 2.0;
        result.halfHeight = (width * s + height * c) / 2.0;
        // The box starts on a pixel corner, so equal motifs get equal pixels.
        // Even sizes reach further to the upper left, as with a brush tip.
        const auto toCorner = [](double v) { return std::ceil(v - 0.5); };
        result.center = {toCorner(center.x - result.halfWidth) + result.halfWidth,
                         toCorner(center.y - result.halfHeight) + result.halfHeight};
        return result;
    }

    void place(PointF position)
    {
        // Always four numbers per motif: switching one kind of variation on
        // must not change the others.
        const double byX = m_random.next();
        const double byY = m_random.next();
        const double byAngle = m_random.next();
        const double byScale = m_random.next();
        const double scale = m_scale * std::max(0.01, 1.0 + byScale * m_jitterScale);
        draw(placement({position.x + byX * m_jitterPosition * m_size, position.y + byY * m_jitterPosition * m_size},
                       m_angle + m_direction + byAngle * m_jitterRotation, scale),
             scale);
    }

    void draw(const Placement& at, double scale)
    {
        const Rect box = Rect::fromEdges(static_cast<int>(std::floor(at.center.x - at.halfWidth)),
                                         static_cast<int>(std::floor(at.center.y - at.halfHeight)),
                                         static_cast<int>(std::ceil(at.center.x + at.halfWidth)),
                                         static_cast<int>(std::ceil(at.center.y + at.halfHeight)))
                             .intersected(m_clip);
        const double middleX = m_motif->size.width / 2.0;
        const double middleY = m_motif->size.height / 2.0;
        const auto inside = [](double v, int size) { return v >= 0.0 && v < size; };
        m_colors.resize(static_cast<std::size_t>(std::max(box.width, 0)));
        for (int y = box.top(); y < box.bottom(); ++y) {
            int from = box.left(); // start of the current run of visible pixels
            const auto write = [&](int to) {
                if (to > from)
                    m_edit->writeSpan(y, from, m_colors.data() + (from - box.x), to - from);
                from = to + 1;
            };
            for (int x = box.left(); x < box.right(); ++x) {
                const PointF local = at.rotation.applyInverse({x + 0.5 - at.center.x, y + 0.5 - at.center.y});
                const double u = local.x / scale + middleX;
                const double v = local.y / scale + middleY;
                Rgba8 color;
                if (inside(u, m_motif->size.width) && inside(v, m_motif->size.height))
                    color = m_motif->row(static_cast<int>(v))[static_cast<int>(u)];
                if (color.a == 0)
                    write(x);
                else
                    m_colors[static_cast<std::size_t>(x - box.x)] = color;
            }
            write(box.right());
        }
    }

    std::unique_ptr<PixelEdit> m_edit;
    PixelImagePtr m_motif;
    Rect m_clip;
    double m_scale;
    double m_angle;
    bool m_follows;
    double m_jitterPosition;
    double m_jitterRotation;
    double m_jitterScale;
    RandomSequence m_random;
    double m_size; ///< longer side as drawn, without variation
    double m_spacing;
    StrokeWalker m_walker;
    PointF m_trail;
    double m_direction = 0.0; ///< degrees; 0 is to the right
    bool m_started = false;
    std::vector<Rgba8> m_colors;
};

} // namespace

ToolDescriptor motifBrushTool()
{
    ToolDescriptor tool;
    tool.id = "motif-brush";
    tool.label = "Motif Brush";
    tool.icon = "draw-motif-brush";
    tool.hint = "Drag to place the current motif at even distances along the stroke.";
    tool.group = 10;
    tool.options
        = {ParamSpec::integer("spacing", "Spacing", 120, 5, 2000, " %")
               .withHelp("Distance between the centres, in percent of the motif's longer side."),
           ParamSpec::real("scale", "Scale", 100.0, 5.0, 3200.0, 1, " %"),
           ParamSpec::real("rotation", "Rotation", 0.0, -360.0, 360.0, 1, "°"),
           ParamSpec::boolean("follow", "Turn with the stroke", false),
           ParamSpec::integer("jitterPosition", "Vary position", 0, 0, 200, " %"),
           ParamSpec::integer("jitterRotation", "Vary rotation", 0, 0, 180, "°"),
           ParamSpec::integer("jitterScale", "Vary scale", 0, 0, 90, " %"),
           ParamSpec::integer("seed", "Seed", 1, 0, 999999)
               .withHelp("The same number always gives the same variation.")};
    tool.begin = [](const ToolContext& context, const PointerSample& start) -> std::unique_ptr<ToolInteraction> {
        if (!context.motif || context.motif->isEmpty()) {
            if (context.refused)
                context.refused(ToolRefusal::NoMotif);
            return nullptr;
        }
        std::unique_ptr<PixelEdit> edit = beginLayerEdit(context, "Motif Brush");
        if (!edit)
            return nullptr;
        return std::make_unique<MotifBrushInteraction>(std::move(edit), context, start);
    };
    return tool;
}

} // namespace loom::drawing
