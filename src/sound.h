#pragma once

#include <QDBusConnection>
#include <QJsonArray>
#include <QObject>
#include <QProcess>
#include <QSet>
#include <QTimer>

class Player;

// What else the computer is doing with sound. Songbook pauses when another
// player or a browser tab starts playing, and plays on a moment after it
// stops; and it pauses when headphones go away, so the song doesn't carry on
// out loud.
class Sound : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool pauseForOthers READ pauseForOthers WRITE setPauseForOthers NOTIFY changed)
    Q_PROPERTY(bool pauseOnUnplug READ pauseOnUnplug WRITE setPauseOnUnplug NOTIFY changed)

public:
    static constexpr qint64 quietMs = 3000;    // this much silence, then play on

    explicit Sound(Player *player, QObject *parent = nullptr);
    ~Sound() override;
    // Begin following the bus and the sound server (not done in tests).
    void watch(const QDBusConnection &bus = QDBusConnection::sessionBus());

    bool pauseForOthers() const { return m_others; }
    void setPauseForOthers(bool on);
    bool pauseOnUnplug() const { return m_unplug; }
    void setPauseOnUnplug(bool on);

    // One look at the bus: which other players sound now, and whether ours
    // does. "pause", "play", or "" to leave things alone.
    QString step(const QSet<QString> &others, bool playing, qint64 nowMs);
    // Whether the default output is a pair of headphones, from pactl's JSON.
    static bool isHeadphones(const QString &defaultSink, const QJsonArray &sinks);

signals:
    void changed();

private:
    void look();
    void checkOutput();

    Player *m_player;
    bool m_others = true, m_unplug = true;
    // What sounded at the last look: only a new one pauses us, so starting a
    // song over a playing tab is left alone.
    QSet<QString> m_before;
    bool m_started = false, m_waiting = false, m_looking = false, m_checking = false, m_again = false;
    qint64 m_quietSince = 0;
    bool m_headphones = false;
    QDBusConnection m_bus;
    QTimer m_timer;
    QProcess m_subscribe;
};
