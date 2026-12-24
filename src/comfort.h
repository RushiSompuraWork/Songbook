#pragma once

#include <QObject>
#include <QStringList>
#include <QVariantList>

#include <functional>

class Loudness;
class Player;
class Prefs;
class Sleep;

// The small comforts, each with its switch in Settings: fades, going back a
// little after a long pause, even loudness, a notice of the song, its title
// on the bar. Kept in the settings and handed to the player.
class Comfort : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool fade READ fade WRITE setFade NOTIFY changed)
    Q_PROPERTY(int join READ join WRITE setJoin NOTIFY changed)            // seconds, 0 off
    Q_PROPERTY(bool sleepFade READ sleepFade WRITE setSleepFade NOTIFY changed)
    Q_PROPERTY(int rewind READ rewind WRITE setRewind NOTIFY changed)      // seconds, 0 off
    Q_PROPERTY(bool even READ even WRITE setEven NOTIFY changed)
    Q_PROPERTY(bool notify READ notify WRITE setNotify NOTIFY changed)
    Q_PROPERTY(bool barTitle READ barTitle WRITE setBarTitle NOTIFY changed)
    // The tour: shown once on a new computer, and from Settings.
    Q_PROPERTY(bool firstRun READ firstRun NOTIFY changed)

public:
    Comfort(Prefs *prefs, Player *player, Sleep *sleep, Loudness *loudness, bool firstRun, QObject *parent = nullptr);

    bool fade() const { return flag("comfort/fade", true); }
    int join() const { return number("comfort/join", 0); }
    bool sleepFade() const { return flag("comfort/sleepFade", true); }
    int rewind() const { return number("comfort/rewind", 10); }
    bool even() const { return flag("comfort/even", true); }
    bool notify() const { return flag("comfort/notify", false); }
    bool barTitle() const { return flag("comfort/barTitle", false); }
    bool firstRun() const { return m_firstRun; }
    void setFade(bool on) { keep("comfort/fade", on); }
    void setJoin(int seconds) { keep("comfort/join", seconds); }
    void setSleepFade(bool on) { keep("comfort/sleepFade", on); }
    void setRewind(int seconds) { keep("comfort/rewind", seconds); }
    void setEven(bool on);
    void setNotify(bool on) { keep("comfort/notify", on); }
    void setBarTitle(bool on) { keep("comfort/barTitle", on); }

    // The songs to measure when loudness is evened out.
    void setLibrary(std::function<QStringList()> songs) { m_songs = std::move(songs); }
    void measureLibrary();
    // The programs Songbook uses: {name, found, what}.
    Q_INVOKABLE static QVariantList programs();
    Q_INVOKABLE void tourSeen();

signals:
    void changed();

private:
    bool flag(const char *key, bool fallback) const;
    int number(const char *key, int fallback) const;
    void keep(const char *key, const QVariant &value);
    void apply();

    Prefs *m_prefs;
    Player *m_player;
    Sleep *m_sleep;
    Loudness *m_loudness;
    bool m_firstRun;
    std::function<QStringList()> m_songs;
};
