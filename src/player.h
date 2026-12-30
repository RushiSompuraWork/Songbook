#pragma once

#include <QTimer>
#include <QHash>
#include <QJsonObject>
#include <QMap>
#include <QUrl>
#include <QObject>
#include <QStringList>
#include <QVariantList>

#include <functional>
#include <memory>

class QAudioOutput;
class QMediaPlayer;

// Plays a queue of song files: a song picked in a folder, then the ones after
// it, and whatever was added to up next. Qt's own player is used so the same
// code plays on Linux, Windows and macOS without a separate player program.
//
// The queue is the order songs will play in. Shuffle reorders what comes after
// the current song and keeps the order it came in, so turning it off goes
// back to that.
class StationTitles;

class Player : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool active READ active NOTIFY songChanged)
    Q_PROPERTY(QString title READ title NOTIFY songChanged)
    Q_PROPERTY(QString path READ path NOTIFY songChanged)
    Q_PROPERTY(int queueIndex READ queueIndex NOTIFY songChanged)
    Q_PROPERTY(int queueLength READ queueLength NOTIFY queueChanged)
    Q_PROPERTY(QVariantList upNext READ upNext NOTIFY queueChanged)
    Q_PROPERTY(bool shuffle READ shuffle NOTIFY queueChanged)
    Q_PROPERTY(QString repeat READ repeat NOTIFY repeatChanged)
    Q_PROPERTY(bool playing READ playing NOTIFY playingChanged)
    Q_PROPERTY(bool loading READ loading NOTIFY loadingChanged)
    // Asked to play and no sound yet: an address being found, a station
    // connecting, a stream run dry.
    Q_PROPERTY(bool connecting READ connecting NOTIFY loadingChanged)
    Q_PROPERTY(bool live READ live NOTIFY songChanged)
    // Songs, stations and book folders each keep their own place: which of
    // them is loaded, and what the other two were left at.
    Q_PROPERTY(QString kind READ kind NOTIFY songChanged)
    Q_PROPERTY(QVariantMap left READ left NOTIFY songChanged)
    Q_PROPERTY(QString nowPlaying READ nowPlaying NOTIFY songChanged)
    Q_PROPERTY(QVariantList stationSongs READ stationSongs NOTIFY songChanged)
    Q_PROPERTY(bool stationSilent READ stationSilent NOTIFY songChanged)
    Q_PROPERTY(qint64 position READ position NOTIFY positionChanged)
    Q_PROPERTY(qint64 duration READ duration NOTIFY durationChanged)
    Q_PROPERTY(QString error READ error NOTIFY errorChanged)
    // How loud, 0 to 100; heard as people hear loudness, not as raw gain.
    Q_PROPERTY(int volume READ volume WRITE setVolume NOTIFY volumeChanged)

public:
    explicit Player(QObject *parent = nullptr);
    // A folder was renamed: every song held from it has its new address.
    void moveFolder(const QString &from, const QString &to);
    // A file renamed, or gone to the trash: what is held follows.
    void moveFile(const QString &from, const QString &to);
    void dropFile(const QString &path);
    ~Player() override;

    bool active() const { return m_index >= 0; }
    QString title() const;
    QString path() const { return active() ? m_queue.at(m_index) : QString(); }
    int queueIndex() const { return m_index; }
    int queueLength() const { return int(m_queue.size()); }
    QStringList queue() const { return m_queue; }
    // The current song and what comes after it: index, name, path, current.
    QVariantList upNext() const;
    bool shuffle() const { return m_shuffle; }
    QString repeat() const { return m_repeat; }
    bool playing() const { return m_playing; }
    // An online song on its way: its address being found, or its first bytes.
    bool loading() const { return m_loading; }
    bool connecting() const { return m_loading || m_connecting; }
    // A song file this long keeps its own place, as a book does.
    static constexpr qint64 longMs = 20 * 60 * 1000;
    void setPlaces(std::function<qint64(const QString &)> get, std::function<void(const QString &, qint64)> set) {
        m_getPlace = std::move(get);
        m_setPlace = std::move(set);
    }
    // "song", "radio" or "book"; empty when nothing is loaded.
    QString kind() const { return active() ? kindOf(path()) : QString(); }
    // kind -> {title, path, position, duration} of what was left there.
    QVariantMap left() const;
    // Audio under these folders is a book.
    void setBookRoot(const QString &root) { m_bookRoot = root; }
    QString kindOf(const QString &path) const;
    // How fast books are heard; songs and stations play as they are.
    void setBookRate(double rate);
    // Play or pause that one: the other's place is kept first.
    Q_INVOKABLE void resume(const QString &kind);
    // A radio station: no end, no seeking.
    bool live() const { return path().startsWith("radio:"); }
    // What a station says it plays now.
    QString nowPlaying() const { return live() ? m_streamTitle : QString(); }
    // What the station has named since it was tuned in, newest first: {title, at}.
    QVariantList stationSongs() const { return live() ? m_stationSongs : QVariantList(); }
    void noteStationSong(const QString &title);
    bool stationSilent() const { return live() && m_stationSilent; }

    // How an online song (yt:…, sc:…) becomes an address to play; it calls
    // back once, with the address or why there is none.
    using Resolver = std::function<void(const QString &key, std::function<void(const QUrl &, const QString &)>)>;
    void setResolver(Resolver resolver) { m_resolver = std::move(resolver); }
    // Names for songs that have no file name to show: key -> name.
    Q_INVOKABLE void setTitles(const QVariantMap &titles);
    qint64 position() const { return m_position; }
    qint64 duration() const { return m_duration; }
    QString error() const { return m_error; }

    Q_INVOKABLE void playQueue(const QStringList &paths);
    // The list as the queue, playing from one in it (stations: so next and
    // previous move between them).
    Q_INVOKABLE void playQueueAt(const QStringList &paths, int index);
    // One song alone, from this far in.
    Q_INVOKABLE void playAt(const QString &path, qint64 ms);
    Q_INVOKABLE void togglePause();
    Q_INVOKABLE void play();
    Q_INVOKABLE void pause();
    Q_INVOKABLE void next();
    Q_INVOKABLE void previous();
    Q_INVOKABLE void seek(qint64 ms);
    Q_INVOKABLE void seekBy(qint64 ms);
    Q_INVOKABLE void stop();

    // Up next: to the end of the queue, or right after the current song.
    Q_INVOKABLE void addToEnd(const QStringList &paths);
    Q_INVOKABLE void playNext(const QStringList &paths);
    Q_INVOKABLE void removeAt(int index);
    // Move the song at index one place later (+1) or earlier (-1); never
    // before or onto the current song. Its new index, or -1.
    Q_INVOKABLE int move(int index, int by);
    // Dragged: the song at `from` to the place `to`, both after the one playing.
    Q_INVOKABLE bool moveTo(int from, int to);
    // Everything after the song playing, taken out and given back (for Undo).
    Q_INVOKABLE QStringList clearUpNext();
    Q_INVOKABLE void jumpTo(int index);
    Q_INVOKABLE void toggleShuffle();
    // off, then all, then one, then off.
    Q_INVOKABLE void cycleRepeat();

    // What to save, and putting it back on the next start: the queue, the
    // song and the place in it, shuffle and repeat. A restored song waits,
    // paused, until it is played.
    QJsonObject state() const;
    void restore(const QJsonObject &state);

    // Stop when this song ends, rather than going on (the sleep timer).
    void setStopAfterCurrent(bool stop) { m_stopAfterCurrent = stop; }
    bool stopAfterCurrent() const { return m_stopAfterCurrent; }

    // Comforts, all off until asked for: a short fade on pause and resume, a
    // fade out and in between songs, going back a little after a long pause.
    void setFade(int ms) { m_fadeMs = ms; }
    void setJoin(int ms) { m_joinMs = ms; }
    void setRewind(int ms) { m_rewindMs = ms; }
    void setLongPause(qint64 ms) { m_longPauseMs = ms; }
    // Pause, the sound falling away over this long (the sleep timer).
    void pauseOver(int ms);
    // What a song's own level multiplies the volume by (even loudness).
    void setLevelProvider(std::function<double(const QString &)> level) { m_levelOf = std::move(level); }
    void refreshLevel();
    // Silences the output; the tests play real files without a sound.
    void setMuted(bool muted);
    int volume() const { return m_volume; }
    void setVolume(int volume);

signals:
    void volumeChanged();
    void songChanged();
    void queueChanged();
    void repeatChanged();
    void playingChanged();
    void loadingChanged();
    void positionChanged();
    void durationChanged();
    void errorChanged();
    // A jump within the song, to this place.
    void seeked(qint64 ms);
    // A song ended and, as asked, nothing played after it.
    void stoppedAfterCurrent();
    // A song began, by its own choice or the queue's: counted as one play.
    void started(const QString &path);

private:
    void ensurePlayer();
    void load(int index, qint64 startAt = 0, bool counted = true);
    void ended();
    void setError(const QString &error);
    void shuffleAfterCurrent();
    void setLoading(bool loading);
    void setConnecting(bool connecting);
    void keepPlace();
    void changeKind(const QString &to);
    static bool isFile(const QString &path);
    void play(const QUrl &url, qint64 startAt);
    QString nameOf(const QString &path) const;

    // Made on the first song: creating Qt's player starts its decoder backend,
    // which probes the graphics card and would slow every launch.
    std::unique_ptr<QAudioOutput> m_output;
    std::unique_ptr<QMediaPlayer> m_player;
    QStringList m_queue;
    QStringList m_unshuffled;      // the queue in the order it came, while shuffled
    int m_index = -1;
    bool m_loaded = false;         // the current song is in Qt's player
    qint64 m_seekWhenLoaded = 0;
    bool m_shuffle = false;
    QString m_repeat = "off";
    bool m_playing = false;
    qint64 m_position = 0;
    qint64 m_duration = 0;
    QString m_error;
    bool m_muted = false;
    int m_volume = 100;
    bool m_loading = false;
    int m_generation = 0;          // which load an address that comes back is for
    // A live station that drops is tried again a few times before moving on.
    int m_retries = 0, m_retryIndex = -1;
    bool m_heard = false;          // this one has played some sound
    void dropped();
    Resolver m_resolver;
    QHash<QString, QString> m_titles;
    QString m_streamTitle;
    QVariantList m_stationSongs;
    StationTitles *m_stationTitles = nullptr;
    bool m_stationSilent = false;
    void stationSays(const QString &title);
    QString m_songsOf;    // the station they are of
    bool m_stopAfterCurrent = false;
    void applyVolume();
    void ramp(double to, int ms, std::function<void()> then = {});
    void stopRamp();
    int m_fadeMs = 0, m_joinMs = 0, m_rewindMs = 0;
    qint64 m_longPauseMs = 5 * 60 * 1000;
    qint64 m_pausedAt = 0;
    double m_fade = 1, m_join = 1, m_level = 1;
    bool m_fadingOut = false, m_fadeIn = false;
    QTimer *m_ramp = nullptr;
    std::function<double(const QString &)> m_levelOf;
    bool m_connecting = false;
    QString m_bookRoot;
    double m_bookRate = 1;
    QMap<QString, QJsonObject> m_left;
    bool m_clearing = false;       // closing the old source before the next
    std::function<qint64(const QString &)> m_getPlace;
    std::function<void(const QString &, qint64)> m_setPlace;
    QString m_loadedPath;          // the file whose place is being watched
    qint64 m_keptAt = 0;
    QString m_restored;            // the song whose length came with the session
    // An episode's queue is its whole show in order, also one saved otherwise.
};
