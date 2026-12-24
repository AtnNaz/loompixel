#include "application/SingleInstance.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDataStream>
#include <QDir>
#include <QLocalServer>
#include <QLocalSocket>

namespace loom {
namespace {

constexpr int kTimeoutMs = 2000;
constexpr qint64 kMaxMessage = 1024 * 1024;
constexpr quint32 kMagic = 0x4C504958; // "LPIX"

} // namespace

SingleInstance::SingleInstance(QString name, QObject* parent) : QObject(parent), m_name(std::move(name)) {}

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
    if (!socket.waitForBytesWritten(kTimeoutMs))
        return false;
    // The answer proves that the other side is alive and has understood.
    return socket.waitForReadyRead(kTimeoutMs) && socket.readAll() == "ok";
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
