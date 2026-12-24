#include "ui/features/JacquardDialogs.h"

#include "ui/EngineText.h"
#include "ui/ParamForm.h"
#include "ui/features/TextileWorkspace.h"

#include <QComboBox>
#include <QDialogButtonBox>
#include <QLabel>
#include <QPushButton>
#include <QRadioButton>
#include <QStringList>
#include <QVBoxLayout>

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <numeric>
#include <utility>

namespace loom::ui {

using namespace Qt::StringLiterals;

// ------------------------------------------------------- JacquardExportDialog

JacquardExportDialog::JacquardExportDialog(std::shared_ptr<const JacquardJob> job, const JacquardExporterRegistry& registry,
                                           const std::string& format, QWidget* parent)
    : QDialog(parent), m_job(std::move(job)), m_registry(registry), m_format(new QComboBox), m_description(new QLabel),
      m_form(new ParamForm), m_result(new QLabel), m_task(this)
{
    setObjectName(u"jacquardExport"_s);
    setWindowTitle(tr("Export for Weaving"));
    m_format->setObjectName(u"exportFormat"_s);
    m_result->setObjectName(u"exportResult"_s);
    for (const auto& item : registry.all())
        m_format->addItem(engineText(item->name()), QString::fromStdString(item->id()));
    m_format->setCurrentIndex(std::max(0, m_format->findData(QString::fromStdString(format))));
    auto* neutral = new QLabel(tr("These are open formats that belong to no manufacturer. LoomPixel does not claim that a "
                                  "particular loom or controller accepts them. Try a file in your own software first."));
    neutral->setObjectName(u"exportNeutral"_s);
    for (QLabel* label : {m_description, m_result, neutral})
        label->setWordWrap(true);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Cancel);
    m_export = buttons->addButton(tr("Export…"), QDialogButtonBox::AcceptRole);
    m_export->setObjectName(u"exportButton"_s);

    auto* layout = new QVBoxLayout(this);
    layout->addWidget(m_format);
    layout->addWidget(m_description);
    layout->addWidget(m_form);
    layout->addWidget(m_result);
    layout->addStretch();
    layout->addWidget(neutral);
    layout->addWidget(buttons);
    resize(480, 460);

    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(m_format, &QComboBox::currentIndexChanged, this, &JacquardExportDialog::showFormat);
    connect(m_form, &ParamForm::changed, this, [this] {
        m_export->setEnabled(false); // until the new settings are checked
        m_delay.start();
    });
    m_delay.setSingleShot(true);
    m_delay.setInterval(150);
    connect(&m_delay, &QTimer::timeout, this, &JacquardExportDialog::check);
    showFormat();
}

const JacquardExporter* JacquardExportDialog::exporter() const
{
    return m_registry.find(m_format->currentData().toString().toStdString());
}

ParamSet JacquardExportDialog::settings() const { return m_form->values(); }

void JacquardExportDialog::showFormat()
{
    m_export->setEnabled(false);
    const JacquardExporter* format = exporter();
    if (!format)
        return;
    m_description->setText(engineText(format->description()));
    const std::vector<ParamSpec> parameters = format->parameters();
    m_form->setParameters(parameters, defaultParameters(parameters));
    check();
}

void JacquardExportDialog::check()
{
    const JacquardExporter* format = exporter();
    m_result->setText(tr("Checking…"));
    using Findings = std::vector<Finding>;
    m_task.start<Findings>(
        [format, job = m_job, settings = settings()](const OperationContext&) -> Result<Findings> {
            return checkExport(*format, *job, settings);
        },
        [this](Result<Findings> findings) {
            if (!findings) {
                m_result->setText(engineText(findings.error().message));
                return;
            }
            QStringList lines;
            bool possible = true;
            for (const Finding& finding : findings.value()) {
                lines << findingText(finding);
                possible = possible && finding.severity != Severity::Error;
            }
            const auto errors = std::count_if(m_job->findings.begin(), m_job->findings.end(),
                                              [](const Finding& item) { return item.severity == Severity::Error; });
            if (possible && errors > 0)
                lines << tr("The check of the design lists %n error(s). The export is possible nevertheless.", nullptr,
                            static_cast<int>(errors));
            m_result->setText(lines.join(u'\n'));
            m_export->setEnabled(possible);
        });
}

// ------------------------------------------------------------ RepeatFitDialog

std::vector<SizeCorrection> sizeCorrections(const JacquardJob& job)
{
    std::vector<SizeCorrection> list;
    const AxisFit& ends = job.fit.ends;
    const AxisFit& picks = job.fit.picks;
    if (job.fit.fits() || ends.period == 0 || picks.period == 0)
        return list;
    std::vector<Size> sizes;
    for (const int width : {ends.smaller, ends.larger}) {
        for (const int height : {picks.smaller, picks.larger}) {
            const Size size{width, height};
            if (!size.isEmpty() && size != job.design && std::find(sizes.begin(), sizes.end(), size) == sizes.end())
                sizes.push_back(size);
        }
    }
    const auto distance = [&](Size size) {
        return std::abs(size.width - job.design.width) + std::abs(size.height - job.design.height);
    };
    std::stable_sort(sizes.begin(), sizes.end(), [&](Size a, Size b) { return distance(a) < distance(b); });
    for (const Size size : sizes)
        list.push_back({SizeCorrection::Kind::ChangeCanvas, size, 1, 1});

    const std::int64_t columns = ends.period / std::gcd(ends.period, ends.threads);
    const std::int64_t rows = picks.period / std::gcd(picks.period, picks.threads);
    if (columns * ends.threads <= LiftPlan::kMaxThreads && rows * picks.threads <= LiftPlan::kMaxThreads
        && columns <= 1000 && rows <= 1000) {
        const auto across = static_cast<int>(columns);
        const auto down = static_cast<int>(rows);
        list.push_back({SizeCorrection::Kind::RepeatDesign,
                        {job.design.width * across, job.design.height * down}, across, down});
    }
    return list;
}

RepeatFitDialog::RepeatFitDialog(const JacquardJob& job, QWidget* parent)
    : QDialog(parent), m_corrections(sizeCorrections(job))
{
    setObjectName(u"repeatFit"_s);
    setWindowTitle(tr("Fit Size to Weaves"));
    const auto axis = [](const AxisFit& fit, const QString& fits, const QString& misfit, const QString& endless) {
        return fit.period == 0 ? endless : (fit.fits ? fits : misfit).arg(fit.threads).arg(fit.period);
    };
    auto* summary = new QLabel(
        axis(job.fit.ends, tr("The %1 ends of the design hold the weave repeat of %2 ends a whole number of times."),
             tr("The %1 ends of the design do not hold the weave repeat of %2 ends a whole number of times."),
             tr("Together the weaves repeat only after more than 32768 ends."))
        + u'\n'
        + axis(job.fit.picks, tr("The %1 picks of the design hold the weave repeat of %2 picks a whole number of times."),
               tr("The %1 picks of the design do not hold the weave repeat of %2 picks a whole number of times."),
               tr("Together the weaves repeat only after more than 32768 picks.")));
    summary->setObjectName(u"repeatFitSummary"_s);
    summary->setWordWrap(true);
    auto* layout = new QVBoxLayout(this);
    layout->addWidget(summary);
    for (const SizeCorrection& item : m_corrections) {
        QString text;
        if (item.kind == SizeCorrection::Kind::RepeatDesign)
            text = tr("Repeat the design %1 × %2 times: %3 × %4 pixels")
                       .arg(item.columns)
                       .arg(item.rows)
                       .arg(item.size.width)
                       .arg(item.size.height);
        else if (item.size.width <= job.design.width && item.size.height <= job.design.height)
            text = tr("Crop to %1 × %2 pixels").arg(item.size.width).arg(item.size.height);
        else
            text = tr("Change the canvas to %1 × %2 pixels; new area is empty").arg(item.size.width).arg(item.size.height);
        auto* button = new QRadioButton(text);
        layout->addWidget(button);
        m_buttons.push_back(button);
    }
    auto* buttons = new QDialogButtonBox;
    if (m_corrections.empty()) {
        if (!job.fit.fits())
            layout->addWidget(new QLabel(tr("No size fits. Use weaves whose repeats have common divisors.")));
        buttons->addButton(QDialogButtonBox::Close);
    } else {
        m_buttons.front()->setChecked(true);
        auto* hint = new QLabel(tr("The top-left corner stays in place. The change can be undone."));
        hint->setWordWrap(true);
        layout->addWidget(hint);
        buttons->addButton(tr("Change Design"), QDialogButtonBox::AcceptRole);
        buttons->addButton(QDialogButtonBox::Cancel);
    }
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
}

SizeCorrection RepeatFitDialog::correction() const
{
    for (std::size_t i = 0; i < m_buttons.size(); ++i) {
        if (m_buttons[i]->isChecked())
            return m_corrections[i];
    }
    return {};
}

} // namespace loom::ui
