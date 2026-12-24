#include "ui/features/WeaveGenerator.h"

#include "textile/TextileData.h"
#include "textile/WeaveTools.h"
#include "ui/EngineText.h"
#include "ui/features/WeaveGrid.h"

#include <QCheckBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSpinBox>
#include <QVBoxLayout>

#include <utility>
#include <vector>

namespace loom::ui {

using namespace Qt::StringLiterals;

WeaveGenerator::WeaveGenerator(QWidget* parent)
    : QDialog(parent), m_firstPick(new QLineEdit(u"3/1 1/3"_s)), m_step(new QSpinBox), m_pointedEnds(new QCheckBox(tr("Pointed across: runs back after the last end"))),
      m_pointedPicks(new QCheckBox(tr("Pointed along: runs back after the last pick"))), m_view(new WeaveRepeatView), m_note(new QLabel)
{
    setObjectName(u"weaveGenerator"_s);
    setWindowTitle(tr("Make a Weave"));
    auto* help = new QLabel(tr("Write the first pick as ends above and below in turn. Each further pick is moved by the step: 1 or -1 makes a twill, a "
                               "larger step a steep twill or a satin."));
    help->setWordWrap(true);
    m_firstPick->setObjectName(u"generatorFirstPick"_s);
    m_step->setObjectName(u"generatorStep"_s);
    m_step->setRange(-TextileData::kMaxWeaveThreads + 1, TextileData::kMaxWeaveThreads - 1);
    m_step->setValue(1);
    m_pointedEnds->setObjectName(u"generatorPointedEnds"_s);
    m_pointedPicks->setObjectName(u"generatorPointedPicks"_s);
    m_note->setObjectName(u"generatorNote"_s);
    m_note->setWordWrap(true);
    auto* form = new QFormLayout;
    form->addRow(tr("First pick:"), m_firstPick);
    form->addRow(tr("Step:"), m_step);
    form->addRow({}, m_pointedEnds);
    form->addRow({}, m_pointedPicks);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    m_ok = buttons->button(QDialogButtonBox::Ok);
    auto* layout = new QVBoxLayout(this);
    layout->addWidget(help);
    layout->addLayout(form);
    layout->addWidget(m_view, 1);
    layout->addWidget(m_note);
    layout->addWidget(buttons);
    resize(460, 520);
    connect(m_firstPick, &QLineEdit::textChanged, this, &WeaveGenerator::calculate);
    connect(m_step, &QSpinBox::valueChanged, this, &WeaveGenerator::calculate);
    connect(m_pointedEnds, &QCheckBox::toggled, this, &WeaveGenerator::calculate);
    connect(m_pointedPicks, &QCheckBox::toggled, this, &WeaveGenerator::calculate);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    calculate();
}

QString WeaveGenerator::name() const
{
    QString text = tr("%1, step %2").arg(m_firstPick->text().simplified()).arg(m_step->value());
    if (m_pointedEnds->isChecked() && m_pointedPicks->isChecked())
        text += u", "_s + tr("pointed both ways");
    else if (m_pointedEnds->isChecked())
        text += u", "_s + tr("pointed across");
    else if (m_pointedPicks->isChecked())
        text += u", "_s + tr("pointed along");
    return text;
}

void WeaveGenerator::calculate()
{
    m_weave.reset();
    const Result<std::vector<int>> firstPick = parseFirstPick(m_firstPick->text().toStdString());
    Result<Weave> weave = firstPick ? weaveFrom({firstPick.value(), m_step->value(), m_pointedEnds->isChecked(), m_pointedPicks->isChecked()})
                                    : Result<Weave>(firstPick.error());
    m_ok->setEnabled(weave.ok());
    if (!weave) {
        m_note->setText(engineText(weave.error().message));
        return;
    }
    m_weave = std::move(weave).value();
    m_view->setWeave(*m_weave);
    const FloatAnalysis floats = m_weave->analyseFloats();
    m_note->setText(tr("%1 ends × %2 picks. On the face the warp floats over up to %3 picks, the weft over up to %4 ends.")
                        .arg(m_weave->ends()).arg(m_weave->picks()).arg(floats.warpFace).arg(floats.weftFace));
}

} // namespace loom::ui
