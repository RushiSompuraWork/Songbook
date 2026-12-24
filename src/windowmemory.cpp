#include "windowmemory.h"

#include <QCoreApplication>
#include <QEvent>
#include <QFileInfo>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalSocket>
#include <QScreen>
#include <QTimer>

#include "prefs.h"

WindowMemory::WindowMemory(Prefs *prefs, QObject *parent) : QObject(parent), m_prefs(prefs) {
    const QString signature = qEnvironmentVariable("HYPRLAND_INSTANCE_SIGNATURE");
    const QString socket = qEnvironmentVariable("XDG_RUNTIME_DIR") + "/hypr/" + signature + "/.socket.sock";
    if (!signature.isEmpty() && QFileInfo::exists(socket))
        m_socket = socket;
}

QByteArray WindowMemory::ask(const QByteArray &request) const {
    QLocalSocket socket;
    socket.connectToServer(m_socket);
    if (!socket.waitForConnected(200))
        return {};
    socket.write(request);
    QByteArray reply;
    while (socket.waitForReadyRead(200))
        reply += socket.readAll();
    return reply + socket.readAll();
}

QVariantMap WindowMemory::client() const {
    const qint64 pid = QCoreApplication::applicationPid();
    for (const QJsonValue &value : QJsonDocument::fromJson(ask("j/clients")).array())
        if (value.toObject().value("pid").toInteger() == pid)
            return value.toObject().toVariantMap();
    return {};
}

bool WindowMemory::inView() const {
    const QVariantMap window = client();
    if (window.isEmpty())
        return false;
    const int workspace = window.value("workspace").toMap().value("id").toInt();
    for (const QJsonValue &value : QJsonDocument::fromJson(ask("j/monitors")).array())
        if (value.toObject().value("activeWorkspace").toObject().value("id").toInt() == workspace)
            return true;
    return false;
}

void WindowMemory::follow(QWindow *window) {
    m_window = window;
    if (!available() || !window)
        return;
    window->installEventFilter(this);
    if (window->isVisible())
        restore();
}

bool WindowMemory::eventFilter(QObject *watched, QEvent *event) {
    if (event->type() == QEvent::Show)
        restore();
    else if (event->type() == QEvent::Close || event->type() == QEvent::FocusOut)
        save();
    return QObject::eventFilter(watched, event);
}

void WindowMemory::save() {
    if (!available() || m_restoring)
        return;
    const QVariantMap window = client();
    if (window.isEmpty())
        return;
    const bool floating = window.value("floating").toBool();
    m_prefs->setValue("card/floating", floating);
    // Tiled, its place and size are the layout's: the floating ones are kept.
    const QVariantList at = window.value("at").toList(), size = window.value("size").toList();
    if (floating && at.size() == 2 && size.size() == 2 && window.value("fullscreen").toInt() == 0) {
        m_prefs->setValue("card/x", at[0].toInt());
        m_prefs->setValue("card/y", at[1].toInt());
        m_prefs->setValue("card/width", size[0].toInt());
        m_prefs->setValue("card/height", size[1].toInt());
    }
}

void WindowMemory::restore() {
    if (!available() || m_restoring)
        return;
    m_restoring = true;
    // The window is Hyprland's to move only once it is on screen.
    auto *wait = new QTimer(this);
    wait->setInterval(30);
    int *tries = new int(0);
    connect(wait, &QObject::destroyed, this, [tries] { delete tries; });
    connect(wait, &QTimer::timeout, this, [this, wait, tries] {
        const bool there = !client().isEmpty();
        if (!there && ++*tries < 40)
            return;
        wait->stop();
        wait->deleteLater();
        if (there) {
            const QByteArray target = "window = 'pid:" + QByteArray::number(QCoreApplication::applicationPid()) + "'";
            const auto dispatch = [this](const QByteArray &what) { ask("dispatch hl.dsp.window." + what); };
            const int w = m_prefs->value("card/width", 0).toInt(), h = m_prefs->value("card/height", 0).toInt();
            const bool onLeft = m_prefs->value("window/side", "right").toString() == "left";
            QScreen *screen = QGuiApplication::primaryScreen();
            QPoint at(m_prefs->value("card/x", -100000).toInt(), m_prefs->value("card/y", -100000).toInt());
            // A place on a screen no longer there is forgotten; a card asked
            // to the left starts there (the right is Hyprland's own rule).
            const bool known = QGuiApplication::screenAt(at + QPoint(40, 20)) != nullptr;
            if (!known && onLeft && screen)
                at = screen->geometry().topLeft() + QPoint(40, screen->geometry().height() * 4 / 100);
            if (w > 0 || known || onLeft) {
                dispatch("float({ action = 'enable', " + target + " })");
                if (w > 0 && h > 0)
                    dispatch("resize({ x = " + QByteArray::number(w) + ", y = " + QByteArray::number(h) + ", " + target + " })");
                if (known || onLeft)
                    dispatch("move({ x = " + QByteArray::number(at.x()) + ", y = " + QByteArray::number(at.y()) + ", " + target + " })");
            }
            // Tiled after, so Super+T brings back the size set above.
            if (!m_prefs->value("card/floating", true).toBool())
                dispatch("float({ action = 'disable', " + target + " })");
        }
        m_restoring = false;
    });
    wait->start();
}
