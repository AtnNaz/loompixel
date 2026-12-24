#pragma once

#include "rendering/ViewStyle.h"
#include "tools/Tool.h"

#include <QObject>

#include <map>
#include <string>

namespace loom {

/// Editing state shared by all open documents: the tools, their settings, the
/// current colour, motif and pattern, and how canvases are drawn.
class EditorState final : public QObject {
    Q_OBJECT

public:
    explicit EditorState(QObject* parent = nullptr);

    [[nodiscard]] ToolRegistry& tools() { return m_tools; }
    [[nodiscard]] const ToolRegistry& tools() const { return m_tools; }
    [[nodiscard]] const ToolDescriptor& tool() const { return *m_tools.find(m_tool); }
    [[nodiscard]] Rgba8 color() const { return m_color; }
    [[nodiscard]] BrushTip brushTip() const { return m_tip; }
    /// Always complete and valid for the tool's descriptor.
    [[nodiscard]] ParamSet toolOptions(const std::string& tool) const;
    [[nodiscard]] PixelImagePtr motif() const { return m_motif; }
    [[nodiscard]] PixelImagePtr pattern() const { return m_pattern; }
    [[nodiscard]] const ViewStyle& viewStyle() const { return m_viewStyle; }
    [[nodiscard]] bool gpuEnabled() const { return m_gpuEnabled; }

    void setTool(const std::string& id); ///< ignores unknown ids
    void setColor(Rgba8 color);
    void setBrushTip(BrushTip tip);
    void setToolOptions(const std::string& tool, const ParamSet& options); ///< ignores invalid values
    void setMotif(PixelImagePtr motif);
    void setPattern(PixelImagePtr pattern);
    void setViewStyle(const ViewStyle& style);
    void setGpuEnabled(bool enabled);

Q_SIGNALS:
    void toolChanged();
    void colorChanged(loom::Rgba8 color);
    void brushTipChanged(loom::BrushTip tip);
    void toolOptionsChanged();
    void motifChanged();
    void patternChanged();
    void viewStyleChanged();
    void gpuEnabledChanged(bool enabled);

private:
    ToolRegistry m_tools;
    std::string m_tool = "pencil";
    Rgba8 m_color = kBlack;
    BrushTip m_tip;
    std::map<std::string, ParamSet> m_options;
    PixelImagePtr m_motif;
    PixelImagePtr m_pattern;
    ViewStyle m_viewStyle;
    bool m_gpuEnabled = true;
};

} // namespace loom
