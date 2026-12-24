#include "tools/Tool.h"

#include <algorithm>
#include <cassert>
#include <cmath>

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

    void dragged(const PointerSample& sample) override
    {
        const Point target = sample.pixel();
        traceLine(m_last, target, [this](Point p) { stampAt(p); });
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
    PickerInteraction(ToolContext context, const PointerSample& start) : m_context(std::move(context)) { dragged(start); }
    void dragged(const PointerSample& sample) override
    {
        // In the repeat preview, the copies stand for the design.
        const DocumentState& state = m_context.document.state();
        const RapportLayout layout(state.rapport, state.size);
        Point pixel = sample.pixel();
        if (layout.extent().contains(pixel))
            pixel = layout.locate(pixel).pixel;
        const std::optional<Rgba8> color = pickColor(state, pixel);
        if (color && m_context.colorPicked)
            m_context.colorPicked(*color);
    }
    void finish() override {}
    void cancel() override {}

private:
    ToolContext m_context;
};

} // namespace

Point PointerSample::pixel() const
{
    const auto toInt = [](double v) { return static_cast<int>(std::floor(std::clamp(v, -1e9, 1e9))); };
    return {toInt(position.x), toInt(position.y)};
}

void ToolRegistry::add(ToolDescriptor tool)
{
    assert(!find(tool.id));
    m_tools.push_back(std::move(tool));
}

const ToolDescriptor* ToolRegistry::find(const std::string& id) const
{
    const auto it = std::find_if(m_tools.begin(), m_tools.end(), [&](const ToolDescriptor& t) { return t.id == id; });
    return it == m_tools.end() ? nullptr : &*it;
}

std::unique_ptr<PixelEdit> beginLayerEdit(const ToolContext& context, const std::string& undoName)
{
    const DocumentState& state = context.document.state();
    const Layer* layer = context.document.activeLayer();
    std::optional<ToolRefusal> refusal;
    if (!layer)
        refusal = ToolRefusal::NoLayer;
    else if (!state.isVisible(*layer))
        refusal = ToolRefusal::LayerHidden;
    else if (state.isLocked(*layer))
        refusal = ToolRefusal::LayerLocked;
    if (refusal) {
        if (context.refused)
            context.refused(*refusal);
        return nullptr;
    }
    return context.document.beginPixelEdit(layer->id, undoName);
}

void registerBasicTools(ToolRegistry& registry)
{
    const auto stroke = [](const char* name, bool erase) {
        return [name, erase](const ToolContext& context, const PointerSample& start) -> std::unique_ptr<ToolInteraction> {
            std::unique_ptr<PixelEdit> edit = beginLayerEdit(context, name);
            if (!edit)
                return nullptr;
            return std::make_unique<FreehandInteraction>(std::move(edit), context.tip,
                                                         erase ? kTransparent : context.color, start.pixel());
        };
    };
    ToolDescriptor pencil;
    pencil.id = "pencil";
    pencil.label = "Pencil";
    pencil.icon = "pencil";
    pencil.shortcut = "B";
    pencil.hint = "Drag to draw hard-edged pixels in the drawing colour.";
    pencil.usesTip = true;
    pencil.begin = stroke("Pencil", false);
    registry.add(std::move(pencil));

    ToolDescriptor eraser;
    eraser.id = "eraser";
    eraser.label = "Eraser";
    eraser.icon = "eraser";
    eraser.shortcut = "E";
    eraser.hint = "Drag to make pixels of the current layer transparent.";
    eraser.usesTip = true;
    eraser.begin = stroke("Eraser", true);
    registry.add(std::move(eraser));

    ToolDescriptor picker;
    picker.id = "picker";
    picker.label = "Colour Picker";
    picker.icon = "picker";
    picker.shortcut = "I";
    picker.hint = "Click or drag on the design to take a colour from it.";
    picker.group = 90;
    picker.begin = [](ToolContext context, const PointerSample& start) -> std::unique_ptr<ToolInteraction> {
        return std::make_unique<PickerInteraction>(std::move(context), start);
    };
    registry.add(std::move(picker));

    ToolDescriptor hand;
    hand.id = "hand";
    hand.label = "Hand";
    hand.icon = "hand";
    hand.shortcut = "H";
    hand.hint = "Drag to move the view. With any tool, hold Space or use the middle mouse button.";
    hand.group = 99;
    registry.add(std::move(hand));
}

std::optional<Rgba8> pickColor(const DocumentState& state, Point pixel)
{
    if (!Rect::fromSize(state.size).contains(pixel))
        return std::nullopt;
    for (auto layer = state.layers.rbegin(); layer != state.layers.rend(); ++layer) {
        if (!state.isVisible(*layer) || state.effectiveOpacity(*layer) <= 0.0F)
            continue;
        const Rgba8 color = layer->pixels.pixel(pixel.x, pixel.y);
        if (color.a != 0)
            return color;
    }
    return std::nullopt;
}

} // namespace loom
