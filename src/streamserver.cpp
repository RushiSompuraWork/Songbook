#include "streamserver.h"

#include <QNetworkProxy>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QTcpSocket>
#include <QUuid>

#include <algorithm>

namespace {

constexpr qint64 chunk = 64 * 1024;
constexpr qint64 buffered = 512 * 1024;    // what a listener may have unsent before we wait

} // namespace

StreamServer::StreamServer(QObject *parent) : QObject(parent) {
    m_server.setProxy(QNetworkProxy::NoProxy);
    m_server.listen(QHostAddress::LocalHost, 0);
    connect(&m_server, &QTcpServer::newConnection, this, [this] {
        while (QTcpSocket *socket = m_server.nextPendingConnection()) {
            m_clients.insert(socket, Client());
            connect(socket, &QTcpSocket::readyRead, this, [this, socket] { read(socket); });
            connect(socket, &QTcpSocket::bytesWritten, this, [this] { pump(); });
            connect(socket, &QTcpSocket::disconnected, this, [this, socket] {
                m_clients.remove(socket);
                socket->deleteLater();
            });
        }
    });
    m_timer.setInterval(100);
    connect(&m_timer, &QTimer::timeout, this, &StreamServer::pump);
}

StreamServer::~StreamServer() {
    for (QTcpSocket *socket : m_clients.keys())
        socket->abort();
}

QUrl StreamServer::serve(const QString &file, qint64 size, const QString &mime) {
    const QString token = QUuid::createUuid().toString(QUuid::Id128);
    m_streams.insert(token, {file, mime, size, false, false});
    return QUrl(QString("http://127.0.0.1:%1/%2").arg(m_server.serverPort()).arg(token));
}

void StreamServer::finished(const QString &file, bool ok) {
    for (Stream &s : m_streams) {
        if (s.file == file) {
            s.complete = ok;
            s.failed = !ok;
        }
    }
    pump();
}

void StreamServer::read(QTcpSocket *socket) {
    Client &client = m_clients[socket];
    if (client.sending)
        return;
    client.request += socket->readAll();
    if (!client.request.contains("\r\n\r\n")) {
        if (client.request.size() > 16 * 1024)
            socket->abort();
        return;
    }
    respond(socket, client);
}

void StreamServer::respond(QTcpSocket *socket, Client &client) {
    const QList<QByteArray> lines = client.request.split('\n');
    const QList<QByteArray> first = lines.value(0).trimmed().split(' ');
    const QByteArray method = first.value(0);
    client.token = QString::fromLatin1(first.value(1)).mid(1);
    const auto stream = m_streams.constFind(client.token);
    auto reply = [socket](const QByteArray &head) {
        socket->write(head + "Connection: close\r\n\r\n");
    };
    if ((method != "GET" && method != "HEAD") || stream == m_streams.constEnd()) {
        reply("HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\n");
        socket->disconnectFromHost();
        return;
    }
    // "Range: bytes=a-" or "bytes=a-b"; nothing asked for means all of it.
    static const QRegularExpression rangeHeader(R"(^range:\s*bytes=(\d*)-(\d*)\s*$)",
                                                QRegularExpression::CaseInsensitiveOption);
    qint64 from = 0, to = stream->size - 1;
    bool ranged = false;
    for (const QByteArray &line : lines) {
        const auto m = rangeHeader.match(QString::fromLatin1(line.trimmed()));
        if (m.hasMatch() && !m.captured(1).isEmpty()) {
            ranged = true;
            from = m.captured(1).toLongLong();
            if (!m.captured(2).isEmpty())
                to = std::min(to, m.captured(2).toLongLong());
        }
    }
    if (from > to || from >= stream->size) {
        reply(QString("HTTP/1.1 416 Range Not Satisfiable\r\nContent-Range: bytes */%1\r\nContent-Length: 0\r\n")
                  .arg(stream->size).toLatin1());
        socket->disconnectFromHost();
        return;
    }
    QByteArray head = ranged ? QByteArray("HTTP/1.1 206 Partial Content\r\n") : QByteArray("HTTP/1.1 200 OK\r\n");
    head += "Accept-Ranges: bytes\r\nContent-Type: " + stream->mime.toLatin1() + "\r\n";
    head += "Content-Length: " + QByteArray::number(to - from + 1) + "\r\n";
    if (ranged)
        head += QString("Content-Range: bytes %1-%2/%3\r\n").arg(from).arg(to).arg(stream->size).toLatin1();
    reply(head);
    if (method == "HEAD") {
        socket->disconnectFromHost();
        return;
    }
    client.sending = true;
    client.next = from;
    client.last = to;
    pump();
}

void StreamServer::pump() {
    bool waiting = false;
    // Closing a socket can drop it from m_clients at once, so they are
    // closed after the walk over it.
    QList<QTcpSocket *> giveUp, done;
    for (auto it = m_clients.begin(); it != m_clients.end(); ++it) {
        QTcpSocket *socket = it.key();
        Client &client = it.value();
        if (!client.sending || socket->state() != QAbstractSocket::ConnectedState)
            continue;
        const Stream stream = m_streams.value(client.token);
        QFile file(stream.file);
        const qint64 onDisk = QFileInfo(stream.file).size();
        while (client.next <= client.last && socket->bytesToWrite() < buffered) {
            if (client.next >= onDisk) {
                if (stream.failed || (stream.complete && onDisk <= client.next)) {
                    // It won't come: let the player go rather than wait forever.
                    giveUp << socket;
                } else {
                    waiting = true;
                }
                break;
            }
            if (!file.isOpen() && !file.open(QIODevice::ReadOnly)) {
                waiting = true;
                break;
            }
            file.seek(client.next);
            const QByteArray bytes = file.read(std::min({chunk, onDisk - client.next, client.last - client.next + 1}));
            if (bytes.isEmpty())
                break;
            socket->write(bytes);
            client.next += bytes.size();
        }
        if (client.next > client.last && socket->state() == QAbstractSocket::ConnectedState) {
            client.sending = false;
            done << socket;
        }
    }
    for (QTcpSocket *socket : giveUp)
        socket->abort();
    for (QTcpSocket *socket : done)
        socket->disconnectFromHost();
    if (waiting && !m_timer.isActive())
        m_timer.start();
    else if (!waiting)
        m_timer.stop();
}
