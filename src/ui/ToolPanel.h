#pragma once

#include "application/EditorState.h"

#include <QWidget>

class QButtonGroup;
class QLabel;
class QSlider;
class QSpinBox;
class QStackedWidget;

namespace loom::ui {

/// Settings of the current tool.
class ToolPanel final : public QWidget {
    Q_OBJECT

public:
    explicit ToolPanel(EditorState& editor, QWidget* parent = nullptr);

private:
    void showTool(ToolId tool);
    void showTip(BrushTip tip);

    EditorState& m_editor;
    QLabel* m_title;
    QStackedWidget* m_pages;
    QLabel* m_hint;
    QSpinBox* m_size;
    QSlider* m_slider;
    QButtonGroup* m_shape;
};

[[nodiscard]] QString toolName(ToolId tool);

} // namespace loom::ui
