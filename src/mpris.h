#pragma once

#include <QDBusAbstractAdaptor>
#include <QDBusConnection>
#include <QDBusObjectPath>
#include <QObject>
#include <QStringList>
#include <QVariantMap>

#include <functional>

class Player;

// Songbook on the desktop's media bus (MPRIS, org.mpris.MediaPlayer2): the
// bar's media widget, the media keys and the lock screen see what plays and
// control it, with no player add-on. Linux only; Windows and macOS each need
// their own small adapter for their media controls.
class Mpris : public QObject {
    Q_OBJECT

public:
    // `raise` brings the window forward when the desktop asks.
    Mpris(Player *player, std::function<void()> raise, const QDBusConnection &bus = QDBusConnection::sessionBus(),
          QObject *parent = nullptr);
    ~Mpris() override;

    // Whether the bar should show the song's title beside its icon.
    void setBarTitle(bool on);
    bool registered() const { return !m_service.isEmpty(); }
    QString service() const { return m_service; }

    Player *player() const { return m_player; }
    void raise() const;
    QVariantMap metadata() const;
    QString playbackStatus() const;
    QString loopStatus() const;

private:
    void changed(const QStringList &names);

    Player *m_player;
    std::function<void()> m_raise;
    QDBusConnection m_bus;
    QString m_service;
    bool m_barTitle = false;
    QObject m_object;    // what the bus sees at /org/mpris/MediaPlayer2
};

class MprisRoot : public QDBusAbstractAdaptor {
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.mpris.MediaPlayer2")
    Q_PROPERTY(bool CanQuit READ canQuit CONSTANT)
    Q_PROPERTY(bool CanRaise READ canRaise CONSTANT)
    Q_PROPERTY(bool HasTrackList READ hasTrackList CONSTANT)
    Q_PROPERTY(QString Identity READ identity CONSTANT)
    Q_PROPERTY(QString DesktopEntry READ desktopEntry CONSTANT)
    Q_PROPERTY(QStringList SupportedUriSchemes READ uriSchemes CONSTANT)
    Q_PROPERTY(QStringList SupportedMimeTypes READ mimeTypes CONSTANT)

public:
    MprisRoot(Mpris *mpris, QObject *object) : QDBusAbstractAdaptor(object), m_mpris(mpris) {}

    bool canQuit() const { return true; }
    bool canRaise() const { return true; }
    bool hasTrackList() const { return false; }
    QString identity() const { return QStringLiteral("Songbook"); }
    QString desktopEntry() const { return QStringLiteral("songbook"); }
    QStringList uriSchemes() const { return {QStringLiteral("file")}; }
    QStringList mimeTypes() const;

public slots:
    void Raise() { m_mpris->raise(); }
    void Quit();

private:
    Mpris *m_mpris;
};

class MprisPlayer : public QDBusAbstractAdaptor {
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.mpris.MediaPlayer2.Player")
    Q_PROPERTY(QString PlaybackStatus READ playbackStatus)
    Q_PROPERTY(QString LoopStatus READ loopStatus WRITE setLoopStatus)
    Q_PROPERTY(double Rate READ rate WRITE setRate)
    Q_PROPERTY(bool Shuffle READ shuffle WRITE setShuffle)
    Q_PROPERTY(QVariantMap Metadata READ metadata)
    Q_PROPERTY(double Volume READ volume WRITE setVolume)
    Q_PROPERTY(qlonglong Position READ position)
    Q_PROPERTY(double MinimumRate READ rate)
    Q_PROPERTY(double MaximumRate READ rate)
    Q_PROPERTY(bool CanGoNext READ canGoNext)
    Q_PROPERTY(bool CanGoPrevious READ canGoPrevious)
    Q_PROPERTY(bool CanPlay READ canPlay)
    Q_PROPERTY(bool CanPause READ canPlay)
    Q_PROPERTY(bool CanSeek READ canPlay)
    Q_PROPERTY(bool CanControl READ canControl)

public:
    MprisPlayer(Mpris *mpris, QObject *object) : QDBusAbstractAdaptor(object), m_mpris(mpris) {}

    QString playbackStatus() const { return m_mpris->playbackStatus(); }
    QString loopStatus() const { return m_mpris->loopStatus(); }
    void setLoopStatus(const QString &status);
    double rate() const { return 1.0; }
    void setRate(double) {}
    bool shuffle() const;
    void setShuffle(bool on);
    QVariantMap metadata() const { return m_mpris->metadata(); }
    double volume() const { return 1.0; }
    void setVolume(double) {}
    qlonglong position() const;
    bool canGoNext() const;
    bool canGoPrevious() const;
    bool canPlay() const;
    bool canControl() const { return true; }

public slots:
    void Next();
    void Previous();
    void Pause();
    void PlayPause();
    void Stop();
    void Play();
    void Seek(qlonglong offsetMicroseconds);
    void SetPosition(const QDBusObjectPath &trackId, qlonglong positionMicroseconds);
    void OpenUri(const QString &) {}

signals:
    void Seeked(qlonglong positionMicroseconds);

private:
    Mpris *m_mpris;
};
