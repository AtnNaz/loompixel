#include "ui/CanvasDialogs.h"

#include "ui/DesignPanel.h"

#include <QButtonGroup>
#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QDateTime>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QGridLayout>
#include <QGroupBox>
#include <QLabel>
#include <QLocale>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QToolButton>
#include <QVBoxLayout>

namespace loom::ui {
namespace {

QSpinBox* newPixelBox(int value)
{
    auto* box = new QSpinBox;
    box->setRange(1, kMaxCanvasDimension);
    box->setValue(value);
    box->setSuffix(QCoreApplication::translate("Units", " px"));
    return box;
}

QDialogButtonBox* newButtons(QDialog* dialog)
{
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    QObject::connect(buttons, &QDialogButtonBox::accepted, dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
    return buttons;
}

} // namespace

// ---------------------------------------------------------- NewDesignDialog

NewDesignDialog::NewDesignDialog(QWidget* parent)
    : QDialog(parent)
    , m_width(newPixelBox(1000))
    , m_height(newPixelBox(1000))
    , m_unit(new QComboBox)
    , m_densityX(new QDoubleSpinBox)
    , m_densityY(new QDoubleSpinBox)
    , m_background(new QComboBox)
    , m_summary(new QLabel)
{
    setWindowTitle(tr("New Design"));
    addLengthUnits(*m_unit);
    m_unit->setCurrentIndex(m_unit->findData(static_cast<int>(m_shownUnit)));
    for (QDoubleSpinBox* box : {m_densityX, m_densityY}) {
        box->setRange(0.001, 100000.0);
        box->setDecimals(3);
        box->setValue(DesignProperties{}.pixelsPerInchX * densityFactor(m_shownUnit));
        box->setSuffix(densitySuffix(m_shownUnit));
    }
    m_background->addItem(tr("White"));
    m_background->addItem(tr("Transparent"));

    auto* form = new QFormLayout;
    form->addRow(tr("Width:"), m_width);
    form->addRow(tr("Height:"), m_height);
    form->addRow(tr("Units:"), m_unit);
    form->addRow(tr("Horizontal density:"), m_densityX);
    form->addRow(tr("Vertical density:"), m_densityY);
    form->addRow(tr("Background:"), m_background);
    form->addRow(tr("Physical size:"), m_summary);
    auto* layout = new QVBoxLayout(this);
    layout->addLayout(form);
    layout->addWidget(newButtons(this));
    layout->setSizeConstraint(QLayout::SetFixedSize);

    connect(m_unit, &QComboBox::currentIndexChanged, this, [this] {
        for (QDoubleSpinBox* box : {m_densityX, m_densityY}) {
            const QSignalBlocker block(box);
            const double perInch = box->value() / densityFactor(m_shownUnit);
            box->setSuffix(densitySuffix(unit()));
            box->setValue(perInch * densityFactor(unit()));
        }
        m_shownUnit = unit();
        updateSummary();
    });
    for (QSpinBox* box : {m_width, m_height})
        connect(box, &QSpinBox::valueChanged, this, &NewDesignDialog::updateSummary);
    for (QDoubleSpinBox* box : {m_densityX, m_densityY})
        connect(box, &QDoubleSpinBox::valueChanged, this, &NewDesignDialog::updateSummary);
    updateSummary();
    m_width->selectAll();
}

LengthUnit NewDesignDialog::unit() const { return static_cast<LengthUnit>(m_unit->currentData().toInt()); }

void NewDesignDialog::updateSummary()
{
    const auto length = [this](const QSpinBox* pixels, const QDoubleSpinBox* density) {
        return formatLength(pixelsToLength(pixels->value(), density->value() / densityFactor(unit()), unit()), unit());
    };
    m_summary->setText(tr("%1 × %2").arg(length(m_width, m_densityX), length(m_height, m_densityY)));
}

DocumentState NewDesignDialog::createState() const
{
    DocumentState state = DocumentState::create({m_width->value(), m_height->value()},
                                                m_background->currentIndex() == 0 ? kWhite : kTransparent);
    state.properties = {m_densityX->value() / densityFactor(unit()), m_densityY->value() / densityFactor(unit()), unit()};
    state.metadata.createdUtc = QDateTime::currentDateTimeUtc().toString(Qt::ISODate).toStdString();
    return state;
}

// --------------------------------------------------------- CanvasSizeDialog

CanvasSizeDialog::CanvasSizeDialog(Size current, QWidget* parent)
    : QDialog(parent)
    , m_current(current)
    , m_width(newPixelBox(current.width))
    , m_height(newPixelBox(current.height))
    , m_anchor(new QButtonGroup(this))
    , m_warning(new QLabel)
{
    setWindowTitle(tr("Canvas Size"));
    auto* anchorGrid = new QGridLayout;
    anchorGrid->setSpacing(2);
    const QString names[9] = {tr("Top left"),    tr("Top"),    tr("Top right"),   tr("Left"),        tr("Centre"),
                              tr("Right"),       tr("Bottom left"), tr("Bottom"), tr("Bottom right")};
    for (int i = 0; i < 9; ++i) {
        auto* button = new QToolButton;
        button->setCheckable(true);
        button->setFixedSize(26, 26);
        button->setToolTip(names[i]);
        button->setAccessibleName(names[i]);
        m_anchor->addButton(button, i);
        anchorGrid->addWidget(button, i / 3, i % 3);
    }
    m_anchor->button(4)->setChecked(true);
    const auto mark = [this] {
        for (QAbstractButton* button : m_anchor->buttons())
            button->setText(button->isChecked() ? QStringLiteral("●") : QString());
    };
    mark();
    auto* anchorRow = new QHBoxLayout;
    anchorRow->addLayout(anchorGrid);
    anchorRow->addStretch();

    auto* form = new QFormLayout;
    form->addRow(tr("Current size:"), new QLabel(tr("%1 × %2 px").arg(current.width).arg(current.height)));
    form->addRow(tr("Width:"), m_width);
    form->addRow(tr("Height:"), m_height);
    form->addRow(tr("Keep in place:"), anchorRow);
    auto* layout = new QVBoxLayout(this);
    layout->addLayout(form);
    layout->addWidget(m_warning);
    layout->addWidget(newButtons(this));

    const auto update = [this] {
        const bool crops = m_width->value() < m_current.width || m_height->value() < m_current.height;
        m_warning->setText(crops ? tr("Parts of the design outside the new canvas will be cut off.") : QString());
    };
    connect(m_width, &QSpinBox::valueChanged, this, update);
    connect(m_height, &QSpinBox::valueChanged, this, update);
    connect(m_anchor, &QButtonGroup::idClicked, this, mark);
}

Size CanvasSizeDialog::newSize() const { return {m_width->value(), m_height->value()}; }

Point CanvasSizeDialog::contentOffset() const
{
    const int column = m_anchor->checkedId() % 3;
    const int row = m_anchor->checkedId() / 3;
    return {(m_width->value() - m_current.width) * column / 2, (m_height->value() - m_current.height) * row / 2};
}

// ------------------------------------------------------- GridSettingsDialog

GridSettingsDialog::GridSettingsDialog(const ViewStyle& style, QWidget* parent)
    : QDialog(parent)
    , m_style(style)
    , m_pixelVisible(new QCheckBox(tr("Show pixel grid")))
    , m_majorVisible(new QCheckBox(tr("Show design grid")))
    , m_spacingX(newPixelBox(style.majorGrid.spacingX))
    , m_spacingY(newPixelBox(style.majorGrid.spacingY))
{
    setWindowTitle(tr("Grid Settings"));
    m_pixelVisible->setChecked(style.pixelGrid.visible);
    m_majorVisible->setChecked(style.majorGrid.visible);
    auto* spacing = new QFormLayout;
    spacing->addRow(tr("Horizontal spacing:"), m_spacingX);
    spacing->addRow(tr("Vertical spacing:"), m_spacingY);
    auto* note = new QLabel(tr("A grid is hidden while its lines would be too close together to read."));
    note->setWordWrap(true);
    auto* layout = new QVBoxLayout(this);
    layout->addWidget(m_pixelVisible);
    layout->addWidget(m_majorVisible);
    layout->addLayout(spacing);
    layout->addWidget(note);
    layout->addWidget(newButtons(this));
}

ViewStyle GridSettingsDialog::style() const
{
    ViewStyle style = m_style;
    style.pixelGrid.visible = m_pixelVisible->isChecked();
    style.majorGrid.visible = m_majorVisible->isChecked();
    style.majorGrid.spacingX = m_spacingX->value();
    style.majorGrid.spacingY = m_spacingY->value();
    return style;
}

} // namespace loom::ui
