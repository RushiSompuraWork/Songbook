#pragma once

#include <QHostAddress>
#include <QObject>
#include <QThread>
#include <QUrl>

#include <atomic>
#include <functional>

// Looking a name up, then connecting to it by name, can reach a second,
// different address. And the player (and ffmpeg) follow redirects and playlists by themselves, so
// checking the first address isn't enough: a station could send them on to a
// router or another device at home. Every connection they make is taken
// through this small proxy on this computer, which looks the name up, refuses
// anything that isn't public, and connects to the very address it checked.
// ffmpeg takes its proxy from http_proxy. A user who has one set already keeps
// theirs, and then this stands aside.
class GuardProxy : public QObject {
    Q_OBJECT
public:
    using Allow = std::function<bool(const QHostAddress &, quint16)>;
    // `allow`: which addresses may be reached (the public ones; a test says its own).
    explicit GuardProxy(Allow allow = {}, QObject *parent = nullptr);
    ~GuardProxy() override;

    quint16 port() const { return m_port; }
    int refused() const { return m_refused; }
    // Points http_proxy and Qt's own requests here; false when the user has
    // a proxy of their own.
    bool install();
    // Songbook's own server on this computer (a song while it downloads).
    void letThrough(quint16 port) { m_own = port; }
    // Runs `what` without our setting, so a program it starts (a file manager,
    // Songbook again) doesn't keep it.
    void outside(const std::function<void()> &what);

public slots:
    // Files and folders are opened this way while the setting is in place.
    void open(const QUrl &url);

private:
    void serve(class QTcpSocket *client);

    Allow m_allow;
    QThread m_thread;    // of its own: the player may wait on it
    quint16 m_port = 0;
    std::atomic<quint16> m_own{0};
    std::atomic<int> m_refused{0};
    bool m_installed = false;
};
