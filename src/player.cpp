#include "player.h"
#include "stationtitles.h"

#include <QTime>
#include <QLocale>
#include <QDateTime>
#include <QTimer>

#include <QAudio>
#include <QAudioOutput>
#include <QFileInfo>
#include <QJsonArray>
#include <QMediaMetaData>
#include <QMediaPlayer>
#include <QPointer>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QUrl>

#include <algorithm>
#include <random>
#include <utility>

namespace {

// Songs and stations not on disk: found through the resolver.
bool isOnline(const QString &path) {
    return path.startsWith("yt:") || path.startsWith("sc:") || path.startsWith("radio:") || path.startsWith("web:")
        || path.startsWith("ext:");
}

} // namespace

QString Player::nameOf(const QString &path) const {
    if (const auto it = m_titles.constFind(path); it != m_titles.constEnd())
        return *it;
    if (isOnline(path))
        return path;
    static const QRegularExpression idSuffix(R"(\s*\[[-\w]{6,}\]$)");
    return QFileInfo(path).completeBaseName().remove(idSuffix);
}

void Player::setTitles(const QVariantMap &titles) {
    for (auto it = titles.begin(); it != titles.end(); ++it)
        if (!it.value().toString().isEmpty())
            m_titles.insert(it.key(), it.value().toString());
    emit songChanged();
    emit queueChanged();
}

void Player::setLoading(bool loading) {
    if (loading == m_loading)
        return;
    m_loading = loading;
    emit loadingChanged();
}

void Player::setConnecting(bool connecting) {
    if (connecting == m_connecting)
        return;
    m_connecting = connecting;
    emit loadingChanged();
}

bool Player::isFile(const QString &path) {
    return !path.isEmpty() && !isOnline(path) && !path.startsWith("radio:") && !path.startsWith("web:");
}

// Near either end there is no place to keep.
void Player::keepPlace() {
    const bool chapter = kindOf(m_loadedPath) == "book";
    if (!m_setPlace || m_seekWhenLoaded > 0 || m_duration <= 0 || (!chapter && m_duration < longMs) || !isFile(m_loadedPath))
        return;
    const qint64 edge = std::min<qint64>(chapter ? 5000 : 30000, m_duration / 10);
    m_keptAt = m_position;
    m_setPlace(m_loadedPath, m_position < edge || m_position > m_duration - edge ? 0 : m_position);
}

Player::Player(QObject *parent) : QObject(parent) {}


QString Player::kindOf(const QString &path) const {
    if (path.startsWith("radio:"))
        return "radio";
    if (!m_bookRoot.isEmpty() && path.startsWith(m_bookRoot + '/'))
        return "book";
    return "song";
}

// What is loaded is set aside under its kind; shuffle and repeat are the
// songs' own, so a station or a book neither has them nor loses them.
void Player::changeKind(const QString &to) {
    if (!active() || kind() == to)
        return;
    keepPlace();
    QJsonObject was = state();
    was.remove("left");
    m_left.insert(kind(), was);
    const QJsonObject next = m_left.take(to);
    const QString repeat = next.value("repeat").toString("off");
    const bool shuffle = next.value("shuffle").toBool();
    const bool changed = shuffle != m_shuffle || repeat != m_repeat;
    m_shuffle = shuffle;
    m_repeat = repeat;
    m_unshuffled.clear();
    if (changed) {
        emit queueChanged();
        emit repeatChanged();
    }
}

QVariantMap Player::left() const {
    QVariantMap out;
    for (auto it = m_left.begin(); it != m_left.end(); ++it) {
        const QJsonArray queue = it->value("queue").toArray();
        const QString path = queue.at(it->value("index").toInt()).toString();
        out.insert(it.key(), QVariantMap{{"title", nameOf(path)}, {"path", path},
                                         {"position", it->value("position").toInteger()},
                                         {"duration", it->value("duration").toInteger()}});
    }
    return out;
}

void Player::moveFolder(const QString &from, const QString &to) {
    const auto moved = [&](const QString &path) {
        return path.startsWith(from + '/') ? to + path.mid(from.size()) : path;
    };
    for (QString &path : m_queue)
        path = moved(path);
    for (QString &path : m_unshuffled)
        path = moved(path);
    m_loadedPath = moved(m_loadedPath);
    for (const QString &path : m_titles.keys())
        if (moved(path) != path)
            m_titles.insert(moved(path), m_titles.take(path));
    for (QJsonObject &one : m_left) {
        for (const QString key : {"queue", "unshuffled"}) {
            QJsonArray paths;
            for (const QJsonValue &v : one.value(key).toArray())
                paths.append(moved(v.toString()));
            one.insert(key, paths);
        }
        const QJsonObject names = one.value("titles").toObject();
        QJsonObject renamed;
        for (auto it = names.begin(); it != names.end(); ++it)
            renamed.insert(moved(it.key()), it.value());
        one.insert("titles", renamed);
    }
    emit queueChanged();
    emit songChanged();
}

void Player::moveFile(const QString &from, const QString &to) {
    for (QString &path : m_queue)
        if (path == from)
            path = to;
    for (QString &path : m_unshuffled)
        if (path == from)
            path = to;
    if (m_loadedPath == from)
        m_loadedPath = to;
    m_titles.remove(from);
    emit queueChanged();
    emit songChanged();
}

void Player::dropFile(const QString &path) {
    // Paused on it: stop, rather than start the next song unasked.
    if (active() && this->path() == path && !m_playing)
        stop();
    for (int i = int(m_queue.size()) - 1; i >= 0; --i)
        if (m_queue.at(i) == path)
            removeAt(i);
}

void Player::setBookRate(double rate) {
    m_bookRate = rate;
    if (m_player && kind() == "book")
        m_player->setPlaybackRate(rate);
}

void Player::resume(const QString &kind) {
    if (this->kind() == kind)
        return togglePause();
    if (!m_left.contains(kind))
        return;
    const QJsonObject next = m_left.value(kind);
    changeKind(kind);
    m_left.remove(kind);
    ++m_generation;
    setLoading(false);
    setConnecting(false);
    m_loadedPath.clear();
    if (m_player) {
        m_clearing = true;
        m_player->setSource(QUrl());
        m_clearing = false;
    }
    restore(next);
    togglePause();
}

Player::~Player() {
    if (m_player)
        m_player->stop();
}

QString Player::title() const {
    return active() ? nameOf(m_queue.at(m_index)) : QString();
}

QVariantList Player::upNext() const {
    QVariantList out;
    for (int i = std::max(m_index, 0); i < m_queue.size(); ++i)
        out.append(QVariantMap{{"kind", "song"}, {"index", i}, {"name", nameOf(m_queue.at(i))},
                               {"path", m_queue.at(i)}, {"current", i == m_index}});
    return out;
}

void Player::ensurePlayer() {
    if (m_player)
        return;
    m_output = std::make_unique<QAudioOutput>();
    m_player = std::make_unique<QMediaPlayer>();
    m_output->setMuted(m_muted);
    applyVolume();
    m_player->setAudioOutput(m_output.get());

    connect(m_player.get(), &QMediaPlayer::playbackStateChanged, this, [this](QMediaPlayer::PlaybackState state) {
        const bool playing = state == QMediaPlayer::PlayingState;
        if (playing != m_playing) {
            m_playing = playing;
            emit playingChanged();
        }
        if (state == QMediaPlayer::PausedState) {
            m_pausedAt = QDateTime::currentMSecsSinceEpoch();
            keepPlace();
        }
    });
    connect(m_player.get(), &QMediaPlayer::positionChanged, this, [this](qint64 ms) {
        if (ms > 0)
            m_heard = true;
        if (m_clearing || m_seekWhenLoaded > 0)
            return;    // the start of a song that is about to jump to its saved place
        m_position = ms;
        if (ms > 0)
            setConnecting(false);
        // Between songs: down over the last seconds, up over the first.
        double join = 1;
        if (m_joinMs > 0 && !live() && m_duration > 3 * m_joinMs) {
            join = std::clamp(double(m_duration - ms) / m_joinMs, 0.0, 1.0);
            if (m_fadeIn)
                join = std::min(join, std::clamp(double(ms) / m_joinMs, 0.0, 1.0));
        }
        if (join != m_join) {
            m_join = join;
            applyVolume();
        }
        if (qAbs(ms - m_keptAt) >= 3000)
            keepPlace();
        emit positionChanged();
    });
    // A station says what it plays now, in its stream's title.
    connect(m_player.get(), &QMediaPlayer::metaDataChanged, this, [this] {
        // (Qt's player says nothing of a station's later songs; see StationTitles.)
        const QString now = m_player->metaData().stringValue(QMediaMetaData::Title).simplified();
        if (!now.isEmpty())
            stationSays(now);
    });
    connect(m_player.get(), &QMediaPlayer::durationChanged, this, [this](qint64 ms) {
        if (m_clearing)
            return;
        m_duration = ms;
        emit durationChanged();
    });
    connect(m_player.get(), &QMediaPlayer::mediaStatusChanged, this, [this](QMediaPlayer::MediaStatus status) {
        if (status == QMediaPlayer::LoadingMedia || status == QMediaPlayer::StalledMedia)
            setConnecting(true);
        else if (status == QMediaPlayer::InvalidMedia || status == QMediaPlayer::EndOfMedia)
            setConnecting(false);
        // A playlist stream says it is ready long before its first sound:
        // the wait ends only when it moves.
        else if (status == QMediaPlayer::BufferedMedia && !m_player->source().path().endsWith(".m3u8"))
            setConnecting(false);
        // A place asked for before the file was open only holds once it is.
        if ((status == QMediaPlayer::LoadedMedia || status == QMediaPlayer::BufferedMedia) && m_seekWhenLoaded > 0) {
            const qint64 at = std::exchange(m_seekWhenLoaded, 0);
            m_player->setPosition(at);
            m_position = at;
            emit positionChanged();
        }
        if (status == QMediaPlayer::EndOfMedia)
            ended();
    });
    connect(m_player.get(), &QMediaPlayer::errorOccurred, this, [this](QMediaPlayer::Error error, const QString &text) {
        if (error == QMediaPlayer::NoError)
            return;
        setConnecting(false);
        // A station that was playing and dropped: tried again first.
        if (live() && m_heard && m_retries < 3)
            return dropped();
        // Say what went wrong, then go on with the queue rather than stopping
        // the whole folder on one damaged file.
        setError(tr("Can't play %1: %2").arg(title(), text));
        if (m_index + 1 < m_queue.size())
            load(m_index + 1);
    });
}

void Player::setError(const QString &error) {
    if (error == m_error)
        return;
    m_error = error;
    emit errorChanged();
}

void Player::load(int index, qint64 startAt, bool counted) {
    ensurePlayer();
    stopRamp();
    m_fade = 1;
    m_join = 1;
    m_pausedAt = 0;
    // Another one (not the same tried again): its own tries.
    if (index != m_retryIndex) {
        m_retries = 0;
        m_retryIndex = index;
    }
    m_heard = false;
    const QString path = m_queue.at(index);
    const bool restored = path == std::exchange(m_restored, QString());
    m_loadedPath.clear();    // nothing of the old song is kept as the new one's
    if (startAt == 0 && m_getPlace && (isFile(path)))
        startAt = m_getPlace(path);
    m_index = index;
    m_streamTitle.clear();
    m_stationSilent = false;
    if (m_stationTitles)
        m_stationTitles->stop();
    if (path != m_songsOf) {    // another station, or a song
        m_songsOf = path;
        m_stationSongs.clear();
    }
    m_loaded = true;
    m_position = startAt;
    m_keptAt = startAt;
    if (!restored)
        m_duration = 0;
    m_loadedPath = path;
    const int generation = ++m_generation;
    emit songChanged();
    emit queueChanged();
    emit positionChanged();
    emit durationChanged();
    if (counted)
        emit started(path);
    if (!isOnline(path) || !m_resolver) {
        play(QUrl::fromLocalFile(path), startAt);
        return;
    }
    // An online song: nothing plays while its address is found.
    m_player->stop();
    setLoading(true);
    QPointer<Player> self(this);
    m_resolver(path, [self, generation, startAt](const QUrl &url, const QString &why) {
        if (!self || generation != self->m_generation)
            return;    // another song was picked meanwhile
        self->setLoading(false);
        if (url.isEmpty()) {
            self->setError(tr("Can't play %1: %2").arg(self->title(), why));
            if (self->m_index + 1 < self->m_queue.size())
                self->load(self->m_index + 1);
            else
                self->stop();
            return;
        }
        self->play(url, startAt);
    });
}

void Player::play(const QUrl &url, qint64 startAt) {
    // The old one is let go first: Qt calls it "loaded" once more as it
    // closes, which would take the new one's place to jump to (and the same
    // file again would be ignored altogether).
    if (!m_player->source().isEmpty()) {
        m_clearing = true;
        m_seekWhenLoaded = 0;
        m_player->setSource(QUrl());
        m_clearing = false;
    }
    refreshLevel();
    applyVolume();
    // A station's song names, asked for beside the sound.
    if (live()) {
        if (!m_stationTitles) {
            m_stationTitles = new StationTitles(this);
            m_stationTitles->setWanted([this] { return live() && playing(); });
            connect(m_stationTitles, &StationTitles::title, this, &Player::stationSays);
            connect(m_stationTitles, &StationTitles::silent, this, [this] {
                m_stationSilent = true;
                emit songChanged();
            });
        }
        m_stationTitles->start(url);
    }
    m_seekWhenLoaded = startAt;
    setConnecting(true);
    m_player->setSource(url);
    m_player->setPlaybackRate(kind() == "book" ? m_bookRate : 1.0);
    m_player->play();
}

void Player::dropped() {
    ++m_retries;
    setError(tr("%1 dropped: trying again (%2 of 3)").arg(title()).arg(m_retries));
    const int index = m_index, generation = m_generation;
    QTimer::singleShot(1500, this, [this, index, generation] {
        if (generation == m_generation && index == m_index)
            load(index, 0, false);
    });
}

void Player::ended() {
    m_fadeIn = m_joinMs > 0;
    if (m_setPlace && (m_duration >= longMs || kindOf(m_loadedPath) == "book") && isFile(m_loadedPath))
        m_setPlace(m_loadedPath, 0);
    // A station has no end: it dropped. Tried again, then the next one.
    if (live()) {
        if (m_heard && m_retries < 3)
            return dropped();
        if (m_index + 1 < m_queue.size())
            return load(m_index + 1);
        return stop();
    }
    // Asked to stop with this song: paused at its start, the queue kept.
    if (m_stopAfterCurrent) {
        m_stopAfterCurrent = false;
        m_player->pause();
        m_player->setPosition(0);
        emit stoppedAfterCurrent();
        return;
    }
    if (m_repeat == "one") {
        m_player->setPosition(0);
        m_player->play();
        emit started(m_queue.at(m_index));
    } else if (m_index + 1 < m_queue.size()) {
        load(m_index + 1);
    } else if (m_repeat == "all" && !m_queue.isEmpty()) {
        load(0);
    } else {
        stop();
    }
}

void Player::shuffleAfterCurrent() {
    std::shuffle(m_queue.begin() + m_index + 1, m_queue.end(), std::mt19937(QRandomGenerator::global()->generate()));
}

void Player::playQueueAt(const QStringList &paths, int index) {
    if (paths.isEmpty())
        return;
    index = std::clamp(index, 0, int(paths.size()) - 1);
    m_fadeIn = false;
    changeKind(kindOf(paths.at(index)));
    if (m_shuffle) {
        // Shuffled: the one picked first, the rest after it in a new order.
        QStringList rest = paths;
        const QString picked = rest.takeAt(index);
        return playQueue(QStringList{picked} + rest);
    }
    m_queue = paths;
    setError(QString());
    load(index);
}

void Player::playQueue(const QStringList &paths) {
    if (paths.isEmpty())
        return;
    changeKind(kindOf(paths.first()));
    m_fadeIn = false;
    m_queue = paths;
    setError(QString());
    // Shuffle on: the song picked first, then the rest in a new order.
    if (m_shuffle) {
        m_unshuffled = paths;
        m_index = 0;
        shuffleAfterCurrent();
    }
    load(0);
}

void Player::togglePause() {
    if (!active())
        return;
    // A song restored from the last time opens where it was left, or a
    // little before: it has been a long pause.
    if (!m_loaded) {
        m_fadeIn = false;
        load(m_index, live() ? 0 : std::max<qint64>(0, m_position - m_rewindMs), false);
        return;
    }
    if (m_player->playbackState() == QMediaPlayer::PlayingState) {
        // Pressed again while fading out: it carries on.
        if (m_fadingOut)
            ramp(1, m_fadeMs);
        else
            pause();
        return;
    }
    if (m_rewindMs > 0 && !live() && m_pausedAt > 0 && QDateTime::currentMSecsSinceEpoch() - m_pausedAt >= m_longPauseMs)
        seek(m_position - m_rewindMs);
    stopRamp();
    if (m_fadeMs > 0) {
        m_fade = 0;
        applyVolume();
    }
    m_player->play();
    if (m_fadeMs > 0)
        ramp(1, m_fadeMs);
}

void Player::play() {
    if (active() && (!m_playing || m_fadingOut))
        togglePause();
}

void Player::pause() {
    pauseOver(m_fadeMs);
}

void Player::pauseOver(int ms) {
    setConnecting(false);
    if (!m_player || !m_playing)
        return;
    if (ms <= 0) {
        stopRamp();
        m_player->pause();
        return;
    }
    ramp(0, ms, [this] {
        m_player->pause();
        m_fade = 1;
        applyVolume();
    });
    m_fadingOut = true;
}

void Player::ramp(double to, int ms, std::function<void()> then) {
    stopRamp();
    const int steps = std::max(1, ms / 25);
    const double step = (to - m_fade) / steps;
    m_ramp = new QTimer(this);
    connect(m_ramp, &QTimer::timeout, this, [this, to, step, then, left = steps]() mutable {
        m_fade = --left > 0 ? m_fade + step : to;
        applyVolume();
        if (left > 0)
            return;
        m_ramp->deleteLater();
        m_ramp = nullptr;
        m_fadingOut = false;
        if (then)
            then();
    });
    m_ramp->start(25);
}

void Player::stopRamp() {
    delete std::exchange(m_ramp, nullptr);
    m_fadingOut = false;
}

void Player::applyVolume() {
    if (!m_output)
        return;
    const double volume = QAudio::convertVolume(m_volume / 100.0, QAudio::LogarithmicVolumeScale, QAudio::LinearVolumeScale);
    m_output->setVolume(float(volume * m_fade * m_join * m_level));
}

void Player::refreshLevel() {
    const double level = m_levelOf && active() && isFile(path()) ? m_levelOf(path()) : 1.0;
    if (level != m_level) {
        m_level = level;
        applyVolume();
    }
}

void Player::stationSays(const QString &title) {
    if (title == m_streamTitle || !live())
        return;
    m_streamTitle = title;
    noteStationSong(title);
    emit songChanged();
}

void Player::noteStationSong(const QString &title) {
    if (title.isEmpty() || !live() || (!m_stationSongs.isEmpty() && m_stationSongs.first().toMap().value("title") == title))
        return;
    m_stationSongs.prepend(QVariantMap{{"title", title}, {"at", QLocale().toString(QTime::currentTime(), QLocale::ShortFormat)}});
    if (m_stationSongs.size() > 30)
        m_stationSongs.removeLast();
    emit songChanged();
}


void Player::next() {
    if (!active())
        return;
    m_fadeIn = false;
    if (m_index + 1 < m_queue.size())
        load(m_index + 1);
    else if (m_repeat == "all")
        load(0);
}

void Player::previous() {
    if (!active())
        return;
    m_fadeIn = false;
    // Like most players: a few seconds in, back to this song's start (a
    // station has no start to go back to: the one before it).
    if (live() && m_index > 0)
        load(m_index - 1);
    else if (m_position > 3000 || m_index == 0)
        seek(0);
    else
        load(m_index - 1);
}

void Player::seek(qint64 ms) {
    if (!active())
        return;
    if (!m_loaded) {
        m_position = std::max<qint64>(ms, 0);
        emit positionChanged();
        emit seeked(m_position);
        return;
    }
    const qint64 to = std::clamp<qint64>(ms, 0, std::max<qint64>(m_duration, 0));
    m_player->setPosition(to);
    m_position = to;
    emit positionChanged();
    emit seeked(to);
}

void Player::seekBy(qint64 ms) {
    seek(m_position + ms);
}

void Player::setVolume(int volume) {
    volume = std::clamp(volume, 0, 100);
    if (volume == m_volume)
        return;
    m_volume = volume;
    applyVolume();
    emit volumeChanged();
}

void Player::setMuted(bool muted) {
    m_muted = muted;
    if (m_output)
        m_output->setMuted(muted);
}

void Player::stop() {
    keepPlace();
    m_loadedPath.clear();
    ++m_generation;
    setConnecting(false);
    setLoading(false);
    if (m_player)
        m_player->stop();
    m_index = -1;
    m_loaded = false;
    m_position = 0;
    m_duration = 0;
    emit songChanged();
    emit queueChanged();
    emit positionChanged();
    emit durationChanged();
}

void Player::addToEnd(const QStringList &paths) {
    if (paths.isEmpty())
        return;
    // With nothing playing, the songs added wait as the queue, first one
    // ready to play.
    if (!active()) {
        m_queue = paths;
        m_unshuffled = m_shuffle ? paths : QStringList();
        m_index = 0;
        m_loaded = false;
        m_position = 0;
        emit songChanged();
        emit queueChanged();
        emit positionChanged();
        return;
    }
    m_queue += paths;
    if (m_shuffle)
        m_unshuffled += paths;
    emit queueChanged();
}

void Player::playNext(const QStringList &paths) {
    if (!active()) {
        addToEnd(paths);
        return;
    }
    for (int i = 0; i < paths.size(); ++i)
        m_queue.insert(m_index + 1 + i, paths.at(i));
    if (m_shuffle)
        m_unshuffled += paths;
    emit queueChanged();
}

void Player::removeAt(int index) {
    if (index < 0 || index >= m_queue.size())
        return;
    if (m_shuffle)
        m_unshuffled.removeOne(m_queue.at(index));
    if (index == m_index) {
        // The playing song goes: the next one plays, or nothing does.
        m_queue.removeAt(index);
        if (m_index < m_queue.size())
            load(m_index);
        else
            stop();
        return;
    }
    m_queue.removeAt(index);
    if (index < m_index) {
        --m_index;
        emit songChanged();
    }
    emit queueChanged();
}

int Player::move(int index, int by) {
    const int to = index + by;
    if (index <= m_index || to <= m_index || index >= m_queue.size() || to >= m_queue.size() || to < 0)
        return -1;
    m_queue.move(index, to);
    emit queueChanged();
    return to;
}

bool Player::moveTo(int from, int to) {
    if (from == to || from <= m_index || to <= m_index || from >= m_queue.size() || to >= m_queue.size())
        return false;
    m_queue.move(from, to);
    emit queueChanged();
    return true;
}

QStringList Player::clearUpNext() {
    const QStringList gone = m_queue.mid(m_index + 1);
    if (gone.isEmpty())
        return gone;
    m_queue.resize(m_index + 1);
    if (m_shuffle)
        for (const QString &path : gone)
            m_unshuffled.removeOne(path);
    emit queueChanged();
    return gone;
}

void Player::playAt(const QString &path, qint64 ms) {
    changeKind(kindOf(path));
    m_fadeIn = false;
    m_queue = {path};
    m_unshuffled = m_queue;
    setError(QString());
    load(0, std::max<qint64>(ms, 0));
}

void Player::jumpTo(int index) {
    m_fadeIn = false;
    if (index >= 0 && index < m_queue.size())
        load(index);
}

void Player::toggleShuffle() {
    m_shuffle = !m_shuffle;
    if (m_shuffle) {
        m_unshuffled = m_queue;
        if (active())
            shuffleAfterCurrent();
    } else if (!m_unshuffled.isEmpty()) {
        // Back to the order it came in, at the song playing now.
        const QString current = path();
        m_queue = m_unshuffled;
        m_unshuffled.clear();
        if (active()) {
            m_index = std::max(0, int(m_queue.indexOf(current)));
            emit songChanged();
        }
    }
    emit queueChanged();
}

void Player::cycleRepeat() {
    m_repeat = m_repeat == "off" ? "all" : m_repeat == "all" ? "one" : "off";
    emit repeatChanged();
}

QJsonObject Player::state() const {
    QJsonObject left;
    for (auto it = m_left.begin(); it != m_left.end(); ++it)
        left.insert(it.key(), it.value());
    return {{"left", left},
            {"queue", QJsonArray::fromStringList(m_queue)},
            {"unshuffled", QJsonArray::fromStringList(m_unshuffled)},
            {"index", m_index},
            {"position", m_position},
            {"duration", m_duration},
            {"shuffle", m_shuffle},
            {"repeat", m_repeat},
            {"titles", [this] {
                 QJsonObject titles;
                 for (const QString &path : m_queue)
                     if (m_titles.contains(path))
                         titles.insert(path, m_titles.value(path));
                 return titles;
             }()}};
}

void Player::restore(const QJsonObject &state) {
    QStringList queue, unshuffled;
    for (const QJsonValue &v : state.value("queue").toArray())
        queue << v.toString();
    for (const QJsonValue &v : state.value("unshuffled").toArray())
        unshuffled << v.toString();
    const int index = state.value("index").toInt(-1);
    // The whole session carries what was left; one kind's own state doesn't.
    if (state.contains("left")) {
        m_left.clear();
        const QJsonObject left = state.value("left").toObject();
        for (auto it = left.begin(); it != left.end(); ++it) {
            const QJsonObject one = it.value().toObject();
            m_left.insert(it.key(), one);
            const QJsonObject names = one.value("titles").toObject();
            for (auto name = names.begin(); name != names.end(); ++name)
                m_titles.insert(name.key(), name.value().toString());
        }
    }
    m_shuffle = state.value("shuffle").toBool();
    const QString repeat = state.value("repeat").toString();
    m_repeat = (repeat == "all" || repeat == "one") ? repeat : "off";
    m_queue = queue;
    m_unshuffled = m_shuffle ? unshuffled : QStringList();
    const QJsonObject titles = state.value("titles").toObject();
    for (auto it = titles.begin(); it != titles.end(); ++it)
        m_titles.insert(it.key(), it.value().toString());
    // A saved song whose file is gone since is not put back.
    const bool usable = index >= 0 && index < queue.size()
        && (isOnline(queue.at(index)) || QFileInfo::exists(queue.at(index)));
    m_index = usable ? index : -1;
    m_loaded = false;
    m_position = usable ? std::max<qint64>(0, state.value("position").toInteger()) : 0;
    // The length too, so the strip is filled before play.
    m_duration = usable && !live() ? std::max<qint64>(0, state.value("duration").toInteger()) : 0;
    m_restored = m_duration > 0 ? queue.at(index) : QString();
    emit songChanged();
    emit queueChanged();
    emit repeatChanged();
    emit positionChanged();
    emit durationChanged();
}
