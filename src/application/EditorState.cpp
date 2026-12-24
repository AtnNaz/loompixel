#include "application/EditorState.h"

#include <algorithm>

namespace loom {

EditorState::EditorState(QObject* parent) : QObject(parent) { registerBasicTools(m_tools); }

ParamSet EditorState::toolOptions(const std::string& tool) const
{
    if (const auto it = m_options.find(tool); it != m_options.end())
        return it->second;
    const ToolDescriptor* descriptor = m_tools.find(tool);
    return descriptor ? defaultParameters(descriptor->options) : ParamSet{};
}

void EditorState::setTool(const std::string& id)
{
    if (id == m_tool || !m_tools.find(id))
        return;
    m_tool = id;
    Q_EMIT toolChanged();
}

void EditorState::setColor(Rgba8 color)
{
    if (color == m_color)
        return;
    m_color = color;
    Q_EMIT colorChanged(color);
}

void EditorState::setBrushTip(BrushTip tip)
{
    tip.size = std::clamp(tip.size, 1, kMaxBrushSize);
    if (tip == m_tip)
        return;
    m_tip = tip;
    Q_EMIT brushTipChanged(tip);
}

void EditorState::setToolOptions(const std::string& tool, const ParamSet& options)
{
    const ToolDescriptor* descriptor = m_tools.find(tool);
    if (!descriptor)
        return;
    Result<ParamSet> valid = validate(descriptor->options, options);
    if (!valid || valid.value() == toolOptions(tool))
        return;
    m_options[tool] = std::move(valid).value();
    Q_EMIT toolOptionsChanged();
}

void EditorState::setMotif(PixelImagePtr motif)
{
    m_motif = std::move(motif);
    Q_EMIT motifChanged();
}

void EditorState::setPattern(PixelImagePtr pattern)
{
    m_pattern = std::move(pattern);
    Q_EMIT patternChanged();
}

void EditorState::setViewStyle(const ViewStyle& style)
{
    if (style == m_viewStyle)
        return;
    m_viewStyle = style;
    Q_EMIT viewStyleChanged();
}

void EditorState::setGpuEnabled(bool enabled)
{
    if (enabled == m_gpuEnabled)
        return;
    m_gpuEnabled = enabled;
    Q_EMIT gpuEnabledChanged(enabled);
}

} // namespace loom
