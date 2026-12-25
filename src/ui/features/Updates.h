#pragma once

#include "application/Updates.h"

#include <QObject>
#include <QPointer>

#include <functional>

class QDialog;
class QWidget;

namespace loom::ui {

class FeatureHost;

/// Help > Check for Updates, and the same once a day at the start.
class Updates final : public QObject {
    Q_OBJECT

public:
    explicit Updates(FeatureHost& host);

    /// `asked`: also say when there is nothing new, or when it failed.
    void check(bool asked);
    /// Does nothing if the user does not want it or it was done within a day.
    void checkAtStart();

    // For tests.
    void setSource(const UpdateSource& source, const QString& package);
    void setInstaller(std::function<bool(const QString& package)> installer) { m_install = std::move(installer); }

private:
    void offer(const Release& release);
    void say(const QString& text, const QString& details = {});

    FeatureHost& m_host;
    Updater* m_updater = nullptr;
    QPointer<QDialog> m_dialog;
    std::function<bool(const QString& package)> m_install;
    // Installed when the program ends.
    QString m_ready;
    QByteArray m_checksum;
};

/// Called by the program itself, so that tests never use the network.
void checkForUpdatesAtStart(QWidget& window);

} // namespace loom::ui
