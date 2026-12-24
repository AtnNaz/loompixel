#include "motifs/MotifTool.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <utility>
#include <vector>

namespace loom {
namespace {

constexpr const char* kUndoName = "Place Motif";
/// Motifs with a more complicated outline are shown by their box.
constexpr std::size_t kMaxOutlineLines = 3000;
constexpr std::int64_t kMaxOutlineArea = 1024 * 1024;

int gridSpacingOf(const ParamSet& options) { return options.boolean("snap") ? options.integer("spacing") : 0; }

void paint(PixelEdit& edit, const TransformedMotif& motif, Point origin, MotifBlend blend, const Rect& reachable)
{
    const Rect box = Rect{origin.x, origin.y, motif.size().width, motif.size().height}.intersected(reachable);
    std::vector<Rgba8> run;
    for (int y = box.top(); y < box.bottom(); ++y) {
        const auto write = [&](int end) {
            if (!run.empty())
                edit.writeSpan(y, end - static_cast<int>(run.size()), run.data(), static_cast<int>(run.size()));
            run.clear();
        };
        for (int x = box.left(); x < box.right(); ++x) {
            const std::optional<Rgba8> color = motif.sample(x - origin.x, y - origin.y);
            if (!color || (blend == MotifBlend::Over && color->a == 0))
                write(x);
            else if (blend == MotifBlend::Replace || color->a == 255)
                run.push_back(*color);
            else // moving towards the opaque colour by its alpha is "over"
                run.push_back(mixColors(edit.original(x, y), {color->r, color->g, color->b, 255}, color->a));
        }
        write(box.right());
    }
}

/// Lines between visible and invisible pixels; empty when there are too many.
std::vector<ToolOverlay::Path> outlineOf(const TransformedMotif& motif)
{
    const Size size = motif.size();
    if (size.area() > kMaxOutlineArea)
        return {};
    std::vector<std::uint8_t> visible(static_cast<std::size_t>(size.area()));
    for (int y = 0; y < size.height; ++y) {
        for (int x = 0; x < size.width; ++x) {
            visible[static_cast<std::size_t>(y) * static_cast<std::size_t>(size.width) + static_cast<std::size_t>(x)]
                = motif.sample(x, y).value_or(kTransparent).a != 0;
        }
    }
    const auto at = [&](int x, int y) {
        return x >= 0 && y >= 0 && x < size.width && y < size.height
            && visible[static_cast<std::size_t>(y) * static_cast<std::size_t>(size.width) + static_cast<std::size_t>(x)];
    };
    std::vector<ToolOverlay::Path> lines;
    // Along one grid line, `differs(i)` tells whether step i is an edge.
    const auto trace = [&lines](int length, const auto& differs, const auto& point) {
        for (int i = 0; i < length; ++i) {
            if (!differs(i))
                continue;
            const int start = i;
            while (i < length && differs(i))
                ++i;
            lines.push_back({{point(start), point(i)}});
        }
        return lines.size() <= kMaxOutlineLines;
    };
    for (int y = 0; y <= size.height; ++y) {
        if (!trace(size.width, [&](int x) { return at(x, y) != at(x, y - 1); },
                   [y](int x) { return PointF{double(x), double(y)}; }))
            return {};
    }
    for (int x = 0; x <= size.width; ++x) {
        if (!trace(size.height, [&](int y) { return at(x, y) != at(x - 1, y); },
                   [x](int y) { return PointF{double(x), double(y)}; }))
            return {};
    }
    return lines;
}

/// Goes on from one placement to the next, so that the outline can follow the
/// pointer between them.
class MotifInteraction final : public ToolInteraction {
public:
    MotifInteraction(ToolContext context, MotifReferenceLookup reference)
        : m_context(std::move(context))
        , m_reference(std::move(reference))
        , m_motif(m_context.motif, motifTransformFrom(m_context.options))
    {
        if (motifBlendFrom(m_context.options) == MotifBlend::Over)
            m_ghost = outlineOf(m_motif);
        if (m_ghost.empty())
            m_ghost.push_back({m_motif.corners(), true, true});
    }

    void pressed(const PointerSample& sample) override
    {
        m_pointer = sample.pixel();
        m_isPressed = true;
    }
    void dragged(const PointerSample& sample) override { m_pointer = sample.pixel(); }
    void hovered(const PointerSample& sample) override { m_pointer = sample.pixel(); }
    bool released(const PointerSample& sample) override
    {
        m_pointer = sample.pixel();
        finish();
        return false;
    }
    void finish() override
    {
        if (std::exchange(m_isPressed, false) && m_pointer)
            placeMotif(m_context, *m_pointer, m_reference);
    }
    void cancel() override {}

    [[nodiscard]] ToolOverlay overlay() const override
    {
        ToolOverlay overlay;
        if (!m_pointer)
            return overlay;
        const Point origin = motifOrigin(m_motif.size(), *m_pointer, gridSpacingOf(m_context.options));
        overlay.paths = m_ghost;
        for (ToolOverlay::Path& path : overlay.paths) {
            for (PointF& point : path.points)
                point = {point.x + origin.x, point.y + origin.y};
        }
        return overlay;
    }

private:
    ToolContext m_context;
    MotifReferenceLookup m_reference;
    TransformedMotif m_motif;
    std::vector<ToolOverlay::Path> m_ghost; ///< relative to the motif's corner
    std::optional<Point> m_pointer;
    bool m_isPressed = false;
};

} // namespace

ParamSpec motifBlendParameter()
{
    return ParamSpec::choice("blend", "Transparent parts", "over",
                             {{"over", "Keep the design"}, {"replace", "Erase the design"}});
}

MotifBlend motifBlendFrom(const ParamSet& values)
{
    return values.text("blend") == "replace" ? MotifBlend::Replace : MotifBlend::Over;
}

Point motifOrigin(Size motif, Point pointer, int gridSpacing)
{
    const auto along = [gridSpacing](int position, int length) {
        const int corner = position - length / 2;
        return gridSpacing > 0 ? floorDiv(corner + gridSpacing / 2, gridSpacing) * gridSpacing : corner;
    };
    return {along(pointer.x, motif.width), along(pointer.y, motif.height)};
}

bool placeMotif(const ToolContext& context, Point pointer, const MotifReferenceLookup& reference)
{
    if (!context.motif || context.motif->isEmpty()) {
        if (context.refused)
            context.refused(ToolRefusal::NoMotif);
        return false;
    }
    const TransformedMotif motif(context.motif, motifTransformFrom(context.options));
    const Point origin = motifOrigin(motif.size(), pointer, gridSpacingOf(context.options));
    const MotifBlend blend = motifBlendFrom(context.options);
    const DocumentState& state = context.document.state();
    const Rect everything{origin.x, origin.y, motif.size().width, motif.size().height};
    const Rect reachable = state.rapport.drawAcross ? everything : Rect::fromSize(state.size);

    const std::optional<MotifReference> used = reference ? reference(context.motif) : std::nullopt;
    const bool known = !used || std::any_of(state.motifs.begin(), state.motifs.end(), [&](const MotifReference& m) {
        return m.id == used->id;
    });
    if (known) {
        const std::unique_ptr<PixelEdit> edit = beginLayerEdit(context, kUndoName);
        if (!edit)
            return false;
        paint(*edit, motif, origin, blend, reachable);
        return edit->commit();
    }
    // The first use also adds a reference. Drawing on a copy and applying it as
    // a whole makes both one undo step.
    Document copy(context.document.snapshot());
    copy.setProtectedColors(context.document.protectedColors());
    const ToolContext onCopy{copy,
                             context.color,
                             context.tip,
                             context.options,
                             context.motif,
                             context.pattern,
                             context.devicePixelsPerPixel,
                             context.colorPicked,
                             context.refused,
                             context.overlayChanged};
    {
        const std::unique_ptr<PixelEdit> edit = beginLayerEdit(onCopy, kUndoName);
        if (!edit)
            return false;
        paint(*edit, motif, origin, blend, reachable);
        if (!edit->commit())
            return false;
    }
    DocumentState next = copy.snapshot();
    next.motifs.push_back(*used);
    return context.document.apply(std::move(next), kUndoName);
}

void registerMotifTools(ToolRegistry& registry, MotifReferenceLookup reference)
{
    ToolDescriptor tool;
    tool.id = "motif";
    tool.label = "Motif";
    tool.icon = "motif";
    tool.shortcut = "O";
    tool.hint = "Click to place the motif that is chosen in the Motifs panel.";
    tool.group = 70;
    tool.options = motifTransformParameters();
    tool.options.push_back(motifBlendParameter());
    tool.options.push_back(ParamSpec::boolean("snap", "Snap to grid", false)
                               .withHelp("Puts the top left corner of the motif on the nearest grid line."));
    tool.options.push_back(ParamSpec::integer("spacing", "Grid spacing", 10, 1, kMaxCanvasDimension, " px"));
    tool.begin = [reference](ToolContext context, const PointerSample& start) -> std::unique_ptr<ToolInteraction> {
        if (!context.motif || context.motif->isEmpty()) {
            if (context.refused)
                context.refused(ToolRefusal::NoMotif);
            return nullptr;
        }
        auto interaction = std::make_unique<MotifInteraction>(std::move(context), reference);
        interaction->pressed(start);
        return interaction;
    };
    tool.activate = [reference](ToolContext context) -> std::unique_ptr<ToolInteraction> {
        if (!context.motif || context.motif->isEmpty())
            return nullptr;
        return std::make_unique<MotifInteraction>(std::move(context), reference);
    };
    registry.add(std::move(tool));
}

} // namespace loom
