#pragma once

#include <QDBusConnection>
#include <QObject>
#include <QVariantMap>

class Player;
class Store;

// "Continue in Songbook": the song a browser is playing (read from the media
// bus) is played here from the same place, and the browser paused. A YouTube
// address is used as it is; otherwise the song is searched for by name.
class Handoff : public QObject {
    Q_OBJECT
    // What a browser has on, or empty.
    Q_PROPERTY(QString title READ title NOTIFY changed)

public:
    Handoff(Player *player, Store *store, const QString &ytdlp = QString(), QObject *parent = nullptr,
            const QDBusConnection &bus = QDBusConnection::sessionBus());

    QString title() const { return m_song.value("title").toString(); }
    // Look again at what the browsers are playing.
    Q_INVOKABLE void look();
    Q_INVOKABLE void take();

    static bool isBrowser(const QString &service);
    // The yt: key in a browser's address, or empty.
    static QString keyOf(const QString &url);

signals:
    void changed();
    void failed(const QString &why);

private:
    void play(const QString &key, const QVariantMap &song);

    Player *m_player;
    Store *m_store;
    QString m_ytdlp;
    QDBusConnection m_bus;
    QVariantMap m_song;    // title, artist, url, position (ms), length (ms), service
    bool m_taking = false;
};
