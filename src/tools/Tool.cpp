#include "tools/Tool.h"

#include <cstdlib>

namespace loom {
namespace {

/// Hard-edged stroke: replaces pixels with exactly `ink`, without blending, so
/// drawing never introduces colours that are not in the design.
class FreehandInteraction final : public ToolInteraction {
public:
    FreehandInteraction(std::unique_ptr<PixelEdit> edit, BrushTip tip, Rgba8 ink, Point start)
        : m_edit(std::move(edit)), m_stamp(tip), m_ink(ink), m_last(start)
    {
        stampAt(start);
        m_edit->flush();
    }

    void moveTo(Point target) override
    {
        if (target == m_last)
            return;
        // Bresenham, skipping the start pixel, which is already stamped.
        const int dx = std::abs(target.x - m_last.x);
        const int dy = -std::abs(target.y - m_last.y);
        const int stepX = m_last.x < target.x ? 1 : -1;
        const int stepY = m_last.y < target.y ? 1 : -1;
        int error = dx + dy;
        Point p = m_last;
        while (p != target) {
            const int doubled = 2 * error;
            if (doubled >= dy) {
                error += dy;
                p.x += stepX;
            }
            if (doubled <= dx) {
                error += dx;
                p.y += stepY;
            }
            stampAt(p);
        }
        m_last = target;
        m_edit->flush();
    }

    void finish() override { m_edit->commit(); }
    void cancel() override { m_edit->cancel(); }

private:
    void stampAt(Point p)
    {
        for (const BrushStamp::Run& run : m_stamp.runs())
            m_edit->fillSpan(p.y + run.y, p.x + run.x0, p.x + run.x1, m_ink);
    }

    std::unique_ptr<PixelEdit> m_edit;
    BrushStamp m_stamp;
    Rgba8 m_ink;
    Point m_last;
};

class PickerInteraction final : public ToolInteraction {
public:
    PickerInteraction(ToolContext context, Point start) : m_context(std::move(context)) { moveTo(start); }
    void moveTo(Point pixel) override
    {
        const std::optional<Rgba8> color = pickColor(m_context.document.state(), pixel);
        if (color && m_context.colorPicked)
            m_context.colorPicked(*color);
    }
    void finish() override {}
    void cancel() override {}

private:
    ToolContext m_context;
};

std::unique_ptr<ToolInteraction> beginStroke(const ToolContext& context, Point pixel, Rgba8 ink, const char* name)
{
    const Layer* layer = context.document.activeLayer();
    std::optional<ToolRefusal> refusal;
    if (!layer)
        refusal = ToolRefusal::NoLayer;
    else if (!layer->visible)
        refusal = ToolRefusal::LayerHidden;
    else if (layer->locked)
        refusal = ToolRefusal::LayerLocked;
    if (refusal) {
        if (context.refused)
            context.refused(*refusal);
        return nullptr;
    }
    std::unique_ptr<PixelEdit> edit = context.document.beginPixelEdit(layer->id, name);
    if (!edit)
        return nullptr;
    return std::make_unique<FreehandInteraction>(std::move(edit), context.settings.tip, ink, pixel);
}

} // namespace

std::unique_ptr<ToolInteraction> beginInteraction(ToolId tool, ToolContext context, Point pixel)
{
    switch (tool) {
    case ToolId::Pencil: return beginStroke(context, pixel, context.settings.color, "Pencil");
    case ToolId::Eraser: return beginStroke(context, pixel, kTransparent, "Eraser");
    case ToolId::ColorPicker: return std::make_unique<PickerInteraction>(std::move(context), pixel);
    case ToolId::Hand: return nullptr;
    }
    return nullptr;
}

std::optional<Rgba8> pickColor(const DocumentState& state, Point pixel)
{
    if (!Rect::fromSize(state.size).contains(pixel))
        return std::nullopt;
    for (auto layer = state.layers.rbegin(); layer != state.layers.rend(); ++layer) {
        if (!layer->visible || layer->opacity <= 0.0F)
            continue;
        const Rgba8 color = layer->pixels.pixel(pixel.x, pixel.y);
        if (color.a != 0)
            return color;
    }
    return std::nullopt;
}

} // namespace loom
