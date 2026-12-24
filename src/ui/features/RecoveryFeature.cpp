#include "application/Recovery.h"
#include "ui/FeatureHost.h"
#include "ui/PreferencesDialog.h"
#include "ui/features/Features.h"

#include <QAction>
#include <QFileInfo>
#include <QApplication>
#include <QLocale>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QTimer>

#include <algorithm>

namespace loom::ui {
namespace {

QString text(const char* source) { return QCoreApplication::translate("Recovery", source); }

/// Offers the designs of a crashed session. They open as modified documents, so
/// the user decides whether and where to save them.
void offerRecovery(FeatureHost& host, Recovery& recovery)
{
    const QList<RecoverableDocument> found = recovery.findRecoverable();
    if (found.isEmpty())
        return;
    QStringList names;
    for (const RecoverableDocument& document : found)
        names << QStringLiteral("• %1 (%2)").arg(document.name, QLocale().toString(document.savedAt.toLocalTime(), QLocale::ShortFormat));
    QMessageBox box(QMessageBox::Question, text("Restore Designs"),
                    text("LoomPixel did not end normally. Restore the unsaved designs?"), QMessageBox::NoButton,
                    host.window());
    box.setInformativeText(names.join(u'\n'));
    QPushButton* restoreButton = box.addButton(text("Restore"), QMessageBox::AcceptRole);
    box.setDefaultButton(restoreButton);
    const QAbstractButton* restore = restoreButton;
    const QAbstractButton* discard = box.addButton(text("Delete Copies"), QMessageBox::DestructiveRole);
    box.addButton(text("Ask Again Next Time"), QMessageBox::RejectRole);
    box.exec();
    if (box.clickedButton() == discard) {
        recovery.discardRecoverable();
        return;
    }
    if (box.clickedButton() != restore)
        return;

    bool allRestored = true;
    for (const RecoverableDocument& document : found) {
        Result<project::Loaded> loaded = project::load(document.copyPath);
        if (!loaded) {
            allRestored = false;
            host.showError(text("“%1” could not be restored.").arg(document.name),
                           QString::fromStdString(loaded.error().message));
            continue;
        }
        // Saving must not replace something newer than the copy: the original was
        // perhaps worked on since the crash, or is open already.
        const QFileInfo original(document.originalPath);
        const bool inUse = std::ranges::any_of(host.sessions(), [&](const DocumentSession* other) {
            return !other->filePath().isEmpty() && QFileInfo(other->filePath()) == original;
        });
        const bool newer = original.exists() && original.lastModified() > document.savedAt.addSecs(1);
        const bool keepsPath = !document.originalPath.isEmpty() && !inUse && !newer;
        DocumentSession* session
            = host.addDocument(std::move(loaded).value().state,
                               document.originalPath.isEmpty() ? document.name : text("%1 (restored)").arg(original.completeBaseName()));
        if (keepsPath)
            session->setFilePath(document.originalPath);
        session->document().markUnsaved();
    }
    // The open documents get copies of their own before the old ones go.
    recovery.saveCopies();
    recovery.waitForWrites();
    if (allRestored && recovery.allCopiesWritten())
        recovery.discardRecoverable();
}

} // namespace

void installRecoveryFeature(FeatureHost& host)
{
    auto* recovery = new Recovery(Recovery::defaultRoot(), host.window());
    recovery->setInterval(Preferences::load().recoveryMinutes * 60);
    host.onSessionChanged(recovery, [&host, recovery](DocumentSession*) {
        for (DocumentSession* session : host.sessions())
            recovery->watch(session);
    });
    // Once the window is on screen and files from the command line are opening.
    QTimer::singleShot(0, recovery, [&host, recovery] { offerRecovery(host, *recovery); });

    host.menu(MenuId::Edit)->addSeparator();
    QAction* preferences = host.addAction(
        MenuId::Edit, QStringLiteral("edit.preferences"), text("&Preferences…"),
        [&host, recovery] {
            PreferencesDialog dialog(Preferences::load(), host.window());
            if (dialog.exec() == QDialog::Accepted) {
                dialog.preferences().save();
                recovery->setInterval(dialog.preferences().recoveryMinutes * 60);
            }
        },
        QKeySequence::keyBindings(QKeySequence::Preferences), {}, false);
    preferences->setMenuRole(QAction::PreferencesRole);
}

} // namespace loom::ui
