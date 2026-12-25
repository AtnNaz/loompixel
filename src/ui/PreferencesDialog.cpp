#include "ui/PreferencesDialog.h"

#include "ui/Translation.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QLabel>
#include <QSettings>
#include <QSpinBox>
#include <QVBoxLayout>

#include <algorithm>

namespace loom::ui {

using namespace Qt::StringLiterals;

Preferences Preferences::load()
{
    const QSettings settings;
    Preferences p;
    p.language = settings.value(u"language"_s, p.language).toString();
    p.recoveryMinutes = std::clamp(settings.value(u"recoveryMinutes"_s, p.recoveryMinutes).toInt(), 0, 60);
    p.keepBackup = settings.value(u"keepBackup"_s, p.keepBackup).toBool();
    p.undoMegabytes = std::clamp(settings.value(u"undoMegabytes"_s, p.undoMegabytes).toInt(), 64, 65536);
    p.checkForUpdates = settings.value(u"checkForUpdates"_s, p.checkForUpdates).toBool();
    return p;
}

void Preferences::save() const
{
    QSettings settings;
    settings.setValue(u"language"_s, language);
    settings.setValue(u"recoveryMinutes"_s, recoveryMinutes);
    settings.setValue(u"keepBackup"_s, keepBackup);
    settings.setValue(u"undoMegabytes"_s, undoMegabytes);
    settings.setValue(u"checkForUpdates"_s, checkForUpdates);
}

PreferencesDialog::PreferencesDialog(const Preferences& p, QWidget* parent)
    : QDialog(parent)
    , m_language(new QComboBox)
    , m_recovery(new QSpinBox)
    , m_backup(new QCheckBox(tr("Keep the previous version as a .bak file when saving")))
    , m_undo(new QSpinBox)
    , m_updates(new QCheckBox(tr("Look for a new version once a day")))
{
    setWindowTitle(tr("Preferences"));
    m_language->addItem(tr("Same as the system"), u"system"_s);
    for (const Language& language : availableLanguages())
        m_language->addItem(language.name, language.code);
    m_language->setCurrentIndex(std::max(0, m_language->findData(p.language)));
    m_recovery->setRange(0, 60);
    m_recovery->setSuffix(tr(" min"));
    m_recovery->setSpecialValueText(tr("Off"));
    m_recovery->setValue(p.recoveryMinutes);
    m_recovery->setToolTip(tr("How often modified designs are copied, so that they can be restored after a crash"));
    m_backup->setChecked(p.keepBackup);
    m_undo->setRange(64, 65536);
    m_undo->setSingleStep(128);
    m_undo->setSuffix(tr(" MB"));
    m_undo->setValue(p.undoMegabytes);
    m_undo->setToolTip(tr("More memory keeps more undo steps. Applies to designs opened from now on."));

    m_updates->setChecked(p.checkForUpdates);
    m_updates->setToolTip(tr("Asks GitHub for the latest version when the program starts. Nothing is installed without asking you."));

    auto* form = new QFormLayout;
    form->addRow(tr("Language:"), m_language);
    form->addRow(QString(), new QLabel(tr("A new language is used after the next start.")));
    form->addRow(tr("Recovery copy every:"), m_recovery);
    form->addRow(QString(), m_backup);
    form->addRow(tr("Undo memory per design:"), m_undo);
    form->addRow(tr("Updates:"), m_updates);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    auto* layout = new QVBoxLayout(this);
    layout->addLayout(form);
    layout->addWidget(buttons);
}

Preferences PreferencesDialog::preferences() const
{
    return {m_language->currentData().toString(), m_recovery->value(), m_backup->isChecked(), m_undo->value(), m_updates->isChecked()};
}

} // namespace loom::ui
