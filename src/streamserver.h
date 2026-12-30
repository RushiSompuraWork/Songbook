#pragma once

#include <QHash>
#include <QObject>
#include <QSet>
#include <QTcpServer>
#include <QTimer>
#include <QUrl>

class QTcpSocket;

// Hands a file that is still downloading to the player, over HTTP on this
// computer only (127.0.0.1): the player asks for the bytes it wants, and the
// server sends them as they land on disk, so a song plays while it downloads
// and a jump ahead waits for that part to arrive. YouTube's own addresses
// refuse the player now and then; yt-dlp, which downloads, gets around that.
class StreamServer : public QObject {
    Q_OBJECT

public:
    explicit StreamServer(QObject *parent = nullptr);
    ~StreamServer() override;

    bool listening() const { return m_server.isListening(); }
    quint16 port() const { return m_server.serverPort(); }

    // An address for `file`, which will be `size` bytes once whole.
    QUrl serve(const QString &file, qint64 size, const QString &mime);
    // The download of `file` ended: whole, or failed (its listeners are let go).
    void finished(const QString &file, bool ok);

private:
    struct Stream {
        QString file, mime;
        qint64 size = 0;
        bool complete = false;
        bool failed = false;
    };
    struct Client {
        QByteArray request;
        QString token;
        qint64 next = 0, last = -1;    // the bytes still to send
        bool sending = false;
    };

    void read(QTcpSocket *socket);
    void respond(QTcpSocket *socket, Client &client);
    void pump();

    QTcpServer m_server;
    QTimer m_timer;    // runs while a listener waits for bytes not on disk yet
    QHash<QString, Stream> m_streams;    // by token
    QHash<QTcpSocket *, Client> m_clients;
};
