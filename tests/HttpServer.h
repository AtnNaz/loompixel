#pragma once

#include <QByteArray>
#include <QHash>
#include <QList>
#include <QTcpServer>
#include <QTcpSocket>
#include <QUrl>

namespace loom::test {

/// Answers requests on this computer, in the place of GitHub.
class HttpServer final {
public:
    struct Answer {
        QByteArray body;
        QByteArray status = "200 OK";
        QByteArray headers = {};  ///< more of them, each with its line end
        qsizetype missing = 0;    ///< bytes that are announced, but never sent
    };

    QHash<QByteArray, Answer> answers; ///< by path; anything else is 404
    QList<QByteArray> requests;

    HttpServer()
    {
        m_server.listen(QHostAddress::LocalHost);
        QObject::connect(&m_server, &QTcpServer::newConnection, &m_server, [this] {
            QTcpSocket* socket = m_server.nextPendingConnection();
            QObject::connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
            QObject::connect(socket, &QTcpSocket::readyRead, socket, [this, socket] {
                const QByteArray request = socket->property("request").toByteArray() + socket->readAll();
                socket->setProperty("request", request);
                if (!request.contains("\r\n\r\n"))
                    return;
                requests << request;
                const Answer answer = answers.value(request.split(' ').value(1), Answer{"", "404 Not Found"});
                socket->write("HTTP/1.1 " + answer.status + "\r\nConnection: close\r\nContent-Length: "
                              + QByteArray::number(answer.body.size() + answer.missing) + "\r\n" + answer.headers + "\r\n" + answer.body);
                if (!answer.missing)
                    socket->disconnectFromHost();
            });
        });
    }
    [[nodiscard]] QString address() const { return QStringLiteral("http://127.0.0.1:%1").arg(m_server.serverPort()); }

private:
    QTcpServer m_server;
};

} // namespace loom::test
