#pragma once

#include <QElapsedTimer>
#include <QObject>
#include <QTimer>

class Player;
class ReadAloud;

// The sleep timer: after 15, 30, 45 or 60 minutes, or at the end of the
// song or chapter playing, the music and the reading stop. Z steps through
// them; the bar shows what is left.
class Sleep : public QObject {
    Q_OBJECT
    // off, 15, 30, 45, 60 or end
    Q_PROPERTY(QString mode READ mode NOTIFY changed)
    Q_PROPERTY(int minutesLeft READ minutesLeft NOTIFY changed)

public:
    Sleep(Player *player, ReadAloud *readAloud, QObject *parent = nullptr);

    QString mode() const { return m_mode; }
    int minutesLeft() const;

    // Off, then 15, 30, 45, 60 minutes, then the end of this one, then off.
    Q_INVOKABLE void cycle();
    Q_INVOKABLE void set(const QString &mode);
    // The reader's chapter ended while set to its end: stop here.
    Q_INVOKABLE void fall();

    // How long the sound takes to fall away when the time is up (0: at once).
    void setFade(int ms) { m_fade = ms; }
    // How long a minute is; a test makes it short.
    void setMinuteLength(int ms) { m_minute = ms; }

signals:
    void changed();
    // It stopped the music or the reading.
    void fell();

private:
    Player *m_player;
    ReadAloud *m_readAloud;
    QString m_mode = QStringLiteral("off");
    QTimer m_timer, m_tick;
    QElapsedTimer m_since;
    int m_minute = 60000;
    int m_fade = 0;
};
