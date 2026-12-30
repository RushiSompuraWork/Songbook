#include "cli.h"
#include "addons.h"

#include "backup.h"
#include "mcp.h"
#include "prefs.h"
#include "remote.h"

#include "radiofile.h"
#include "radio.h"
#include "search.h"
#include "store.h"

#include <QRegularExpression>
#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusInterface>
#include <QDBusReply>
#include <QDir>
#include <QSet>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSqlQuery>

namespace Cli {

namespace {

const QStringList commands{"liked", "books", "imports", "now", "search", "radio", "backup", "play-pause", "next", "previous", "mcp", "addon", "help", "--help", "-h"};

// Titles and station names come from files and the web: without their control
// codes, which a terminal would obey.
QString shown(QString text) {
    text.removeIf([](QChar c) { return c.category() == QChar::Other_Control && c != '\t'; });
    return text;
}

void print(QTextStream &out, bool json, const QJsonArray &rows, const std::function<QString(const QJsonObject &)> &line) {
    if (json) {
        out << QJsonDocument(rows).toJson(QJsonDocument::Indented);
        return;
    }
    for (const QJsonValue &r : rows)
        out << shown(line(r.toObject())) << '\n';
}

int usage(QTextStream &out) {
    out << "songbook                      open Songbook (or: songbook <music folder>)\n"
           "songbook liked [--json]       the liked songs, newest first\n"
           "songbook books [--json]       the books, with how far each is read\n"
           "songbook imports [--json]     the imported playlists, with how many were found\n"
           "songbook now [--json]         what is playing, or was last\n"
           "songbook search <words>       your music by words, #tag, folder:name, genre:name\n"
           "songbook play-pause | next | previous   the running Songbook\n"
           "songbook mcp                  for an assistant (MCP); needs AI control switched on\n"
           "songbook radio list [--json]  your stations file, and what's wrong in it\n"
           "songbook radio add <url> [name]   add a station to it\n"
           "songbook radio import <file>      stations from an M3U, PLS, XSPF or radios.toml into it\n"
           "songbook radio export <file>      your stations and favourites as an M3U\n"
           "songbook backup [folder]      your marks (likes, plays, tags, stations) into one file\n";
    return 0;
}

int control(const QString &method, QTextStream &err) {
    // The running app is on the session bus, as the media keys find it.
    QDBusConnection bus = QDBusConnection::sessionBus();
    QString service;
    if (bus.isConnected())
        for (const QString &name : bus.interface()->registeredServiceNames().value())
            if (name.startsWith("org.mpris.MediaPlayer2.songbook"))
                service = name;
    if (service.isEmpty()) {
        err << "Songbook isn't running\n";
        return 1;
    }
    QDBusInterface player(service, "/org/mpris/MediaPlayer2", "org.mpris.MediaPlayer2.Player", bus);
    const QDBusMessage reply = player.call(method);
    if (reply.type() == QDBusMessage::ErrorMessage) {
        err << reply.errorMessage() << '\n';
        return 1;
    }
    return 0;
}

} // namespace

bool isCommand(const QStringList &args) {
    return !args.isEmpty() && commands.contains(args.first());
}

// The user's stations file, read and added to without a running Songbook.
int radio(const QStringList &args, bool json, const QString &file, const QString &storePath, QTextStream &out, QTextStream &err) {
    QFile in(file);
    const QString text = in.open(QIODevice::ReadOnly) ? QString::fromUtf8(in.readAll()) : QString();
    in.close();
    const auto write = [&err](const QString &path, const QString &content) {
        QDir().mkpath(QFileInfo(path).absolutePath());
        QSaveFile save(path);
        save.setDirectWriteFallback(false);
        if (!save.open(QIODevice::WriteOnly) || save.write(content.toUtf8()) < 0 || !save.commit()) {
            err << "Can't write " << path << '\n';
            return false;
        }
        return true;
    };
    if (args.value(1) == "import") {
        bool readable = false;
        const auto stations = Radio::stationsIn(args.value(2), &readable);
        if (!readable) {
            err << "Can't read " << args.value(2) << '\n';
            return 1;
        }
        int added = 0;
        const QString next = RadioFile::withStations(text, stations, &added);
        if (added > 0 && !write(file, next))
            return 1;
        out << added << " new of " << stations.size() << ", in " << file << '\n';
        return 0;
    }
    if (args.value(1) == "export") {
        if (args.value(2).isEmpty()) {
            err << "songbook radio export <file>\n";
            return 1;
        }
        QList<QPair<QString, QString>> stations;
        QSet<QString> have;
        QStringList problems;
        for (const RadioFile::Entry &e : RadioFile::parse(text, &problems))
            if (e.kind == "station" && !have.contains(e.fields.value("url").toString())) {
                have << e.fields.value("url").toString();
                stations.append({e.fields.value("name").toString(), e.fields.value("url").toString()});
            }
        if (QFileInfo::exists(storePath)) {
            StoreSession session(storePath);
            if (session.isOpen())
                for (const auto &f : Radio::favouritesIn(session.db()))
                    if (!have.contains(f.second)) {
                        have << f.second;
                        stations.append(f);
                    }
        }
        if (!write(args.value(2), RadioFile::m3uOf(stations)))
            return 1;
        out << stations.size() << " stations in " << args.value(2) << '\n';
        return 0;
    }
    if (args.value(1) == "add") {
        const QString url = args.value(2);
        if (!url.startsWith("http://") && !url.startsWith("https://")) {
            err << "radio add needs an address starting with http:// or https://\n";
            return 1;
        }
        QDir().mkpath(QFileInfo(file).absolutePath());
        QSaveFile save(file);
        save.setDirectWriteFallback(false);
        const QString name = args.mid(3).join(' ').trimmed();
        if (!save.open(QIODevice::WriteOnly)
            || save.write(RadioFile::withStation(text, name.isEmpty() ? QUrl(url).host() : name, url).toUtf8()) < 0
            || !save.commit()) {
            err << "Can't write " << file << '\n';
            return 1;
        }
        out << "Added to " << file << '\n';
        return 0;
    }
    if (args.value(1) != "list") {
        err << "songbook radio list | add <url> [name] | import <file> | export <file>\n";
        return 1;
    }
    QStringList problems;
    QJsonArray stations, sources;
    for (const RadioFile::Entry &e : RadioFile::parse(text, &problems))
        (e.kind == "station" ? stations : sources) << QJsonObject::fromVariantMap(e.fields);
    if (json) {
        out << QJsonDocument(QJsonObject{{"file", file}, {"stations", stations}, {"sources", sources},
                                         {"problems", QJsonArray::fromStringList(problems)}}).toJson(QJsonDocument::Indented);
    } else {
        for (const QJsonValue &s : stations)
            out << shown(s["name"].toString() + "  " + s["url"].toString()) << '\n';
        for (const QJsonValue &s : sources)
            out << "source: " << shown(s["name"].toString() + "  " + s["url"].toString()) << '\n';
        for (const QString &p : problems)
            err << file << ": " << p << '\n';
    }
    return problems.isEmpty() ? 0 : 1;
}

// songbook addon new <id> | check <folder> [words… | --open <id>]
int addon(QStringList args, const QString &folder, QTextStream &out, QTextStream &err) {
    const QString verb = args.value(0);
    QString why;
    if (verb == "new" && args.size() == 2) {
        static const QRegularExpression good(QStringLiteral("^[a-z0-9][a-z0-9-]{0,39}$"));
        if (!good.match(args.at(1)).hasMatch())
            why = QStringLiteral("the name must be small letters, digits and hyphens");
        else if (AddonRun::writeExample(folder + "/" + args.at(1), &why)) {
            out << folder + "/" + args.at(1) << Qt::endl;
            return 0;
        }
        err << why << Qt::endl;
        return 1;
    }
    if (verb != "check" || args.size() < 2) {
        err << "songbook addon new <id>\nsongbook addon check <folder> [words… | --open <id>]" << Qt::endl;
        return 1;
    }
    AddonRun::Info info;
    if (!AddonRun::read(QDir(args.at(1)).absolutePath(), &info, &why)) {
        err << why << Qt::endl;
        return 1;
    }
    const bool open = args.value(2) == "--open";
    const QString arg = open ? args.value(3) : args.mid(2).join(' ');
    const AddonRun::Result result = AddonRun::run(info, open ? "open" : arg.isEmpty() ? "home" : "search", arg);
    if (!result.error.isEmpty()) {
        err << result.error << Qt::endl;
        return 1;
    }
    for (const QVariant &v : result.rows) {
        const QVariantMap r = v.toMap();
        out << (r.value("folder").toBool() ? "folder" : "audio ") << "  " << r.value("id").toString() << "  "
            << r.value("title").toString() << "  " << r.value("detail").toString() << "  " << r.value("url").toString() << '\n';
    }
    out << result.rows.size() << " rows" << Qt::endl;
    return 0;
}

int run(const QStringList &all, const QString &storePath, const QString &musicRoot, QTextStream &out, QTextStream &err,
        const QString &stationsFile) {
    QStringList args = all;
    const bool json = args.removeAll("--json") > 0;
    const QString command = args.value(0);
    if (command == "help" || command == "--help" || command == "-h")
        return usage(out);
    if (command == "play-pause")
        return control("PlayPause", err);
    if (command == "next")
        return control("Next", err);
    if (command == "previous")
        return control("Previous", err);
    if (command == "mcp") {
        const QString dataDir = qEnvironmentVariable("SONGBOOK_DATA");
        const QString conf = dataDir.isEmpty() ? QString() : dataDir + "/songbook.conf";
        const QString instance = Remote::instanceName(dataDir);
        Prefs prefs(conf);
        const QString root = prefs.value("library/root").toString();
        return Mcp::run({storePath, root.isEmpty() ? musicRoot : root, 
                         [conf] { return Prefs(conf).value("addons/ai", false).toString() == "true"; },
                         [instance](const QJsonObject &request) { return Mcp::askSongbook(instance, request); }});
    }
    if (command == "addon")
        return addon(args.mid(1), QFileInfo(storePath).absolutePath() + "/addons", out, err);
    if (command == "radio")
        return radio(args, json, stationsFile, storePath, out, err);

    if (!QFileInfo::exists(storePath)) {
        err << "There's nothing yet: open Songbook once first\n";
        return 1;
    }
    Store store(storePath);
    QString why;
    if (!store.open(QString(), &why)) {
        err << "Can't open " << storePath << ": " << why << '\n';
        return 1;
    }

    if (command == "backup") {
        // Into the folder given, else Exports in the music folder, as Settings does.
        Backup backup(&store, args.value(1).isEmpty() ? musicRoot + "/Exports" : args.value(1));
        const QString file = backup.write();
        if (file.isEmpty()) {
            err << "Couldn't write the backup\n";
            return 1;
        }
        out << file << '\n';
        return 0;
    }
    if (command == "liked") {
        QJsonArray rows;
        for (const Store::LikedSong &s : store.liked())
            rows << QJsonObject{{"id", s.contentId}, {"title", s.title}, {"artist", s.creator},
                                {"source", s.source}, {"file", s.path}};
        print(out, json, rows, [](const QJsonObject &r) {
            return (r["artist"].toString().isEmpty() ? QString() : r["artist"].toString() + " - ") + r["title"].toString();
        });
        return 0;
    }
    if (command == "books") {
        QJsonArray rows;
        QSqlQuery q(store.db());
        q.exec("SELECT i.content_id, i.title, i.creator, p.progress FROM items i LEFT JOIN positions p ON p.content_id = i.content_id "
               "WHERE i.type_id = 'book.edition' ORDER BY i.title COLLATE NOCASE");
        while (q.next())
            rows << QJsonObject{{"id", q.value(0).toString()}, {"title", q.value(1).toString()},
                                {"author", q.value(2).toString()}, {"read", q.value(3).isNull() ? 0.0 : q.value(3).toDouble()}};
        print(out, json, rows, [](const QJsonObject &r) {
            return QString("%1 (%2%)").arg(r["title"].toString()).arg(qRound(r["read"].toDouble() * 100));
        });
        return 0;
    }
    if (command == "imports") {
        QJsonArray rows;
        QSqlQuery q(store.db());
        q.exec("SELECT i.import_id, i.name, SUM(r.status IN ('found', 'unsure')), COUNT(r.ordinal) FROM imports i "
               "LEFT JOIN import_rows r ON r.import_id = i.import_id GROUP BY i.import_id ORDER BY i.created_at_ms DESC");
        while (q.next())
            rows << QJsonObject{{"id", q.value(0).toString()}, {"name", q.value(1).toString()},
                                {"found", q.value(2).toInt()}, {"songs", q.value(3).toInt()}};
        print(out, json, rows, [](const QJsonObject &r) {
            return QString("%1: %2 of %3 found").arg(r["name"].toString()).arg(r["found"].toInt()).arg(r["songs"].toInt());
        });
        return 0;
    }
    if (command == "now") {
        const QJsonObject state = store.loadSession();
        const QJsonArray queue = state.value("queue").toArray();
        const int index = state.value("index").toInt(-1);
        QJsonObject now;
        if (index >= 0 && index < queue.size()) {
            const QString path = queue.at(index).toString();
            const QString title = state.value("titles").toObject().value(path).toString();
            now = QJsonObject{{"song", path}, {"title", title.isEmpty() ? QFileInfo(path).completeBaseName() : title},
                              {"position_ms", state.value("position").toInteger()}, {"queue_length", queue.size()},
                              {"shuffle", state.value("shuffle").toBool()}, {"repeat", state.value("repeat").toString("off")}};
        }
        if (json)
            out << QJsonDocument(now).toJson(QJsonDocument::Indented);
        else
            out << (now.isEmpty() ? QString("Nothing is playing") : shown(now["title"].toString())) << '\n';
        return 0;
    }
    if (command == "search") {
        const QString words = args.mid(1).join(' ');
        if (words.trimmed().isEmpty()) {
            err << "search needs words: songbook search <words>\n";
            return 1;
        }
        Search search(&store, musicRoot);
        search.setQuery(words);
        QJsonArray rows;
        for (const QVariant &v : search.results())
            rows << QJsonObject{{"name", v.toMap().value("name").toString()}, {"file", v.toMap().value("path").toString()},
                                {"folder", v.toMap().value("source").toString()}};
        print(out, json, rows, [](const QJsonObject &r) { return r["file"].toString(); });
        return 0;
    }
    err << "No such command: " << command << " (songbook help)\n";
    return 1;
}

} // namespace Cli
