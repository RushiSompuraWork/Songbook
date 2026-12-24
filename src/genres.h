#pragma once

#include <QObject>
#include <QStringList>
#include <QTimer>

class QNetworkAccessManager;
class Store;

// Genres for the user's own songs, which their files almost never carry (most say
// nothing, or YouTube's "Music"): each song looked up once on Apple's free
// iTunes search by its title and artist, in the background and slowly (it
// allows about 20 searches a minute), and its genre kept with it in the
// store. A result counts only when its title is the song's. One not found is
// tried again after 30 days. The user may turn it off: the titles go to Apple.
class Genres : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool enabled READ enabled WRITE setEnabled NOTIFY changed)
    Q_PROPERTY(bool running READ running NOTIFY changed)
    Q_PROPERTY(int done READ done NOTIFY changed)
    Q_PROPERTY(int total READ total NOTIFY changed)
    // Last.fm, beside Apple: listeners' tags for each song ("lofi, chill,
    // sad"), with the user's own free key (none: Apple alone).
    Q_PROPERTY(QString lastfmKey READ lastfmKey WRITE setLastfmKey NOTIFY changed)
    Q_PROPERTY(QString lastfmError READ lastfmError NOTIFY changed)

public:
    // `api`: the search's address (a test gives its own); `country`: the
    // store to ask (the songs the user hears are in the user's own country's store).
    explicit Genres(Store *store, const QString &api = QStringLiteral("https://itunes.apple.com/search"),
                    const QString &country = QString(), QObject *parent = nullptr,
                    const QString &lastfmApi = QStringLiteral("https://ws.audioscrobbler.com/2.0/"));

    bool enabled() const { return m_enabled; }
    void setEnabled(bool on);
    bool running() const { return !m_todo.isEmpty() || m_busy; }
    int done() const { return m_done; }
    int total() const { return m_total; }
    QString lastfmKey() const { return m_lastfmKey; }
    void setLastfmKey(const QString &key);
    QString lastfmError() const { return m_lastfmError; }
    // Last.fm's tags for a song as kept: its most-used ones that say
    // something (not "seen live", "favorites" or the artist's own name).
    static QStringList goodTags(const QByteArray &json, const QString &artist);

    // Look up the songs without a genre yet (once the user's library is read).
    Q_INVOKABLE void start();
    // Time between two searches (the tests make it short).
    void setPause(int ms) { m_pause.setInterval(ms); }
    // The rest after a failed lookup (30 s; doubled when told to slow down).
    void setRest(int ms) { m_rest = ms; }

    // A song's title as it is searched for: no "(Official Video)", "[id]",
    // "| lyrics", "ft. someone" or "Slowed and Reverb".
    static QString cleanTitle(const QString &title);
    // Title and artist as they are best searched: a YouTube channel isn't an
    // artist ("SonyMusicVEVO"), and "Artist - Song" in a title is both.
    static QPair<QString, QString> songOf(const QString &title, const QString &creator);
    // Is the song found the one the user has? Its title is the user's (the user's title and
    // artist may be the wrong way round, as file names have them), and its
    // artist is the user's. A song with no artist is never taken: it can't be told
    // from a stranger's song of the same name.
    static bool sameSong(const QString &title, const QString &artist, const QString &foundTitle, const QString &foundArtist);

signals:
    void changed();
    // Some genres were found: search should read them.
    void found();

private:
    struct Song {
        QString id, title, artist;
        bool needGenre = true, needTags = false;
    };
    void next();
    void askApple(const Song &song);
    void askLastfm(const Song &song, const QString &title, const QString &artist, bool swapped);
    void finish(const Song &song, bool foundSomething);
    void keep(const QString &id, const QString &field, const QVariant &value);

    Store *m_store;
    QString m_api, m_country, m_lastfmApi, m_lastfmKey, m_lastfmError;
    QNetworkAccessManager *m_net;
    QList<Song> m_todo;
    QTimer m_pause;
    bool m_enabled = false, m_busy = false;
    int m_done = 0, m_total = 0, m_foundSince = 0;
    int m_failures = 0, m_rest = 30000;    // lookups failed in a row (no network): three, and the round stops
};
