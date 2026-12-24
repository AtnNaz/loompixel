#pragma once

#include "application/EditorState.h"

#include <QWidget>

class QButtonGroup;
class QLabel;
class QSlider;
class QSpinBox;

namespace loom::ui {

class ParamForm;

/// Settings of the current tool.
class ToolPanel final : public QWidget {
    Q_OBJECT

public:
    explicit ToolPanel(EditorState& editor, QWidget* parent = nullptr);

private:
    void showTool();
    void showTip(BrushTip tip);

    EditorState& m_editor;
    QLabel* m_title;
    QWidget* m_tipBox;
    ParamForm* m_options;
    QLabel* m_hint;
    QSpinBox* m_size;
    QSlider* m_slider;
    QButtonGroup* m_shape;
};

} // namespace loom::ui
