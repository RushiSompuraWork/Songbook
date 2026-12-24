#pragma once

#include <QHash>
#include <QList>
#include <QObject>
#include <QVariantMap>

class QProcess;
class Store;

// Saving online songs into the music folder, as the Python Songbook does:
// Music/YouTube or Music/SoundCloud, "<title> [<id>].opus", its title and
// artist inside the file. The saved file is tied to the online song (its
// byte hash is an alias of yt:<id>), so its likes, tags and plays follow it.
class Downloads : public QObject {
    Q_OBJECT
    // key -> how far it has got, 0 to 100; -1 while yt-dlp gets ready.
    Q_PROPERTY(QVariantMap active READ active NOTIFY changed)
    // "opus", as YouTube sends it, or "mp3", which plays everywhere.
    Q_PROPERTY(QString format READ format WRITE setFormat NOTIFY formatChanged)
    // Cut sponsors, self-promotion and non-music parts (SponsorBlock).
    Q_PROPERTY(bool cutAds READ cutAds WRITE setCutAds NOTIFY formatChanged)
    Q_PROPERTY(int waiting READ waiting NOTIFY changed)

public:
    Downloads(const QString &musicRoot, Store *store, const QString &ytdlp = QString(), QObject *parent = nullptr);
    ~Downloads() override;

    QVariantMap active() const { return m_active; }
    // Where songs are saved: one folder under the music folder, "Song".
    QString folderFor(const QString &key) const;
    QString folder() const { return m_folder; }
    QString format() const { return m_format; }
    void setFormat(const QString &format) {
        const QString to = format == "mp3" ? format : QStringLiteral("opus");
        if (to != m_format) {
            m_format = to;
            emit formatChanged();
        }
    }
    void setFolder(const QString &folder) { m_folder = folder; }

    bool cutAds() const { return m_cutAds; }
    void setCutAds(bool on) {
        if (on != m_cutAds) {
            m_cutAds = on;
            emit formatChanged();
        }
    }
    int waiting() const { return int(m_queue.size()); }

    // Save the song, into a folder of that name under the music folder when
    // one is given; false when it can't start (not online, no yt-dlp, already
    // going).
    Q_INVOKABLE bool download(const QString &key, const QString &folderName = QString());
    // Many songs, one after another, none twice; how many were added.
    Q_INVOKABLE int downloadAll(const QStringList &keys, const QString &folderName = QString());

signals:
    void changed();
    void formatChanged();
    void finished(const QString &key, const QString &path);
    void failed(const QString &key, const QString &reason);

private:
    void next();

    QString m_root;
    bool m_cutAds = false;
    QList<QPair<QString, QString>> m_queue;    // key, folder name
    QString m_folder = "Song";
    QString m_format = "opus";
    Store *m_store;
    QString m_ytdlp;
    QVariantMap m_active;
    QHash<QString, QProcess *> m_running;
};
