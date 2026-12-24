#include "application/EditorState.h"

#include <algorithm>

namespace loom {

void EditorState::setTool(ToolId tool)
{
    if (tool == m_tool)
        return;
    m_tool = tool;
    Q_EMIT toolChanged(tool);
}

void EditorState::setColor(Rgba8 color)
{
    if (color == m_settings.color)
        return;
    m_settings.color = color;
    Q_EMIT colorChanged(color);
}

void EditorState::setBrushTip(BrushTip tip)
{
    tip.size = std::clamp(tip.size, 1, kMaxBrushSize);
    if (tip == m_settings.tip)
        return;
    m_settings.tip = tip;
    Q_EMIT brushTipChanged(tip);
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
