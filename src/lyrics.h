#pragma once

#include <QHash>
#include <QObject>
#include <QVariantList>
#include <QVariantMap>

class QNetworkAccessManager;
class Store;

// The words of the song playing, from lrclib.net (free, no account): timed
// line by line where it has them, so the line being sung can be lit, else
// plain. A result counts only when its title and artist are the song's (and
// its length is near, when known). Found lyrics are kept, and "none" too,
// so a song isn't asked for twice. The user may turn it off: the song's title and
// artist go to lrclib.
class Lyrics : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool loading READ loading NOTIFY changed)
    Q_PROPERTY(QString error READ error NOTIFY changed)
    Q_PROPERTY(QString song READ song NOTIFY changed)          // "Artist - Title", as looked for
    Q_PROPERTY(QString plain READ plain NOTIFY changed)
    // Timed lines: {ms, text}; empty when only plain words are known.
    Q_PROPERTY(QVariantList lines READ lines NOTIFY changed)
    Q_PROPERTY(bool enabled READ enabled WRITE setEnabled NOTIFY enabledChanged)

public:
    explicit Lyrics(Store *store, const QString &cacheFile = QString(),
                    const QString &api = QStringLiteral("https://lrclib.net/api"), QObject *parent = nullptr);

    bool loading() const { return m_loading; }
    QString error() const { return m_error; }
    QString song() const { return m_song; }
    QString plain() const { return m_plain; }
    QVariantList lines() const { return m_lines; }
    bool enabled() const { return m_enabled; }
    void setEnabled(bool on);

    // The song playing: its path (a file, yt:, sc:, radio:), the name the
    // player shows, its length, and what a station says it plays.
    Q_INVOKABLE void find(const QString &path, const QString &shown, qint64 durationMs, const QString &stationSays = QString());
    // The line sung at this moment (-1: before the first).
    Q_INVOKABLE int lineAt(qint64 ms) const;

    // "[01:02.50] words" lines, in time order (a line may carry two times).
    static QVariantList parseSynced(const QString &text);
    // The words in a file beside the song (.lrc, .srt, .vtt or .txt, of the
    // song's own name), as lrclib would give them; empty when there is none.
    static QVariantMap besideSong(const QString &path);

signals:
    void changed();
    void enabledChanged();

private:
    QPair<QString, QString> songOf(const QString &path, const QString &shown, const QString &stationSays) const;
    void ask(const QString &key, const QString &title, const QString &artist, int seconds, bool timed);
    void search(const QString &key, const QString &title, const QString &artist, int seconds, bool timed, bool swapped = false);
    void show(const QVariantMap &found, bool timed);
    void keep(const QString &key, const QVariantMap &found);

    Store *m_store;
    QString m_cacheFile, m_api;
    QNetworkAccessManager *m_net;
    QHash<QString, QVariantMap> m_kept;
    QString m_song, m_plain, m_error;
    QVariantList m_lines;
    bool m_loading = false, m_enabled = true;
    int m_generation = 0;
};
