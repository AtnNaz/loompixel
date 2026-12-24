#pragma once

#include "rendering/ViewStyle.h"
#include "tools/Tool.h"

#include <QObject>

namespace loom {

/// Editing state shared by all open documents: the current tool, its settings,
/// and how canvases are drawn.
class EditorState final : public QObject {
    Q_OBJECT

public:
    using QObject::QObject;

    [[nodiscard]] ToolId tool() const { return m_tool; }
    [[nodiscard]] const ToolSettings& toolSettings() const { return m_settings; }
    [[nodiscard]] const ViewStyle& viewStyle() const { return m_viewStyle; }
    [[nodiscard]] bool gpuEnabled() const { return m_gpuEnabled; }

    void setTool(ToolId tool);
    void setColor(Rgba8 color);
    void setBrushTip(BrushTip tip);
    void setViewStyle(const ViewStyle& style);
    void setGpuEnabled(bool enabled);

Q_SIGNALS:
    void toolChanged(loom::ToolId tool);
    void colorChanged(loom::Rgba8 color);
    void brushTipChanged(loom::BrushTip tip);
    void viewStyleChanged();
    void gpuEnabledChanged(bool enabled);

private:
    ToolId m_tool = ToolId::Pencil;
    ToolSettings m_settings;
    ViewStyle m_viewStyle;
    bool m_gpuEnabled = true;
};

} // namespace loom
