#include "ui/OperationDialog.h"

#include "ui/EngineText.h"
#include "ui/ParamForm.h"

#include <QCheckBox>
#include <QDialogButtonBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QVBoxLayout>

namespace loom::ui {

OperationDialog::OperationDialog(OperationRunner& runner, DocumentSession& session, const Operation& operation,
                                 ParamSet values, QWidget* parent)
    : QDialog(parent)
    , m_runner(runner)
    , m_session(&session)
    , m_operation(operation.id)
    , m_form(new ParamForm)
    , m_preview(new QCheckBox(tr("&Preview")))
    , m_problem(new QLabel)
{
    setWindowTitle(engineText(operation.label));
    std::vector<Rgba8> palette;
    for (const PaletteEntry& entry : session.document().state().palette.entries)
        palette.push_back(entry.color);
    m_form->setParameters(operation.parameters, values, palette);
    m_preview->setChecked(true);
    m_problem->setWordWrap(true);

    auto* compare = new QPushButton(tr("Hold to See Original"));
    compare->setAutoDefault(false);
    auto* previewRow = new QHBoxLayout;
    previewRow->addWidget(m_preview);
    previewRow->addStretch();
    previewRow->addWidget(compare);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    auto* layout = new QVBoxLayout(this);
    layout->addWidget(m_form);
    layout->addLayout(previewRow);
    layout->addWidget(m_problem);
    layout->addStretch();
    layout->addWidget(buttons);
    setMinimumWidth(340);

    m_delay.setSingleShot(true);
    m_delay.setInterval(120);
    connect(&m_delay, &QTimer::timeout, this, &OperationDialog::updatePreview);
    connect(m_form, &ParamForm::changed, &m_delay, qOverload<>(&QTimer::start));
    connect(m_preview, &QCheckBox::toggled, this, &OperationDialog::updatePreview);
    connect(compare, &QPushButton::pressed, this, [this] {
        if (m_session)
            m_runner.endPreview(*m_session);
    });
    connect(compare, &QPushButton::released, this, &OperationDialog::updatePreview);
    connect(buttons, &QDialogButtonBox::accepted, this, &OperationDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &OperationDialog::reject);
    connect(&session, &QObject::destroyed, this, &OperationDialog::reject);
    // There is no preview while another operation runs; show it afterwards.
    connect(&runner, &OperationRunner::activityChanged, this, [this] {
        if (!m_runner.isRunning())
            updatePreview();
    }, Qt::QueuedConnection);
    updatePreview();
}

ParamSet OperationDialog::values() const { return m_form->values(); }

void OperationDialog::updatePreview()
{
    if (!m_session)
        return;
    if (!m_preview->isChecked()) {
        m_runner.endPreview(*m_session);
        m_problem->clear();
        return;
    }
    m_runner.preview(*m_session, m_operation, m_form->values(), [this, guard = QPointer(this)](const Status& status) {
        if (guard)
            m_problem->setText(status ? QString() : engineText(status.error().message));
    });
}

void OperationDialog::done(int result)
{
    m_delay.stop();
    if (m_session)
        m_runner.endPreview(*m_session);
    QDialog::done(result);
}

} // namespace loom::ui
