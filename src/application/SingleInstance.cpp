#include "application/SingleInstance.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDataStream>
#include <QDir>
#include <QLocalServer>
#include <QLocalSocket>
#include <QLockFile>
#include <QThread>

namespace loom {
namespace {

constexpr int kTimeoutMs = 2000;
/// The other instance answers from its event loop, after building its window.
constexpr int kAnswerTimeoutMs = 15000;
constexpr qint64 kMaxMessage = 1024 * 1024;
constexpr quint32 kMagic = 0x4C504958; // "LPIX"

} // namespace

SingleInstance::SingleInstance(QString name, QObject* parent) : QObject(parent), m_name(std::move(name)) {}
SingleInstance::~SingleInstance() = default;

QString SingleInstance::defaultName()
{
    // The home folder tells users apart where pipes are shared by all of them.
    const QByteArray user = QCryptographicHash::hash(QDir::homePath().toUtf8(), QCryptographicHash::Sha256).toHex().left(16);
    return QCoreApplication::applicationName() + u'-' + QString::fromLatin1(user);
}

bool SingleInstance::sendToRunning(const QStringList& paths)
{
    QLocalSocket socket;
    socket.connectToServer(m_name);
    if (!socket.waitForConnected(kTimeoutMs))
        return false;
    QByteArray message;
    QDataStream stream(&message, QIODevice::WriteOnly);
    stream.setVersion(QDataStream::Qt_6_0);
    stream << kMagic << paths;
    socket.write(message);
    // The other side answers and hangs up at once. If it was quick, the answer is here
    // already and the socket is closed; then waiting for either fails.
    if (!socket.waitForBytesWritten(kTimeoutMs) && socket.bytesAvailable() == 0)
        return false;
    if (socket.bytesAvailable() == 0)
        (void)socket.waitForReadyRead(kAnswerTimeoutMs);
    // The answer proves that the other side is alive and has understood.
    return socket.readAll() == "ok";
}

bool SingleInstance::claim(const QStringList& paths)
{
    auto lock = std::make_unique<QLockFile>(QDir::temp().filePath(m_name + QStringLiteral(".lock")));
    lock->setStaleLockTime(0); // only a dead owner makes it stale
    for (int attempt = 0; attempt < 50; ++attempt) {
        if (lock->tryLock(0)) {
            m_lock = std::move(lock);
            listen();
            return true;
        }
        if (sendToRunning(paths))
            return false;
        QThread::msleep(100); // the owner of the lock is about to listen
    }
    return true; // something is wrong with the other one: work on its own
}

bool SingleInstance::listen()
{
    m_server = new QLocalServer(this);
    m_server->setSocketOptions(QLocalServer::UserAccessOption);
    connect(m_server, &QLocalServer::newConnection, this, [this] {
        while (QLocalSocket* socket = m_server->nextPendingConnection()) {
            connect(socket, &QLocalSocket::disconnected, socket, &QObject::deleteLater);
            const auto read = [this, socket] {
                if (socket->bytesAvailable() > kMaxMessage) {
                    socket->abort();
                    return;
                }
                QDataStream stream(socket);
                stream.setVersion(QDataStream::Qt_6_0);
                stream.startTransaction();
                quint32 magic = 0;
                QStringList paths;
                stream >> magic >> paths;
                if (!stream.commitTransaction())
                    return; // more to come
                if (magic == kMagic) {
                    socket->write("ok");
                    socket->flush();
                    Q_EMIT received(paths);
                }
                socket->disconnectFromServer();
            };
            connect(socket, &QLocalSocket::readyRead, this, read);
            if (socket->bytesAvailable() > 0)
                read();
        }
    });
    if (m_server->listen(m_name))
        return true;
    // On Unix the socket file of a crashed instance is still there.
    QLocalServer::removeServer(m_name);
    return m_server->listen(m_name);
}

} // namespace loom
