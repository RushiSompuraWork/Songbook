#include "sound.h"
#include "player.h"

#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QDBusVariant>
#include <QDateTime>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcessEnvironment>
#include <QStandardPaths>
#include <memory>

Sound::Sound(Player *player, QObject *parent) : QObject(parent), m_player(player), m_bus(QString()) {
    m_timer.setInterval(1000);
    connect(&m_timer, &QTimer::timeout, this, &Sound::look);
}

Sound::~Sound() {
    m_subscribe.disconnect(this);
    if (m_subscribe.state() != QProcess::NotRunning) {
        m_subscribe.kill();
        m_subscribe.waitForFinished(500);
    }
}

void Sound::watch(const QDBusConnection &bus) {
    m_bus = bus;
    m_timer.start();
    if (QStandardPaths::findExecutable("pactl").isEmpty())
        return;
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert("LC_ALL", "C");
    m_subscribe.setProcessEnvironment(env);
    connect(&m_subscribe, &QProcess::readyReadStandardOutput, this, [this] {
        const QByteArray lines = m_subscribe.readAllStandardOutput();
        // Outputs changing, not every stream that comes and goes.
        if (lines.contains("on sink #") || lines.contains("on card #") || lines.contains("on server"))
            checkOutput();
    });
    m_subscribe.start("pactl", {"subscribe"});
    checkOutput();
}

void Sound::setPauseForOthers(bool on) {
    if (on == m_others)
        return;
    m_others = on;
    m_waiting = false;
    emit changed();
}

void Sound::setPauseOnUnplug(bool on) {
    if (on == m_unplug)
        return;
    m_unplug = on;
    emit changed();
}

QString Sound::step(const QSet<QString> &others, bool playing, qint64 nowMs) {
    const bool newOne = !(others - m_before).isEmpty();
    const bool started = m_started;
    m_before = others;
    m_started = playing || m_waiting;
    if (!m_others)
        return {};
    if (playing) {
        m_waiting = false;    // the user pressed play: that stands
        return started && newOne ? (m_waiting = true, m_quietSince = 0, QStringLiteral("pause")) : QString();
    }
    if (!m_waiting)
        return {};
    if (!others.isEmpty()) {
        m_quietSince = 0;
        return {};
    }
    if (m_quietSince == 0)
        m_quietSince = nowMs;
    if (nowMs - m_quietSince < quietMs)
        return {};
    m_waiting = false;
    return QStringLiteral("play");
}

void Sound::look() {
    if (!m_others || m_looking || !(m_player->playing() || m_waiting)) {
        if (!m_player->playing() && !m_waiting)
            m_started = false;
        return;
    }
    // Asked without waiting: a player that hangs must not hang the window.
    m_looking = true;
    struct Ask { QSet<QString> playing; int left = 0; };
    const auto ask = std::make_shared<Ask>();
    const auto done = [this, ask] {
        if (--ask->left > 0)
            return;
        m_looking = false;
        const QString what = step(ask->playing, m_player->playing(), QDateTime::currentMSecsSinceEpoch());
        if (what == "pause")
            m_player->pause();
        else if (what == "play")
            m_player->play();
    };
    auto *names = new QDBusPendingCallWatcher(m_bus.asyncCall(QDBusMessage::createMethodCall(
        "org.freedesktop.DBus", "/org/freedesktop/DBus", "org.freedesktop.DBus", "ListNames"), 1000), this);
    connect(names, &QDBusPendingCallWatcher::finished, this, [this, ask, done](QDBusPendingCallWatcher *w) {
        w->deleteLater();
        const QDBusPendingReply<QStringList> reply = *w;
        QStringList players;
        if (reply.isValid())
            for (const QString &name : reply.value())
                if (name.startsWith("org.mpris.MediaPlayer2.") && !name.startsWith("org.mpris.MediaPlayer2.songbook"))
                    players << name;
        if (players.isEmpty()) {
            ask->left = 1;
            return done();
        }
        ask->left = int(players.size());
        for (const QString &name : players) {
            QDBusMessage get = QDBusMessage::createMethodCall(name, "/org/mpris/MediaPlayer2",
                                                              "org.freedesktop.DBus.Properties", "Get");
            get << "org.mpris.MediaPlayer2.Player" << "PlaybackStatus";
            auto *one = new QDBusPendingCallWatcher(m_bus.asyncCall(get, 1000), this);
            connect(one, &QDBusPendingCallWatcher::finished, this, [ask, done, name](QDBusPendingCallWatcher *w) {
                w->deleteLater();
                const QDBusPendingReply<QDBusVariant> status = *w;
                if (status.isValid() && status.value().variant().toString() == "Playing")
                    ask->playing.insert(name);
                done();
            });
        }
    });
}

bool Sound::isHeadphones(const QString &defaultSink, const QJsonArray &sinks) {
    for (const QJsonValue &v : sinks) {
        const QJsonObject sink = v.toObject();
        if (sink.value("name").toString() != defaultSink)
            continue;
        const QJsonObject props = sink.value("properties").toObject();
        if (props.value("device.api").toString() == "bluez5" || props.value("device.bus").toString() == "bluetooth")
            return true;
        const QString active = sink.value("active_port").toString();
        for (const QJsonValue &p : sink.value("ports").toArray()) {
            const QJsonObject port = p.toObject();
            if (port.value("name").toString() != active)
                continue;
            const QString type = port.value("type").toString().toLower();
            return (type == "headphones" || type == "headset")
                   && port.value("availability").toString() != "not available";
        }
    }
    return false;
}

void Sound::checkOutput() {
    if (m_checking) {
        m_again = true;
        return;
    }
    m_checking = true;
    auto *info = new QProcess(this);
    connect(info, &QProcess::finished, this, [this, info] {
        info->deleteLater();
        const QString name = QJsonDocument::fromJson(info->readAllStandardOutput()).object()
                                 .value("default_sink_name").toString();
        auto *list = new QProcess(this);
        connect(list, &QProcess::finished, this, [this, list, name] {
            list->deleteLater();
            const QJsonDocument sinks = QJsonDocument::fromJson(list->readAllStandardOutput());
            m_checking = false;
            if (sinks.isArray() && !name.isEmpty()) {
                const bool now = isHeadphones(name, sinks.array());
                if (m_headphones && !now && m_unplug && m_player->playing()) {
                    m_waiting = false;
                    m_player->pauseOver(0);    // at once: the speakers are next
                }
                m_headphones = now;
            }
            if (std::exchange(m_again, false))
                checkOutput();
        });
        list->start("pactl", {"-f", "json", "list", "sinks"});
    });
    info->start("pactl", {"-f", "json", "info"});
}
