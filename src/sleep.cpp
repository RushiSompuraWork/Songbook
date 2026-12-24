#include "sleep.h"

#include "player.h"
#include "readaloud.h"

#include <cmath>

Sleep::Sleep(Player *player, ReadAloud *readAloud, QObject *parent)
    : QObject(parent), m_player(player), m_readAloud(readAloud) {
    m_timer.setSingleShot(true);
    connect(&m_timer, &QTimer::timeout, this, &Sleep::fall);
    // The minutes left, kept current while it runs.
    m_tick.setInterval(15000);
    connect(&m_tick, &QTimer::timeout, this, &Sleep::changed);
    connect(player, &Player::stoppedAfterCurrent, this, [this] {
        if (m_mode == "end") {
            m_mode = "off";
            emit changed();
            emit fell();
        }
    });
}

int Sleep::minutesLeft() const {
    if (!m_timer.isActive())
        return 0;
    return int(std::ceil(double(m_timer.remainingTime()) / m_minute));
}

void Sleep::set(const QString &mode) {
    m_timer.stop();
    m_tick.stop();
    m_player->setStopAfterCurrent(false);
    m_mode = mode;
    if (mode == "end") {
        // A song ends where it ends; the reader stops at the chapter's end itself.
        m_player->setStopAfterCurrent(true);
    } else if (mode != "off") {
        m_timer.start(mode.toInt() * m_minute);
        m_tick.start();
    }
    emit changed();
}

void Sleep::cycle() {
    static const QStringList modes{"off", "15", "30", "45", "60", "end"};
    set(modes.value((modes.indexOf(m_mode) + 1) % modes.size()));
}

void Sleep::fall() {
    m_player->pauseOver(m_fade);
    m_readAloud->pause();
    set("off");
    emit fell();
}
