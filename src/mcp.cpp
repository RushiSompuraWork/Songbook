#include "mcp.h"

#include "search.h"
#include "store.h"

#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLocalSocket>
#include <QProcess>
#include <QStandardPaths>
#include <QSqlQuery>
#include <QThread>

#include <iostream>
#include <string>

namespace Mcp {

namespace {

constexpr int most = 25;

QJsonObject tool(const QString &name, const QString &what, const QJsonObject &fields = {}, const QJsonArray &needed = {}) {
    return {{"name", name}, {"description", what},
            {"inputSchema", QJsonObject{{"type", "object"}, {"properties", fields}, {"required", needed}}}};
}

QJsonArray tools() {
    const QJsonObject text{{"type", "string"}}, number{{"type", "number"}}, yesNo{{"type", "boolean"}};
    const QJsonObject texts{{"type", "array"}, {"items", text}};
    return {tool("search", "Look in the user's own library for songs and books. Gives ids for play.",
                 {{"words", text}}, {"words"}),
            tool("play", "Play what search found: one or more song ids, or one book: or radio: id, or yt: ids (give their names too); "
                         "or one list:<name> or tag:<name>.",
                 {{"ids", QJsonObject{{"type", "array"}, {"items", text}}},
                  {"names", QJsonObject{{"type", "array"}, {"items", text}}}}, {"ids"}),
            tool("now_playing", "What Songbook is playing."),
            tool("pause", "Pause."),
            tool("resume", "Carry on playing."),
            tool("next", "The next one."),
            tool("previous", "The one before."),
            tool("sleep_timer", "Stop after a while: off, 15, 30, 45, 60 (minutes) or end (of this one).",
                 {{"mode", text}}, {"mode"}),
            tool("books", "All the user\u2019s books, with ids for play."),
            tool("radio_stations", "The user\u2019s own and favourite radio stations."),
            tool("radio_search", "Find radio stations in the world by name or genre (asks RadioBrowser).", {{"words", text}}, {"words"}),
            tool("youtube_search", "Look on YouTube, when the library has nothing (asks YouTube). Gives yt: ids for play.",
                 {{"words", text}}, {"words"}),
            tool("volume", "Read the volume, or set it (0 to 100).", {{"level", number}}),
            tool("shuffle", "Shuffle on or off.", {{"on", yesNo}}, {"on"}),
            tool("repeat", "Repeat off, all or one.", {{"mode", text}}, {"mode"}),
            tool("like", "Like (or unlike) the song or station playing."),
            tool("seek", "Move forward (or back, negative) by seconds.", {{"seconds", number}}, {"seconds"}),
            tool("speed", "How fast a book read aloud goes.", {{"times", number}}, {"times"}),
            tool("show", "Show a page: songs, radio, books, upnext or liked.", {{"page", text}}, {"page"}),
            tool("up_next", "What is waiting to play."),
            tool("up_next_add", "Add songs (ids from search, or yt: ids with their names) to the end of Up next.",
                 {{"ids", texts}, {"names", texts}}, {"ids"}),
            tool("lists", "The user\u2019s own lists."),
            tool("list_add", "Add songs to the list of this name, made if there is none.",
                 {{"name", text}, {"ids", texts}, {"names", texts}}, {"name", "ids"}),
            tool("tags", "The user\u2019s tags."),
            tool("tag_add", "Put a tag on songs.", {{"name", text}, {"ids", texts}, {"names", texts}}, {"name", "ids"}),
            tool("kept", "Songs the user kept while they were on the radio (names only; look them up with youtube_search)."),
            tool("settings_list", "Every Songbook setting, what it is now and what it takes."),
            tool("settings_set", "Change one setting, by the full name settings_list gives. Only what the user asked for; "
                                 "a note says when a setting sends something online.",
                 {{"name", text}, {"value", text}}, {"name", "value"})};
}

bool holds(const QString &text, const QStringList &words) {
    for (const QString &w : words)
        if (!text.contains(w, Qt::CaseInsensitive))
            return false;
    return true;
}

QJsonObject search(const QString &words, const Context &c) {
    const QStringList parts = words.split(' ', Qt::SkipEmptyParts);
    if (parts.isEmpty())
        return {{"ok", false}, {"said", "Say what to look for"}};
    QJsonArray songs, books, episodes;
    if (QFileInfo::exists(c.storePath)) {
        Store store(c.storePath);
        if (store.open()) {
            Search find(&store, c.musicRoot);
            find.setQuery(words);
            for (const QVariant &v : find.results()) {
                if (songs.size() >= most)
                    break;
                songs << QJsonObject{{"id", v.toMap().value("path").toString()}, {"name", v.toMap().value("name").toString()}};
            }
            QSqlQuery q(store.db());
            q.exec("SELECT content_id, title, creator FROM items WHERE type_id = 'book.edition' ORDER BY title COLLATE NOCASE");
            while (q.next() && books.size() < most)
                if (holds(q.value(1).toString() + ' ' + q.value(2).toString(), parts))
                    books << QJsonObject{{"id", "book:" + q.value(0).toString()}, {"name", q.value(1).toString()},
                                         {"author", q.value(2).toString()}};
        }
    }
    const QJsonObject asked = c.ask ? c.ask({{"do", "books"}}) : QJsonObject();
    if (asked.value("ok").toBool()) {    // folders of audio are known only there
        books = {};
        for (const QJsonValue &v : QJsonDocument::fromJson(asked.value("said").toString().toUtf8()).array())
            if (books.size() < most && holds(v.toObject().value("name").toString() + ' ' + v.toObject().value("author").toString(), parts))
                books << v;
    }
    const QJsonObject found{{"songs", songs}, {"books", books}};
    return {{"ok", true}, {"said", QString::fromUtf8(QJsonDocument(found).toJson(QJsonDocument::Compact))}};
}

// The window knows every book, folders of audio among them; closed, the
// database still knows those with words.
QJsonObject books(const Context &c) {
    if (c.ask) {
        const QJsonObject done = c.ask({{"do", "books"}});
        if (done.value("ok").toBool())
            return done;
    }
    QJsonArray out;
    if (QFileInfo::exists(c.storePath)) {
        Store store(c.storePath);
        if (store.open()) {
            QSqlQuery q(store.db());
            q.exec("SELECT content_id, title, creator FROM items WHERE type_id = 'book.edition' ORDER BY title COLLATE NOCASE LIMIT 200");
            while (q.next())
                out << QJsonObject{{"id", "book:" + q.value(0).toString()}, {"name", q.value(1).toString()}, {"author", q.value(2).toString()}};
        }
    }
    return {{"ok", true}, {"said", QString::fromUtf8(QJsonDocument(out).toJson(QJsonDocument::Compact))}};
}


// Through yt-dlp, as the search box does.
QJsonObject youtube(const QString &words) {
    const QString program = QStandardPaths::findExecutable("yt-dlp");
    if (program.isEmpty() || words.trimmed().isEmpty())
        return {{"ok", false}, {"said", program.isEmpty() ? "Online search needs yt-dlp" : "Say what to look for"}};
    QProcess ask;
    ask.start(program, {"--flat-playlist", "-j", "--no-warnings", "ytsearch8:" + words.simplified().left(200)});
    if (!ask.waitForFinished(45000)) {
        ask.kill();
        ask.waitForFinished(1000);
        return {{"ok", false}, {"said", "YouTube didn't answer"}};
    }
    QJsonArray found;
    for (const QByteArray &line : ask.readAllStandardOutput().split('\n')) {
        const QJsonObject o = QJsonDocument::fromJson(line).object();
        if (!o.value("id").toString().isEmpty())
            found << QJsonObject{{"id", "yt:" + o.value("id").toString()}, {"name", o.value("title").toString()},
                                 {"by", o.value("uploader").toString(o.value("channel").toString())},
                                 {"minutes", qRound(o.value("duration").toDouble() / 60)}};
    }
    return {{"ok", !found.isEmpty()}, {"said", found.isEmpty() ? QString("Nothing found")
                                                                 : QString::fromUtf8(QJsonDocument(found).toJson(QJsonDocument::Compact))}};
}

QJsonObject call(const QString &name, const QJsonObject &args, const Context &c) {
    if (!c.allowed || !c.allowed())
        return {{"ok", false}, {"said", "AI control is off. Switch it on in Songbook: Settings, Add-ons."}};
    if (name == "search")
        return search(args.value("words").toString(), c);
    if (name == "books")
        return books(c);
    if (name == "youtube_search")
        return youtube(args.value("words").toString());
    static const QHash<QString, QString> verbs{{"now_playing", "now"}, {"sleep_timer", "sleep"}, {"radio_stations", "stations"},
                                               {"settings_list", "settings"}, {"settings_set", "set"}};
    QJsonObject request = args;
    request.insert("do", verbs.value(name, name));
    // Words stay words, whatever way the assistant sent them.
    for (const char *key : {"mode", "value"})
        if (args.contains(key))
            request.insert(key, args.value(key).toVariant().toString());
    QJsonObject done = c.ask(request);
    // A book takes a moment to be read; said only once it sounds.
    if (name == "play" && done.value("ok").toBool()
        && args.value("ids").toArray().first().toString().startsWith("book:")) {
        for (int i = 0; i < 20; ++i) {
            const QJsonObject state = c.ask({{"do", "book_state"}});
            if (!state.value("pending").toBool())
                return state;
            QThread::msleep(500);
        }
        return {{"ok", false}, {"said", "The book was opened but didn't start. Is a read-aloud voice set up (Settings, Book)?"}};
    }
    if (name != "radio_search")
        return done;
    // The search answers later: asked again until it has.
    for (int i = 0; done.value("pending").toBool() && i < 30; ++i) {
        QThread::msleep(500);
        done = c.ask({{"do", "radio_results"}});
    }
    return done;
}

} // namespace

QJsonObject answer(const QJsonObject &message, const Context &context) {
    if (!message.contains("id"))
        return {};
    const QString method = message.value("method").toString();
    const QJsonObject params = message.value("params").toObject();
    QJsonObject reply{{"jsonrpc", "2.0"}, {"id", message.value("id")}};
    if (method == "initialize") {
        reply.insert("result", QJsonObject{{"protocolVersion", params.value("protocolVersion").toString("2025-06-18")},
                                           {"capabilities", QJsonObject{{"tools", QJsonObject()}}},
                                           {"serverInfo", QJsonObject{{"name", "songbook"}, {"version", "1"}}}});
    } else if (method == "ping") {
        reply.insert("result", QJsonObject());
    } else if (method == "tools/list") {
        reply.insert("result", QJsonObject{{"tools", tools()}});
    } else if (method == "tools/call") {
        const QString name = params.value("name").toString();
        bool known = false;
        for (const QJsonValue &t : tools())
            known = known || t.toObject().value("name") == name;
        if (!known) {
            reply.insert("error", QJsonObject{{"code", -32602}, {"message", "No such tool"}});
            return reply;
        }
        const QJsonObject done = call(name, params.value("arguments").toObject(), context);
        reply.insert("result", QJsonObject{{"content", QJsonArray{QJsonObject{{"type", "text"}, {"text", done.value("said")}}}},
                                           {"isError", !done.value("ok").toBool()}});
    } else {
        reply.insert("error", QJsonObject{{"code", -32601}, {"message", "No such method"}});
    }
    return reply;
}

QJsonObject askSongbook(const QString &instance, const QJsonObject &request) {
    const QJsonObject closed{{"ok", false}, {"said", "Songbook isn't open. Open it first (Super+M)."}};
    QLocalSocket socket;
    socket.connectToServer(instance);
    if (!socket.waitForConnected(1000))
        return closed;
    socket.write("do " + QJsonDocument(request).toJson(QJsonDocument::Compact) + '\n');
    socket.waitForBytesWritten(1000);
    while (!socket.canReadLine())
        if (!socket.waitForReadyRead(5000))
            return {{"ok", false}, {"said", "Songbook didn't answer. Restart it if it was updated."}};
    return QJsonDocument::fromJson(socket.readLine()).object();
}

int run(const Context &context) {
    std::string line;
    while (std::getline(std::cin, line)) {
        const QJsonDocument message = QJsonDocument::fromJson(QByteArray::fromStdString(line));
        if (!message.isObject())
            continue;
        const QJsonObject reply = answer(message.object(), context);
        if (!reply.isEmpty())
            std::cout << QJsonDocument(reply).toJson(QJsonDocument::Compact).toStdString() << std::endl;
    }
    return 0;
}

} // namespace Mcp
