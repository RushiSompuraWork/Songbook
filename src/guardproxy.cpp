#include "guardproxy.h"
#include "stationcheck.h"

#include <QDesktopServices>
#include <QHostInfo>
#include <QNetworkProxy>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTimer>

#include <memory>

namespace {

constexpr qint64 kHeld = 1 << 20;    // waiting to be taken, at most

// What one side says, to the other, no faster than it is taken.
void pass(QTcpSocket *from, QTcpSocket *to) {
    from->setReadBufferSize(kHeld);
    const auto move = [from, to] {
        while (to->state() == QAbstractSocket::ConnectedState && to->bytesToWrite() < kHeld && from->bytesAvailable() > 0)
            to->write(from->read(64 * 1024));
    };
    QObject::connect(from, &QTcpSocket::readyRead, to, move);
    QObject::connect(to, &QTcpSocket::bytesWritten, from, move);
    move();
}

void turnAway(QTcpSocket *client, const char *status) {
    client->write("HTTP/1.1 " + QByteArray(status) + "\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
    client->disconnectFromHost();
}

// Connects to the first of the checked addresses that answers.
void reach(QTcpSocket *client, QList<QHostAddress> addresses, quint16 port, const QByteArray &send, bool tunnel) {
    if (addresses.isEmpty())
        return turnAway(client, "502 Bad Gateway");
    auto *server = new QTcpSocket(client);
    server->setProxy(QNetworkProxy::NoProxy);    // never through itself
    const QHostAddress address = addresses.takeFirst();
    auto joined = std::make_shared<bool>(false);
    QObject::connect(server, &QTcpSocket::connected, client, [client, server, send, tunnel, joined] {
        *joined = true;
        if (tunnel)
            client->write("HTTP/1.1 200 Connection established\r\n\r\n");
        server->write(send);
        pass(client, server);
        pass(server, client);
    });
    QObject::connect(server, &QTcpSocket::errorOccurred, client, [=](QAbstractSocket::SocketError) {
        if (*joined)
            return;
        server->disconnect(client);
        server->deleteLater();
        reach(client, addresses, port, send, tunnel);
    });
    QObject::connect(server, &QTcpSocket::disconnected, client, [client, server] {
        client->write(server->readAll());    // the last of it
        client->disconnectFromHost();
    });
    // An address that says nothing (a broken IPv6 route) is given up on soon.
    if (!addresses.isEmpty())
        QTimer::singleShot(4000, server, [=] {
            if (*joined)
                return;
            server->disconnect(client);
            server->abort();
            server->deleteLater();
            reach(client, addresses, port, send, tunnel);
        });
    server->connectToHost(address, port);
}

} // namespace

GuardProxy::GuardProxy(Allow allow, QObject *parent) : QObject(parent), m_allow(std::move(allow)) {
    if (!m_allow)
        m_allow = [](const QHostAddress &a, quint16) { return StationCheck::isPublic(a); };
    m_thread.start();
    auto *host = new QObject;
    host->moveToThread(&m_thread);
    connect(&m_thread, &QThread::finished, host, &QObject::deleteLater);
    QMetaObject::invokeMethod(host, [this, host] {
        auto *server = new QTcpServer(host);
        server->setProxy(QNetworkProxy::NoProxy);
        if (!server->listen(QHostAddress::LocalHost))
            return;
        m_port = server->serverPort();
        connect(server, &QTcpServer::newConnection, host, [this, server] {
            while (QTcpSocket *client = server->nextPendingConnection())
                serve(client);
        });
    }, Qt::BlockingQueuedConnection);
}

GuardProxy::~GuardProxy() {
    if (m_installed) {
        qunsetenv("http_proxy");
        QDesktopServices::unsetUrlHandler("file");
        QNetworkProxy::setApplicationProxy(QNetworkProxy::DefaultProxy);
    }
    m_thread.quit();
    m_thread.wait();
}

// One request: "CONNECT host:port" (https), or "GET http://host/path".
void GuardProxy::serve(QTcpSocket *client) {
    connect(client, &QTcpSocket::disconnected, client, &QObject::deleteLater);
    auto head = std::make_shared<QByteArray>();
    auto first = std::make_shared<QMetaObject::Connection>();
    *first = connect(client, &QTcpSocket::readyRead, client, [this, client, head, first] {
        head->append(client->read(32 * 1024 - head->size()));
        const qsizetype end = head->indexOf("\r\n\r\n");
        if (end < 0) {
            if (head->size() >= 32 * 1024)
                client->abort();
            return;
        }
        disconnect(*first);
        const QList<QByteArray> lines = head->left(end).split('\n');
        const QList<QByteArray> asked = lines.value(0).trimmed().split(' ');
        const bool tunnel = asked.value(0) == "CONNECT";
        const QUrl url = tunnel ? QUrl("https://" + QString::fromLatin1(asked.value(1)))
                                : QUrl::fromEncoded(asked.value(1));
        const int port = url.port(tunnel ? 443 : 80);
        if (asked.size() != 3 || url.host().isEmpty() || port <= 0 || (!tunnel && url.scheme() != "http"))
            return turnAway(client, "400 Bad Request");
        QByteArray send;
        if (!tunnel) {
            QByteArray path = url.path(QUrl::FullyEncoded).toLatin1();
            if (path.isEmpty())
                path = "/";
            if (url.hasQuery())
                path += '?' + url.query(QUrl::FullyEncoded).toLatin1();
            send = asked.at(0) + ' ' + path + ' ' + asked.at(2) + "\r\n";
            for (qsizetype i = 1; i < lines.size(); ++i) {
                const QByteArray line = lines.at(i).trimmed(), low = line.toLower();
                if (!line.isEmpty() && !low.startsWith("proxy-") && !low.startsWith("connection:"))
                    send += line + "\r\n";
            }
            // One request a connection: the next is checked afresh.
            send += "Connection: close\r\n\r\n";
        }
        send += head->mid(end + 4);
        const auto go = [this, client, port, send, tunnel](const QList<QHostAddress> &addresses) {
            // Every address the name has must be allowed, as for stations.
            bool ok = !addresses.isEmpty();
            for (const QHostAddress &a : addresses)
                ok = ok && (m_allow(a, quint16(port)) || (a.isLoopback() && port == m_own));
            if (!ok) {
                if (!addresses.isEmpty())
                    ++m_refused;
                return turnAway(client, addresses.isEmpty() ? "502 Bad Gateway" : "403 Forbidden");
            }
            reach(client, addresses, quint16(port), send, tunnel);
        };
        QHostAddress literal;
        if (literal.setAddress(url.host()))
            return go({literal});
        QHostInfo::lookupHost(url.host(), client, [go](const QHostInfo &info) {
            go(info.error() == QHostInfo::NoError ? info.addresses() : QList<QHostAddress>());
        });
    });
}

bool GuardProxy::install() {
    if (!m_port || !qEnvironmentVariableIsEmpty("http_proxy"))
        return false;
    qputenv("http_proxy", "http://127.0.0.1:" + QByteArray::number(m_port));
    qunsetenv("no_proxy");    // no name is let past
    m_installed = true;
    // The app's own requests too: what was checked is what is connected to.
    QNetworkProxy::setApplicationProxy(QNetworkProxy(QNetworkProxy::HttpProxy, "127.0.0.1", m_port));
    QDesktopServices::setUrlHandler("file", this, "open");
    return true;
}

void GuardProxy::outside(const std::function<void()> &what) {
    if (!m_installed)
        return what();
    const QByteArray ours = qgetenv("http_proxy");
    qunsetenv("http_proxy");
    what();
    qputenv("http_proxy", ours);
}

void GuardProxy::open(const QUrl &url) {
    QDesktopServices::unsetUrlHandler("file");
    outside([&url] { QDesktopServices::openUrl(url); });
    QDesktopServices::setUrlHandler("file", this, "open");
}
