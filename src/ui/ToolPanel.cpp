#include "ui/ToolPanel.h"

#include <QButtonGroup>
#include <QCoreApplication>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QRadioButton>
#include <QSignalBlocker>
#include <QSlider>
#include <QSpinBox>
#include <QStackedWidget>
#include <QVBoxLayout>

namespace loom::ui {

QString toolName(ToolId tool)
{
    switch (tool) {
    case ToolId::Pencil: return QCoreApplication::translate("Tools", "Pencil");
    case ToolId::Eraser: return QCoreApplication::translate("Tools", "Eraser");
    case ToolId::ColorPicker: return QCoreApplication::translate("Tools", "Colour Picker");
    case ToolId::Hand: return QCoreApplication::translate("Tools", "Hand");
    }
    return {};
}

ToolPanel::ToolPanel(EditorState& editor, QWidget* parent)
    : QWidget(parent)
    , m_editor(editor)
    , m_title(new QLabel)
    , m_pages(new QStackedWidget)
    , m_hint(new QLabel)
    , m_size(new QSpinBox)
    , m_slider(new QSlider(Qt::Horizontal))
    , m_shape(new QButtonGroup(this))
{
    QFont bold = m_title->font();
    bold.setBold(true);
    m_title->setFont(bold);
    m_hint->setWordWrap(true);
    m_hint->setAlignment(Qt::AlignTop | Qt::AlignLeft);

    m_size->setRange(1, kMaxBrushSize);
    m_size->setSuffix(tr(" px"));
    m_slider->setRange(1, 64); // the spin box reaches the full range
    auto* square = new QRadioButton(tr("Square"));
    auto* round = new QRadioButton(tr("Round"));
    m_shape->addButton(square, static_cast<int>(BrushShape::Square));
    m_shape->addButton(round, static_cast<int>(BrushShape::Round));

    auto* sizeRow = new QHBoxLayout;
    sizeRow->addWidget(m_slider, 1);
    sizeRow->addWidget(m_size);
    auto* shapeRow = new QHBoxLayout;
    shapeRow->addWidget(square);
    shapeRow->addWidget(round);
    shapeRow->addStretch();
    auto* tipPage = new QWidget;
    auto* form = new QFormLayout(tipPage);
    form->setContentsMargins(0, 0, 0, 0);
    form->addRow(tr("Size:"), sizeRow);
    form->addRow(tr("Shape:"), shapeRow);
    m_pages->addWidget(tipPage);
    m_pages->addWidget(m_hint);

    auto* layout = new QVBoxLayout(this);
    layout->addWidget(m_title);
    layout->addWidget(m_pages);
    layout->addStretch();

    const auto setSize = [this](int size) {
        BrushTip tip = m_editor.toolSettings().tip;
        tip.size = size;
        m_editor.setBrushTip(tip);
    };
    connect(m_size, &QSpinBox::valueChanged, this, setSize);
    connect(m_slider, &QSlider::valueChanged, this, setSize);
    connect(m_shape, &QButtonGroup::idClicked, this, [this](int id) {
        BrushTip tip = m_editor.toolSettings().tip;
        tip.shape = static_cast<BrushShape>(id);
        m_editor.setBrushTip(tip);
    });
    connect(&editor, &EditorState::toolChanged, this, &ToolPanel::showTool);
    connect(&editor, &EditorState::brushTipChanged, this, &ToolPanel::showTip);
    showTool(editor.tool());
    showTip(editor.toolSettings().tip);
}

void ToolPanel::showTool(ToolId tool)
{
    m_title->setText(toolName(tool));
    m_pages->setCurrentIndex(usesBrushTip(tool) ? 0 : 1);
    if (tool == ToolId::ColorPicker)
        m_hint->setText(tr("Click or drag on the design to take a colour from it."));
    else if (tool == ToolId::Hand)
        m_hint->setText(tr("Drag to move the view. With any tool, hold Space or use the middle mouse button."));
}

void ToolPanel::showTip(BrushTip tip)
{
    const QSignalBlocker blockSize(m_size);
    const QSignalBlocker blockSlider(m_slider);
    m_size->setValue(tip.size);
    m_slider->setValue(tip.size);
    m_shape->button(static_cast<int>(tip.shape))->setChecked(true);
}

} // namespace loom::ui
