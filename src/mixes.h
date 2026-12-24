#pragma once

#include <QObject>
#include <QPointer>
#include <QSet>
#include <QVariantList>

class Player;
class QProcess;
class Store;

// A YouTube mix as a station: from a song (the user's own, found on YouTube by its
// name, or a YouTube one), YouTube's endless mix of songs like it plays as
// the queue; a few songs from its end, more are fetched (the mix of the song
// playing then), those heard already passed over. The mixes the user started are
// kept, to start again.
class Mixes : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    Q_PROPERTY(QString error READ error NOTIFY changed)
    // The mixes the user started: {kind "mix", id, name, source}.
    Q_PROPERTY(QVariantList mixes READ mixes NOTIFY changed)

public:
    Mixes(Store *store, Player *player, const QString &ytdlp, const QString &keptFile = QString(), QObject *parent = nullptr);
    ~Mixes() override;

    bool busy() const { return m_fetching != nullptr; }
    QString error() const { return m_error; }
    QVariantList mixes() const;

    // A mix from a song: its path (yt:<id> is its own seed; anything else is
    // found on YouTube by `name`, "Artist - Title").
    Q_INVOKABLE void start(const QString &path, const QString &name);
    // Let a kept mix go.
    Q_INVOKABLE void forget(const QString &id);

    static constexpr int perFetch = 30;    // a mix's first songs (it never ends)

signals:
    void changed();
    // A mix began playing: its name, for a word to the user.
    void started(const QString &name);
    // It couldn't: why, once.
    void failed(const QString &reason);

private:
    void fetchMix(const QString &id, bool first, const QString &name);
    void onSong();
    void remember(const QString &id, const QString &name);
    void save();

    Store *m_store;
    Player *m_player;
    QString m_ytdlp, m_keptFile, m_error;
    QPointer<QProcess> m_fetching;
    QList<QVariantMap> m_kept;    // id, name, at
    QSet<QString> m_heard;        // the playing mix's songs, so none comes twice
    bool m_active = false;
    bool m_updating = false;    // the queue is being changed by the mix itself
    int m_unplayed = 0;         // more fetched while nothing played: two, and the mix stops
};
