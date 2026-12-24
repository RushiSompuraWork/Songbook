#include "handoff.h"

#include "player.h"
#include "readers.h"
#include "store.h"

#include <QDBusArgument>
#include <QDBusConnectionInterface>
#include <QDBusMessage>
#include <QDBusVariant>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QStandardPaths>
#include <QUrl>

Handoff::Handoff(Player *player, Store *store, const QString &ytdlp, QObject *parent, const QDBusConnection &bus)
    : QObject(parent), m_player(player), m_store(store),
      m_ytdlp(ytdlp.isEmpty() ? QStandardPaths::findExecutable("yt-dlp") : ytdlp), m_bus(bus) {}

bool Handoff::isBrowser(const QString &service) {
    static const QStringList names{"chrom", "firefox", "brave", "vivaldi", "edge", "opera", "zen", "librewolf",
                                   "plasma-browser-integration"};
    if (!service.startsWith("org.mpris.MediaPlayer2."))
        return false;
    const QString name = service.mid(23).toLower();
    return std::any_of(names.cbegin(), names.cend(), [&](const QString &n) { return name.startsWith(n); });
}

QString Handoff::keyOf(const QString &url) {
    const QString id = Readers::youtubeId(url);
    return id.isEmpty() ? QString() : "yt:" + id;
}

void Handoff::look() {
    QVariantMap song;
    if (m_bus.isConnected() && m_bus.interface()) {
        const QStringList services = m_bus.interface()->registeredServiceNames().value();
        for (const QString &service : services) {
            if (!isBrowser(service))
                continue;
            const auto get = [&](const QString &property) {
                QDBusMessage ask = QDBusMessage::createMethodCall(service, "/org/mpris/MediaPlayer2",
                                                                  "org.freedesktop.DBus.Properties", "Get");
                ask << "org.mpris.MediaPlayer2.Player" << property;
                const QDBusMessage answer = m_bus.call(ask, QDBus::Block, 500);
                return answer.arguments().isEmpty() ? QVariant()
                                                    : answer.arguments().first().value<QDBusVariant>().variant();
            };
            const QString status = get("PlaybackStatus").toString();
            if (status != "Playing" && status != "Paused")
                continue;
            const QVariant raw = get("Metadata");
            const QVariantMap data = raw.canConvert<QDBusArgument>() ? qdbus_cast<QVariantMap>(raw.value<QDBusArgument>()) : raw.toMap();
            if (data.value("xesam:title").toString().isEmpty())
                continue;
            song = {{"title", data.value("xesam:title").toString()},
                    {"artist", data.value("xesam:artist").toStringList().join(", ")},
                    {"url", data.value("xesam:url").toString()},
                    {"position", get("Position").toLongLong() / 1000},
                    {"length", data.value("mpris:length").toLongLong() / 1000},
                    {"service", service}};
            if (status == "Playing")
                break;    // the one sounding wins over a paused one
        }
    }
    if (song != m_song) {
        m_song = song;
        emit changed();
    }
}

void Handoff::take() {
    look();
    if (m_song.isEmpty())
        return emit failed(tr("No browser is playing anything"));
    if (m_taking)
        return;
    const QVariantMap song = m_song;
    const QString key = keyOf(song.value("url").toString());
    if (!key.isEmpty())
        return play(key, song);
    if (!QFileInfo(m_ytdlp).isExecutable())
        return emit failed(tr("Online songs need yt-dlp, which isn't installed"));
    // Browsers often give no address: the song is found by its name.
    m_taking = true;
    auto *search = new QProcess(this);
    connect(search, &QProcess::finished, this, [this, search, song] {
        search->deleteLater();
        m_taking = false;
        const QJsonObject found = QJsonDocument::fromJson(search->readAllStandardOutput().split('\n').value(0)).object();
        const QString id = found.value("id").toString();
        if (id.isEmpty())
            return emit failed(tr("Couldn't find “%1” on YouTube").arg(song.value("title").toString()));
        play("yt:" + id, song);
    });
    search->start(m_ytdlp, {"--flat-playlist", "-j", "--no-warnings",
                            "ytsearch1:" + (song.value("artist").toString() + ' ' + song.value("title").toString()).trimmed()});
}

void Handoff::play(const QString &key, const QVariantMap &song) {
    const QString artist = song.value("artist").toString(), title = song.value("title").toString();
    if (m_store)
        m_store->upsertOnline(key, title, artist, song.value("length").toLongLong());
    m_player->setTitles({{key, artist.isEmpty() ? title : artist + " - " + title}});
    m_bus.call(QDBusMessage::createMethodCall(song.value("service").toString(), "/org/mpris/MediaPlayer2",
                                              "org.mpris.MediaPlayer2.Player", "Pause"), QDBus::NoBlock);
    m_player->playAt(key, song.value("position").toLongLong());
}
