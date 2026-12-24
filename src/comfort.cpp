#include "comfort.h"

#include "loudness.h"
#include "player.h"
#include "prefs.h"
#include "sleep.h"

#include <QProcess>
#include <QStandardPaths>
#include <QVariantMap>

Comfort::Comfort(Prefs *prefs, Player *player, Sleep *sleep, Loudness *loudness, bool firstRun, QObject *parent)
    : QObject(parent), m_prefs(prefs), m_player(player), m_sleep(sleep), m_loudness(loudness), m_firstRun(firstRun) {
    player->setLevelProvider([this](const QString &path) { return even() ? m_loudness->gainOf(path) : 1.0; });
    connect(loudness, &Loudness::measured, player, &Player::refreshLevel);
    // The song on and the one after it are measured first.
    connect(player, &Player::songChanged, this, [this] {
        if (even() && m_player->active())
            m_loudness->measure(m_player->queue().mid(m_player->queueIndex(), 2));
    });
    connect(player, &Player::started, this, [this] {
        if (notify() && m_player->kind() != "book")
            QProcess::startDetached("notify-send", {"-a", "Songbook", "-h", "string:x-canonical-private-synchronous:songbook", "--",
                                                    m_player->title().remove('<').remove('>').remove('&')});
    });
    apply();
}

bool Comfort::flag(const char *key, bool fallback) const {
    const QVariant v = m_prefs->value(key, fallback);
    return v.toString() == "true" || (v.typeId() == QMetaType::Bool && v.toBool());
}

int Comfort::number(const char *key, int fallback) const { return m_prefs->value(key, fallback).toInt(); }

void Comfort::keep(const char *key, const QVariant &value) {
    m_prefs->setValue(key, value);
    apply();
    emit changed();
}

void Comfort::apply() {
    m_player->setFade(fade() ? 250 : 0);
    m_player->setJoin(join() * 1000);
    m_player->setRewind(rewind() * 1000);
    if (m_sleep)
        m_sleep->setFade(sleepFade() ? 10000 : 0);
    m_player->refreshLevel();
}

void Comfort::setEven(bool on) {
    keep("comfort/even", on);
    if (on)
        measureLibrary();
    else
        m_loudness->stop();
}

void Comfort::measureLibrary() {
    if (even() && m_songs)
        m_loudness->measure(m_songs());
}

QVariantList Comfort::programs() {
    const auto one = [](const char *name, const QString &what) {
        return QVariant(QVariantMap{{"name", name}, {"found", !QStandardPaths::findExecutable(name).isEmpty()}, {"what", what}});
    };
    return {one("yt-dlp", tr("YouTube and SoundCloud")), one("ffmpeg", tr("downloads, covers, even loudness")),
            one("notify-send", tr("the song notice")), one("pactl", tr("pause when headphones unplug"))};
}

void Comfort::tourSeen() {
    m_prefs->setValue("tour/done", true);
    if (m_firstRun) {
        m_firstRun = false;
        emit changed();
    }
}
