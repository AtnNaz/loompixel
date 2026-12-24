#include "ui/ToolPanel.h"

#include "ui/EngineText.h"
#include "ui/ParamForm.h"

#include <QButtonGroup>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QRadioButton>
#include <QSignalBlocker>
#include <QSlider>
#include <QSpinBox>
#include <QVBoxLayout>

namespace loom::ui {

ToolPanel::ToolPanel(EditorState& editor, QWidget* parent)
    : QWidget(parent)
    , m_editor(editor)
    , m_title(new QLabel)
    , m_tipBox(new QWidget)
    , m_options(new ParamForm)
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
    auto* form = new QFormLayout(m_tipBox);
    form->setContentsMargins(0, 0, 0, 0);
    form->addRow(tr("Size:"), sizeRow);
    form->addRow(tr("Shape:"), shapeRow);

    auto* layout = new QVBoxLayout(this);
    layout->addWidget(m_title);
    layout->addWidget(m_tipBox);
    layout->addWidget(m_options);
    layout->addWidget(m_hint);
    layout->addStretch();

    const auto setSize = [this](int size) {
        BrushTip tip = m_editor.brushTip();
        tip.size = size;
        m_editor.setBrushTip(tip);
    };
    connect(m_size, &QSpinBox::valueChanged, this, setSize);
    connect(m_slider, &QSlider::valueChanged, this, setSize);
    connect(m_shape, &QButtonGroup::idClicked, this, [this](int id) {
        BrushTip tip = m_editor.brushTip();
        tip.shape = static_cast<BrushShape>(id);
        m_editor.setBrushTip(tip);
    });
    connect(&editor, &EditorState::toolChanged, this, &ToolPanel::showTool);
    connect(&editor, &EditorState::brushTipChanged, this, &ToolPanel::showTip);
    connect(m_options, &ParamForm::changed, this,
            [this] { m_editor.setToolOptions(m_editor.tool().id, m_options->values()); });
    connect(&editor, &EditorState::toolOptionsChanged, this, [this] {
        if (const ParamSet values = m_editor.toolOptions(m_editor.tool().id); values != m_options->values())
            m_options->setValues(values);
    });
    showTool();
    showTip(editor.brushTip());
}

void ToolPanel::showTool()
{
    const ToolDescriptor& tool = m_editor.tool();
    m_title->setText(engineText(tool.label));
    m_tipBox->setVisible(tool.usesTip);
    m_options->setParameters(tool.options, m_editor.toolOptions(tool.id));
    m_options->setVisible(!tool.options.empty());
    m_hint->setText(engineText(tool.hint));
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
