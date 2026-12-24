#pragma once

#include <QObject>
#include <QString>
#include <QStringList>

class QLocalServer;

namespace loom {

/// Makes a second start of the program hand its files to the first one, so that
/// opening a project in the file manager uses the window that is already there.
class SingleInstance final : public QObject {
    Q_OBJECT

public:
    /// `name` distinguishes programs and users.
    explicit SingleInstance(QString name, QObject* parent = nullptr);

    /// Name for this user and program.
    [[nodiscard]] static QString defaultName();

    /// Passes the paths to a running instance. True if one took them; the caller
    /// should then exit. Paths must be absolute.
    [[nodiscard]] bool sendToRunning(const QStringList& paths);
    /// Becomes the instance that others send to.
    bool listen();

Q_SIGNALS:
    /// Empty when the program was simply started again.
    void received(const QStringList& paths);

private:
    QString m_name;
    QLocalServer* m_server = nullptr;
};

} // namespace loom
