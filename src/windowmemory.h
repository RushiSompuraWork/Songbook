#pragma once

#include <QByteArray>
#include <QObject>
#include <QPointer>
#include <QWindow>

class Prefs;

// Where the card was left: its place, its size, and whether it floated or was
// tiled (Super+T). A Wayland app can't ask or set that itself, so it goes
// through Hyprland's socket; elsewhere nothing happens.
class WindowMemory : public QObject {
    Q_OBJECT

public:
    explicit WindowMemory(Prefs *prefs, QObject *parent = nullptr);

    bool available() const { return !m_socket.isEmpty(); }
    // Watch this window: what it was is put back each time it is shown, and
    // kept when it is hidden, closed or left.
    void follow(QWindow *window);
    void save();
    void restore();
    // On the workspace the user is looking at (so a toggle closes it).
    bool inView() const;

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    QByteArray ask(const QByteArray &request) const;
    QVariantMap client() const;    // this process's window, as Hyprland sees it

    Prefs *m_prefs;
    QPointer<QWindow> m_window;
    QString m_socket;
    bool m_restoring = false;
};
