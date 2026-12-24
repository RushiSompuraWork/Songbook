#pragma once

#include <QHash>
#include <QObject>
#include <QStringList>

class QNetworkAccessManager;

// Pictures for what the list and the card show: the art inside a song file
// (taken out by ffmpeg, made small), a folder's own picture (cover.jpg and
// the like) or else its first song's, a YouTube video's thumbnail. Each is
// kept as a small JPEG in the cache, named by the song and its size and
// date, so a changed file is read again; a song with no picture is noted,
// and asked about only once. url() answers at once with what is known and
// starts the rest in the background; changed() says when more is known.
class Covers : public QObject {
    Q_OBJECT
    Q_PROPERTY(int revision READ revision NOTIFY changed)

public:
    explicit Covers(const QString &cacheDir, const QString &ffmpeg = "ffmpeg",
                    const QString &thumbBase = "https://i.ytimg.com", QObject *parent = nullptr);

    int revision() const { return m_revision; }
    // A file:// address of the picture for a song file, a folder or a
    // "yt:<id>" song; "" while it is being found, or when there is none.
    Q_INVOKABLE QString url(const QString &key);
    // A picture from the web for what has an address for one (a station's
    // logo): http or https only, at most 1 MB, kept like the rest.
    Q_INVOKABLE QString logo(const QString &key, const QString &address);
    // For the tests: logos from this computer allowed.
    void allowLocal(bool on) { m_allowLocal = on; }
    // For a folder without a picture of its own: up to four of its songs,
    // whose pictures make a 2x2 mosaic; none when it has its own picture
    // or fewer than two songs.
    Q_INVOKABLE QStringList mosaicOf(const QString &folder);
    // How many are being found now (for tests).
    int pending() const { return int(m_queue.size()) + m_running; }

signals:
    void changed();

private:
    QString cacheFile(const QString &key) const;
    QString folderPicture(const QString &folder) const;
    void pump();
    void found(const QString &key, const QString &file);

    void fetchPicture(const QString &key, const QUrl &url, bool logo, int hops);

    bool m_allowLocal = false;
    QString m_dir, m_ffmpeg, m_thumbBase;
    QHash<QString, QString> m_known;    // key -> picture file, or "" for none
    QHash<QString, QString> m_addresses;    // key -> where its picture is on the web
    QHash<QString, QStringList> m_mosaics;    // folder -> the songs of its mosaic
    QStringList m_queue;
    int m_running = 0;
    int m_revision = 0;
    QNetworkAccessManager *m_net = nullptr;
};
