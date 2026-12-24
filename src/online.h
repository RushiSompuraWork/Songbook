#pragma once

#include <QHash>
#include <QObject>
#include <QStringList>
#include <QUrl>
#include <QVariantList>
#include <QVariantMap>

#include <functional>

class QProcess;
class Store;
class StreamServer;

// Songs from YouTube and SoundCloud, through yt-dlp, the program that knows
// how to reach them. A song online is named as the Python Songbook names it:
// yt:<video id>, sc:<track id>.
//
// Searching asks yt-dlp for a source's first results. Playing differs by
// source: SoundCloud's stream address plays as it is; YouTube's addresses
// refuse the player now and then, so yt-dlp downloads the song into the cache
// and the player streams it from there as it arrives (StreamServer). A song
// already in the cache plays from it at once, and offline.
class Online : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantMap waits READ waits NOTIFY waitsChanged)
    Q_PROPERTY(bool available READ available CONSTANT)
    Q_PROPERTY(QVariantMap results READ results NOTIFY resultsChanged)
    Q_PROPERTY(QVariantMap searching READ searching NOTIFY resultsChanged)
    Q_PROPERTY(QVariantMap errors READ errors NOTIFY resultsChanged)
    // The songs kept for streaming (not ones saved to the user's library): their
    // size, and the most there may be before the oldest heard go (MB).
    Q_PROPERTY(qint64 cacheBytes READ cacheBytes NOTIFY cacheChanged)
    Q_PROPERTY(int cacheLimitMb READ cacheLimitMb WRITE setCacheLimitMb NOTIFY cacheChanged)

public:
    // The yt-dlp it runs (for others that need it too).
    QString ytdlp() const { return m_ytdlp; }
    // `ytdlp` empty means the one on PATH.
    Online(const QString &cacheDir, StreamServer *server, Store *store = nullptr, const QString &ytdlp = QString(),
           QObject *parent = nullptr);
    ~Online() override;

    bool available() const;
    // Songs YouTube is making wait: key -> when it may start (ms since 1970).
    QVariantMap waits() const { return m_waits; }
    QVariantMap results() const { return m_results; }
    QVariantMap searching() const { return m_searching; }
    QVariantMap errors() const { return m_errors; }

    static bool isOnline(const QString &key);
    // Anything not a file on disk: an online song, a station, a song on the web.
    static bool isRemote(const QString &key) {
        return isOnline(key) || key.startsWith("radio:") || key.startsWith("web:");
    }
    static QString pageOf(const QString &key);
    static QString sourceName(const QString &source);

    // The first results for `query` from "yt" or "sc", into results[source].
    Q_INVOKABLE void search(const QString &source, const QString &query);
    // Keep a song's name in the store, so it can be liked, tagged and counted.
    Q_INVOKABLE void remember(const QString &key);

    // An address for the player, or why there is none. Called back once.
    // The sound of something live: its address, asked each time.
    void live(const QUrl &page, std::function<void(const QUrl &, const QString &)> done);
    void prepare(const QString &key, std::function<void(const QUrl &, const QString &)> done);
    // Start a YouTube song downloading into the cache ahead of time, so it
    // plays at once when its turn comes; YouTube makes each song wait a few
    // seconds before it may download. Does nothing for one there already.
    Q_INVOKABLE void prefetch(const QString &key);

    qint64 cacheBytes() const { return m_cacheBytes; }
    int cacheLimitMb() const { return m_cacheLimitMb; }
    void setCacheLimitMb(int mb);
    // Songs not to let go of now (the one playing and the next).
    void setKeep(const QStringList &keys) { m_keep = keys; }
    // The cache down to its limit (0: all it can), the songs heard longest
    // ago first; never one being fetched, or kept. How much went (bytes).
    Q_INVOKABLE qint64 trimCache(qint64 limitBytes = -1);
    Q_INVOKABLE qint64 emptyCache() { return trimCache(0); }
    // The whole song in the cache, or an empty string.
    QString cached(const QString &key) const;
    // What the last search said about a song: title, creator, duration.
    QVariantMap infoOf(const QString &key) const;

signals:
    void cacheChanged();
    void waitsChanged();
    void resultsChanged();
    // A song finished downloading into the cache.
    void fetched(const QString &key, const QString &file);

private:
    struct Fetch {
        QProcess *process = nullptr;
        QString file;
        qint64 size = -1;
        bool exact = false;
        QList<std::function<void(const QUrl &, const QString &)>> waiting;
        QUrl url;
    };
    void fetch(const QString &key);
    void lookUp(const QString &key, std::function<void(const QUrl &, const QString &)> done);
    QString cacheName(const QString &key) const;

    QString m_cacheDir;
    qint64 m_cacheBytes = 0;
    int m_cacheLimitMb = 1000;
    QStringList m_keep;
    StreamServer *m_server;
    Store *m_store;
    QString m_ytdlp;
    QVariantMap m_results, m_searching, m_errors;
    QHash<QString, QProcess *> m_searches;
    QHash<QString, QVariantMap> m_info;
    QHash<QString, Fetch> m_fetches;
    QVariantMap m_waits;
};
