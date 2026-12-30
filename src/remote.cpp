#include "remote.h"

#include "player.h"
#include "sleep.h"

#include <QCryptographicHash>
#include <QFileInfo>
#include <QJsonArray>
#include <QRegularExpression>

#ifdef Q_OS_UNIX
#include <unistd.h>
#endif

namespace {

QJsonObject yes(const QString &said) { return {{"ok", true}, {"said", said}}; }
QJsonObject no(const QString &said) { return {{"ok", false}, {"said", said}}; }

QString clock(qint64 ms) {
    return QString("%1:%2").arg(ms / 60000).arg(ms / 1000 % 60, 2, 10, QLatin1Char('0'));
}

} // namespace

// Where one Songbook listens for the next. On Linux in the user's own runtime
// folder: in /tmp, another user could take the name first and keep Songbook
// from opening. Windows and macOS keep each user's names apart themselves.
QString Remote::instanceName(const QString &dataDir) {
    const QString name = QString("songbook-%1%2").arg(QString::fromLocal8Bit(qgetenv("USER")),
        dataDir.isEmpty() ? QString() : '-' + QString(QCryptographicHash::hash(dataDir.toUtf8(), QCryptographicHash::Sha1).toHex().left(10)));
#if defined(Q_OS_UNIX) && !defined(Q_OS_MACOS)
    // Without XDG_RUNTIME_DIR (a program started with a bare environment) it
    // is where systemd puts it, so both ends still meet.
    QString dir = qEnvironmentVariable("XDG_RUNTIME_DIR");
    if (dir.isEmpty())
        dir = "/run/user/" + QString::number(getuid());
    const QFileInfo info(dir);
    if (info.isDir() && info.ownerId() == getuid())
        return dir + '/' + name;
#endif
    return name;
}

QString Remote::playing() const {
    Player *p = m.player;
    if (!p->active())
        return "Nothing is playing";
    QString said = QString("%1: %2 (%3)").arg(p->playing() || p->connecting() ? "Playing" : "Paused", p->title(), p->kind());
    if (p->live() && !p->nowPlaying().isEmpty())
        said += ", on now: " + p->nowPlaying();
    else if (p->duration() > 0)
        said += ", " + clock(p->position()) + " of " + clock(p->duration());
    if (m.sleep && m.sleep->mode() != "off")
        said += m.sleep->mode() == "end" ? QString(", sleeping at the end of this one")
                                         : QString(", sleeping in %1 minutes").arg(m.sleep->minutesLeft());
    return said;
}

// The songs named: files inside the music folder, and online ones by id.
QStringList Remote::songsOf(const QJsonObject &request) const {
    static const QRegularExpression online("^(yt:[-\\w]{11}|sc:\\d{1,20})$");
    const QString root = QFileInfo(m.musicRoot).canonicalFilePath() + '/';
    QStringList songs;
    for (const QJsonValue &v : request.value("ids").toArray()) {
        const QString id = v.toString();
        const QFileInfo file(id);
        if (online.match(id).hasMatch() || (file.isFile() && file.canonicalFilePath().startsWith(root)))
            songs << id;
    }
    return songs;
}

QJsonObject Remote::handle(const QJsonObject &request) const {
    if (!m.allowed || !m.allowed())
        return no("AI control is off. Switch it on in Songbook: Settings, Add-ons.");
    const QString what = request.value("do").toString();
    Player *p = m.player;
    if (m.window) {
        QJsonObject asked = request;
        if (what == "up_next_add" || what == "list_add" || what == "tag_add") {
            const QStringList songs = songsOf(request);
            if (songs.isEmpty())
                return no("No such songs; search first");
            QJsonObject names;    // online ones are named by the assistant
            const QJsonArray ids = request.value("ids").toArray(), said = request.value("names").toArray();
            for (int i = 0; i < ids.size(); ++i)
                names.insert(ids.at(i).toString(), said.at(i).toString().left(300));
            asked.insert("ids", QJsonArray::fromStringList(songs));
            asked.insert("names", names);
        }
        const QJsonObject done = m.window(asked);
        if (!done.isEmpty())
            return done;
    }
    if (what == "now")
        return yes(playing());
    if (what == "pause") {
        if (m.stopReading)
            m.stopReading();
        p->pause();
        return yes("Paused");
    }
    if (what == "resume") {
        if (!p->active())
            return no("Nothing to resume");
        p->play();
        return yes("Playing: " + p->title());
    }
    if (what == "next" || what == "previous") {
        if (!p->active())
            return no("Nothing is playing");
        what == "next" ? p->next() : p->previous();
        return yes(playing());
    }
    if (what == "sleep") {
        const QString mode = request.value("mode").toString();
        if (!m.sleep || !QStringList{"off", "15", "30", "45", "60", "end"}.contains(mode))
            return no("The sleep timer takes off, 15, 30, 45, 60 or end");
        m.sleep->set(mode);
        return yes("Sleep timer: " + mode);
    }
    if (what != "play")
        return no("No such request");

    QStringList ids;
    for (const QJsonValue &v : request.value("ids").toArray())
        ids << v.toString();
    if (ids.isEmpty())
        return no("Nothing to play was named");
    if (ids.first().startsWith("book:"))
        return m.playBook && m.playBook(ids.first().mid(5)) ? yes("Playing the book") : no("That book can't be played");
    // Songs: only files inside the music folder.
    const QString root = QFileInfo(m.musicRoot).canonicalFilePath() + '/';
    QStringList songs;
    for (const QString &id : std::as_const(ids)) {
        const QFileInfo file(id);
        if (file.isFile() && file.canonicalFilePath().startsWith(root))
            songs << id;
    }
    if (songs.isEmpty())
        return no("No such song in the music folder");
    p->playQueue(songs);
    return yes(QString("Playing: %1 (%2 queued)").arg(p->title()).arg(songs.size()));
}
