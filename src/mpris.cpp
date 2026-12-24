#include "mpris.h"

#include "online.h"
#include "player.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDBusMessage>
#include <QUrl>

namespace {

const QString objectPath = QStringLiteral("/org/mpris/MediaPlayer2");
const QString playerInterface = QStringLiteral("org.mpris.MediaPlayer2.Player");

} // namespace

Mpris::Mpris(Player *player, std::function<void()> raise, const QDBusConnection &bus, QObject *parent)
    : QObject(parent), m_player(player), m_raise(std::move(raise)), m_bus(bus) {
    new MprisRoot(this, &m_object);
    auto *adaptor = new MprisPlayer(this, &m_object);
    if (!m_bus.isConnected() || !m_bus.registerObject(objectPath, &m_object))
        return;
    // A second Songbook takes a name of its own, as the spec allows.
    for (const QString &name : {QStringLiteral("org.mpris.MediaPlayer2.songbook"),
                                QStringLiteral("org.mpris.MediaPlayer2.songbook.instance%1").arg(QCoreApplication::applicationPid())}) {
        if (m_bus.registerService(name)) {
            m_service = name;
            break;
        }
    }

    connect(player, &Player::songChanged, this, [this] {
        changed({"Metadata", "CanGoNext", "CanGoPrevious", "CanPlay", "CanPause", "CanSeek", "PlaybackStatus"});
    });
    connect(player, &Player::queueChanged, this, [this] { changed({"CanGoNext", "CanGoPrevious", "Shuffle"}); });
    connect(player, &Player::durationChanged, this, [this] { changed({"Metadata"}); });
    connect(player, &Player::playingChanged, this, [this] { changed({"PlaybackStatus"}); });
    connect(player, &Player::repeatChanged, this, [this] { changed({"LoopStatus"}); });
    connect(player, &Player::seeked, adaptor, [adaptor](qint64 ms) { emit adaptor->Seeked(ms * 1000); });
}

Mpris::~Mpris() {
    if (!m_service.isEmpty())
        m_bus.unregisterService(m_service);
    m_bus.unregisterObject(objectPath);
}

void Mpris::raise() const {
    if (m_raise)
        m_raise();
}

QString Mpris::playbackStatus() const {
    if (!m_player->active())
        return QStringLiteral("Stopped");
    return m_player->playing() ? QStringLiteral("Playing") : QStringLiteral("Paused");
}

QString Mpris::loopStatus() const {
    const QString repeat = m_player->repeat();
    return repeat == "one" ? QStringLiteral("Track") : repeat == "all" ? QStringLiteral("Playlist") : QStringLiteral("None");
}

void Mpris::setBarTitle(bool on) {
    if (on == m_barTitle)
        return;
    m_barTitle = on;
    changed({"Metadata"});
}

QVariantMap Mpris::metadata() const {
    if (!m_player->active())
        return {{"mpris:trackid", QVariant::fromValue(QDBusObjectPath("/org/mpris/MediaPlayer2/TrackList/NoTrack"))}};
    // A track id is a D-Bus path, so it can't hold the file's name: a hash of
    // it, and of its place in the queue, since a song may be queued twice.
    const QByteArray key = (m_player->path() + '\n' + QString::number(m_player->queueIndex())).toUtf8();
    const QString id = "/org/mpris/MediaPlayer2/songbook/"
        + QString::fromLatin1(QCryptographicHash::hash(key, QCryptographicHash::Sha1).toHex().left(16));
    // Names are "Artist - Title" more often than not.
    const QString name = m_player->title();
    const qsizetype dash = name.indexOf(" - ");
    QVariantMap map{{"mpris:trackid", QVariant::fromValue(QDBusObjectPath(id))},
                    {"xesam:title", dash > 0 ? name.mid(dash + 3) : name},
                    {"xesam:url", m_player->path().startsWith("yt:") || m_player->path().startsWith("sc:")
                                      ? Online::pageOf(m_player->path())
                                      : QUrl::fromLocalFile(m_player->path()).toString()}};
    if (dash > 0)
        map.insert("xesam:artist", QStringList{name.left(dash)});
    if (m_player->duration() > 0)
        map.insert("mpris:length", qlonglong(m_player->duration() * 1000));
    if (m_barTitle)
        map.insert("songbook:barTitle", true);
    return map;
}

void Mpris::changed(const QStringList &names) {
    if (m_service.isEmpty())
        return;
    // Qt's adaptors don't announce their own changes; the spec's
    // PropertiesChanged signal carries the new values.
    QVariantMap values;
    auto *adaptor = m_object.findChild<MprisPlayer *>();
    for (const QString &name : names)
        values.insert(name, adaptor->property(name.toUtf8()));
    QDBusMessage signal = QDBusMessage::createSignal(objectPath, "org.freedesktop.DBus.Properties", "PropertiesChanged");
    signal << playerInterface << values << QStringList();
    m_bus.send(signal);
}

QStringList MprisRoot::mimeTypes() const {
    return {"audio/mpeg", "audio/ogg", "audio/opus", "audio/flac", "audio/mp4", "audio/aac", "audio/x-wav", "audio/webm"};
}

void MprisRoot::Quit() {
    QCoreApplication::quit();
}

void MprisPlayer::setLoopStatus(const QString &status) {
    const QString want = status == "Track" ? "one" : status == "Playlist" ? "all" : "off";
    for (int i = 0; i < 3 && m_mpris->player()->repeat() != want; ++i)
        m_mpris->player()->cycleRepeat();
}

bool MprisPlayer::shuffle() const {
    return m_mpris->player()->shuffle();
}

void MprisPlayer::setShuffle(bool on) {
    if (m_mpris->player()->shuffle() != on)
        m_mpris->player()->toggleShuffle();
}

qlonglong MprisPlayer::position() const {
    return m_mpris->player()->position() * 1000;
}

bool MprisPlayer::canGoNext() const {
    const Player *p = m_mpris->player();
    return p->active() && (p->queueIndex() + 1 < p->queueLength() || p->repeat() == "all");
}

bool MprisPlayer::canGoPrevious() const {
    return m_mpris->player()->active();
}

bool MprisPlayer::canPlay() const {
    return m_mpris->player()->active();
}

void MprisPlayer::Next() { m_mpris->player()->next(); }
void MprisPlayer::Previous() { m_mpris->player()->previous(); }
void MprisPlayer::Pause() { m_mpris->player()->pause(); }
void MprisPlayer::PlayPause() { m_mpris->player()->togglePause(); }
void MprisPlayer::Stop() { m_mpris->player()->pause(); }
void MprisPlayer::Play() { m_mpris->player()->play(); }

void MprisPlayer::Seek(qlonglong offsetMicroseconds) {
    m_mpris->player()->seekBy(offsetMicroseconds / 1000);
}

void MprisPlayer::SetPosition(const QDBusObjectPath &trackId, qlonglong positionMicroseconds) {
    // Only for the song it was asked about; a stale request is ignored.
    if (trackId.path() == m_mpris->metadata().value("mpris:trackid").value<QDBusObjectPath>().path())
        m_mpris->player()->seek(positionMicroseconds / 1000);
}
