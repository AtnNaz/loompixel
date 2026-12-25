#include "ui/features/Updates.h"

#include "core/Logger.h"
#include "ui/EngineText.h"
#include "ui/FeatureHost.h"
#include "ui/PreferencesDialog.h"
#include "ui/features/Features.h"

#include <QApplication>
#include <QDateTime>
#include <QDesktopServices>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QLabel>
#include <QLocale>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QSettings>
#include <QStandardPaths>
#include <QTimer>
#include <QVBoxLayout>

#include <chrono>
#include <utility>

namespace loom::ui {
namespace {

using namespace Qt::StringLiterals;
using namespace std::chrono_literals;

QString text(const char* source) { return QCoreApplication::translate("Updates", source); }

QString packageFolder() { return QDir(QStandardPaths::writableLocation(QStandardPaths::CacheLocation)).filePath(u"updates"_s); }

} // namespace

Updates::Updates(FeatureHost& host)
    : QObject(host.window())
    , m_host(host)
    , m_install([](const QString& package) { return installWhenClosed(package, runningProgram()); })
{
    setSource(UpdateSource::gitHub(), installablePackage());
    connect(qApp, &QCoreApplication::aboutToQuit, this, [this] {
        if (m_ready.isEmpty())
            return;
        // Compared once more, as the program may have been open for days since.
        if (!hasChecksum(m_ready, m_checksum) || !m_install(m_ready))
            log::error("update", "the new version could not be installed");
        else
            log::info("update", "the new version is installed now");
    });
}

void Updates::setSource(const UpdateSource& source, const QString& package)
{
    delete m_updater;
    m_updater = new Updater(source, package, packageFolder(), this);
}

void Updates::checkAtStart()
{
    const QDateTime now = QDateTime::currentDateTimeUtc();
    const QDateTime last = QSettings().value(u"updates/lastCheck"_s).toDateTime();
    if (Preferences::load().checkForUpdates && (!last.isValid() || last > now || last.addDays(1) <= now))
        check(false);
}

void Updates::check(bool asked)
{
    if (m_dialog) { // perhaps with a download
        m_dialog->raise();
        m_dialog->activateWindow();
        return;
    }
    if (!m_ready.isEmpty()) {
        if (asked)
            say(text("A new version is ready. It is installed when you close LoomPixel."));
        return;
    }
    if (asked)
        m_host.showStatus(text("Looking for a new version…"));
    m_updater->check([this, asked](const Result<Release>& result) {
        if (!result) {
            log::warning("update", result.error().message);
            if (asked && result.error().code == ErrorCode::FileNotFound)
                say(engineText(result.error().message));
            else if (asked)
                say(text("It could not be found out whether there is a new version."), engineText(result.error().message));
            return;
        }
        QSettings settings;
        settings.setValue(u"updates/lastCheck"_s, QDateTime::currentDateTimeUtc());
        const Release& release = result.value();
        const QVersionNumber current = QVersionNumber::fromString(QStringLiteral(LOOM_VERSION));
        if (release.version <= current) {
            if (asked)
                say(text("LoomPixel %1 is the latest version.").arg(current.toString()));
        } else if (asked || settings.value(u"updates/skipped"_s).toString() != release.version.toString()) {
            offer(release);
        }
    });
}

void Updates::say(const QString& message, const QString& details)
{
    auto* box = new QMessageBox(QMessageBox::Information, text("Updates"), message, QMessageBox::Ok, m_host.window());
    box->setAttribute(Qt::WA_DeleteOnClose);
    box->setInformativeText(details);
    box->open();
}

void Updates::offer(const Release& release)
{
    auto* dialog = new QDialog(m_host.window());
    m_dialog = dialog;
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setObjectName(u"updates"_s);
    dialog->setWindowTitle(text("New Version"));
    const QString version = release.version.toString();

    auto* title = new QLabel(text("LoomPixel %1 is available. You have %2.").arg(version, QStringLiteral(LOOM_VERSION)));
    QFont bold = title->font();
    bold.setBold(true);
    title->setFont(bold);
    auto* notes = new QPlainTextEdit(release.notes);
    notes->setReadOnly(true);
    notes->setMinimumSize(520, 220);
    auto* state = new QLabel(release.hasPackage()
                                 ? text("The download has %1. Nothing is installed before you agree.").arg(QLocale().formattedDataSize(release.size))
                                 : text("This version has to be downloaded and installed by hand."));
    state->setWordWrap(true);
    state->setTextFormat(Qt::PlainText);
    auto* bar = new QProgressBar;
    bar->setRange(0, 1000);
    bar->hide();
    auto* buttons = new QDialogButtonBox;
    auto* go = buttons->addButton(release.hasPackage() ? text("&Download") : text("Open Download &Page"), QDialogButtonBox::AcceptRole);
    auto* skip = buttons->addButton(text("&Skip This Version"), QDialogButtonBox::DestructiveRole);
    auto* later = buttons->addButton(text("&Later"), QDialogButtonBox::RejectRole);
    go->setObjectName(u"go"_s);
    skip->setObjectName(u"skip"_s);
    later->setObjectName(u"later"_s);
    go->setDefault(true);
    auto* layout = new QVBoxLayout(dialog);
    layout->addWidget(title);
    layout->addWidget(notes, 1);
    layout->addWidget(state);
    layout->addWidget(bar);
    layout->addWidget(buttons);

    connect(dialog, &QDialog::finished, m_updater, &Updater::cancel);
    connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
    connect(skip, &QPushButton::clicked, dialog, [dialog, version] {
        QSettings().setValue(u"updates/skipped"_s, version);
        dialog->reject();
    });
    connect(m_updater, &Updater::progress, bar, [bar](qint64 received, qint64 total) { bar->setValue(static_cast<int>(1000 * received / total)); });

    const auto ready = [this, dialog, release, state, bar, go, later](const QString& path) {
        m_ready = path;
        m_checksum = release.sha256;
        bar->hide();
        state->setText(text("The new version is ready. LoomPixel closes, installs it and starts again. You are asked about designs that are not saved."));
        go->setText(text("&Install Now"));
        go->setEnabled(true);
        later->setText(text("When I &Close LoomPixel"));
        go->disconnect(dialog);
        connect(go, &QPushButton::clicked, dialog, [this, dialog] {
            dialog->accept();
            // If the user goes on working after all, it is installed at the end.
            QTimer::singleShot(0, m_host.window(), &QWidget::close);
        });
    };
    connect(go, &QPushButton::clicked, dialog, [this, dialog, release, state, bar, go, skip, later, ready] {
        if (!release.hasPackage()) {
            QDesktopServices::openUrl(release.page);
            dialog->accept();
            return;
        }
        go->setEnabled(false);
        skip->hide();
        later->setText(text("Cancel"));
        bar->setValue(0);
        bar->show();
        state->setText(text("Downloading…"));
        m_updater->download(release, [state, bar, go, later, ready](const Result<QString>& path) {
            if (path) {
                ready(path.value());
                return;
            }
            log::warning("update", path.error().message);
            bar->hide();
            state->setText(text("The new version could not be downloaded.") + u' ' + engineText(path.error().message));
            go->setText(text("&Try Again"));
            go->setEnabled(true);
            later->setText(text("&Later"));
        });
    });
    dialog->show();
}

void checkForUpdatesAtStart(QWidget& window)
{
    // After the window is there, and the question about designs of a crash.
    if (auto* updates = window.findChild<Updates*>())
        QTimer::singleShot(3s, updates, &Updates::checkAtStart);
}

void installUpdatesFeature(FeatureHost& host)
{
    auto* updates = new Updates(host);
    QAction* check = host.addAction(MenuId::Help, u"help.updates"_s, text("Check for &Updates…"), [updates] { updates->check(true); }, {}, {}, false);
    check->setMenuRole(QAction::NoRole);
}

} // namespace loom::ui
