#include "ui/DesignPanel.h"

#include <QComboBox>
#include <QCoreApplication>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QLabel>
#include <QLocale>
#include <QSignalBlocker>

namespace loom::ui {
namespace {

QDoubleSpinBox* newDensityBox()
{
    auto* box = new QDoubleSpinBox;
    box->setRange(0.001, 100000.0);
    box->setDecimals(3);
    box->setKeyboardTracking(false); // one undo step per entered value
    return box;
}

} // namespace

void addLengthUnits(QComboBox& combo)
{
    combo.addItem(QCoreApplication::translate("Units", "Millimetres"), static_cast<int>(LengthUnit::Millimeter));
    combo.addItem(QCoreApplication::translate("Units", "Centimetres"), static_cast<int>(LengthUnit::Centimeter));
    combo.addItem(QCoreApplication::translate("Units", "Metres"), static_cast<int>(LengthUnit::Meter));
    combo.addItem(QCoreApplication::translate("Units", "Inches"), static_cast<int>(LengthUnit::Inch));
}

double densityFactor(LengthUnit unit) { return unit == LengthUnit::Inch ? 1.0 : 1.0 / 2.54; }

QString densitySuffix(LengthUnit unit)
{
    return unit == LengthUnit::Inch ? QCoreApplication::translate("Units", " px/in")
                                    : QCoreApplication::translate("Units", " px/cm");
}

QString formatLength(double value, LengthUnit unit)
{
    const std::string_view symbol = unitSymbol(unit);
    const int decimals = unit == LengthUnit::Meter ? 4 : 2;
    return QStringLiteral("%1 %2").arg(QLocale().toString(value, 'f', decimals),
                                       QLatin1String(symbol.data(), static_cast<qsizetype>(symbol.size())));
}

DesignPanel::DesignPanel(QWidget* parent)
    : QWidget(parent)
    , m_pixels(new QLabel)
    , m_densityX(newDensityBox())
    , m_densityY(newDensityBox())
    , m_unit(new QComboBox)
    , m_physicalWidth(new QLabel)
    , m_physicalHeight(new QLabel)
    , m_layers(new QLabel)
{
    addLengthUnits(*m_unit);
    auto* form = new QFormLayout(this);
    form->addRow(tr("Pixels:"), m_pixels);
    form->addRow(tr("Units:"), m_unit);
    form->addRow(tr("Horizontal density:"), m_densityX);
    form->addRow(tr("Vertical density:"), m_densityY);
    form->addRow(tr("Width:"), m_physicalWidth);
    form->addRow(tr("Height:"), m_physicalHeight);
    form->addRow(tr("Layers:"), m_layers);

    connect(m_densityX, &QDoubleSpinBox::valueChanged, this, &DesignPanel::applyDensityX);
    connect(m_densityY, &QDoubleSpinBox::valueChanged, this, &DesignPanel::applyDensityY);
    connect(m_unit, &QComboBox::activated, this, &DesignPanel::applyUnit);
    refresh();
}

void DesignPanel::commitPendingEdits()
{
    m_densityX->interpretText(); // emits valueChanged if the text is new
    m_densityY->interpretText();
}

void DesignPanel::setSession(DocumentSession* session)
{
    if (session != m_session)
        commitPendingEdits();
    if (m_session)
        disconnect(m_session, nullptr, this, nullptr);
    m_session = session;
    if (session) {
        connect(session, &DocumentSession::changed, this, [this](const DocumentChange& change) {
            if (change.properties || change.canvasSize || change.layers)
                refresh();
        });
    }
    refresh();
}

void DesignPanel::refresh()
{
    setEnabled(m_session);
    if (!m_session) {
        for (QLabel* label : {m_pixels, m_physicalWidth, m_physicalHeight, m_layers})
            label->setText(QStringLiteral("–"));
        return;
    }
    const QSignalBlocker blockX(m_densityX);
    const QSignalBlocker blockY(m_densityY);
    const DocumentState& state = m_session->document().state();
    const DesignProperties& p = state.properties;

    m_pixels->setText(tr("%1 × %2").arg(state.size.width).arg(state.size.height));
    m_unit->setCurrentIndex(m_unit->findData(static_cast<int>(p.unit)));
    m_densityX->setSuffix(densitySuffix(p.unit));
    m_densityY->setSuffix(densitySuffix(p.unit));
    m_densityX->setValue(p.pixelsPerInchX * densityFactor(p.unit));
    m_densityY->setValue(p.pixelsPerInchY * densityFactor(p.unit));
    m_physicalWidth->setText(formatLength(pixelsToLength(state.size.width, p.pixelsPerInchX, p.unit), p.unit));
    m_physicalHeight->setText(formatLength(pixelsToLength(state.size.height, p.pixelsPerInchY, p.unit), p.unit));
    m_layers->setText(QString::number(state.layers.size()));
}

// One axis at a time: the other box shows a rounded value.

void DesignPanel::applyDensityX()
{
    if (!m_session)
        return;
    m_session->prepareForEdit();
    DesignProperties p = m_session->document().state().properties;
    p.pixelsPerInchX = m_densityX->value() / densityFactor(p.unit);
    m_session->document().setProperties(p, "Horizontal Density");
}

void DesignPanel::applyDensityY()
{
    if (!m_session)
        return;
    m_session->prepareForEdit();
    DesignProperties p = m_session->document().state().properties;
    p.pixelsPerInchY = m_densityY->value() / densityFactor(p.unit);
    m_session->document().setProperties(p, "Vertical Density");
}

void DesignPanel::applyUnit()
{
    if (!m_session)
        return;
    m_session->prepareForEdit();
    DesignProperties p = m_session->document().state().properties;
    p.unit = static_cast<LengthUnit>(m_unit->currentData().toInt());
    m_session->document().setProperties(p, "Units");
}

} // namespace loom::ui
