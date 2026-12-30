#include <zip.h>
#include <QScopeGuard>
#include <QCryptographicHash>
#include <QDBusConnection>
#include <QDBusInterface>
#include <QDBusReply>
#include <QDir>
#include <QDirIterator>
#include <QSqlQuery>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalServer>
#include <QTcpServer>
#include <QTcpSocket>
#include <QNetworkAccessManager>
#include <QMediaPlayer>
#include <QNetworkProxy>
#include <QNetworkReply>
#include <QLocalSocket>
#include <QGuiApplication>
#include <QImage>
#include <QStyleHints>
#include <QWheelEvent>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQmlExpression>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QProcess>
#include <QSignalSpy>
#include <QPainter>
#include <QPdfWriter>
#include <QtTest>

#include <functional>

#include <cmath>

#include "guide.h"
#include "addons.h"
#include "stationtitles.h"
#include "loudness.h"
#include "handoff.h"
#include "recorder.h"
#include "bookformats.h"
#include "audiobooks.h"
#include "autotags.h"
#include "books.h"
#include "cli.h"
#include "dictionary.h"
#include "downloads.h"
#include "genres.h"
#include "epub.h"
#include "imports.h"
#include "indexer.h"
#include "library.h"
#include "shortcut.h"
#include "sound.h"
#include "lyrics.h"
#include "matching.h"
#include "backup.h"
#include "covers.h"
#include "exports.h"
#include "mixes.h"
#include "mpris.h"
#include "online.h"
#include "stationcheck.h"
#include "likes.h"
#include "lists.h"
#include "player.h"
#include "radio.h"
#include "radiofile.h"
#include "stationlist.h"
#include "mcp.h"
#include <QQuickImageProvider>
#include <zip.h>
#include "guardproxy.h"
#include "prefs.h"
#include "remote.h"
#include "readaloud.h"
#include "readers.h"
#include "search.h"
#include "sleep.h"
#include "store.h"
#include "streamserver.h"
#include "tags.h"
#include "voices.h"
#include "theme.h"
#include "translator.h"
#include "windowmemory.h"

#include <QThread>
#include <atomic>

namespace {

bool write(const QString &path, const QByteArray &contents) {
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(contents) == contents.size();
}

int lines(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll().count('\n') : 0;
}

// The window's item with this objectName. What a Repeater, ListView or Loader
// makes isn't a QObject child of the window, so findChild never finds it; walk
// the items instead. Popups aren't items: find those with findChild.
QQuickItem *item(QQuickItem *from, const QString &name) {
    for (auto *child : from->childItems()) {
        if (child->objectName() == name)
            return child;
        if (auto *found = item(child, name))
            return found;
    }
    return nullptr;
}

// A hyprctl that answers with response.json beside it and counts its calls.
QString fakeHyprctl(const QString &directory) {
    const QString command = directory + "/hyprctl";
    write(command, "#!/bin/bash\necho >> '" + directory.toUtf8() + "/calls'\ncat '" + directory.toUtf8()
                       + "/response.json'\n");
    QFile::setPermissions(command, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    return command;
}

// A small library: songs at the top, songs two folders down, an empty folder,
// and files that aren't songs.
bool makeMusic(const QString &root) {
    QDir dir(root);
    return dir.mkpath("Albums/one") && dir.mkpath("Albums/deep/er") && dir.mkpath("empty")
        && write(root + "/song 2.mp3", "x") && write(root + "/Song 10.opus", "x") && write(root + "/notes.txt", "x")
        && write(root + "/Albums/one/a.flac", "x") && write(root + "/Albums/deep/er/b.m4a", "x")
        && write(root + "/Albums/one/cover.jpg", "x");
}

// A real song: a tone of `seconds`, made by ffmpeg, which Omarchy ships.
// A voices folder as Piper's is laid out: piper/piper and models/<voice>.onnx.
QString fakeVoices(const QString &root) {
    QDir().mkpath(root + "/piper");
    QDir().mkpath(root + "/models");
    QFile::copy(QFINDTESTDATA("fixtures/fake-piper"), root + "/piper/piper");
    QFile::setPermissions(root + "/piper/piper", QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    write(root + "/models/en_GB-test-high.onnx", "model");
    write(root + "/models/en_GB-test-high.onnx.json", "{}");
    write(root + "/models/no-settings.onnx", "model");    // unusable without its .json
    return root + "/models/en_GB-test-high.onnx";
}

bool tone(const QString &path, int seconds) {
    return QProcess::execute("ffmpeg", {"-loglevel", "error", "-y", "-f", "lavfi", "-i",
                                        QString("sine=frequency=440:duration=%1").arg(seconds), path})
        == 0;
}

QByteArray sha(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? QCryptographicHash::hash(file.readAll(), QCryptographicHash::Sha256) : QByteArray();
}

QJsonObject readCatalog(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(file.readAll()).object() : QJsonObject();
}

// The placeholders in a text, sorted: %1 to %99, and the count (%n, %Ln).
QStringList placeholders(const QString &text) {
    static const QRegularExpression placeholder("%L?(?:[1-9][0-9]?|n)");
    QStringList found;
    for (auto it = placeholder.globalMatch(text); it.hasNext();)
        found << it.next().captured();
    found.sort();
    return found;
}

// Every text the sources hand to qsTr() or tr(), and whether a call passes it
// a count. It walks the code a token at a time, so a string never hides a
// comment or the other way round, C++'s adjacent literals join, and QML's
// single quotes count. A text that isn't a literal can't be in a catalog.
QMap<QString, bool> translatables(const QString &folder, QStringList *problems) {
    QMap<QString, bool> found;
    for (QDirIterator sources(folder, {"*.qml", "*.js", "*.cpp", "*.h"}, QDir::Files, QDirIterator::Subdirectories); sources.hasNext();) {
        const QFileInfo info(sources.next());
        QFile file(info.filePath());
        if (!file.open(QIODevice::ReadOnly))
            continue;
        const QString code = QString::fromUtf8(file.readAll());
        qsizetype i = 0;
        auto literal = [&](QString *text) {
            const QChar quote = code[i++];
            for (; i < code.size() && code[i] != quote; ++i) {
                if (code[i] == '\\' && i + 1 < code.size()) {
                    const QChar escaped = code[++i];
                    const int digits = escaped == 'u' ? 4 : escaped == 'x' ? 2 : 0;
                    bool hex = false;
                    const ushort unit = code.mid(i + 1, digits).toUShort(&hex, 16);
                    if (digits && hex) {
                        *text += QChar(unit);
                        i += digits;
                    } else {
                        *text += escaped == 'n' ? QChar('\n') : escaped == 't' ? QChar('\t') : escaped;
                    }
                } else {
                    *text += code[i];
                }
            }
            ++i;
        };
        auto skipSpace = [&] {
            while (i < code.size() && code[i].isSpace())
                ++i;
        };
        while (i < code.size()) {
            const QChar c = code[i];
            if (code.mid(i, 2) == "//") {
                i = code.indexOf('\n', i);
                if (i < 0)
                    break;
            } else if (code.mid(i, 2) == "/*") {
                i = code.indexOf("*/", i + 2);
                if (i < 0)
                    break;
                i += 2;
            } else if (c == '"' || c == '\'') {
                QString skipped;
                literal(&skipped);
            } else if (c.isLetter() || c == '_') {
                const qsizetype start = i;
                while (i < code.size() && (code[i].isLetterOrNumber() || code[i] == '_'))
                    ++i;
                const QString word = code.mid(start, i - start);
                skipSpace();
                if ((word != "qsTr" && word != "tr") || i >= code.size() || code[i] != '(')
                    continue;
                ++i;
                skipSpace();
                if (i >= code.size() || (code[i] != '"' && code[i] != '\'')) {
                    *problems << info.fileName() + ": not a literal: " + code.mid(start, 40);
                    continue;
                }
                QString text;
                do {
                    literal(&text);
                    skipSpace();
                } while (i < code.size() && code[i] == '"');
                // The arguments after the text, to the call's closing parenthesis.
                int depth = 0, commas = 0;
                while (i < code.size()) {
                    const QChar d = code[i];
                    if (d == '"' || d == '\'') {
                        QString skipped;
                        literal(&skipped);
                        continue;
                    }
                    if (d == '(' || d == '[' || d == '{')
                        ++depth;
                    else if ((d == ')' || d == ']' || d == '}') && depth-- == 0)
                        break;
                    else if (d == ',' && depth == 0)
                        ++commas;
                    ++i;
                }
                found[text] = found.value(text) || commas >= 2;
            } else {
                ++i;
            }
        }
    }
    return found;
}

// A stand-in for RadioBrowser and station lists on the web: a request gets
// the body set for its path, or `body`; the requests are kept.
class FakeApi : public QObject {
    Q_OBJECT
public:
    QByteArray body;
    QHash<QString, QByteArray> bodies;
    // Or an answer made from the whole request line (path and question).
    std::function<QByteArray(const QString &)> reply;
    QStringList asked;
    QTcpServer server;
    FakeApi() {
        server.listen(QHostAddress::LocalHost, 0);
        connect(&server, &QTcpServer::newConnection, this, [this] {
            QTcpSocket *s = server.nextPendingConnection();
            connect(s, &QTcpSocket::readyRead, s, [this, s] {
                const QString line = QString::fromLatin1(s->readAll().split('\n').value(0)).trimmed();
                asked << line;
                const QByteArray answer = reply ? reply(line) : bodies.value(line.section(' ', 1, 1).section('?', 0, 0), body);
                // "REDIRECT <where>": sent on, as a short link is.
                if (answer.startsWith("REDIRECT ")) {
                    s->write("HTTP/1.1 302 Found\r\nLocation: " + answer.mid(9) + "\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
                    s->disconnectFromHost();
                    return;
                }
                s->write("HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nContent-Length: " + QByteArray::number(answer.size())
                         + "\r\nConnection: close\r\n\r\n" + answer);
                s->disconnectFromHost();
            });
        });
    }
    QString address() const { return QString("http://127.0.0.1:%1").arg(server.serverPort()); }
};

// Stations on this computer, each path a way a real one behaves.
class FakeStations : public QObject {
    Q_OBJECT
public:
    QTcpServer server;
    QList<QPointer<QTcpSocket>> open;    // kept open while a test runs
    FakeStations() {
        server.listen(QHostAddress::LocalHost, 0);
        connect(&server, &QTcpServer::newConnection, this, [this] {
            QTcpSocket *s = server.nextPendingConnection();
            open << s;
            connect(s, &QTcpSocket::readyRead, s, [s] {
                const QString path = QString::fromLatin1(s->readAll().split('\n').value(0)).section(' ', 1, 1);
                const QByteArray sound(40 * 1024, 'x');
                const QByteArray audio = "Content-Type: audio/mpeg\r\n\r\n";
                if (path == "/fast") {
                    s->write("HTTP/1.0 200 OK\r\n" + audio + sound);
                    s->disconnectFromHost();
                } else if (path == "/icy") {
                    s->write("ICY 200 OK\r\nicy-name: Old Shoutcast\r\n" + audio + sound);
                    s->disconnectFromHost();
                } else if (path == "/slow") {
                    s->write("HTTP/1.1 200 OK\r\n" + audio);
                    QTimer::singleShot(400, s, [s, sound] { s->write(sound); s->disconnectFromHost(); });
                } else if (path == "/moved") {
                    s->write("HTTP/1.1 302 Found\r\nLocation: /fast\r\n\r\n");
                    s->disconnectFromHost();
                } else if (path == "/loop") {
                    s->write("HTTP/1.1 302 Found\r\nLocation: /loop\r\n\r\n");
                    s->disconnectFromHost();
                } else if (path == "/page") {
                    s->write("HTTP/1.1 200 OK\r\nContent-Type: text/html\r\n\r\n<html>Listen live!</html>");
                    s->disconnectFromHost();
                } else if (path == "/list.pls") {
                    s->write("HTTP/1.1 200 OK\r\nContent-Type: audio/x-scpls\r\n\r\n[playlist]\nFile1=http://x/\n");
                    s->disconnectFromHost();
                } else if (path == "/trickle") {
                    s->write("HTTP/1.1 200 OK\r\n" + audio + QByteArray(1024, 'x'));    // then nothing more
                } else if (path == "/silent") {
                    s->write("HTTP/1.1 200 OK\r\n" + audio);                            // never a sound
                } else {
                    s->write("HTTP/1.1 404 Not Found\r\n\r\n");
                    s->disconnectFromHost();
                }
            });
        });
    }
    QUrl at(const QString &path) const { return QUrl(QString("http://127.0.0.1:%1%2").arg(server.serverPort()).arg(path)); }
};

// Hears the PropertiesChanged signals on a bus.
class Changes : public QObject {
    Q_OBJECT
public:
    QList<QVariantMap> seen;
public slots:
    void changed(const QString &, const QVariantMap &values, const QStringList &) { seen << values; }
};

} // namespace

// A test book: its files zipped as an EPUB, once per run.
static QString fixtureBook(const QString &name) {
    static QTemporaryDir made;
    const QString path = made.filePath(name + ".epub");
    if (QFileInfo::exists(path))
        return path;
    const QDir from(QFINDTESTDATA("fixtures/books/" + name));
    QStringList files;
    QDirIterator it(from.path(), QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext())
        files << from.relativeFilePath(it.next());
    std::sort(files.begin(), files.end());
    if (files.removeAll("mimetype"))
        files.prepend("mimetype");
    zip_t *zip = zip_open(QFile::encodeName(path).constData(), ZIP_CREATE, nullptr);
    for (const QString &file : files) {
        zip_source_t *source = zip_source_file(zip, QFile::encodeName(from.filePath(file)).constData(), 0, -1);
        const zip_int64_t at = zip_file_add(zip, file.toUtf8().constData(), source, ZIP_FL_ENC_UTF_8);
        if (file == "mimetype")
            zip_set_file_compression(zip, at, ZIP_CM_STORE, 0);
    }
    zip_close(zip);
    return path;
}

// A made-up add-on page: a folder with one thing in it.
class FakePage : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantList rows MEMBER rows NOTIFY changed)
    Q_PROPERTY(QString crumb MEMBER crumb NOTIFY changed)
    Q_PROPERTY(QString message MEMBER message NOTIFY changed)
public:
    QVariantList rows;
    QString crumb, message, played, searched;
    Q_INVOKABLE void home() { set({}, {{"a", "A folder", "2 things", true}}); }
    Q_INVOKABLE void open(const QString &) { set("A folder", {{"b", "One thing", "3 min", false}}); }
    Q_INVOKABLE void search(const QString &text) { searched = text; set({}, {}); }
    Q_INVOKABLE void play(const QString &id) { played = id; }
    Q_INVOKABLE bool back() { if (crumb.isEmpty()) return false; home(); return true; }
signals:
    void changed();
private:
    struct Row { QString id, title, detail; bool folder; };
    void set(const QString &where, const QList<Row> &list) {
        crumb = where;
        rows.clear();
        for (const Row &r : list)
            rows << QVariantMap{{"id", r.id}, {"title", r.title}, {"detail", r.detail}, {"folder", r.folder}};
        emit changed();
    }
};

class SongbookTests : public QObject {
    Q_OBJECT


private slots:
    void initTestCase() { QQuickStyle::setStyle("Material"); }

    void libraryListsFoldersThenSongs() {
        QTemporaryDir music;
        QVERIFY(makeMusic(music.path()));
        Library library(music.path());
        QTRY_VERIFY(!library.loading());

        QStringList seen;
        for (const QVariant &v : library.entries()) {
            const QVariantMap e = v.toMap();
            seen << e.value("kind").toString() + ":" + e.value("name").toString() + ":"
                        + e.value("songs").toString();
        }
        // Folders first, then songs; names in reading order, case aside; a
        // folder counts the songs anywhere below it and nothing else.
        // An empty folder isn't listed: nothing in it plays.
        QCOMPARE(seen, QStringList({"folder:Albums:2", "song:song 2:0", "song:Song 10:0"}));
        QVERIFY(!library.rootMissing());
        QVERIFY(library.openFolders().isEmpty());
    }

    void libraryFoldersOpenInPlace() {
        QTemporaryDir music;
        QVERIFY(makeMusic(music.path()));
        Library library(music.path());
        QTRY_VERIFY(!library.loading());
        auto shape = [&] {
            QStringList seen;
            for (const QVariant &v : library.entries()) {
                const QVariantMap e = v.toMap();
                seen << QString(e.value("depth").toInt() * 2, ' ') + e.value("name").toString()
                            + (e.value("open").toBool() ? " v" : "");
            }
            return seen;
        };

        // Albums opens under itself, one step in; the songs below stay put.
        library.enter(0);
        QCOMPARE(library.openFolders(), QStringList({"Albums"}));
        QTRY_VERIFY(!library.loading());
        QCOMPARE(shape(), QStringList({"Albums v", "  deep", "  one", "song 2", "Song 10"}));
        // A second level too; then its song, inside both.
        library.toggle(2);
        QTRY_COMPARE(shape(), QStringList({"Albums v", "  deep", "  one v", "    a", "song 2", "Song 10"}));
        QCOMPARE(library.entries().at(3).toMap().value("parent").toString(), music.filePath("Albums/one"));

        // From a song inside a folder, only that folder's songs play on.
        QCOMPARE(library.songsFrom(3), QStringList({music.filePath("Albums/one/a.flac")}));
        QCOMPARE(library.songsFrom(4), QStringList({music.filePath("song 2.mp3"), music.filePath("Song 10.opus")}));

        // Closing from a row inside closes its folder, and says which.
        QSignalSpy cameBack(&library, &Library::cameBackFrom);
        library.closeAt(3);
        QTRY_COMPARE(cameBack.size(), 1);
        QCOMPARE(cameBack.first().first().toString(), music.filePath("Albums/one"));
        QCOMPARE(shape(), QStringList({"Albums v", "  deep", "  one", "song 2", "Song 10"}));
        // Closing a folder closes those open inside it as well.
        library.toggle(1);
        QTRY_COMPARE(library.openFolders(), QStringList({"Albums", "Albums/deep"}));
        QTRY_VERIFY(!library.loading());
        library.toggle(0);
        QCOMPARE(library.openFolders(), QStringList());
        QTRY_COMPARE(shape(), QStringList({"Albums", "song 2", "Song 10"}));

        // A song neither opens nor closes; nothing at the top closes.
        library.enter(1);
        library.closeAt(1);
        QVERIFY(library.openFolders().isEmpty());
    }

    void libraryQueuesTheSongsFromOneOn() {
        QTemporaryDir music;
        QVERIFY(makeMusic(music.path()));
        Library library(music.path());
        QTRY_VERIFY(!library.loading());
        // From a folder's row, only the songs after it; never the folders.
        QCOMPARE(library.songsFrom(0), QStringList({music.filePath("song 2.mp3"), music.filePath("Song 10.opus")}));
        QCOMPARE(library.songsFrom(2), QStringList({music.filePath("Song 10.opus")}));
        QVERIFY(library.songsFrom(9).isEmpty());
    }

    void librarySaysWhenThereIsNoMusicFolder() {
        QTemporaryDir dir;
        Library library(dir.filePath("nowhere"));
        QTRY_VERIFY(!library.loading());
        QVERIFY(library.rootMissing());
        QVERIFY(library.entries().isEmpty());
    }

    void playerPlaysAQueueToItsEnd() {
        QTemporaryDir dir;
        QVERIFY(tone(dir.filePath("a.opus"), 1));
        QVERIFY(tone(dir.filePath("b.opus"), 1));
        Player player;
        player.setMuted(true);
        QVERIFY(!player.active());

        QSignalSpy started(&player, &Player::started);
        player.playQueue({dir.filePath("a.opus"), dir.filePath("b.opus")});
        QCOMPARE(player.title(), QString("a"));
        QTRY_VERIFY(player.playing());
        QTRY_VERIFY(player.duration() > 500);
        // The end of one song starts the next, and the last one ends it all.
        QTRY_COMPARE_WITH_TIMEOUT(player.queueIndex(), 1, 5000);
        QCOMPARE(player.title(), QString("b"));
        QTRY_VERIFY_WITH_TIMEOUT(!player.active(), 5000);
        QVERIFY(player.error().isEmpty());
        // Each song that began is one play.
        QCOMPARE(started.size(), 2);
    }

    void playerSaysWhatItCannotPlayAndGoesOn() {
        QTemporaryDir dir;
        QVERIFY(write(dir.filePath("broken.mp3"), "this is not audio"));
        QVERIFY(tone(dir.filePath("good.opus"), 1));
        Player player;
        player.setMuted(true);
        player.playQueue({dir.filePath("broken.mp3"), dir.filePath("good.opus")});
        QTRY_VERIFY_WITH_TIMEOUT(!player.error().isEmpty(), 5000);
        QVERIFY(player.error().contains("broken"));
        QTRY_COMPARE(player.title(), QString("good"));
        QTRY_VERIFY(player.playing());
    }

    void themeFallsBack() {
        QTemporaryDir dir;
        Theme theme(dir.path());
        QCOMPARE(theme.accent(), QColor("#FFD60A"));
        QCOMPARE(theme.accentForeground(), QColor("black"));
        QVERIFY(!theme.light());
        QCOMPARE(theme.radius(), 0);
    }

    void themeReadsThePalette() {
        QTemporaryDir dir;
        QVERIFY(QDir(dir.path()).mkpath("theme"));
        QVERIFY(write(dir.path() + "/theme/colors.toml", "mode = \"light\"\n"
                                                         "theme_type = \"dark\"\n"
                                                         "accent = \"#112233\"\n"
                                                         "bg = #fafafa # paper\n"
                                                         "foreground = '#202020'\n"
                                                         "color1 = \"#aa0000\"\n"));

        Theme theme(dir.path());
        QCOMPARE(theme.accent(), QColor("#112233"));
        QCOMPARE(theme.accentForeground(), QColor("white"));
        QCOMPARE(theme.background(), QColor("#fafafa"));
        QCOMPARE(theme.foreground(), QColor("#202020"));
        QCOMPARE(theme.colors().value("red").value<QColor>(), QColor("#aa0000"));
        QVERIFY(theme.light());
    }

    void themeAsksHyprlandAgainOnlyWhenItReloads() {
        // The fake Hyprland lives outside the theme directory, whose changes
        // the Theme also follows.
        QTemporaryDir dir, hypr;
        const QString command = fakeHyprctl(hypr.path());
        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":4}"));
        QLocalServer events;
        QVERIFY(events.listen(hypr.filePath("events.sock")));

        // Once on start, and once more when the event socket connects.
        Theme theme(dir.path(), nullptr, command, events.fullServerName());
        QTRY_VERIFY(events.hasPendingConnections());
        QLocalSocket *hyprland = events.nextPendingConnection();
        QTRY_COMPARE(lines(hypr.filePath("calls")), 2);
        QTRY_COMPARE(theme.radius(), 4);

        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":10}"));
        QTest::qWait(300);
        QCOMPARE(lines(hypr.filePath("calls")), 2);
        // Events arrive in pieces; only a whole configreloaded line counts.
        hyprland->write("activewindow>>kitty,~\nconfigrel");
        hyprland->flush();
        QTest::qWait(100);
        QCOMPARE(lines(hypr.filePath("calls")), 2);
        hyprland->write("oaded>>\n");
        QTRY_COMPARE(theme.radius(), 10);
        QCOMPARE(lines(hypr.filePath("calls")), 3);
    }

    void themeReachesHyprlandOnceItListens() {
        QTemporaryDir dir, hypr;
        const QString command = fakeHyprctl(hypr.path());
        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":4}"));
        Theme theme(dir.path(), nullptr, command, hypr.filePath("events.sock"));
        QTRY_COMPARE(theme.radius(), 4);

        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":8}"));
        QLocalServer events;
        QVERIFY(events.listen(hypr.filePath("events.sock")));
        QTRY_VERIFY_WITH_TIMEOUT(events.hasPendingConnections(), 5000);
        QTRY_COMPARE(theme.radius(), 8);
    }

    void translatorFallsBackToEnglish() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.language(), QString("en"));
        QVERIFY(translator.translate("Main", "Save").isNull());
    }

    void translatorFollowsTheLanguageFile() {
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/language", "pt-BR\n"));
        QVERIFY(write(dir.path() + "/pt.json", R"({"Save": "Guardar", "Open": "Abrir"})"));
        QVERIFY(write(dir.path() + "/pt-BR.json", R"({"Save": "Salvar"})"));

        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.language(), QString("pt-BR"));
        QCOMPARE(translator.translate("Main", "Save"), QString("Salvar"));
        QCOMPARE(translator.translate("Main", "Open"), QString("Abrir"));
        QVERIFY(translator.translate("Main", "Quit").isNull());
    }

    void translatorSeesAFirstPick() {
        // Before the first pick there is no ~/.config/omarchy to watch.
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/da.json", R"({"Save": "Gem"})"));
        Translator translator(dir.path() + "/omarchy/language", dir.path());
        QVERIFY(QDir(dir.path()).mkpath("omarchy"));
        QVERIFY(write(dir.path() + "/omarchy/language", "da\n"));
        QTRY_COMPARE(translator.translate("Main", "Save"), QString("Gem"));
    }

    void translatorPicksPluralForms() {
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/language", "ru\n"));
        QVERIFY(write(dir.path() + "/en.json", R"({"%n clips": {"one": "%n clip", "other": "%n clips"},
                                                   "%n files": {"one": "%n file", "other": "%n files"}})"));
        QVERIFY(write(dir.path() + "/ru.json", R"({"%n clips": {"one": "%n клип", "few": "%n клипа", "many": "%n клипов", "other": "%n клипа"}})"));

        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 21), QString("%n клип"));
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 22), QString("%n клипа"));
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 25), QString("%n клипов"));
        // An untranslated counted string falls back to English, with English rules.
        QCOMPARE(translator.translate("Main", "%n files", nullptr, 21), QString("%n files"));
    }

    // The card's place, kept and put back through Hyprland: a stand-in for
    // its socket answers and writes down what it was told.
    void windowMemoryKeepsTheCardsPlaceAndTiling() {
        QTemporaryDir dir;
        QVERIFY(QDir().mkpath(dir.filePath("hypr/test")));
        const QByteArray oldRuntime = qgetenv("XDG_RUNTIME_DIR"), oldSignature = qgetenv("HYPRLAND_INSTANCE_SIGNATURE");
        qputenv("XDG_RUNTIME_DIR", dir.path().toUtf8());
        qputenv("HYPRLAND_INSTANCE_SIGNATURE", "test");
        QMutex lock;
        QByteArrayList told;
        std::atomic<bool> floating{true}, stop{false}, listening{false};
        const QString path = dir.filePath("hypr/test/.socket.sock");
        std::unique_ptr<QThread> hyprland(QThread::create([&] {
            QLocalServer server;
            server.listen(path);
            listening = true;
            while (!stop) {
                if (!server.waitForNewConnection(20))
                    continue;
                std::unique_ptr<QLocalSocket> asked(server.nextPendingConnection());
                asked->waitForReadyRead(500);
                const QByteArray request = asked->readAll();
                if (request == "j/clients") {
                    const QJsonObject window{{"pid", QCoreApplication::applicationPid()}, {"floating", floating.load()},
                                             {"at", QJsonArray{30, 40}}, {"size", QJsonArray{400, 650}}, {"fullscreen", 0}};
                    asked->write(QJsonDocument(QJsonArray{window}).toJson());
                } else {
                    QMutexLocker held(&lock);
                    told << request;
                    asked->write("ok");
                }
                asked->waitForBytesWritten(500);
                asked->disconnectFromServer();
            }
        }));
        hyprland->start();
        QTRY_VERIFY(listening.load());
        {
            Prefs prefs(dir.filePath("songbook.conf"));
            WindowMemory memory(&prefs);
            QVERIFY(memory.available());
            memory.save();
            QCOMPARE(prefs.value("card/x").toInt(), 30);
            QCOMPARE(prefs.value("card/height").toInt(), 650);
            // Tiled (Super+T): that is kept, the floating size with it.
            floating = false;
            memory.save();
            QCOMPARE(prefs.value("card/floating").toBool(), false);
            QCOMPARE(prefs.value("card/width").toInt(), 400);
            memory.restore();
            const auto commands = [&] { QMutexLocker held(&lock); return told; };
            QTRY_VERIFY(!commands().isEmpty() && commands().last().contains("action = 'disable'"));
            // Floated at its size first, so Super+T brings that size back.
            QVERIFY(commands().first().contains("action = 'enable'"));
            QVERIFY(commands().join(' ').contains("resize({ x = 400, y = 650"));
        }
        stop = true;
        hyprland->wait();
        qputenv("XDG_RUNTIME_DIR", oldRuntime);
        oldSignature.isNull() ? qunsetenv("HYPRLAND_INSTANCE_SIGNATURE") : qputenv("HYPRLAND_INSTANCE_SIGNATURE", oldSignature);
    }

    void aRestoredSongKnowsItsLengthBeforePlay() {
        QTemporaryDir dir;
        QVERIFY(tone(dir.filePath("a.wav"), 4));
        Player first;
        first.setMuted(true);
        first.playQueue({dir.filePath("a.wav")});
        QTRY_VERIFY(first.duration() > 3000);
        Player again;
        again.restore(first.state());
        QCOMPARE(again.duration(), first.duration());
    }

    void aLongFileKeepsItsOwnPlace() {
        QTemporaryDir dir;
        const QString book = dir.filePath("long.wav"), song = dir.filePath("short.wav");
        QVERIFY(tone(book, 21 * 60) && tone(song, 3));
        QHash<QString, qint64> places;
        Player player;
        player.setMuted(true);
        player.setPlaces([&places](const QString &path) { return places.value(path); },
                         [&places](const QString &path, qint64 ms) { places[path] = ms; });
        player.playQueue({book});
        QTRY_VERIFY_WITH_TIMEOUT(player.duration() > Player::longMs, 10000);
        player.seek(600000);
        QTRY_VERIFY(places.value(book) >= 600000);
        player.playQueue({song});
        QTRY_VERIFY(player.duration() > 2000 && player.duration() < 5000);
        QVERIFY(!places.contains(song));
        player.playQueue({book});
        QTRY_VERIFY_WITH_TIMEOUT(player.position() >= 600000, 10000);
        QTRY_VERIFY(!player.connecting());
        // Picked twice in a row, as a second Enter or click does.
        player.playQueue({song});
        QTRY_VERIFY(player.duration() > 2000 && player.duration() < 5000);
        player.playQueue({book});
        QTest::qWait(800);
        player.playQueue({book});
        QTest::qWait(4000);
        QVERIFY2(player.position() >= 600000, qPrintable(QString::number(player.position())));
        QVERIFY(places.value(book) >= 600000);
        // Heard to the end: it starts over the next time.
        player.seek(player.duration() - 500);
        QTRY_COMPARE_WITH_TIMEOUT(places.value(book), 0, 10000);
    }

    void aSongAddedWhileRunningIsFound() {
        QTemporaryDir dir;
        QVERIFY(QDir().mkpath(dir.filePath("music/in")));
        Store store(dir.filePath("songbook.db"));
        QVERIFY(store.open());
        Indexer indexer(store.path());
        QSignalSpy changed(&indexer, &Indexer::changedOnDisk), done(&indexer, &Indexer::finished);
        indexer.watch(dir.filePath("music"));
        QTRY_VERIFY(done.count() >= 1);
        QVERIFY(write(dir.filePath("music/in/Someone - New.mp3"), "not really"));
        QTRY_VERIFY_WITH_TIMEOUT(changed.count() >= 1 && done.count() >= 2, 10000);
        QCOMPARE(indexer.last().added, 1);
    }

    void aStationOnItsWaySaysSo() {
        Player player;
        player.setMuted(true);
        player.setResolver([](const QString &, std::function<void(const QUrl &, const QString &)>) {});    // no answer yet
        QSignalSpy told(&player, &Player::loadingChanged);
        player.playQueue({"yt:abcdefgh"});
        QVERIFY(player.connecting());
        player.stop();
        QVERIFY(!player.connecting());
        QVERIFY(told.count() >= 2);
    }

    void songsStationsAndBooksEachKeepTheirPlace() {
        QTemporaryDir dir;
        QVERIFY(QDir().mkpath(dir.filePath("Books/One")));
        const QString a = dir.filePath("a.wav"), b = dir.filePath("b.wav"), book = dir.filePath("Books/One/1.wav");
        QVERIFY(tone(a, 60) && tone(b, 60) && tone(book, 60));
        Player player;
        player.setMuted(true);
        player.setBookRoot(dir.filePath("Books"));
        player.setResolver([](const QString &, std::function<void(const QUrl &, const QString &)>) {});
        player.playQueue({a, b});
        player.toggleShuffle();
        player.cycleRepeat();
        QTRY_VERIFY(player.duration() > 50000);
        player.seek(20000);
        QCOMPARE(player.kind(), QString("song"));

        player.playQueueAt({"radio:one", "radio:two"}, 0);
        QCOMPARE(player.kind(), QString("radio"));
        QVERIFY(!player.shuffle() && player.repeat() == "off");    // the songs' own
        QCOMPARE(player.left().value("song").toMap().value("position").toLongLong(), 20000);

        player.playQueue({book});
        QCOMPARE(player.kind(), QString("book"));
        QVERIFY(player.left().contains("radio") && player.left().contains("song"));

        // Saved and brought back, all three with it.
        Player again;
        again.setBookRoot(dir.filePath("Books"));
        again.restore(player.state());
        QCOMPARE(again.kind(), QString("book"));
        QCOMPARE(again.left().value("song").toMap().value("position").toLongLong(), 20000);

        player.resume("song");
        QCOMPARE(player.kind(), QString("song"));
        QVERIFY(player.shuffle() && player.repeat() == "all");
        QTRY_VERIFY_WITH_TIMEOUT(player.playing() && player.position() >= 20000, 10000);
        QCOMPARE(player.queueLength(), 2);
        QVERIFY(player.left().contains("radio") && player.left().contains("book") && !player.left().contains("song"));
    }

    void aFolderOfAudioInBooksIsABook() {
        QTemporaryDir dir;
        const QString music = dir.filePath("music"), book = music + "/Books/The Long Road";
        QVERIFY(QDir().mkpath(book));
        QVERIFY(tone(book + "/10 - end.mp3", 20) && tone(book + "/2 - middle.mp3", 20) && tone(book + "/1 - start.mp3", 20));
        QVERIFY(tone(music + "/song.mp3", 2));
        // Not a song: the Song page doesn't list it.
        for (const Library::Entry &e : Library::tree(music, {}))
            QVERIFY(e.name != "Books");
        Store store(dir.filePath("songbook.db"));
        QVERIFY(store.open());
        Books books(&store, music);
        books.reload();
        QCOMPARE(books.entries().size(), 1);
        const QVariantMap entry = books.entries().first().toMap();
        QCOMPARE(entry.value("name").toString(), QString("The Long Road"));
        const QString id = entry.value("contentId").toString();
        const QStringList files = books.filesOf(id);
        QCOMPARE(files, (QStringList{book + "/1 - start.mp3", book + "/2 - middle.mp3", book + "/10 - end.mp3"}));

        QHash<QString, qint64> places;
        Player player;
        player.setMuted(true);
        player.setBookRoot(music + "/Books");
        player.setPlaces([&places](const QString &path) { return places.value(path); },
                         [&places](const QString &path, qint64 ms) { places[path] = ms; });
        connect(&player, &Player::positionChanged, &books,
                [&] { books.noteFolder(player.path(), player.position(), player.duration()); });
        player.playQueueAt(files, 0);
        QTRY_VERIFY(player.duration() > 15000);
        player.seek(10000);
        QTRY_VERIFY(places.value(files[0]) >= 10000);    // a short chapter keeps its place too
        player.playQueueAt(files, 1);
        QTRY_COMPARE(books.chapterOf(id), 1);
        player.playQueueAt(files, 0);
        QTRY_VERIFY_WITH_TIMEOUT(player.position() >= 10000, 10000);
        player.seek(player.duration() - 200);
        QTRY_VERIFY_WITH_TIMEOUT(books.chaptersOf(id).first().toMap().value("heard").toBool(), 10000);
        books.markFolder(id, files[1], 4000);
        Books again(&store, music);
        again.reload();
        QCOMPARE(again.marksOf(id).size(), 1);
        QVERIFY(again.chaptersOf(id).first().toMap().value("heard").toBool());
    }

    void booksCanBeFinishedTrashedAndGoMissing() {
        QTemporaryDir dir;
        const QString music = dir.filePath("music"), book = music + "/Books/Road";
        QVERIFY(QDir().mkpath(book) && tone(book + "/1.mp3", 2) && tone(book + "/2.mp3", 2));
        Store store(dir.filePath("songbook.db"));
        QVERIFY(store.open());
        Books books(&store, music);
        books.reload();
        const QString id = books.entries().first().toMap().value("contentId").toString();
        books.setFinished(id, true);
        QCOMPARE(books.entries().first().toMap().value("progress").toDouble(), 1.0);
        QCOMPARE(books.details(id).value("files").toInt(), 2);
        books.takeOffContinue(id);
        QCOMPARE(books.entries().first().toMap().value("lastRead").toLongLong(), 0);
        books.setFinished(id, false);
        QVERIFY(books.entries().first().toMap().value("progress").toDouble() < 0);
        QVERIFY(books.removeBook(id));
        QVERIFY(!QFileInfo::exists(book) && books.entries().isEmpty());
        books.undoRemove();
        QVERIFY(QFileInfo::exists(book + "/1.mp3"));
        QCOMPARE(books.entries().size(), 1);

        // A book whose file is gone: under one row at the end, then off the list.
        QSqlQuery q(store.db());
        QVERIFY(q.exec("INSERT INTO items(content_id, type_id, source_id, title, metadata_json, created_at_ms, updated_at_ms) "
                       "VALUES('book:gone:0', 'book.edition', 'local', 'Gone', '{}', 1, 1)"));
        books.reload();
        QCOMPARE(books.entries().size(), 2);
        QCOMPARE(books.entries().last().toMap().value("kind").toString(), QString("missing"));
        books.toggleMissing();
        QCOMPARE(books.entries().size(), 3);
        QVERIFY(books.entries().last().toMap().value("missing").toBool());
        books.forgetMissing();
        QCOMPARE(books.entries().size(), 1);
    }

    void upNextCanBeReorderedAndCleared() {
        Player player;
        player.setMuted(true);
        player.setResolver([](const QString &, std::function<void(const QUrl &, const QString &)>) {});
        player.playQueue({"yt:a", "yt:b", "yt:c", "yt:d"});
        QVERIFY(player.moveTo(3, 1));
        QCOMPARE(player.queue(), (QStringList{"yt:a", "yt:d", "yt:b", "yt:c"}));
        QVERIFY(!player.moveTo(1, 0) && !player.moveTo(0, 2) && !player.moveTo(2, 9));
        const QStringList gone = player.clearUpNext();
        QCOMPARE(gone, (QStringList{"yt:d", "yt:b", "yt:c"}));
        QCOMPARE(player.queue(), QStringList{"yt:a"});
        QCOMPARE(player.path(), QString("yt:a"));
        player.addToEnd(gone);
        QCOMPARE(player.queueLength(), 4);
    }

    void hisOwnListsKeepHisOrder() {
        QTemporaryDir dir;
        QVERIFY(tone(dir.filePath("a.wav"), 1) && tone(dir.filePath("b.wav"), 2) && tone(dir.filePath("c.wav"), 3));
        Store store(dir.filePath("songbook.db"));
        QVERIFY(store.open());
        const QStringList songs{dir.filePath("a.wav"), dir.filePath("b.wav"), dir.filePath("c.wav")};
        QString id;
        {
            Lists lists(&store);
            id = lists.create("  Night  ");
            QVERIFY(!id.isEmpty() && lists.create("night") == id && lists.create("  ").isEmpty());
            QCOMPARE(lists.add(id, songs), 3);
            QCOMPARE(lists.add(id, songs), 0);    // each song once
            lists.openList(id);
            QVERIFY(lists.move(2, 0));
            QCOMPARE(lists.playableFrom(0), (QStringList{songs[2], songs[0], songs[1]}));
        }
        Lists lists(&store);    // read back
        lists.openList(id);
        QCOMPARE(lists.playableFrom(0), (QStringList{songs[2], songs[0], songs[1]}));
        lists.removeAt(1);
        QCOMPARE(lists.songs().size(), 2);
        lists.undo();
        QCOMPARE(lists.songs().size(), 3);
        QVERIFY(lists.rename(id, "Late"));
        QCOMPARE(lists.openName(), QString("Late"));
        lists.remove(id);
        QVERIFY(lists.entries().isEmpty() && lists.open().isEmpty());
        lists.undo();
        QCOMPARE(lists.entries().first().toMap().value("songs").toInt(), 3);
    }

    void booksCanBeGroupedInCollections() {
        QTemporaryDir dir;
        const QString music = dir.filePath("music");
        for (const QString name : {"Alpha", "Beta", "Gamma"})
            QVERIFY(QDir().mkpath(music + "/Books/" + name) && tone(music + "/Books/" + name + "/1.mp3", 1));
        Store store(dir.filePath("songbook.db"));
        QVERIFY(store.open());
        Books books(&store, music);
        books.reload();
        const auto names = [](const QVariantList &rows) {
            QStringList out;
            for (const QVariant &v : rows)
                out << v.toMap().value("name").toString();
            return out;
        };
        const QString beta = books.entries().at(1).toMap().value("contentId").toString();
        QVERIFY(books.addToCollection(beta, "  Night reads "));
        QVERIFY(books.addToCollection(beta, "night reads"));    // the same one
        QCOMPARE(names(books.entries()), (QStringList{"Night reads", "Beta", "Alpha", "Gamma"}));
        QCOMPARE(books.entries().at(1).toMap().value("depth").toInt(), 1);
        books.toggleCollection("Night reads");
        QCOMPARE(names(books.entries()), (QStringList{"Night reads", "Alpha", "Gamma"}));
        QCOMPARE(books.all().size(), 3);    // closed, and still findable
        books.setFilter("bet");
        QCOMPARE(names(books.entries()), QStringList{"Beta"});
        books.setFilter("");
        QVERIFY(books.renameCollection("Night reads", "Later"));
        Books again(&store, music);    // read back
        again.reload();
        QCOMPARE(names(again.entries()), (QStringList{"Later", "Alpha", "Gamma"}));
        again.removeCollection("Later");
        QCOMPARE(again.entries().size(), 3);
        again.undoCollection();
        QVERIFY(again.collectionsOf(beta).first().toMap().value("in").toBool());
        again.takeFromCollection(beta, "Later");
        QCOMPARE(again.entries().first().toMap().value("songs").toInt(), 0);
    }

    void aLoneAudioFileIsAnAudiobookAndRemovingTakesItsAudio() {
        QTemporaryDir dir;
        const QString music = dir.filePath("music"), folder = music + "/Books";
        QVERIFY(QDir().mkpath(folder) && tone(folder + "/Alone.m4a", 1) && tone(folder + "/Made Up.m4a", 1)
                && tone(folder + "/other name.m4a", 1));
        QVERIFY(QFile::copy(fixtureBook("sample"), folder + "/Made Up.epub"));
        for (const QString name : {"Made Up.srt", "other name.srt"}) {
            QFile srt(folder + '/' + name);
            QVERIFY(srt.open(QIODevice::WriteOnly));
            srt.write("1\n00:00:00,000 --> 00:00:01,000\nhello\n");
        }
        Store store(dir.filePath("songbook.db"));
        QVERIFY(store.open());
        Books books(&store, music);
        books.scan();
        QTRY_VERIFY(!books.scanning());
        QString alone, text;
        for (const QVariant &v : books.all()) {
            const QVariantMap e = v.toMap();
            if (e.value("single").toBool()) {
                QCOMPARE(e.value("name").toString(), QString("Alone"));    // only the one with nothing of its name
                alone = e.value("contentId").toString();
            } else {
                text = e.value("contentId").toString();
            }
        }
        QVERIFY(!alone.isEmpty() && !text.isEmpty());
        QCOMPARE(books.all().size(), 2);
        // Removing the text book takes its own audio and subtitles, and those
        // matched to it under another name.
        QVERIFY(books.removeBook(text, {folder + "/other name.srt", folder + "/other name.m4a"}));
        QCOMPARE(QDir(folder).entryList(QDir::Files), QStringList{"Alone.m4a"});
        books.undoRemove();
        QCOMPARE(QDir(folder).entryList(QDir::Files).size(), 6);
        QVERIFY(books.removeBook(alone));
        QVERIFY(!QFileInfo::exists(folder + "/Alone.m4a"));
        books.undoRemove();
    }

    void tagsCanBeRenamedMergedAndDeleted() {
        QTemporaryDir dir;
        QVERIFY(tone(dir.filePath("a.wav"), 1) && tone(dir.filePath("b.wav"), 2));
        Store store(dir.filePath("songbook.db"));
        QVERIFY(store.open());
        Tags tags(&store);
        const auto names = [&tags] {
            QStringList out;
            for (const QVariant &v : tags.entries())
                out << v.toMap().value("name").toString() + ':' + v.toMap().value("songs").toString();
            return out;
        };
        QVERIFY(tags.toggle({dir.filePath("a.wav")}, "calm"));
        QVERIFY(tags.toggle({dir.filePath("b.wav")}, "Night"));
        tags.openTag("calm");
        QVERIFY(tags.rename("calm", "Quiet"));
        QCOMPARE(tags.open(), QString("Quiet"));
        QVERIFY(tags.rename("Quiet", "quiet"));    // only the capital
        QCOMPARE(names(), (QStringList{"Night:1", "quiet:1"}));
        QVERIFY(tags.rename("quiet", "night"));    // onto one there: one tag
        QCOMPARE(names(), QStringList{"Night:2"});
        tags.remove("Night");
        QVERIFY(tags.entries().isEmpty() && tags.open().isEmpty());
        tags.undo();
        QCOMPARE(names(), QStringList{"Night:2"});
    }

    void songsAreTaggedByThemselvesAndStayUntagged() {
        QTemporaryDir dir;
        const QString music = dir.filePath("music");
        QVERIFY(QDir().mkpath(music));
        const QString yt = music + "/One [abcdefghijk].wav", sc = music + "/Two [123456789].wav", own = music + "/Mine.wav";
        QVERIFY(tone(yt, 1) && tone(sc, 2) && tone(own, 3));
        Store store(dir.filePath("songbook.db"));
        QVERIFY(store.open());
        QSqlDatabase db = store.db();
        const QString ytId = Indexer::indexFile(db, yt), scId = Indexer::indexFile(db, sc), ownId = Indexer::indexFile(db, own);
        QSqlQuery q(db);
        QVERIFY(q.exec("UPDATE items SET metadata_json = '{\"genre\":\"Pop\"}' WHERE content_id = '" + ytId + "'"));
        QVERIFY(q.exec("INSERT INTO imports(import_id, name, source_kind, source_label, created_at_ms) VALUES('i', 'L', 'file', 'L.csv', 1)"));
        QVERIFY(q.exec("INSERT INTO import_rows(import_id, ordinal, title, link, status, matched_content_id) "
                       "VALUES('i', 0, 'One', 'https://open.spotify.com/track/x', 'found', '" + ytId + "')"));
        QCOMPARE(AutoTags::serviceOfFile(sc), QString("SoundCloud"));
        QCOMPARE(AutoTags::serviceOf("https://music.apple.com/it/album/x"), QString("Apple Music"));
        AutoTags autoTags(store.path(), music);
        autoTags.run();
        QTRY_VERIFY(!autoTags.running());
        QStringList first = store.tagsOf(ytId);
        QCOMPARE(first, (QStringList{"Pop", "Spotify"}));    // the list's service, not the file's
        QCOMPARE(store.tagsOf(scId), QStringList{"SoundCloud"});
        QVERIFY(store.tagsOf(ownId).isEmpty());
        store.removeTag(ytId, "Pop");    // taken off: stays off
        autoTags.run();
        QTRY_VERIFY(!autoTags.running());
        QCOMPARE(store.tagsOf(ytId), QStringList{"Spotify"});
        Tags tags(&store);
        QCOMPARE(tags.tagsAt(yt), QStringList{"Spotify"});
    }

    void pastedListsAreToldApartAndStationsStayOutOfLikedSongs() {
        QTemporaryDir dir;
        Store store(dir.filePath("songbook.db"));
        QVERIFY(store.open());
        QSqlQuery q(store.db());
        QVERIFY(q.exec("INSERT INTO imports(import_id, name, source_kind, source_label, created_at_ms) VALUES('i', 'Pasted songs', 'text', 'pasted', 1)"));
        QVERIFY(q.exec("INSERT INTO import_rows(import_id, ordinal, title, artist) VALUES('i', 0, 'Song', 'Band'), ('i', 1, 'Other', 'Band')"));
        Imports imports(&store, dir.path());
        imports.setFindOnline(true);
        QCOMPARE(imports.entries().first().toMap().value("name").toString(), QString("Band - Song  +1"));

        for (const QString id : {"radio:abc", "yt:abc"}) {
            QVERIFY(q.exec("INSERT INTO items(content_id, type_id, title, metadata_json, created_at_ms, updated_at_ms) "
                           "VALUES('" + id + "', 'audio.track', 'T', '{}', 1, 1)"));
            QVERIFY(q.exec("INSERT INTO item_marks(content_id, liked_at_ms, updated_at_ms) VALUES('" + id + "', 1, 1)"));
        }
        Likes likes(&store);
        QCOMPARE(likes.entries().size(), 2);    // the station keeps its heart
        QCOMPARE(likes.songs().size(), 1);
        QCOMPARE(likes.playableFrom(0), QStringList{"yt:abc"});
    }

    void aDownloadWithoutAPictureShowsItsVideos() {
        QTemporaryDir dir;
        const QString song = dir.filePath("Tune [abcdefghijk].wav"), own = dir.filePath("Mine.wav");
        QVERIFY(tone(song, 1) && tone(own, 1));
        QDir().mkpath(dir.filePath("web/vi/abcdefghijk"));
        QImage picture(32, 18, QImage::Format_RGB32);
        picture.fill(Qt::red);
        QVERIFY(picture.save(dir.filePath("web/vi/abcdefghijk/mqdefault.jpg")));
        Covers covers(dir.filePath("cache"), "ffmpeg", "file://" + dir.filePath("web"));
        covers.url(song);
        covers.url(own);
        QTRY_VERIFY_WITH_TIMEOUT(!covers.url(song).isEmpty(), 10000);
        QVERIFY(covers.url(own).isEmpty());
        Covers again(dir.filePath("cache"), "ffmpeg", "file://" + dir.filePath("web"));
        QVERIFY(!again.url(song).isEmpty());    // kept
    }

    void foldersAreRenamedAndSortedByWhatWasPlayed() {
        QTemporaryDir dir;
        const QString root = dir.filePath("Music");
        QVERIFY(QDir().mkpath(root + "/Alpha") && QDir().mkpath(root + "/Beta") && QDir().mkpath(root + "/Books"));
        QVERIFY(tone(root + "/Alpha/one.wav", 1) && tone(root + "/Beta/two.wav", 2));
        Store store(dir.filePath("songbook.db"));
        QVERIFY(store.open());
        QSqlDatabase db = store.db();
        const QString two = Indexer::indexFile(db, root + "/Beta/two.wav");
        QSqlQuery q(db);
        QVERIFY(q.exec("INSERT INTO item_marks(content_id, last_played_at_ms, liked_at_ms, updated_at_ms) VALUES('" + two + "', 5, 5, 1)"));
        Library library(root, &store);
        library.setOpenFolders({"Beta"});
        QTRY_VERIFY(!library.loading());
        const auto first = [&] { return library.entries().value(0).toMap().value("name").toString(); };
        QTRY_COMPARE(first(), QString("Alpha"));
        library.setFolderSort("played");
        QTRY_COMPARE(first(), QString("Beta"));

        QVERIFY(!library.renameFolder(root + "/Beta", "Alpha").isEmpty());    // taken
        QVERIFY(!library.renameFolder(root + "/Beta", "Books").isEmpty());
        QVERIFY(!library.renameFolder(root + "/Beta", "../out").isEmpty());
        QCOMPARE(library.renameFolder(root + "/Beta", "Gamma"), QString());
        QVERIFY(QFileInfo::exists(root + "/Gamma/two.wav"));
        QCOMPARE(library.openFolders(), QStringList{"Gamma"});
        QTRY_VERIFY(library.entries().value(1).toMap().value("liked").toBool());    // its heart came along
    }

    void filesAreRenamedAndTrashedWithUndo() {
        QTemporaryDir dir(QDir::homePath() + "/trash-test-XXXXXX");
        const QByteArray data = qgetenv("XDG_DATA_HOME");
        QVERIFY(QDir().mkpath(dir.filePath("data")));
        qputenv("XDG_DATA_HOME", dir.filePath("data").toUtf8());
        const auto back = qScopeGuard([&] { data.isEmpty() ? void(qunsetenv("XDG_DATA_HOME")) : void(qputenv("XDG_DATA_HOME", data)); });
        const QString root = dir.filePath("Music");
        QVERIFY(QDir().mkpath(root) && tone(root + "/Old [abcdefghijk].wav", 1));
        Store store(dir.filePath("songbook.db"));
        QVERIFY(store.open());
        QSqlDatabase db = store.db();
        const QString id = Indexer::indexFile(db, root + "/Old [abcdefghijk].wav");
        QSqlQuery q(db);
        QVERIFY(q.exec("INSERT INTO item_marks(content_id, liked_at_ms, updated_at_ms) VALUES('" + id + "', 5, 1)"));
        Library library(root, &store);
        Likes likes(&store);
        QCOMPARE(Library::fileTitle(root + "/Old [abcdefghijk].wav"), QString("Old"));
        QVERIFY(!library.renameFile(root + "/Old [abcdefghijk].wav", "a/b").isEmpty());
        QVERIFY(!library.owns("/etc/hostname"));
        QCOMPARE(library.renameFile(root + "/Old [abcdefghijk].wav", "Band - New"), QString());
        const QString path = root + "/Band - New [abcdefghijk].wav";
        likes.reload();
        QCOMPARE(likes.songs().value(0).toMap().value("name").toString(), QString("Band - New"));
        QVERIFY(library.trashFile(path));
        QVERIFY(!QFileInfo::exists(path));
        QCOMPARE(QDir(dir.filePath("data/Trash/info")).entryList(QDir::Files).size(), 1);
        likes.reload();
        QCOMPARE(likes.songs().size(), 0);
        library.undoTrash();
        QVERIFY(QFileInfo::exists(path));
        QVERIFY(QDir(dir.filePath("data/Trash/info")).entryList(QDir::Files).isEmpty());
        likes.reload();
        QCOMPARE(likes.songs().size(), 1);    // its heart came back with it
    }

    void othersPauseSongbookAndItPlaysOnAfterQuiet() {
        Player player;
        Sound sound(&player);
        const QSet<QString> tab{"org.mpris.MediaPlayer2.browser"};
        QCOMPARE(sound.step(tab, true, 0), QString());        // already playing when we started
        QCOMPARE(sound.step({}, true, 1000), QString());
        QCOMPARE(sound.step(tab, true, 2000), QString("pause"));
        QCOMPARE(sound.step(tab, false, 3000), QString());
        QCOMPARE(sound.step({}, false, 4000), QString());     // quiet begins
        QCOMPARE(sound.step({}, false, 6000), QString());
        QCOMPARE(sound.step({}, false, 7100), QString("play"));
        QCOMPARE(sound.step(tab, true, 8000), QString("pause"));
        QCOMPARE(sound.step(tab, true, 9000), QString());     // the user pressed play anyway
        QCOMPARE(sound.step({}, false, 20000), QString());    // and paused: left alone

        const auto sinks = QJsonDocument::fromJson(
            R"([{"name":"s","active_port":"p","ports":[{"name":"p","type":"Headphones","availability":"available"}]},
                {"name":"t","active_port":"q","ports":[{"name":"q","type":"Speaker"}]},
                {"name":"b","properties":{"device.api":"bluez5"}}])").array();
        QVERIFY(Sound::isHeadphones("s", sinks));
        QVERIFY(!Sound::isHeadphones("t", sinks));
        QVERIFY(Sound::isHeadphones("b", sinks));
    }

    void superMIsAddedOnlyWhenFree() {
        QTemporaryDir dir;
        const auto script = [&](const QString &name, const QByteArray &body) {
            QFile file(dir.filePath(name));
            if (!file.open(QIODevice::WriteOnly))
                return QString();
            file.write("#!/bin/sh\n" + body + "\n");
            file.setPermissions(QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
            return file.fileName();
        };
        const QString bindings = dir.filePath("bindings.lua");
        QFile file(bindings);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("-- his\n");
        file.close();
        const QString omarchy = script("omarchy", "grep -q 'SUPER + M' '" + bindings.toUtf8()
                                       + "' && printf 'SUPER + M  \\342\\206\\222 Songbook\\n' || true");
        Shortcut shortcut(bindings, omarchy, script("hyprctl", "true"));
        shortcut.check();
        QCOMPARE(shortcut.state(), QString("free"));
        QCOMPARE(shortcut.add(), QString());
        QCOMPARE(shortcut.state(), QString("added"));

        Shortcut taken(bindings, script("other", "printf 'SUPER + M \\342\\206\\222 Music\\n'"), script("hyprctl", "true"));
        taken.check();
        QCOMPARE(taken.state(), QString("taken"));
        QVERIFY(!taken.add().isEmpty());
    }

    void anotherLanguageAnswersInItsOwnShape() {
        const QVariantMap entry = Dictionary::parseWiktionary(
            R"({"entries":[{"partOfSpeech":"noun","senses":[{"definition":"water","examples":["a glass"]}]}]})");
        QCOMPARE(entry.value("meanings").toList().value(0).toMap().value("part").toString(), QString("noun"));
        QVERIFY(Dictionary::parseWiktionary("{}").isEmpty());
    }

    void comfortsFadeRewindAndEvenOut() {
        QCOMPARE(Loudness::parse("x\n  Integrated loudness:\n    I:         -10.0 LUFS\n"), -10.0);
        QCOMPARE(Loudness::parse("nothing"), 0.0);
        QTemporaryDir dir;
        const QString song = dir.filePath("Loud.wav");
        QVERIFY(tone(song, 3));
        Player player;
        player.setMuted(true);
        player.setFade(100);
        player.playQueue({song});
        QTRY_VERIFY(player.playing());
        QTRY_VERIFY(player.position() > 200);
        // Paused: the sound falls away first, then it stops.
        player.pause();
        QVERIFY(player.playing());
        QTRY_VERIFY(!player.playing());
        // Played again after what counts as long: a little back.
        const qint64 at = player.position();
        player.setRewind(10000);
        player.setLongPause(0);
        player.togglePause();
        QVERIFY(player.position() < at);
        QTRY_VERIFY(player.playing());

        // A loud tone is measured and turned down, never up, and kept.
        if (QStandardPaths::findExecutable("ffmpeg").isEmpty())
            QSKIP("no ffmpeg");
        const QString cache = dir.filePath("loudness.json");
        {
            Loudness loudness(cache);
            QSignalSpy measured(&loudness, &Loudness::measured);
            QCOMPARE(loudness.gainOf(song), 1.0);
            loudness.measure({song});
            QTRY_COMPARE_WITH_TIMEOUT(measured.size(), 1, 20000);
            QVERIFY(loudness.gainOf(song) <= 1.0);
        }
        Loudness again(cache);
        QSignalSpy measured(&again, &Loudness::measured);
        again.measure({song});
        QTest::qWait(200);
        QCOMPARE(measured.size(), 0);
    }

    void listsDownloadOnceRefreshAndRematch() {
        QTemporaryDir dir;
        const QString music = dir.filePath("Music"), phone = dir.filePath("Downloads");
        QVERIFY(QDir().mkpath(music) && QDir().mkpath(phone));
        QVERIFY(tone(dir.filePath("source.wav"), 1));
        qputenv("FAKE_SONG", dir.filePath("source.wav").toUtf8());
        Store store(dir.filePath("songbook.sqlite3"));
        QVERIFY(store.open({}, nullptr));
        Imports imports(&store, music, QFINDTESTDATA("fixtures/fake-yt-dlp"));
        imports.setFindOnline(true);
        Downloads downloads(music, &store, QFINDTESTDATA("fixtures/fake-yt-dlp"));
        QSignalSpy imported(&imports, &Imports::imported), noted(&imports, &Imports::noted), saved(&downloads, &Downloads::finished);

        imports.importAny("https://www.youtube.com/playlist?list=PL1");
        QTRY_COMPARE(imported.size(), 1);
        const QString id = imported.first().at(0).toString();
        QCOMPARE(imports.entries().at(0).toMap().value("from").toString(), QString("yt"));
        QCOMPARE(imports.entries().at(0).toMap().value("source").toString(), QString("YouTube"));
        imports.refresh(id);
        QTRY_COMPARE(noted.size(), 1);
        QCOMPARE(imports.entries().size(), 1);
        QCOMPARE(imports.entries().at(0).toMap().value("songs").toInt(), 2);

        // A song's link that names its list brings the whole list.
        imports.importAny("https://www.youtube.com/watch?v=aaaaaaaaaaa&list=PLaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa");
        QTRY_COMPARE(imported.size(), 2);
        QCOMPARE(imported.last().at(2).toInt(), 2);
        imports.remove(imported.last().at(0).toString());

        // All of them, one after another, into a folder; asked twice, saved once.
        QCOMPARE(imports.toDownload(id), QStringList({"yt:rrr111", "yt:rrr222"}));
        QCOMPARE(downloads.downloadAll(imports.toDownload(id), "../Road/Mix"), 2);
        QCOMPARE(downloads.downloadAll(imports.toDownload(id), "../Road/Mix"), 0);
        QTRY_COMPARE_WITH_TIMEOUT(saved.size(), 2, 20000);
        QVERIFY(saved.first().at(1).toString().startsWith(music + "/Road Mix/"));

        // Another match for a row.
        imports.openImport(id);
        QSignalSpy others(&imports, &Imports::others);
        imports.findOthers(0);
        QTRY_COMPARE(others.size(), 1);
        imports.pick(0, others.first().at(1).toList().at(1).toMap());
        QCOMPARE(imports.rows().at(0).toMap().value("path").toString(), QString("yt:zzz999"));

        // What the phone sent: copied in, the original left, not offered again.
        imports.setDownloadsFolder(phone);
        QVERIFY(tone(phone + "/Sent.wav", 1));
        QCOMPARE(imports.inDownloads(), 1);
        QCOMPARE(imports.takeDownloads(), 1);
        QVERIFY(QFileInfo::exists(phone + "/Sent.wav") && QFileInfo::exists(music + "/Song/Sent.wav"));
        QCOMPARE(imports.inDownloads(), 0);
    }

    void ownLyricsRecordingAndTheBrowsersSong() {
        QTemporaryDir dir;
        const QString song = dir.filePath("Song.wav");
        QVERIFY(tone(song, 2));
        QVERIFY(Lyrics::besideSong(song).isEmpty());
        QVERIFY(write(dir.filePath("Song.srt"), "1\n00:00:01,500 --> 00:00:02,000\n<i>Hello</i>\nthere\n\n2\n00:01:02,000 --> 00:01:03,000\nAgain\n"));
        Lyrics lyrics(nullptr);
        lyrics.setEnabled(false);
        lyrics.find(song, "Song", 2000);
        QCOMPARE(lyrics.lines().size(), 2);
        QCOMPARE(lyrics.lines().at(0).toMap().value("ms").toLongLong(), 1500);
        QCOMPARE(lyrics.lines().at(0).toMap().value("text").toString(), QString("Hello there"));
        QCOMPARE(lyrics.lines().at(1).toMap().value("ms").toLongLong(), 62000);
        // An .lrc wins over it.
        QVERIFY(write(dir.filePath("Song.lrc"), "[00:00.50]Mine\n"));
        lyrics.find(song, "Song", 2000);
        QCOMPARE(lyrics.lines().at(0).toMap().value("text").toString(), QString("Mine"));

        QVERIFY(Handoff::isBrowser("org.mpris.MediaPlayer2.chromium.instance12"));
        QVERIFY(!Handoff::isBrowser("org.mpris.MediaPlayer2.mpd"));
        QCOMPARE(Handoff::keyOf("https://www.youtube.com/watch?v=dQw4w9WgXcQ"), QString("yt:dQw4w9WgXcQ"));
        QVERIFY(Handoff::keyOf("https://open.spotify.com/track/x").isEmpty());

        if (QStandardPaths::findExecutable("ffmpeg").isEmpty())
            QSKIP("no ffmpeg");
        Recorder recorder(dir.filePath("Music"));
        recorder.setResolver([&](const QString &, std::function<void(const QUrl &, const QString &)> done) {
            done(QUrl::fromLocalFile(song), {});
        });
        QSignalSpy saved(&recorder, &Recorder::saved);
        recorder.start("radio:url-1", "My / Station");
        QTRY_COMPARE_WITH_TIMEOUT(saved.size(), 1, 20000);
        QVERIFY(saved.first().at(0).toString().startsWith(dir.filePath("Music/Recordings/My Station ")));
        QVERIFY(!recorder.recording());
    }

    void guideHasEveryTopic() {
        const QVariantList topics = guide::topics();
        QStringList names, addons;
        QString keys;
        for (const QVariant &topic : topics) {
            const QVariantMap t = topic.toMap();
            names << t.value("name").toString();
            if (!t.value("addon").toString().isEmpty())
                addons << t.value("addon").toString();
            QVERIFY2(!t.value("blocks").toList().isEmpty(), qPrintable(names.last()));
            // No link or table is left as written.
            QVERIFY2(!t.value("text").toString().contains("](") && !t.value("text").toString().contains("|---"),
                     qPrintable(names.last()));
            if (names.last() == "Read a book")
                for (const QVariant &block : t.value("blocks").toList())
                    keys += block.toMap().value("k").toString() + ';';
        }
        QCOMPARE(names.first(), QString("Start here"));
        QVERIFY(!names.join(' ').contains("I want to"));
        QVERIFY2(keys.contains("← →;") && keys.contains(";Esc;"), qPrintable(keys));    // keys first
        QCOMPARE(addons, (QStringList{"ai"}));
    }

    void englishCatalogListsEveryString() {
        // en.json is what translators work from: every text the sources
        // translate is in it, as itself or, when counted, as its English
        // plural forms, and nothing else is.
        const QString sources = QFileInfo(QFINDTESTDATA("../src/Main.qml")).absolutePath();
        QStringList problems;
        const QMap<QString, bool> used = translatables(sources, &problems);
        const QJsonObject english = readCatalog(sources + "/i18n/en.json");
        for (auto it = used.begin(); it != used.end(); ++it) {
            const QJsonValue value = english.value(it.key());
            if (value.isUndefined())
                problems << "missing from en.json: " + it.key();
            else if (it.value() && (value.toObject().keys() != QStringList{"one", "other"}
                                    || value.toObject().value("other").toString() != it.key()))
                problems << "counted, so needs its one and other forms: " + it.key();
            else if (!it.value() && value.toString() != it.key())
                problems << "should be itself: " + it.key();
        }
        for (const QString &key : english.keys())
            if (!used.contains(key))
                problems << "in en.json but no source translates it: " + key;
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join('\n')));
    }

    void catalogsMatchTheEnglishOne() {
        // A catalog may lack a string (it shows in English meanwhile), but what
        // it has translates something in en.json, with the same placeholders,
        // and a counted string has every form its language uses.
        const QString folder = QFileInfo(QFINDTESTDATA("../src/i18n/en.json")).absolutePath();
        const QJsonObject english = readCatalog(folder + "/en.json");
        QStringList problems;
        for (const QFileInfo &file : QDir(folder).entryInfoList({"*.json"}, QDir::Files)) {
            const QString code = file.completeBaseName();
            const QJsonObject catalog = readCatalog(file.filePath());
            if (catalog.isEmpty())
                problems << code + ": not a JSON object, or empty";
            // Some languages reach a form only at a million ("many" in French).
            QSet<QString> categories{"other", Translator::pluralCategory(code, 1000000)};
            for (long long n = 0; n <= 1000; ++n)
                categories << Translator::pluralCategory(code, n);
            for (auto it = catalog.begin(); it != catalog.end(); ++it) {
                const QString where = code + ": " + it.key() + ": ";
                const QJsonValue source = english.value(it.key());
                if (source.isUndefined()) {
                    problems << where + "not in en.json";
                } else if (source.isString()) {
                    if (!it.value().isString() || it.value().toString().isEmpty())
                        problems << where + "needs a translation";
                    else if (placeholders(it.value().toString()) != placeholders(it.key()))
                        problems << where + "has other placeholders than the English";
                } else {
                    const QJsonObject forms = it.value().toObject();
                    const QStringList wanted = placeholders(source.toObject().value("other").toString());
                    for (const QString &category : categories)
                        if (forms.value(category).toString().isEmpty())
                            problems << where + "needs its " + category + " form";
                    // A form other than "other" may say its number in words.
                    for (auto form = forms.begin(); form != forms.end(); ++form) {
                        const QStringList has = placeholders(form.value().toString());
                        QStringList needed = wanted;
                        if (form.key() != "other")
                            needed.removeIf([&](const QString &p) { return p.endsWith('n') && !has.contains(p); });
                        if (has != needed)
                            problems << where + form.key() + " has other placeholders than the English";
                    }
                }
            }
        }
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join('\n')));
    }

    void storeMakesTheLayout() {
        QTemporaryDir dir;
        Store store(dir.filePath("data/songbook.sqlite3"));
        QString error;
        QVERIFY2(store.open(QString(), &error), qPrintable(error));
        QVERIFY(!store.copiedFromLegacy());
        QSqlQuery q(store.db());
        QVERIFY(q.exec("SELECT version FROM schema_migrations ORDER BY version"));
        QList<int> versions;
        while (q.next())
            versions << q.value(0).toInt();
        QCOMPARE(versions, QList<int>({1, 2, 3, 4, 5}));
        // The rows the layout itself puts in, quotes and all.
        QVERIFY(q.exec("SELECT display_name FROM content_types WHERE type_id = 'audio.track'") && q.next());
        QCOMPARE(q.value(0).toString(), QString("Song"));
        // Opening again changes nothing.
        Store again(store.path());
        QVERIFY(again.open());
    }

    void storeCopiesThePythonDatabaseOnceAndLeavesIt() {
        QTemporaryDir dir;
        const QString legacy = dir.filePath("legacy.sqlite3");
        {
            Store old(legacy);
            QVERIFY(old.open());
            QSqlQuery q(old.db());
            QVERIFY(q.exec("INSERT INTO items(content_id, type_id, created_at_ms, updated_at_ms) VALUES('sha256:aa', 'audio.track', 1, 1)"));
            QVERIFY(q.exec("INSERT INTO item_marks(content_id, liked_at_ms, play_count, updated_at_ms) VALUES('sha256:aa', 5, 7, 5)"));
        }
        const QByteArray before = sha(legacy);

        Store store(dir.filePath("new/songbook.sqlite3"));
        QVERIFY(store.open(legacy));
        QVERIFY(store.copiedFromLegacy());
        QSqlQuery q(store.db());
        QVERIFY(q.exec("SELECT liked_at_ms, play_count FROM item_marks WHERE content_id = 'sha256:aa'") && q.next());
        QCOMPARE(q.value(0).toLongLong(), 5);
        QCOMPARE(q.value(1).toInt(), 7);
        QCOMPARE(sha(legacy), before);

        // Only the first time: later changes there aren't copied over ours.
        {
            Store old(legacy);
            QVERIFY(old.open());
            QSqlQuery w(old.db());
            QVERIFY(w.exec("UPDATE item_marks SET play_count = 99"));
        }
        Store again(store.path());
        QVERIFY(again.open(legacy));
        QVERIFY(!again.copiedFromLegacy());
        QSqlQuery r(again.db());
        QVERIFY(r.exec("SELECT play_count FROM item_marks WHERE content_id = 'sha256:aa'") && r.next());
        QCOMPARE(r.value(0).toInt(), 7);
    }

    void indexerNamesSongsAsThePythonSongbookDoes() {
        QCOMPARE(Indexer::titleAndCreator("/m/Daft Punk - One More Time [dQw4w9WgXcQ].opus"),
                 qMakePair(QString("One More Time"), QString("Daft Punk")));
        QCOMPARE(Indexer::titleAndCreator("/m/Just a name.mp3"), qMakePair(QString("Just a name"), QString()));

        QTemporaryDir dir, music;
        QVERIFY(makeMusic(music.path()));
        QVERIFY(write(music.filePath("song 2.mp3"), "some bytes"));
        QCOMPARE(Indexer::contentIdOf(music.filePath("song 2.mp3")),
                 "sha256:" + QCryptographicHash::hash("some bytes", QCryptographicHash::Sha256).toHex());

        Store store(dir.filePath("songbook.sqlite3"));
        QVERIFY(store.open());
        Indexer indexer(store.path());
        QSignalSpy finished(&indexer, &Indexer::finished);
        indexer.start(music.path());
        QTRY_COMPARE(finished.size(), 1);
        QCOMPARE(indexer.last().added, 4);
        QCOMPARE(indexer.total(), 4);
        QCOMPARE(indexer.done(), 4);

        const QString root = QFileInfo(music.path()).canonicalFilePath();
        QSqlQuery q(store.db());
        q.prepare("SELECT a.content_id, i.title, a.source_id FROM assets a JOIN items i USING(content_id) WHERE a.locator = ?");
        q.addBindValue("file://" + root + "/song 2.mp3");
        QVERIFY(q.exec() && q.next());
        QCOMPARE(q.value(0).toString(), Indexer::contentIdOf(root + "/song 2.mp3"));
        QCOMPARE(q.value(1).toString(), QString("song 2"));
        QCOMPARE(q.value(2).toString(), QString("local"));

        // Again: nothing read twice. Then a changed file is another song.
        indexer.start(music.path());
        QTRY_COMPARE(finished.size(), 2);
        QCOMPARE(indexer.last().unchanged, 4);
        QVERIFY(write(music.filePath("song 2.mp3"), "other bytes, longer"));
        indexer.start(music.path());
        QTRY_COMPARE(finished.size(), 3);
        QCOMPARE(indexer.last().updated, 1);
        QVERIFY(q.exec() && q.next());
        QCOMPARE(q.value(0).toString(), Indexer::contentIdOf(root + "/song 2.mp3"));
    }

    void libraryShowsLikesAndPlays() {
        QTemporaryDir dir, music;
        QVERIFY(makeMusic(music.path()));
        QVERIFY(write(music.filePath("song 2.mp3"), "liked one"));
        Store store(dir.filePath("songbook.sqlite3"));
        QVERIFY(store.open());
        Indexer indexer(store.path());
        QSignalSpy finished(&indexer, &Indexer::finished);
        indexer.start(music.path());
        QTRY_COMPARE(finished.size(), 1);

        const QString liked = Indexer::contentIdOf(music.filePath("song 2.mp3"));
        QSqlQuery q(store.db());
        QVERIFY(q.exec("INSERT INTO item_marks(content_id, liked_at_ms, updated_at_ms) VALUES('" + liked + "', 1, 1)"));

        Library library(music.path(), &store);
        QTRY_VERIFY(!library.loading());
        auto song = [&](const QString &name) {
            for (const QVariant &v : library.entries())
                if (v.toMap().value("name") == name)
                    return v.toMap();
            return QVariantMap();
        };
        QVERIFY(song("song 2").value("liked").toBool());
        QCOMPARE(song("song 2").value("contentId").toString(), liked);
        QVERIFY(!song("Song 10").value("liked").toBool());

        QSqlDatabase db = store.db();
        Store::notePlayed(db, liked);
        Store::notePlayed(db, liked);
        library.refreshMarks();
        QCOMPARE(song("song 2").value("plays").toInt(), 2);
        QVERIFY(song("song 2").value("liked").toBool());
    }

    void libraryReopensTheFoldersLeftOpen() {
        QTemporaryDir music;
        QVERIFY(makeMusic(music.path()));
        Library library(music.path());
        library.setOpenFolders({"Albums", "Albums/one"});
        QCOMPARE(library.openFolders(), QStringList({"Albums", "Albums/one"}));
        QTRY_VERIFY(!library.loading());
        QTRY_COMPARE(library.entries().size(), 6);
        // A folder gone since, one with no songs, and one outside the music
        // folder stay shut; the rest open.
        library.setOpenFolders({"Albums/gone", "empty", "../../etc", "Albums/./one", "Albums"});
        QCOMPARE(library.openFolders(), QStringList({"Albums"}));
        // The place kept by older versions opens each folder down to it.
        library.openPlace("Albums/deep/gone");
        QCOMPARE(library.openFolders(), QStringList({"Albums", "Albums/deep"}));
        library.openPlace("../../etc");
        QVERIFY(library.openFolders().isEmpty());
    }

    void listsGoOutAsPlaylistsAndCsv() {
        QTemporaryDir music;
        Exports exports(music.path());
        const QVariantList rows{
            QVariantMap{{"kind", "header"}, {"name", "Your music"}},
            QVariantMap{{"kind", "song"}, {"name", "Mira Sol - Paperboat"}, {"path", "/music/b.mp3"}},
            QVariantMap{{"kind", "song"}, {"name", "=HYPERLINK(\"x\") - Sneaky\nLine"}, {"path", "yt:abcdef12345"}},
            QVariantMap{{"kind", "song"}, {"name", "A Station"}, {"path", "radio:u-1"}},       // only Songbook plays it
            QVariantMap{{"kind", "song"}, {"name", "Bad id"}, {"path", "yt:../../etc"}}};
        // An M3U8: files by path, YouTube songs by their page; one line each.
        const QString m3u = exports.write("Liked / mine", rows, "m3u8");
        QCOMPARE(m3u, music.filePath("Exports/Liked - mine.m3u8"));
        QFile f(m3u);
        QVERIFY(f.open(QIODevice::ReadOnly));
        QCOMPARE(QString::fromUtf8(f.readAll()),
                 QString("#EXTM3U\n#EXTINF:-1,Mira Sol - Paperboat\n/music/b.mp3\n"
                         "#EXTINF:-1,=HYPERLINK(\"x\") - Sneaky Line\nhttps://www.youtube.com/watch?v=abcdef12345\n"));
        // Never over the first; a CSV keeps a formula as text.
        QCOMPARE(exports.write("Liked / mine", rows, "m3u8"), music.filePath("Exports/Liked - mine (2).m3u8"));
        const QString csv = exports.write("../escape", rows, "csv");
        QCOMPARE(QFileInfo(csv).absolutePath(), music.filePath("Exports"));
        QFile c(csv);
        QVERIFY(c.open(QIODevice::ReadOnly));
        const QStringList lines = QString::fromUtf8(c.readAll()).split('\n', Qt::SkipEmptyParts);
        QCOMPARE(lines.size(), 3);
        QCOMPARE(lines.at(1), QString("\"Paperboat\",\"Mira Sol\",\"/music/b.mp3\""));
        QVERIFY(lines.at(2).startsWith("\"Sneaky Line\",\"'=HYPERLINK(\"\"x\"\")\""));
        // Nothing to write: no file.
        QCOMPARE(exports.write("Empty", {rows.at(3)}, "m3u8"), QString());
    }

    void backupCommandWritesHisMarks() {
        QTemporaryDir dir, music;
        Store store(dir.filePath("songbook.sqlite3"));
        QVERIFY(store.open());
        QString text, problems;
        QTextStream o(&text), e(&problems);
        // Into the folder given; else into Exports in the music folder.
        QCOMPARE(Cli::run({"backup", dir.filePath("out")}, store.path(), music.path(), o, e), 0);
        o.flush();
        QVERIFY(text.trimmed().startsWith(dir.filePath("out/Songbook marks")));
        QVERIFY(QFileInfo::exists(text.trimmed()));
        QCOMPARE(Cli::run({"backup"}, store.path(), music.path(), o, e), 0);
        // A name from a file or the web is printed without its control codes.
        store.saveSession(QJsonObject{{"queue", QJsonArray{"x"}}, {"index", 0},
                                      {"titles", QJsonObject{{"x", "Song \x1b]0;own\x07 one"}}}}, false);
        text.clear();
        QCOMPARE(Cli::run({"now"}, store.path(), music.path(), o, e), 0);
        o.flush();
        QCOMPARE(text, QString("Song ]0;own one\n"));
        QCOMPARE(QDir(music.filePath("Exports")).entryList({"*.json"}).size(), 1);
        // Nothing to back up before Songbook was ever opened.
        QCOMPARE(Cli::run({"backup"}, dir.filePath("none.sqlite3"), music.path(), o, e), 1);
        QVERIFY(Cli::isCommand({"backup"}));
    }

    void marksGoIntoABackupAndComeBackMerged() {
        QTemporaryDir dir;
        const QString song = "sha256:" + QString(64, 'a');
        auto addItem = [](Store &store, const QString &id, const QString &type, const QString &source, const QString &meta = "{}") {
            QSqlQuery q(store.db());
            q.prepare("INSERT INTO items(content_id, type_id, source_id, title, creator, metadata_json, created_at_ms, updated_at_ms) "
                      "VALUES(?, ?, ?, 'T', 'C', ?, 1, 1)");
            for (const QVariant &v : QVariantList{id, type, source.isEmpty() ? QVariant() : QVariant(source), meta})
                q.addBindValue(v);
            QVERIFY(q.exec());
        };
        auto marks = [](Store &store, const QString &id) {
            QSqlQuery q(store.db());
            q.prepare("SELECT liked_at_ms, not_interested_at_ms, play_count FROM item_marks WHERE content_id = ?");
            q.addBindValue(id);
            return q.exec() && q.next() ? QVariantList{!q.value(0).isNull(), !q.value(1).isNull(), q.value(2).toInt()} : QVariantList();
        };
        // One computer: a song liked, tagged, played 5 times; a YouTube song not
        // for the user; a station kept.
        Store one(dir.filePath("one.sqlite3"));
        QVERIFY(one.open());
        addItem(one, song, "audio.track", "local");
        addItem(one, "yt:abcdef12345", "audio.track", "yt");
        addItem(one, "radio:u-1", "radio.station", "", "{\"url\": \"https://example.org/live\", \"favicon\": \"https://example.org/a.png\"}");
        QVERIFY(one.toggleLiked(song));
        one.addTag(song, "chill");
        QSqlDatabase db1 = one.db();
        for (int i = 0; i < 5; ++i)
            Store::notePlayed(db1, song);
        QVERIFY(one.toggleNotForMe("yt:abcdef12345"));
        QVERIFY(one.toggleLiked("radio:u-1"));
        Backup backupOne(&one, dir.filePath("Exports"));
        const QString file = backupOne.write();
        QVERIFY(file.startsWith(dir.filePath("Exports/Songbook marks")));
        QCOMPARE(backupOne.backups().size(), 1);

        // Another: the same song, played 9 times, not liked.
        Store two(dir.filePath("two.sqlite3"));
        QVERIFY(two.open());
        addItem(two, song, "audio.track", "local");
        QSqlDatabase db2 = two.db();
        for (int i = 0; i < 9; ++i)
            Store::notePlayed(db2, song);
        Backup backupTwo(&two, dir.filePath("Exports"));
        QSignalSpy restored(&backupTwo, &Backup::restored);
        const QVariantMap result = backupTwo.restore(file);
        QCOMPARE(result.value("error").toString(), QString());
        QCOMPARE(result.value("songs").toInt(), 3);
        QCOMPARE(restored.size(), 1);
        // Merged: liked from the backup, the larger count kept, the tag added;
        // the others come with what they are.
        QCOMPARE(marks(two, song), QVariantList({true, false, 9}));
        QCOMPARE(two.tagsOf(song), QStringList({"chill"}));
        QCOMPARE(marks(two, "yt:abcdef12345"), QVariantList({false, true, 0}));
        QVERIFY(two.notForMe().contains("yt:abcdef12345"));
        QSqlQuery q(two.db());
        QVERIFY(q.exec("SELECT json_extract(metadata_json, '$.favicon') FROM items WHERE content_id = 'radio:u-1'") && q.next());
        QCOMPARE(q.value(0).toString(), QString("https://example.org/a.png"));

        // Undo: exactly as it was before the restore.
        QVERIFY(QFileInfo::exists(result.value("before").toString()));
        QVERIFY(backupTwo.restore(result.value("before").toString(), true).value("error").toString().isEmpty());
        QCOMPARE(marks(two, song), QVariantList({false, false, 9}));
        QVERIFY(two.tagsOf(song).isEmpty());
        QVERIFY(!two.notForMe().contains("yt:abcdef12345"));

        // A hostile file: unknown ids, kinds and sources dropped; not a backup, refused.
        writeText(dir.filePath("bad.json"), "{\"songbook\": \"marks\", \"items\": [ "
            "{\"id\": \"../../etc\", \"type\": \"audio.track\", \"liked\": 5}, "
            "{\"id\": \"yt:abcdef12345\", \"type\": \"book.edition\", \"liked\": 5}, "
            "{\"id\": \"yt:zyxwvut9876\", \"type\": \"audio.track\", \"source\": \"evil\", \"liked\": 5}, "
            "{\"id\": \"yt:zyxwvut9876\", \"type\": \"audio.track\", \"source\": \"yt\", \"liked\": 99999999999999, \"plays\": -4}, "
            "{\"id\": \"sc:../../me\", \"type\": \"audio.track\", \"source\": \"sc\", \"liked\": 5}]}");
        const QVariantMap bad = backupTwo.restore(dir.filePath("bad.json"));
        QCOMPARE(bad.value("songs").toInt(), 1);
        QCOMPARE(marks(two, "yt:zyxwvut9876"), QVariantList({false, false, 0}));    // a time to come and a count below 0, not taken
        writeText(dir.filePath("other.json"), "{\"name\": \"something else\"}");
        QVERIFY(!backupTwo.restore(dir.filePath("other.json")).value("error").toString().isEmpty());
    }

    void searchListsHisMainGenres() {
        QTemporaryDir dir;
        QDir().mkpath(dir.filePath("music"));
        Store store(dir.filePath("songbook.sqlite3"));
        QVERIFY(store.open());
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        int n = 0;
        // Four Indie Pop songs (one with Last.fm tags beside), three Lofi, two Jazz, one Music.
        const auto song = [&](const QString &file, const QString &meta) {
            const QString id = QString("sha256:%1").arg(++n);
            writeText(dir.filePath("music/" + file), "x");
            QSqlQuery q(store.db());
            q.prepare("INSERT INTO items(content_id, type_id, source_id, title, creator, metadata_json, created_at_ms, updated_at_ms) "
                      "VALUES(?, 'audio.track', 'local', ?, 'A', ?, ?, ?)");
            for (const QVariant &v : QVariantList{id, file, meta, now, now})
                q.addBindValue(v);
            QVERIFY(q.exec());
            q.prepare("INSERT INTO assets(asset_id, content_id, source_id, locator, locator_kind, added_at_ms, last_seen_at_ms) "
                      "VALUES(?, ?, 'local', ?, 'file', ?, ?)");
            for (const QVariant &v : QVariantList{id + "-a", id, Store::locator(dir.filePath("music/" + file)), now, now})
                q.addBindValue(v);
            QVERIFY(q.exec());
        };
        song("d.mp3", R"({"genre": "Indie Pop"})");
        song("b.mp3", R"({"genre": "Indie Pop", "tags": "chill, lofi"})");
        song("c.mp3", R"({"genre": "indie pop"})");
        song("a.mp3", R"({"genre": "Indie Pop"})");
        song("l1.mp3", R"({"genre": "Lofi"})");
        song("l2.mp3", R"({"genre": "Lofi"})");
        song("l3.mp3", R"({"genre": "Lofi"})");
        song("j1.mp3", R"({"genre": "Jazz"})");
        song("j2.mp3", R"({"genre": "Jazz"})");
        song("m.mp3", R"({"genre": "Music"})");    // YouTube's word: no genre
        Search search(&store, dir.filePath("music"));
        // Most songs first; two songs make no list; tags beside don't count.
        const QVariantList top = search.genres();
        QCOMPARE(top.size(), 2);
        QCOMPARE(top.at(0).toMap().value("name").toString(), QString("Indie Pop"));
        QCOMPARE(top.at(0).toMap().value("songs").toInt(), 4);
        QCOMPARE(top.at(1).toMap().value("songs").toInt(), 3);
        // A genre's songs, by name.
        QStringList names;
        for (const QVariant &v : search.genreSongs(top.at(0).toMap().value("genre").toString()))
            names << v.toMap().value("name").toString();
        QCOMPARE(names, QStringList({"a", "b", "c", "d"}));
        QCOMPARE(search.genres(1).size(), 1);
    }

    void madeForYouListsMostPlayedAndNotHeardLately() {
        QTemporaryDir dir;
        Store store(dir.filePath("songbook.sqlite3"));
        QVERIFY(store.open());
        QSqlQuery q(store.db());
        const qint64 now = QDateTime::currentMSecsSinceEpoch(), day = 24 * 3600 * 1000LL;
        // Four online songs and a station: played often, played once, liked
        // and heard long ago, liked and never played; the station played most.
        const QList<std::tuple<QString, QString, int, qint64, qint64>> songs{
            {"yt:often", "Often", 9, now - day, 0}, {"yt:once", "Once", 1, now - day, 4},
            {"yt:old", "Old", 2, now - 60 * day, 5}, {"yt:never", "Never", 0, 0, 6}, {"radio:x", "A Station", 50, now, 7}};
        for (const auto &[id, title, plays, last, liked] : songs) {
            QVERIFY(q.exec(QString("INSERT INTO items(content_id, type_id, source_id, title, creator, created_at_ms, updated_at_ms) "
                                   "VALUES('%1', 'audio.track', 'yt', '%2', 'Band', 1, 1)").arg(id, title)));
            QVERIFY(q.exec(QString("INSERT INTO item_marks(content_id, play_count, last_played_at_ms, liked_at_ms, updated_at_ms) "
                                   "VALUES('%1', %2, %3, %4, 1)").arg(id).arg(plays).arg(last ? QString::number(last) : "NULL")
                               .arg(liked ? QString::number(liked) : "NULL")));
        }
        Likes likes(&store);
        auto names = [&](const QString &which) {
            QStringList out;
            for (const QVariant &v : likes.madeForYou(which))
                out << v.toMap().value("name").toString();
            return out;
        };
        // Most played first, never a station; a song never played isn't there.
        QCOMPARE(names("most"), QStringList({"Band - Often", "Band - Old", "Band - Once"}));
        // Liked and not played this month: the never played, then the longest unheard.
        QCOMPARE(names("lately"), QStringList({"Band - Never", "Band - Old"}));
        QVERIFY(likes.madeForYou("other").isEmpty());
        // A row plays from its source, as Liked's do.
        QCOMPARE(likes.madeForYou("most").at(0).toMap().value("path").toString(), QString("yt:often"));
        // "Not for me" takes a song out of both lists, and is known by its key;
        // a second time puts it back.
        QVERIFY(likes.toggleNotForMe("yt:old", "yt:old"));
        QVERIFY(likes.notForMe().contains("yt:old"));
        QCOMPARE(names("most"), QStringList({"Band - Often", "Band - Once"}));
        QCOMPARE(names("lately"), QStringList({"Band - Never"}));
        QVERIFY(!likes.toggleNotForMe("yt:old", "yt:old"));
        QVERIFY(likes.notForMe().isEmpty());
        QCOMPARE(names("lately"), QStringList({"Band - Never", "Band - Old"}));
        // Rediscover: only songs with a file of the user's, not heard this month, at random.
        for (const auto &[id, plays, last] : QList<std::tuple<QString, int, qint64>>{
                 {"sha256:fresh", 3, now - day}, {"sha256:stale", 2, now - 90 * day}, {"sha256:unheard", 0, 0}}) {
            QVERIFY(q.exec(QString("INSERT INTO items(content_id, type_id, source_id, title, creator, created_at_ms, updated_at_ms) "
                                   "VALUES('%1', 'audio.track', 'local', '%2', 'Me', 1, 1)").arg(id, id.mid(7))));
            QVERIFY(q.exec(QString("INSERT INTO assets(asset_id, content_id, source_id, locator, locator_kind, added_at_ms, last_seen_at_ms) "
                                   "VALUES('%1-a', '%1', 'local', 'file:///music/%2.mp3', 'file', 1, 1)").arg(id, id.mid(7))));
            QVERIFY(q.exec(QString("INSERT INTO item_marks(content_id, play_count, last_played_at_ms, updated_at_ms) VALUES('%1', %2, %3, 1)")
                               .arg(id).arg(plays).arg(last ? QString::number(last) : "NULL")));
        }
        QStringList again = names("rediscover");
        again.sort();
        QCOMPARE(again, QStringList({"Me - stale", "Me - unheard"}));
        QVERIFY(likes.toggleNotForMe("", "sha256:stale"));
        QCOMPARE(names("rediscover"), QStringList({"Me - unheard"}));
    }

    void likesToggleAndListEveryLikedSong() {
        QTemporaryDir dir, music;
        QVERIFY(makeMusic(music.path()));
        QVERIFY(write(music.filePath("song 2.mp3"), "a song"));
        Store store(dir.filePath("songbook.sqlite3"));
        QVERIFY(store.open());
        // A song liked online, not on disk, liked long ago.
        QSqlQuery q(store.db());
        QVERIFY(q.exec("INSERT INTO items(content_id, type_id, source_id, title, creator, created_at_ms, updated_at_ms) "
                       "VALUES('yt:abc', 'audio.track', 'yt', 'Far Away', 'Some Band', 1, 1)"));
        QVERIFY(q.exec("INSERT INTO item_marks(content_id, liked_at_ms, updated_at_ms) VALUES('yt:abc', 1, 1)"));

        Likes likes(&store);
        QCOMPARE(likes.entries().size(), 1);
        QVariantMap online = likes.entries().at(0).toMap();
        QCOMPARE(online.value("name").toString(), QString("Some Band - Far Away"));
        QCOMPARE(online.value("source").toString(), QString("YouTube"));
        // Not on disk, so it plays from YouTube, by its name.
        QVERIFY(online.value("playable").toBool());
        QCOMPARE(online.value("path").toString(), QString("yt:abc"));

        // A file never indexed is read for its name, then liked; newest first.
        QSignalSpy changed(&likes, &Likes::changed);
        QVERIFY(likes.toggle(music.filePath("song 2.mp3"), QString()));
        QCOMPARE(changed.size(), 1);
        QCOMPARE(likes.entries().size(), 2);
        const QVariantMap local = likes.entries().at(0).toMap();
        QCOMPARE(local.value("contentId").toString(), Indexer::contentIdOf(music.filePath("song 2.mp3")));
        QVERIFY(local.value("playable").toBool());
        QCOMPARE(likes.playableFrom(0), QStringList({QFileInfo(music.filePath("song 2.mp3")).absoluteFilePath(), "yt:abc"}));
        QCOMPARE(likes.playableFrom(1), QStringList({"yt:abc"}));

        QVERIFY(!likes.toggle(QString(), local.value("contentId").toString()));
        QCOMPARE(likes.entries().size(), 1);

        Likes none(nullptr);
        QVERIFY(!none.available());
        QVERIFY(!none.toggle(music.filePath("song 2.mp3"), QString()));
    }

    void libraryHidesADownloadsIdTail() {
        QTemporaryDir music;
        QVERIFY(write(music.filePath("Artist - Song [dQw4w9WgXcQ].opus"), "x"));
        QVERIFY(write(music.filePath("Keeps [this].mp3"), "x"));
        Library library(music.path());
        QTRY_VERIFY(!library.loading());
        QCOMPARE(library.entries().at(0).toMap().value("name").toString(), QString("Artist - Song"));
        QCOMPARE(library.entries().at(1).toMap().value("name").toString(), QString("Keeps [this]"));
    }

    void searchAnswersThePythonSongbooksCases() {
        // The same file the Python Songbook's two copies of these rules answer.
        QFile file(QFINDTESTDATA("fixtures/rules_cases.json"));
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QJsonObject cases = QJsonDocument::fromJson(file.readAll()).object();
        QHash<QString, QStringList> on;    // song -> the lists it is on
        for (const QJsonValue &list : cases.value("lists").toArray())
            for (const QJsonValue &song : list.toObject().value("songs").toArray())
                on[song.toString()] << list.toObject().value("name").toString();
        const QJsonArray songs = cases.value("songs").toArray();
        QVERIFY(cases.value("searches").toArray().size() >= 15);
        for (const QJsonValue &c : cases.value("searches").toArray()) {
            const QString q = c.toObject().value("q").toString();
            const Search::Query parsed = Search::parse(q);
            QStringList got, want;
            for (const QJsonValue &song : songs) {
                const QVariantMap fields = song.toObject().toVariantMap();
                if (Search::matches(fields, on.value(fields.value("path").toString()), parsed, Search::rules()))
                    got << fields.value("path").toString();
            }
            for (const QJsonValue &w : c.toObject().value("want").toArray())
                want << w.toString();
            QVERIFY2(got == want, qPrintable(QString("%1: got %2, want %3").arg(q, got.join(','), want.join(','))));
        }
    }

    void searchFindsTheSongsInTheStore() {
        QTemporaryDir dir, music;
        QVERIFY(makeMusic(music.path()));
        Store store(dir.filePath("songbook.sqlite3"));
        QVERIFY(store.open());
        Indexer indexer(store.path());
        QSignalSpy finished(&indexer, &Indexer::finished);
        indexer.start(music.path());
        QTRY_COMPARE(finished.size(), 1);

        Search search(&store, music.path());
        QVERIFY(search.results().isEmpty());       // nothing typed, nothing listed
        search.setQuery("song");
        QCOMPARE(search.matched(), 2);
        search.setQuery("folder:albums");
        QCOMPARE(search.matched(), 2);
        QCOMPARE(search.results().at(0).toMap().value("source").toString(), QString("Albums/deep/er"));
        search.setQuery("folder:albums/one");
        QCOMPARE(search.matched(), 1);
        QCOMPARE(search.songsFrom(0), QStringList({QFileInfo(music.filePath("Albums/one/a.flac")).canonicalFilePath()}));

        // A file gone since it was indexed isn't offered.
        QVERIFY(QFile::remove(music.filePath("Albums/one/a.flac")));
        search.reload();
        QCOMPARE(search.matched(), 0);

        Search none(nullptr, music.path());
        none.setQuery("song");
        QCOMPARE(none.matched(), 0);
    }

    void upNextAddsPlaysNextMovesAndRemoves() {
        QTemporaryDir dir;
        QStringList p;
        for (const char *name : {"a", "b", "c", "d", "e"}) {
            QVERIFY(write(dir.filePath(QString(name) + ".mp3"), "x"));
            p << dir.filePath(QString(name) + ".mp3");
        }
        Player player;
        // Restored, so a song is current without anything playing.
        player.restore({{"queue", QJsonArray::fromStringList({p[0], p[1], p[2]})}, {"index", 0}, {"position", 0}});
        QVERIFY(player.active());
        QVERIFY(!player.playing());

        player.addToEnd({p[3]});
        player.playNext({p[4]});
        QCOMPARE(player.queue(), QStringList({p[0], p[4], p[1], p[2], p[3]}));
        QCOMPARE(player.upNext().size(), 5);
        QVERIFY(player.upNext().at(0).toMap().value("current").toBool());
        QCOMPARE(player.upNext().at(1).toMap().value("name").toString(), QString("e"));

        QCOMPARE(player.move(1, 1), 2);
        QCOMPARE(player.queue(), QStringList({p[0], p[1], p[4], p[2], p[3]}));
        QCOMPARE(player.move(1, -1), -1);           // never onto the current song
        QCOMPARE(player.move(4, 1), -1);            // nor past the end
        player.removeAt(2);
        QCOMPARE(player.queue(), QStringList({p[0], p[1], p[2], p[3]}));
        QCOMPARE(player.queueIndex(), 0);
    }

    void shuffleKeepsTheCurrentSongAndComesBackInOrder() {
        QTemporaryDir dir;
        QStringList p;
        for (int i = 0; i < 30; ++i) {
            QVERIFY(write(dir.filePath(QString("%1.mp3").arg(i)), "x"));
            p << dir.filePath(QString("%1.mp3").arg(i));
        }
        Player player;
        player.restore({{"queue", QJsonArray::fromStringList(p)}, {"index", 3}});
        player.toggleShuffle();
        QVERIFY(player.shuffle());
        QCOMPARE(player.queue().mid(0, 4), p.mid(0, 4));     // played and playing stay
        QStringList rest = player.queue().mid(4), sorted = p.mid(4);
        QVERIFY(rest != sorted);                             // 26! orders: never the same by chance
        std::sort(rest.begin(), rest.end());
        std::sort(sorted.begin(), sorted.end());
        QCOMPARE(rest, sorted);

        // Saved and restored shuffled, then off: the order it came in, at the same song.
        Player again;
        again.restore(player.state());
        QVERIFY(again.shuffle());
        again.toggleShuffle();
        QCOMPARE(again.queue(), p);
        QCOMPARE(again.queueIndex(), 3);
    }

    void repeatCyclesAndPlaysOn() {
        Player player;
        QCOMPARE(player.repeat(), QString("off"));
        player.cycleRepeat();
        QCOMPARE(player.repeat(), QString("all"));
        player.cycleRepeat();
        QCOMPARE(player.repeat(), QString("one"));
        player.cycleRepeat();
        QCOMPARE(player.repeat(), QString("off"));

        QTemporaryDir dir;
        QVERIFY(tone(dir.filePath("a.opus"), 1));
        QVERIFY(tone(dir.filePath("b.opus"), 1));
        player.setMuted(true);
        QSignalSpy started(&player, &Player::started);
        // One: the same song again, and each time is a play.
        player.cycleRepeat();
        player.cycleRepeat();
        player.playQueue({dir.filePath("a.opus")});
        QTRY_VERIFY_WITH_TIMEOUT(started.size() >= 2, 6000);
        QVERIFY(player.active());
        QCOMPARE(player.title(), QString("a"));
        // All: after the last song, the first.
        player.cycleRepeat();
        player.cycleRepeat();
        QCOMPARE(player.repeat(), QString("all"));
        player.playQueue({dir.filePath("a.opus"), dir.filePath("b.opus")});
        QTRY_COMPARE_WITH_TIMEOUT(player.queueIndex(), 1, 6000);
        QTRY_COMPARE_WITH_TIMEOUT(player.queueIndex(), 0, 6000);
        player.stop();
    }

    void aRestoredSongPlaysOnFromItsPlace() {
        QTemporaryDir dir;
        QVERIFY(tone(dir.filePath("a.opus"), 3));
        Player player;
        player.setMuted(true);
        player.restore({{"queue", QJsonArray::fromStringList({dir.filePath("a.opus")})}, {"index", 0},
                        {"position", 1500}, {"repeat", "all"}});
        QCOMPARE(player.position(), 1500);
        QCOMPARE(player.repeat(), QString("all"));
        QSignalSpy started(&player, &Player::started);
        player.togglePause();
        QTRY_VERIFY(player.playing());
        // At its place almost at once; played from the start it would take 1.5 s.
        QTRY_VERIFY_WITH_TIMEOUT(player.position() >= 1500, 700);
        QVERIFY(player.position() < 2900);
        QCOMPARE(started.size(), 0);                // going on isn't another play
        player.stop();

        // A song whose file is gone isn't put back.
        Player gone;
        gone.restore({{"queue", QJsonArray::fromStringList({dir.filePath("gone.opus")})}, {"index", 0}});
        QVERIFY(!gone.active());
    }

    void storeKeepsWhatIsPlaying() {
        QTemporaryDir dir;
        Store store(dir.filePath("songbook.sqlite3"));
        QVERIFY(store.open());
        QVERIFY(store.loadSession().isEmpty());
        // The Python Songbook's own row is no session of ours.
        QSqlQuery q(store.db());
        QVERIFY(q.exec("INSERT INTO active_session(singleton, state, state_json, updated_at_ms) VALUES(1, 'stopped', '{}', 1)"));
        QVERIFY(store.loadSession().isEmpty());
        const QJsonObject state{{"queue", QJsonArray::fromStringList({"/m/a.mp3"})}, {"index", 0}, {"position", 42}};
        store.saveSession(state, true);
        QCOMPARE(store.loadSession(), state);
        QVERIFY(q.exec("SELECT state FROM active_session") && q.next());
        QCOMPARE(q.value(0).toString(), QString("playing"));
    }

    void libraryGivesEverySongInAFolder() {
        QTemporaryDir music;
        QVERIFY(makeMusic(music.path()));
        Library library(music.path());
        QTRY_VERIFY(!library.loading());
        const QString root = library.root();
        QCOMPARE(library.songsAt(0), QStringList({root + "/Albums/deep/er/b.m4a", root + "/Albums/one/a.flac"}));
        QCOMPARE(library.songsAt(1), QStringList({root + "/song 2.mp3"}));
        QVERIFY(library.songsAt(7).isEmpty());
    }

    void tagsGoOnComeOffAndKeepTheirOrder() {
        QTemporaryDir dir, music;
        QVERIFY(makeMusic(music.path()));
        QVERIFY(write(music.filePath("song 2.mp3"), "two"));
        QVERIFY(write(music.filePath("Song 10.opus"), "ten"));
        const QString two = music.filePath("song 2.mp3"), ten = music.filePath("Song 10.opus");
        Store store(dir.filePath("songbook.sqlite3"));
        QVERIFY(store.open());
        Tags tags(&store);
        QVERIFY(tags.entries().isEmpty());

        // Ten first, then two: a tag plays in the order its songs were tagged.
        QVERIFY(tags.toggle({ten}, " Study  "));
        QTest::qWait(5);
        QVERIFY(tags.toggle({two, ten}, "study"));     // not all had it: on for all
        QCOMPARE(tags.entries().size(), 1);
        QCOMPARE(tags.entries().at(0).toMap().value("name").toString(), QString("Study"));
        QCOMPARE(tags.entries().at(0).toMap().value("songs").toInt(), 2);
        const QVariantMap forTwo = tags.tagsFor({two}).at(0).toMap();
        QVERIFY(forTwo.value("all").toBool());

        tags.openTag("Study");
        QCOMPARE(tags.songs().size(), 2);
        QCOMPARE(tags.playableFrom(0), QStringList({QFileInfo(ten).absoluteFilePath(), QFileInfo(two).absoluteFilePath()}));

        // #study finds them, whatever the case.
        Search search(&store, music.path());
        search.setQuery("#STUDY");
        QCOMPARE(search.matched(), 2);

        // All have it: off for all, and a tag nothing carries leaves the list.
        QVERIFY(!tags.toggle({two, ten}, "STUDY"));
        QVERIFY(tags.entries().isEmpty());
        QVERIFY(tags.songs().isEmpty());
        QVERIFY(!tags.toggle({two}, "   "));            // no name, no tag

        Tags none(nullptr);
        QVERIFY(!none.toggle({two}, "x"));
    }

    void mprisShowsAndControlsWhatPlays() {
        // A private bus, never the desktop's.
        QProcess daemon;
        daemon.start("dbus-daemon", {"--session", "--nofork", "--print-address=1"});
        QVERIFY(daemon.waitForReadyRead(5000));
        const QString address = QString::fromUtf8(daemon.readLine()).trimmed();
        {
            QDBusConnection bus = QDBusConnection::connectToBus(address, "songbook-test-bus");
            QVERIFY(bus.isConnected());

            QTemporaryDir dir;
            QVERIFY(tone(dir.filePath("The Band - A Song.opus"), 3));
            Player player;
            player.setMuted(true);
            int raised = 0;
            Mpris mpris(&player, [&raised] { ++raised; }, bus);
            QVERIFY(mpris.registered());
            QCOMPARE(mpris.service(), QString("org.mpris.MediaPlayer2.songbook"));

            Changes changes;
            QVERIFY(bus.connect(QString(), "/org/mpris/MediaPlayer2", "org.freedesktop.DBus.Properties",
                                "PropertiesChanged", &changes, SLOT(changed(QString, QVariantMap, QStringList))));
            QDBusInterface root(mpris.service(), "/org/mpris/MediaPlayer2", "org.mpris.MediaPlayer2", bus);
            QDBusInterface remote(mpris.service(), "/org/mpris/MediaPlayer2", "org.mpris.MediaPlayer2.Player", bus);
            QCOMPARE(root.property("Identity").toString(), QString("Songbook"));
            QCOMPARE(root.property("DesktopEntry").toString(), QString("songbook"));
            QCOMPARE(remote.property("PlaybackStatus").toString(), QString("Stopped"));
            QVERIFY(!remote.property("CanPlay").toBool());

            player.playQueue({dir.filePath("The Band - A Song.opus")});
            QTRY_COMPARE(remote.property("PlaybackStatus").toString(), QString("Playing"));
            // Whoever listens is told, without asking.
            QTRY_VERIFY(std::any_of(changes.seen.begin(), changes.seen.end(), [](const QVariantMap &m) {
                return m.value("PlaybackStatus") == "Playing";
            }));
            QDBusMessage get = QDBusMessage::createMethodCall(mpris.service(), "/org/mpris/MediaPlayer2",
                                                              "org.freedesktop.DBus.Properties", "Get");
            get << QString("org.mpris.MediaPlayer2.Player") << QString("Metadata");
            QTRY_VERIFY(player.duration() > 0);
            const QDBusMessage reply = bus.call(get);
            const QVariantMap meta = qdbus_cast<QVariantMap>(reply.arguments().value(0).value<QDBusVariant>().variant());
            QCOMPARE(meta.value("xesam:title").toString(), QString("A Song"));
            QCOMPARE(meta.value("xesam:artist").toStringList(), QStringList({"The Band"}));
            QVERIFY(meta.value("mpris:length").toLongLong() > 2000000);

            // The media keys: play/pause, repeat, shuffle, bring the window forward.
            remote.call("PlayPause");
            QTRY_VERIFY(!player.playing());
            QTRY_COMPARE(remote.property("PlaybackStatus").toString(), QString("Paused"));
            remote.call("Play");
            QTRY_VERIFY(player.playing());
            QVERIFY(remote.setProperty("LoopStatus", "Playlist"));
            QTRY_COMPARE(player.repeat(), QString("all"));
            QVERIFY(remote.setProperty("Shuffle", true));
            QTRY_VERIFY(player.shuffle());
            root.call("Raise");
            QTRY_COMPARE(raised, 1);

            // A second Songbook, its own connection as its own process would
            // have, takes a name of its own.
            {
                QDBusConnection otherBus = QDBusConnection::connectToBus(address, "songbook-test-bus-2");
                Player other;
                Mpris second(&other, nullptr, otherBus);
                QVERIFY(second.registered());
                QVERIFY(second.service().startsWith("org.mpris.MediaPlayer2.songbook.instance"));
            }
            QDBusConnection::disconnectFromBus("songbook-test-bus-2");
            player.stop();
        }
        QDBusConnection::disconnectFromBus("songbook-test-bus");
        daemon.terminate();
        daemon.waitForFinished(3000);
    }

    void streamServerSendsWhatIsOnDiskAndWaitsForTheRest() {
        QTemporaryDir dir;
        const QString file = dir.filePath("growing.bin");
        QByteArray whole;
        for (int i = 0; i < 1000; ++i)
            whole += char(i % 251);
        QVERIFY(write(file, whole.left(400)));
        StreamServer server;
        QVERIFY(server.listening());
        const QUrl url = server.serve(file, whole.size(), "audio/webm");
        QCOMPARE(url.host(), QString("127.0.0.1"));
        QNetworkAccessManager net;
        auto get = [&](const QByteArray &range, const QUrl &where) {
            QNetworkRequest request(where);
            if (!range.isEmpty())
                request.setRawHeader("Range", range);
            return net.get(request);
        };

        // Bytes on disk come at once, with their place in the whole.
        QNetworkReply *head = get("bytes=0-99", url);
        QTRY_VERIFY(head->isFinished());
        QCOMPARE(head->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt(), 206);
        QCOMPARE(head->rawHeader("Content-Range"), QByteArray("bytes 0-99/1000"));
        QCOMPARE(head->readAll(), whole.left(100));

        // Bytes not on disk yet are waited for, then sent.
        QNetworkReply *tail = get("bytes=600-", url);
        QTest::qWait(300);
        QVERIFY(!tail->isFinished());
        QFile grow(file);
        QVERIFY(grow.open(QIODevice::Append));
        grow.write(whole.mid(400));
        grow.close();
        server.finished(file, true);
        QTRY_VERIFY(tail->isFinished());
        QCOMPARE(tail->readAll(), whole.mid(600));

        // No range: all of it.
        QNetworkReply *all = get(QByteArray(), url);
        QTRY_VERIFY(all->isFinished());
        QCOMPARE(all->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt(), 200);
        QCOMPARE(all->readAll(), whole);

        // Nothing for an address it never gave.
        QUrl other = url;
        other.setPath("/nothing");
        QNetworkReply *missing = get(QByteArray(), other);
        QTRY_VERIFY(missing->isFinished());
        QCOMPARE(missing->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt(), 404);

        // A download that fails lets a waiting listener go.
        const QString broken = dir.filePath("broken.bin");
        QVERIFY(write(broken, "abc"));
        QNetworkReply *stuck = get("bytes=0-", server.serve(broken, 50, "audio/webm"));
        QTest::qWait(200);
        server.finished(broken, false);
        QTRY_VERIFY(stuck->isFinished());
    }

    void onlineSearchesAndSaysWhatWentWrong() {
        QTemporaryDir dir;
        StreamServer server;
        Store store(dir.filePath("songbook.sqlite3"));
        QVERIFY(store.open());
        Online online(dir.filePath("cache"), &server, &store, QFINDTESTDATA("fixtures/fake-yt-dlp"));
        QVERIFY(online.available());
        online.search("yt", "calm");
        QVERIFY(online.searching().value("yt").toBool());
        QTRY_VERIFY(!online.searching().value("yt").toBool());
        const QVariantList rows = online.results().value("yt").toList();
        QCOMPARE(rows.size(), 2);
        QCOMPARE(rows.at(0).toMap().value("path").toString(), QString("yt:aaa111"));
        QCOMPARE(rows.at(0).toMap().value("name").toString(), QString("First Song"));
        QCOMPARE(rows.at(0).toMap().value("source").toString(), QString("Band"));
        QCOMPARE(rows.at(1).toMap().value("source").toString(), QString("Other"));    // a channel, no uploader

        // Remembered, it can be liked, and the Liked list names it.
        online.remember("yt:aaa111");
        Likes likes(&store);
        QVERIFY(likes.toggle("yt:aaa111", "yt:aaa111"));
        QCOMPARE(likes.entries().at(0).toMap().value("name").toString(), QString("Band - First Song"));

        online.search("sc", "fail");
        QTRY_VERIFY(!online.errors().value("sc").toString().isEmpty());
        QVERIFY(online.errors().value("sc").toString().contains("no network"));
        QVERIFY(online.results().value("sc").toList().isEmpty());

        // Without yt-dlp it says so rather than doing nothing.
        Online none(dir.filePath("cache2"), &server, nullptr, dir.filePath("no-yt-dlp"));
        QVERIFY(!none.available());
        QString why;
        none.prepare("yt:aaa111", [&why](const QUrl &, const QString &w) { why = w; });
        QVERIFY(why.contains("yt-dlp"));
        QCOMPARE(Online::pageOf("sc:42"), QString("https://api.soundcloud.com/tracks/42"));
        QCOMPARE(Online::pageOf("yt:abc"), QString("https://www.youtube.com/watch?v=abc"));
    }

    void youtubePlaysWhileItDownloadsAndThenFromTheCache() {
        QTemporaryDir dir;
        // WebM, as YouTube sends: its length is at its start, so it plays
        // from its first bytes.
        QVERIFY(tone(dir.filePath("song.webm"), 8));
        qputenv("FAKE_SONG", dir.filePath("song.webm").toUtf8());
        StreamServer server;
        Online online(dir.filePath("cache"), &server, nullptr, QFINDTESTDATA("fixtures/fake-yt-dlp"));
        Player player;
        player.setMuted(true);
        player.setResolver([&online](const QString &key, std::function<void(const QUrl &, const QString &)> done) {
            online.prepare(key, std::move(done));
        });
        QSignalSpy fetched(&online, &Online::fetched);
        player.setTitles({{"yt:aaa111", "First Song"}});
        player.playQueue({"yt:aaa111"});
        QCOMPARE(player.title(), QString("First Song"));
        QVERIFY(player.loading());
        // Playing well before the download (about three seconds) is done.
        QTRY_VERIFY_WITH_TIMEOUT(player.playing(), 3000);
        QVERIFY(fetched.isEmpty());
        QVERIFY(!player.loading());
        QTRY_VERIFY_WITH_TIMEOUT(fetched.size() == 1, 8000);
        QVERIFY(!online.cached("yt:aaa111").isEmpty());
        player.stop();

        // Next time it comes from the cache, at once.
        QUrl again;
        online.prepare("yt:aaa111", [&again](const QUrl &url, const QString &) { again = url; });
        QVERIFY(again.isLocalFile());

        // Fetched ahead of its turn, the next song is ready when it comes.
        QSignalSpy ahead(&online, &Online::fetched);
        online.prefetch("yt:ccc333");
        online.prefetch("yt:ccc333");                 // once is enough
        online.prefetch("sc:42");                     // SoundCloud streams; nothing to fetch
        QTRY_VERIFY_WITH_TIMEOUT(ahead.size() == 1, 8000);
        QVERIFY(!online.cached("yt:ccc333").isEmpty());
        QTest::qWait(500);
        QCOMPARE(ahead.size(), 1);

        // SoundCloud's address is looked up and played as it is.
        QUrl sc;
        online.prepare("sc:42", [&sc](const QUrl &url, const QString &) { sc = url; });
        QTRY_COMPARE(sc.toString(), QString("https://example.invalid/stream/42.m4a"));
    }

    void anOnlineSongThatFailsIsSaidAndSkipped() {
        QTemporaryDir dir;
        QVERIFY(tone(dir.filePath("song.opus"), 2));
        qputenv("FAKE_SONG", dir.filePath("song.opus").toUtf8());
        StreamServer server;
        Online online(dir.filePath("cache"), &server, nullptr, QFINDTESTDATA("fixtures/fake-yt-dlp"));
        Player player;
        player.setMuted(true);
        player.setResolver([&online](const QString &key, std::function<void(const QUrl &, const QString &)> done) {
            online.prepare(key, std::move(done));
        });
        player.setTitles({{"yt:bad999", "Gone Song"}});
        player.playQueue({"yt:bad999", "yt:aaa111"});
        QTRY_VERIFY_WITH_TIMEOUT(player.error().contains("Video unavailable"), 5000);
        QVERIFY(player.error().contains("Gone Song"));
        QTRY_COMPARE(player.queueIndex(), 1);
        QTRY_VERIFY_WITH_TIMEOUT(player.playing(), 4000);
        player.stop();
    }

    void aSavedSongKeepsItsLikesAndPlaysFromDisk() {
        QTemporaryDir dir, music;
        QVERIFY(tone(dir.filePath("song.opus"), 1));
        qputenv("FAKE_SONG", dir.filePath("song.opus").toUtf8());
        Store store(dir.filePath("songbook.sqlite3"));
        QVERIFY(store.open());
        store.upsertOnline("yt:aaa111", "First Song", "Band", 0);
        QVERIFY(store.toggleLiked("yt:aaa111"));

        const QString root = QFileInfo(music.path()).canonicalFilePath();
        Downloads downloads(root, &store, QFINDTESTDATA("fixtures/fake-yt-dlp"));
        QSignalSpy finished(&downloads, &Downloads::finished);
        int most = -1;    // how far it was seen to get, from yt-dlp's decimal sizes
        connect(&downloads, &Downloads::changed, this, [&] {
            most = std::max(most, downloads.active().value("yt:aaa111", -1).toInt());
        });
        QVERIFY(downloads.download("yt:aaa111"));
        QVERIFY(downloads.active().contains("yt:aaa111"));
        QVERIFY(!downloads.download("yt:aaa111"));           // once at a time
        QVERIFY(!downloads.download(root + "/a.mp3"));       // only online songs
        QTRY_VERIFY_WITH_TIMEOUT(finished.size() == 1, 5000);
        QVERIFY(downloads.active().isEmpty());
        QCOMPARE(most, 100);
        const QString path = finished.first().at(1).toString();
        QCOMPARE(path, root + "/Song/First Song [aaa111].opus");

        // The file is the online song: the same heart, and Liked plays it from disk.
        QSqlQuery q(store.db());
        q.prepare("SELECT content_id FROM assets WHERE locator = ?");
        q.addBindValue(Store::locator(path));
        QVERIFY(q.exec() && q.next());
        QCOMPARE(q.value(0).toString(), QString("yt:aaa111"));
        Library library(root + "/Song", &store);
        QTRY_VERIFY(!library.loading());
        QVERIFY(library.entries().at(0).toMap().value("liked").toBool());
        Likes likes(&store);
        QCOMPARE(likes.entries().at(0).toMap().value("path").toString(), path);

        // A song it can't save says why.
        QSignalSpy failed(&downloads, &Downloads::failed);
        QVERIFY(downloads.download("yt:bad999"));
        QTRY_VERIFY_WITH_TIMEOUT(failed.size() == 1, 5000);
        QVERIFY(failed.first().at(1).toString().contains("Video unavailable"));
    }

    void matchingAnswersAsThePythonSongbookDoes() {
        QFile file(QFINDTESTDATA("fixtures/import_cases.json"));
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QJsonObject cases = QJsonDocument::fromJson(file.readAll()).object();
        const QJsonObject fixed = cases.value("words_fixed").toObject();
        const QJsonObject words = cases.value("words").toObject();
        QVERIFY(words.size() >= 19);
        for (auto it = words.begin(); it != words.end(); ++it) {
            // Where the port answers otherwise on purpose, that answer.
            const QJsonArray want = (fixed.contains(it.key()) ? fixed.value(it.key()) : it.value()).toArray();
            QCOMPARE(QJsonArray::fromStringList(Matching::words(it.key())), want);
        }
        for (const QJsonValue &c : cases.value("passed_over").toArray())
            QCOMPARE(Matching::passedOver(c[0].toString(), c[1].toString()), c[2].toBool());

        QList<Matching::Local> local;
        for (const QJsonValue &r : cases.value("local").toArray()) {
            QSet<QString> w;
            for (const QJsonValue &x : r["words"].toArray())
                w << x.toString();
            local << Matching::Local{r["content_id"].toString(), w, r["duration"].toDouble()};
        }
        for (const QJsonValue &c : cases.value("match_local").toArray())
            QCOMPARE(Matching::matchLocal(c[0].toObject().toVariantMap(), local), c[1].toString());

        QHash<QString, QVariantMap> results;
        QStringList order;
        for (const QJsonValue &r : cases.value("results").toArray()) {
            results.insert(r["id"].toString(), r.toObject().toVariantMap());
            order << r["id"].toString();
        }
        for (const QJsonValue &c : cases.value("scores").toArray()) {
            const double got = Matching::score(c[0].toObject().toVariantMap(), results.value(c[1].toString()));
            QVERIFY2(std::abs(got - c[2].toDouble()) < 1e-9, qPrintable(QString("%1 vs %2").arg(got).arg(c[2].toDouble())));
        }
        for (const QJsonValue &c : cases.value("judges").toArray()) {
            QVariantList some;    // in the results' own order, as the Python cases made them
            for (const QString &id : order)
                if (c[1].toArray().contains(id))
                    some << results.value(id);
            const Matching::Verdict v = Matching::judge(c[0].toObject().toVariantMap(), some);
            const QJsonArray want = c[2].toArray();
            QCOMPARE(v.status, want[0].toString());
            QCOMPARE(v.id, want[1].toString());
            QCOMPARE(QJsonArray::fromStringList(v.others), want[2].toArray());
        }
        for (const QJsonValue &c : cases.value("queries").toArray())
            QCOMPARE(Matching::query(c[0].toObject().toVariantMap()), c[1].toString());
    }

    void readersReadAsThePythonSongbookDoes() {
        QFile file(QFINDTESTDATA("fixtures/import_cases.json"));
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QJsonObject cases = QJsonDocument::fromJson(file.readAll()).object();
        const QJsonObject files = cases.value("files").toObject();
        QVERIFY(files.size() >= 7);
        for (auto it = files.begin(); it != files.end(); ++it) {
            QString error;
            const QVariantList lists = Readers::readFile(it.value().toObject().value("text").toString().toUtf8(), it.key(), &error);
            const QJsonObject want = it.value().toObject().value("read").toObject();
            if (want.contains("error")) {
                QCOMPARE(error, want.value("error").toString());
                continue;
            }
            QVERIFY2(error.isEmpty(), qPrintable(it.key() + ": " + error));
            QCOMPARE(QJsonValue::fromVariant(lists).toArray(), want.value("lists").toArray());
        }
        const QJsonObject text = cases.value("text").toObject();
        QCOMPARE(QJsonValue::fromVariant(Readers::readText(text["text"].toString())).toObject(), text["read"].toObject());

        // A byte-order mark, Windows line ends and a title hidden in zero-width marks.
        QString error;
        const QVariantList bom = Readers::readFile("\xef\xbb\xbf#EXTM3U\r\n#EXTINF:10,A\u200b - B\r\nb.mp3\r\n", "x.m3u", &error);
        QCOMPARE(bom.at(0).toMap().value("songs").toList().at(0).toMap().value("artist").toString(), QString("A"));
        QVERIFY(Readers::readFile(QByteArray("PK\x03\x04rest", 8), "spotify.zip", &error).isEmpty());
        QVERIFY(!error.isEmpty());
    }

    void importsMatchHisFilesThenYouTube() {
        QTemporaryDir dir, music;
        QVERIFY(write(music.filePath("Adele - Hello.mp3"), "hello bytes"));
        Store store(dir.filePath("songbook.sqlite3"));
        QVERIFY(store.open());
        QSqlDatabase db = store.db();
        QVERIFY(!Indexer::indexFile(db, music.filePath("Adele - Hello.mp3")).isEmpty());

        Imports imports(&store, music.path(), QFINDTESTDATA("fixtures/fake-yt-dlp"));
        imports.setFindOnline(true);
        QSignalSpy imported(&imports, &Imports::imported);
        imports.importAny("Adele - Hello\nNobody - Lost Song\nhttps://youtu.be/dQw4w9WgXcQ\n");
        QCOMPARE(imported.size(), 1);
        QCOMPARE(imported.first().at(2).toInt(), 3);
        imports.openImport(imported.first().at(0).toString());
        // The user's file at once, the link at once, the other after a search.
        QCOMPARE(imports.rows().at(0).toMap().value("status").toString(), QString("found"));
        QCOMPARE(imports.rows().at(0).toMap().value("path").toString(), QFileInfo(music.filePath("Adele - Hello.mp3")).absoluteFilePath());
        QCOMPARE(imports.rows().at(2).toMap().value("path").toString(), QString("yt:dQw4w9WgXcQ"));
        QTRY_COMPARE(imports.rows().at(1).toMap().value("status").toString(), QString("found"));
        QVERIFY(imports.rows().at(1).toMap().value("path").toString().startsWith("yt:m"));
        QTRY_VERIFY(!imports.matching());
        QCOMPARE(imports.playableFrom(1).size(), 2);
        QCOMPARE(imports.entries().at(0).toMap().value("found").toInt(), 3);

        // A playlist link: its songs, found at once.
        imports.importAny("https://www.youtube.com/playlist?list=PL1");
        QTRY_COMPARE(imported.size(), 2);
        QCOMPARE(imported.last().at(1).toString(), QString("Road Mix"));
        imports.openImport(imported.last().at(0).toString());
        QCOMPARE(imports.playableFrom(0), QStringList({"yt:rrr111", "yt:rrr222"}));
        QCOMPARE(imports.rows().at(0).toMap().value("name").toString(), QString("Night Owl - Drive"));

        // What can't be imported says why.
        QSignalSpy failed(&imports, &Imports::failed);
        imports.importAny("https://www.youtube.com/playlist?list=broken");
        QTRY_COMPARE(failed.size(), 1);
        QVERIFY(failed.last().at(0).toString().contains("does not exist"));
        imports.importAny("https://example.com/list");
        QVERIFY(failed.last().at(0).toString().contains("YouTube, SoundCloud, Spotify"));
        imports.importAny("   ");
        QCOMPARE(failed.size(), 3);

        // A playlist file by its path.
        QVERIFY(write(dir.filePath("mix.csv"), "Track Name,Artist Name(s)\nHello,Adele\n"));
        imports.importAny(dir.filePath("mix.csv"));
        QCOMPARE(imported.last().at(1).toString(), QString("mix"));

        imports.remove(imported.last().at(0).toString());
        QCOMPARE(imports.entries().size(), 2);
    }


    void everyKokoroVoiceHasItsSample() {
        for (const auto &[speaker, accent] : Kokoro::speakers()) {
            QVERIFY2(QFile::exists(":/voice-samples/" + speaker + ".ogg"), qPrintable(speaker));
            QVERIFY(accent.endsWith("woman") || accent.endsWith("man"));
        }
        QCOMPARE(Kokoro::nameOf("af"), QString("Bella + Sarah mix"));
        QCOMPARE(Kokoro::nameOf("bm_lewis"), QString("Lewis"));
    }

    void extensionHostsAreExactOrUnderAName() {
        const QStringList hosts{"example.org", "*.pictures.net"};
        QVERIFY(AddonRun::named(hosts, "example.org"));
        QVERIFY(AddonRun::named(hosts, "a.b.pictures.net"));
        for (const char *no : {"www.example.org", "pictures.net", "evilpictures.net", ".pictures.net", "pictures.net.evil.com"})
            QVERIFY2(!AddonRun::named(hosts, no), no);
    }






    void anAssistantAsksOnlyWhenAllowed() {
        QTemporaryDir dir;
        QDir().mkpath(dir.path() + "/music");
        QVERIFY(write(dir.path() + "/music/Owl - Drive.mp3", "x"));
        QVERIFY(write(dir.path() + "/outside.mp3", "x"));
        bool on = false;
        Player player;
        player.setMuted(true);
        const Remote remote({&player, nullptr, dir.path() + "/music", [&on] { return on; }, {}, {}, {}});
        const Mcp::Context context{dir.filePath("none.sqlite3"), dir.path() + "/music", [&on] { return on; },
                                   [&remote](const QJsonObject &r) { return remote.handle(r); }};
        auto call = [&](const QString &name, const QJsonObject &args) {
            return Mcp::answer({{"jsonrpc", "2.0"}, {"id", 1}, {"method", "tools/call"},
                                {"params", QJsonObject{{"name", name}, {"arguments", args}}}}, context).value("result").toObject();
        };
        auto said = [](const QJsonObject &r) { return r.value("content").toArray().first().toObject().value("text").toString(); };
        const QString song = dir.path() + "/music/Owl - Drive.mp3";
        QVERIFY(call("play", {{"ids", QJsonArray{song}}}).value("isError").toBool());
        QVERIFY(call("search", {{"words", "sleep"}}).value("isError").toBool());
        QVERIFY(!player.active());
        on = true;
        QVERIFY(!call("search", {{"words", "night sleep"}}).value("isError").toBool());
        QVERIFY(call("play", {{"ids", QJsonArray{dir.path() + "/outside.mp3"}}}).value("isError").toBool());
        QVERIFY(call("play", {{"ids", QJsonArray{dir.path() + "/music/../outside.mp3"}}}).value("isError").toBool());
        QVERIFY(!player.active());
        QVERIFY(!call("play", {{"ids", QJsonArray{song}}}).value("isError").toBool());
        QCOMPARE(player.path(), song);
        QVERIFY(said(call("now_playing", {})).contains("Owl - Drive"));
        QVERIFY(!call("pause", {}).value("isError").toBool());
        QVERIFY(Mcp::answer({{"jsonrpc", "2.0"}, {"method", "notifications/initialized"}}, context).isEmpty());
        const QJsonObject list = Mcp::answer({{"jsonrpc", "2.0"}, {"id", 2}, {"method", "tools/list"}}, context);
        QCOMPARE(list.value("result").toObject().value("tools").toArray().size(), 28);
        player.stop();
    }


    void aStationCannotSendThePlayerHome() {
        // One "public" server and one at home, told apart by their ports.
        struct Site {
            QTcpServer server;
            QByteArray answer;
            int asked = 0;
            Site() {
                server.listen(QHostAddress::LocalHost);
                QObject::connect(&server, &QTcpServer::newConnection, &server, [this] {
                    QTcpSocket *s = server.nextPendingConnection();
                    QObject::connect(s, &QTcpSocket::readyRead, s, [this, s] {
                        s->readAll();
                        ++asked;
                        s->write(answer);
                        s->disconnectFromHost();
                    });
                });
            }
            QString url(const char *path = "/") const { return QString("http://127.0.0.1:%1%2").arg(server.serverPort()).arg(path); }
        } outside, home;
        home.answer = "HTTP/1.1 200 OK\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
        const quint16 open = outside.server.serverPort();
        const QByteArray before = qgetenv("http_proxy");
        qunsetenv("http_proxy");
        {
            GuardProxy guard([open](const QHostAddress &, quint16 port) { return port == open; });
            QVERIFY(guard.install());
            // Qt's own requests go through it too: a name is looked up once.
            QCOMPARE(QNetworkProxy::applicationProxy().type(), QNetworkProxy::HttpProxy);
            {
                QNetworkAccessManager net;
                // A name nothing can find: the answer comes from the guard, which
                // looks it up, so Qt never looked it up to connect by itself.
                std::unique_ptr<QNetworkReply> reply(net.get(QNetworkRequest(QUrl("http://nowhere.invalid/x"))));
                QTRY_VERIFY_WITH_TIMEOUT(reply->isFinished(), 15000);
                QCOMPARE(reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt(), 502);
            }
            // Songbook's own server (a song while it downloads) is let through.
            {
                QTemporaryDir dir;
                QVERIFY(tone(dir.filePath("a.opus"), 3));
                StreamServer streams;    // made while the guard is in place
                QVERIFY(streams.listening());
                const QUrl address = streams.serve(dir.filePath("a.opus"), QFileInfo(dir.filePath("a.opus")).size(), "audio/ogg");
                QMediaPlayer player;
                player.setSource(address);
                player.play();
                QTest::qWait(1500);
                QVERIFY(player.position() == 0);    // not until it is let through
                guard.letThrough(streams.port());
                player.setSource(QUrl());
                player.setSource(address);
                player.play();
                QTRY_VERIFY_WITH_TIMEOUT(player.position() > 0, 8000);
            }
            const auto plays = [](const QString &url) {
                QMediaPlayer player;
                player.setSource(QUrl(url));
                player.play();
                QTest::qWait(1500);
            };
            // Redirected home.
            outside.answer = "HTTP/1.1 302 Found\r\nLocation: " + home.url().toUtf8()
                             + "\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
            plays(outside.url("/station"));
            QVERIFY(outside.asked >= 1);
            QCOMPARE(home.asked, 0);
            QVERIFY(guard.refused() >= 1);
            // A list whose pieces are at home.
            const QByteArray list = "#EXTM3U\n#EXT-X-TARGETDURATION:5\n#EXTINF:5,\n" + home.url("/a.ts").toUtf8() + "\n#EXT-X-ENDLIST\n";
            outside.answer = "HTTP/1.1 200 OK\r\nContent-Type: application/vnd.apple.mpegurl\r\nContent-Length: "
                             + QByteArray::number(list.size()) + "\r\nConnection: close\r\n\r\n" + list;
            int refused = guard.refused();
            plays(outside.url("/list.m3u8"));
            QCOMPARE(home.asked, 0);
            QVERIFY(guard.refused() > refused);
            // Straight home, secure too.
            refused = guard.refused();
            plays(QString("https://127.0.0.1:%1/x").arg(home.server.serverPort()));
            QVERIFY(guard.refused() > refused);
            QCOMPARE(home.asked, 0);
        }
        QVERIFY(qEnvironmentVariableIsEmpty("http_proxy"));
        // A user's own proxy is left alone.
        qputenv("http_proxy", "http://proxy.invalid:3128");
        {
            GuardProxy guard;
            QVERIFY(!guard.install());
        }
        QCOMPARE(qgetenv("http_proxy"), QByteArray("http://proxy.invalid:3128"));
        before.isEmpty() ? void(qunsetenv("http_proxy")) : void(qputenv("http_proxy", before));
    }

    void oneSongbookListensWhereOnlyItsUserCanBe() {
        QTemporaryDir run;
        const QByteArray before = qgetenv("XDG_RUNTIME_DIR");
        qputenv("XDG_RUNTIME_DIR", run.path().toUtf8());
        const QString name = Remote::instanceName(QString());
        QCOMPARE(QFileInfo(name).absolutePath(), run.path());
        QVERIFY(Remote::instanceName("/somewhere") != name);
        QLocalServer server;
        QVERIFY(server.listen(name));
        QLocalSocket socket;
        socket.connectToServer(name);
        QVERIFY(socket.waitForConnected(1000));
        // A folder that isn't the user's is not used.
        qputenv("XDG_RUNTIME_DIR", "/");
        QVERIFY(!Remote::instanceName(QString()).startsWith('/'));
        qputenv("XDG_RUNTIME_DIR", before);
    }

    void onlyPlainPicturesAreDecoded() {
        QTemporaryDir dir;
        const auto put = [&dir](const QString &name, const QByteArray &body) {
            QFile f(dir.filePath(name));
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write(body);
        };
        Covers covers(dir.filePath("cache"));
        // A drawing that calls itself a photograph is not opened.
        put("cover.jpg", "<svg xmlns='http://www.w3.org/2000/svg' width='10' height='10'><rect width='10' height='10'/></svg>");
        QCOMPARE(covers.url(dir.path()), QString());
        QImage image(8, 8, QImage::Format_RGB32);
        image.fill(Qt::red);
        QVERIFY(image.save(dir.filePath("folder.png")));
        QCOMPARE(covers.url(dir.path()), QUrl::fromLocalFile(dir.filePath("folder.png")).toString());
    }


    void aStationsSongsAreRememberedWhileItPlays() {
        Player player;
        player.setResolver([](const QString &, std::function<void(const QUrl &, const QString &)>) {});
        player.playQueue({"radio:http://127.0.0.1:1/a", "radio:http://127.0.0.1:1/b"});
        player.noteStationSong("One - First");
        player.noteStationSong("One - First");
        player.noteStationSong("Two - Second");
        QCOMPARE(player.stationSongs().size(), 2);
        QCOMPARE(player.stationSongs().first().toMap().value("title").toString(), QString("Two - Second"));
        player.next();
        QVERIFY(player.stationSongs().isEmpty());
    }

    void anAddOnListsSearchesAndPlaysAndCanDoNothingElse() {
        QTemporaryDir dir;
        QString why;
        QVERIFY(AddonRun::writeExample(dir.filePath("books"), &why));
        AddonRun::Info info;
        QVERIFY2(AddonRun::read(dir.filePath("books"), &info, &why), qPrintable(why));
        QCOMPARE(info.hosts, QStringList{"example.org"});

        const AddonRun::Fetch site = [](const QUrl &, const QStringList &, QString *) { return QString(); };
        // The real fetch asks no one it wasn't told to, and nothing at home.
        for (const auto &[address, hosts] : QList<std::pair<QString, QStringList>>{
                 {"http://archive.org/x", {"archive.org"}}, {"https://example.com/x", {"archive.org"}},
                 {"file:///etc/passwd", {"archive.org"}}, {"https://127.0.0.1/x", {"127.0.0.1"}},
                 {"https://archive.org:8443/x", {"archive.org"}}}) {
            why.clear();
            QCOMPARE(AddonRun::guardedFetch(QUrl(address), hosts, &why), QString());
            QVERIFY2(!why.isEmpty(), qPrintable(address));
        }

        // A script has no other door, a loop is stopped, bad rows are dropped.
        const auto script = [&](const QByteArray &js) {
            QFile f(dir.filePath("books/main.js"));
            return f.open(QIODevice::WriteOnly) && f.write(js) == js.size();
        };
        QVERIFY(script("function home() { return [{title: [typeof XMLHttpRequest, typeof Qt, typeof require, typeof console].join(), kind: 'folder'},"
                       "{title: 'file', kind: 'audio', url: 'file:///etc/passwd'}, {title: 'plain', kind: 'audio', url: 'http://a.example/x.mp3'},"
                       "{title: 'tube', kind: 'audio', url: 'yt:abcdefghijk'}] }"));
        AddonRun::Result r = AddonRun::run(info, "home", {}, site);
        QCOMPARE(r.rows.size(), 2);
        QCOMPARE(r.rows.first().toMap().value("title").toString(), QString("undefined,undefined,undefined,undefined"));
        QVERIFY(script("function home() { for (;;) {} }"));
        r = AddonRun::run(info, "home", {}, site, 300);
        QCOMPARE(r.error, QString("it took too long and was stopped"));
        QVERIFY(script("function home() { fetch('https://archive.org/') }"));
        r = AddonRun::run(info, "home", {}, [](const QUrl &, const QStringList &, QString *w) { *w = "no"; return QString(); });
        QVERIFY2(r.error.contains("fetch: no"), qPrintable(r.error));

        // Off until switched on; on, it is a page of the window's.
        Prefs prefs(dir.filePath("p.conf"));
        Addons addons(dir.path(), &prefs);
        QCOMPARE(addons.all().size(), 1);
        QVERIFY(addons.pages().isEmpty());
        addons.setOn("books", true);
        QCOMPARE(addons.pages().size(), 1);
        addons.setOn("books", false);
        QVERIFY(addons.pages().isEmpty());

        QString out, err;
        QTextStream o(&out), e(&err);
        QCOMPARE(Cli::run({"addon", "new", "mine"}, dir.filePath("s.sqlite3"), dir.path(), o, e), 0);
        QVERIFY(QFile::exists(dir.filePath("addons/mine/main.js")));
        QCOMPARE(Cli::run({"addon", "new", "../x"}, dir.filePath("s.sqlite3"), dir.path(), o, e), 1);
    }

    // What the blind check found: each stays fixed.
    void addonSoundsComeOnlyFromNamedWebsites() {
        QTemporaryDir dir;
        QDir().mkpath(dir.filePath("owl"));
        QFile manifest(dir.filePath("owl/addon.json")), script(dir.filePath("owl/main.js"));
        QVERIFY(manifest.open(QIODevice::WriteOnly) && script.open(QIODevice::WriteOnly));
        manifest.write(R"({"name": "Owl", "hosts": ["example.org"]})");
        script.write("function home() { return [{id: 'a', title: 'a', url: 'https://example.org/a.mp3'},"
                     " {id: 'b', title: 'b', url: 'https://elsewhere.net/b.mp3'}] }");
        manifest.close();
        script.close();
        AddonRun::Info info;
        QString why;
        QVERIFY(AddonRun::read(dir.filePath("owl"), &info, &why));
        const auto result = AddonRun::run(info, "home", {}, [](const QUrl &, const QStringList &, QString *) { return QString(); });
        QCOMPARE(result.rows.size(), 1);
    }

    void removedImportComesBack() {
        QTemporaryDir dir;
        Store store(dir.filePath("s.sqlite3"));
        QVERIFY(store.open());
        Imports imports(&store, nullptr, QString());
        imports.importText("Alpha - One\nBeta - Two");
        QCOMPARE(imports.entries().size(), 1);
        const QString id = imports.entries().first().toMap().value("id").toString();
        imports.openImport(id);
        const int rows = imports.rows().size();
        imports.remove(id);
        QVERIFY(imports.entries().isEmpty());
        imports.undo();
        QCOMPARE(imports.entries().size(), 1);
        imports.openImport(id);
        QCOMPARE(imports.rows().size(), rows);
    }

    // One someone shared: looked at, added switched off, updated, removed.
    void addonIsAddedFromALink() {
        QTemporaryDir dir;
        Prefs prefs(dir.filePath("p.conf"));
        Addons addons(dir.filePath("addons"), &prefs);
        QByteArray manifest = R"({"name": "Owl Songs", "version": "1", "hosts": ["example.org"]})";
        QMutex lock;
        QStringList asked;
        addons.setFetch([&](const QUrl &url, const QStringList &, QString *) {
            QMutexLocker held(&lock);
            asked << url.toString();
            return QString::fromUtf8(url.path().endsWith("addon.json") ? manifest : QByteArray("function home() { return [] }"));
        });
        const QString link = "https://github.com/someone/owls/tree/main/songs";
        const auto look = [&](const QString &where) {
            addons.look(where);
            QTRY_VERIFY(!addons.offer().isEmpty());
        };
        look(link);
        QCOMPARE(asked.value(0), QString("https://raw.githubusercontent.com/someone/owls/main/songs/addon.json"));
        QCOMPARE(addons.offer().value("hosts").toString(), QString("example.org"));
        QVERIFY(!addons.offer().value("update").toBool());
        QVERIFY(addons.all().isEmpty());    // looking adds nothing
        QVERIFY(addons.add());
        QCOMPARE(addons.all().size(), 1);
        QVERIFY(!addons.all().first().toMap().value("on").toBool());
        addons.setOn("owl-songs", true);

        // The same place again is an update; one asking somewhere new goes off.
        look(link);
        QVERIFY(addons.offer().value("update").toBool());
        QVERIFY(addons.add());
        QVERIFY(addons.all().first().toMap().value("on").toBool());
        manifest = R"({"name": "Owl Songs", "version": "2", "hosts": ["example.org", "other.org"]})";
        look(link);
        QCOMPARE(addons.offer().value("fresh").toString(), QString("other.org"));
        QVERIFY(addons.add());
        QVERIFY(!addons.all().first().toMap().value("on").toBool());

        look("https://example.org/elsewhere");    // never over one from somewhere else
        QVERIFY(addons.offer().contains("error"));
        QVERIFY(!addons.add());
        // Removed, its folder is in the Trash; here, one of this test's own.
        const QByteArray data = qgetenv("XDG_DATA_HOME");
        QVERIFY(QDir().mkpath(dir.filePath("data")));
        qputenv("XDG_DATA_HOME", dir.filePath("data").toUtf8());
        const auto back = qScopeGuard([&] { data.isEmpty() ? void(qunsetenv("XDG_DATA_HOME")) : void(qputenv("XDG_DATA_HOME", data)); });
        QVERIFY(addons.remove("owl-songs"));
        QVERIFY(addons.all().isEmpty());
        QVERIFY(!QFileInfo::exists(dir.filePath("addons/owl-songs")));

        // One made by hand is never overwritten.
        QString why;
        QVERIFY(AddonRun::writeExample(dir.filePath("addons/owl-songs"), &why));
        addons.reload();
        look(link);
        QVERIFY(addons.offer().contains("error"));
        QVERIFY(!addons.remove("not-there"));
        QVERIFY(!addons.remove("../addons"));
        QCOMPARE(addons.all().size(), 1);
    }

    void aStationsNamesAreReadBesideTheSound() {
        // A made-up station: redirects once, then sound, an empty block, a title.
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        QByteArray asked;
        connect(&server, &QTcpServer::newConnection, &server, [&] {
            QTcpSocket *s = server.nextPendingConnection();
            connect(s, &QTcpSocket::readyRead, s, [&, s] {
                const QByteArray request = s->readAll();
                asked += request;
                if (request.startsWith("GET /old")) {
                    s->write("HTTP/1.1 302 Found\r\nLocation: /live\r\nContent-Length: 0\r\n\r\n");
                } else if (request.startsWith("GET /quiet")) {
                    s->write("HTTP/1.0 200 OK\r\nContent-Type: audio/mpeg\r\n\r\nsoundsound");
                } else {
                    QByteArray block = "StreamTitle='Sine - Lazy Sunday';";
                    block.resize(48, '\0');
                    s->write("HTTP/1.0 200 OK\r\nicy-metaint: 16\r\n\r\n" + QByteArray(16, 'a') + '\0'
                             + QByteArray(16, 'b') + char(3) + block);
                }
            });
        });
        const QString base = QStringLiteral("http://127.0.0.1:%1").arg(server.serverPort());
        StationTitles names(nullptr, [](const QUrl &, QObject *, std::function<void(bool)> done) { done(true); });
        QSignalSpy titles(&names, &StationTitles::title), silent(&names, &StationTitles::silent);
        names.start(QUrl(base + "/old"));
        QTRY_COMPARE(titles.size(), 1);
        QCOMPARE(titles.first().at(0).toString(), QString("Sine - Lazy Sunday"));
        QVERIFY(asked.toLower().contains("icy-metadata: 1"));    // header names are of any case
        names.start(QUrl(base + "/quiet"));
        QTRY_COMPARE(silent.size(), 1);
        QCOMPARE(titles.size(), 1);
        // Left to itself, it asks nothing at home.
        StationTitles careful;
        const int before = asked.size();
        careful.start(QUrl(base + "/live"));
        QTest::qWait(200);
        QCOMPARE(asked.size(), before);
    }

    void findingOneListLeavesTheOthersAlone() {
        QTemporaryDir dir;
        Store store(dir.filePath("songbook.sqlite3"));
        QVERIFY(store.open());
        Imports imports(&store, dir.path(), QFINDTESTDATA("fixtures/fake-yt-dlp"));
        QSignalSpy imported(&imports, &Imports::imported);
        imports.importAny("Nobody - First Song");
        imports.importAny("Nobody - Second Song");
        const QString first = imported.at(0).at(0).toString(), second = imported.at(1).at(0).toString();
        QVERIFY(!imports.matching());
        imports.openImport(second);
        imports.findOpen();
        QTRY_COMPARE(imports.openPending(), 0);
        QVERIFY(!imports.matching());
        imports.openImport(first);
        QCOMPARE(imports.openPending(), 1);
        QVERIFY(!imports.openSearched());
        QVERIFY(!imports.findOnline());
        imports.importAny("Nobody - Third Song");
        QVERIFY(!imports.matching());
    }

    void importMatchingWaitsWhenOffline() {
        QTemporaryDir dir;
        Store store(dir.filePath("songbook.sqlite3"));
        QVERIFY(store.open());
        Imports imports(&store, dir.path(), QFINDTESTDATA("fixtures/fake-yt-dlp"));
        imports.setFindOnline(true);
        QSignalSpy imported(&imports, &Imports::imported);
        imports.importAny("offline - song one\noffline - song two");
        imports.openImport(imported.first().at(0).toString());
        QTRY_VERIFY(!imports.waiting().isEmpty());
        QVERIFY(imports.waiting().contains("unreachable"));
        QVERIFY(!imports.matching());
        // Both wait, unmatched, until it is tried again.
        QCOMPARE(imports.rows().at(0).toMap().value("status").toString(), QString("pending"));
        QCOMPARE(imports.rows().at(1).toMap().value("status").toString(), QString("pending"));
        imports.resume();
        QVERIFY(imports.matching());
        QTRY_VERIFY(!imports.waiting().isEmpty());
    }

    void epubReadsAsThePythonSongbookDoes() {
        QFile file(QFINDTESTDATA("fixtures/epub_cases.json"));
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QJsonObject cases = QJsonDocument::fromJson(file.readAll()).object();
        const QString book = fixtureBook("sample");
        QString error;
        const Epub::Outline outline = Epub::outline(book, &error);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        const QJsonObject want = cases.value("outline").toObject();
        QCOMPARE(outline.title, want.value("title").toString());
        QCOMPARE(outline.author, want.value("author").toString());
        QCOMPARE(QJsonArray::fromStringList(outline.chapters), want.value("chapters").toArray());
        // The same paragraphs, so a saved chapter and paragraph is the same place.
        for (const QJsonValue &c : cases.value("chapters").toArray()) {
            const Epub::Chapter chapter = Epub::chapter(book, c["index"].toInt(), &error);
            QVERIFY2(error.isEmpty(), qPrintable(error));
            QCOMPARE(QJsonArray::fromStringList(chapter.blocks), c["blocks"].toArray());
            QCOMPARE(chapter.title, c["title"].toString());
        }
        Epub::chapter(book, 7, &error);
        QVERIFY(!error.isEmpty());

        // What the Python reader couldn't open: a part named with %20.
        const Epub::Chapter spaced = Epub::chapter(fixtureBook("spaces"), 0, &error);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        QCOMPARE(spaced.blocks, QStringList({"Found despite the space."}));

        // Not a book, and a part that tries to leave the book.
        QTemporaryDir dir;
        QVERIFY(write(dir.filePath("fake.epub"), "not a zip"));
        Epub::outline(dir.filePath("fake.epub"), &error);
        QVERIFY(!error.isEmpty());
        QCOMPARE(Epub::blocksOf("<p>a</p><script>x<p>no</p></script><style>y</style><p>b &#x1F600; &unknown; c</p>"),
                 QStringList({"a", QString("b ") + QString::fromUcs4(U"\U0001F600") + " &unknown; c"}));
    }

    void booksOpenWhereTheyWereLeft() {
        QTemporaryDir dir, music;
        QVERIFY(QDir(music.path()).mkpath("Books"));
        QVERIFY(QFile::copy(fixtureBook("sample"), music.filePath("Books/Made Up.epub")));
        QVERIFY(write(music.filePath("Books/broken.epub"), "not a book"));
        Store store(dir.filePath("songbook.sqlite3"));
        QVERIFY(store.open());
        Books books(&store, music.path());
        QVERIFY(books.entries().isEmpty());
        books.scan();
        QTRY_COMPARE(books.entries().size(), 1);    // the broken one left out
        const QVariantMap entry = books.entries().at(0).toMap();
        QCOMPARE(entry.value("name").toString(), QString("The Made-Up Book"));
        QCOMPARE(entry.value("source").toString(), QString("A. Writer"));
        // The Python Songbook's name for a book.
        const QString id = "book:" + Indexer::contentIdOf(music.filePath("Books/Made Up.epub")).mid(7) + ":0";
        QCOMPARE(entry.value("contentId").toString(), id);

        QVERIFY(books.openBook(id));
        QCOMPARE(books.chapters().size(), 3);
        QCOMPARE(books.chapter(), 0);
        QCOMPARE(books.blocks().at(1), QString("Chapter One"));
        QVERIFY(books.showChapter(2));
        books.savePlace(2, 1);
        books.closeBook();
        QVERIFY(books.entries().at(0).toMap().value("progress").toDouble() > 0.7);

        // Again: at chapter 3, paragraph 2, as the Python Songbook saves it.
        QVERIFY(books.openBook(id));
        QCOMPARE(books.chapter(), 2);
        QCOMPARE(books.place().value("block").toInt(), 1);
        QSqlQuery q(store.db());
        QVERIFY(q.exec("SELECT position_kind, position_json FROM positions") && q.next());
        QCOMPARE(q.value(0).toString(), QString("text"));
        QCOMPARE(QJsonDocument::fromJson(q.value(1).toByteArray()).object().value("chapter").toInt(), 2);

        // A book whose file is gone says so.
        books.closeBook();
        QVERIFY(QFile::remove(music.filePath("Books/Made Up.epub")));
        QVERIFY(!books.openBook(id));
        QVERIFY(books.error().contains("missing"));
    }

    void prefsTakeThePythonReadersChoicesOnce() {
        QTemporaryDir dir;
        QVERIFY(write(dir.filePath("prefs.json"), R"({"readerFont": 22, "readerLineHeight": 1.6, "readerWidth": 2020, "pageMode": 1, "voice": {"model": "/v/cori.onnx"}})"));
        Prefs prefs(dir.filePath("songbook.conf"));
        prefs.adoptPython(dir.filePath("prefs.json"));
        QCOMPARE(prefs.value("reader/font").toInt(), 22);
        QCOMPARE(prefs.value("reader/lineHeight").toDouble(), 1.6);
        QCOMPARE(prefs.value("reader/width").toInt(), 2020);
        QVERIFY(prefs.value("reader/pageMode").toBool());
        QCOMPARE(prefs.value("voice/pythonModel").toString(), QString("/v/cori.onnx"));
        // The user's own later choice isn't overwritten by a second look.
        prefs.setValue("reader/font", 18);
        prefs.adoptPython(dir.filePath("prefs.json"));
        QCOMPARE(prefs.value("reader/font").toInt(), 18);
    }

    void sentencesSplitAsThePythonReaderDid() {
        QFile file(QFINDTESTDATA("fixtures/sentence_cases.json"));
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QJsonArray cases = QJsonDocument::fromJson(file.readAll()).object().value("cases").toArray();
        QVERIFY(cases.size() >= 16);
        for (const QJsonValue &c : cases)
            QCOMPARE(QJsonArray::fromStringList(ReadAloud::sentencesOf(c[0].toString())), c[1].toArray());
    }

    // Seconds of silence as a WAV file: an audiobook to follow without a sound.
    static void writeSilence(const QString &path, int seconds) {
        const quint32 rate = 8000, bytes = rate * 2 * seconds;
        QByteArray wav;
        QDataStream out(&wav, QIODevice::WriteOnly);
        out.setByteOrder(QDataStream::LittleEndian);
        out.writeRawData("RIFF", 4);
        out << quint32(36 + bytes);
        out.writeRawData("WAVEfmt ", 8);
        out << quint32(16) << quint16(1) << quint16(1) << rate << quint32(rate * 2) << quint16(2) << quint16(16);
        out.writeRawData("data", 4);
        out << bytes;
        wav.append(QByteArray(int(bytes), '\0'));
        QFile f(path);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(wav);
    }
    static void writeText(const QString &path, const QString &text) {
        QFile f(path);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(text.toUtf8());
    }

    void audiobookSubtitlesFindTheirSentences() {
        const QVector<Audiobooks::Cue> cues = Audiobooks::parseSrt(
            "1\r\n00:00:00,000 --> 00:00:01,000\r\n#1 Chapter: Title Translate to\r\n\r\n"
            "2\n00:00:01,000 --> 00:00:02,000\n<i>Title</i> line.\n\n"
            "3\n00:00:02,000 --> 00:00:06,000\nAlpha one is here.\nBeta two is there.\n\n"
            "4\n00:00:06,000 --> 00:00:07,000\nGamma three.\n\n"
            "5\n00:00:07,000 --> 00:00:08,000\nDelta four.\n\n"
            "6\n00:00:08,000 --> 00:00:09,500\nEpsilon five.\n");
        QCOMPARE(cues.size(), 6);
        QCOMPARE(cues.at(1).text, QString("Title line."));
        QCOMPARE(cues.at(2).text, QString("Alpha one is here. Beta two is there."));
        QCOMPARE(cues.at(5).end, 9500);
        QCOMPARE(Audiobooks::normalized("Wasn’t it — “Mr. X”?"), QString("wasn t it mr x"));

        const QVector<QStringList> chapters{{"Title line.", "Alpha one is here. Beta two is there.", "Gamma three."},
                                            {"Delta four.", "Epsilon five."}};
        const Audiobooks::Match m = Audiobooks::match(cues, chapters, "book.m4b");
        QCOMPARE(m.cues, 6);
        QCOMPARE(m.matched, 5);    // all but abogen's own announcement
        const auto place = [](const Audiobooks::Slice &s) { return QList<qint64>{s.start, s.end, s.block, s.sentence}; };
        QList<QList<qint64>> first;
        for (const auto &s : m.chapters.value(0))
            first << place(s);
        // The announcement is heard with the line after it; the paragraph of
        // two sentences gives each its share of the time.
        QCOMPARE(first, (QList<QList<qint64>>{{0, 2000, 0, 0}, {2000, 4000, 1, 0}, {4000, 6000, 1, 1}, {6000, 7000, 2, 0}}));
        QCOMPARE(m.chapters.value(1).size(), 2);
        QCOMPARE(place(m.chapters.value(1).at(1)), (QList<qint64>{8000, 9500, 1, 0}));
        QCOMPARE(m.chapters.value(1).at(0).file, QString("book.m4b"));

        // Another book's audio finds next to nothing here.
        const QVector<Audiobooks::Cue> other = Audiobooks::parseSrt(
            "1\n00:00:00,000 --> 00:00:01,000\nSomething else entirely is said here.\n\n"
            "2\n00:00:01,000 --> 00:00:02,000\nAnd nothing like this book.\n");
        QCOMPARE(Audiobooks::match(other, chapters, "other.m4b").matched, 0);
    }

    void audiobooksJoinTheirBookWhateverTheirName() {
        QTemporaryDir dir;
        QDir().mkpath(dir.filePath("music/Books"));
        Store store(dir.filePath("songbook.sqlite3"));
        QVERIFY(store.open());
        const QString folder = dir.filePath("music/Books");
        writeText(folder + "/A Long Road.txt",
                  "Chapter 1\n\nThe road began at the old mill by the river.\n\n"
                  "Chapter 2\n\nRain fell on the travellers all through the night.\n\nThey waited under the bridge until dawn.\n\n"
                  "Chapter 3\n\nThe city gates opened slowly in the morning light.\n");
        Books books(&store, dir.filePath("music"));
        QSignalSpy listed(&books, &Books::entriesChanged);
        books.scan();
        QTRY_VERIFY(books.entries().size() == 1);
        const QString id = books.entries().at(0).toMap().value("contentId").toString();
        QVERIFY(books.openBook(id));
        const int total = int(books.chapters().size());
        int second = -1;
        for (int c = 0; c < total && second < 0; ++c) {
            books.showChapter(c);
            if (books.blocks().join(' ').contains("Rain fell"))
                second = c;
        }
        QVERIFY(second > 0);

        // Volume two, in a file of any name; and an audiobook of another book.
        writeText(folder + "/vol2 final mix.srt",
                  "1\n00:00:00,000 --> 00:00:01,000\nChapter 2\n\n"
                  "2\n00:00:01,000 --> 00:00:03,000\nRain fell on the travellers all through the night.\n\n"
                  "3\n00:00:03,000 --> 00:00:04,000\nThey waited under the bridge until dawn.\n\n"
                  "4\n00:00:04,000 --> 00:00:06,000\nThe city gates opened slowly in the morning light.\n");
        writeSilence(folder + "/vol2 final mix.m4a", 1);
        writeText(folder + "/Other Book.srt",
                  "1\n00:00:00,000 --> 00:00:01,000\nA dragon slept beneath the mountain.\n\n"
                  "2\n00:00:01,000 --> 00:00:02,000\nNobody had seen it for a thousand years.\n\n"
                  "3\n00:00:02,000 --> 00:00:03,000\nThe road began at the old mill by the river.\n\n"
                  "4\n00:00:03,000 --> 00:00:04,000\nIts scales were the colour of old coins.\n");
        writeSilence(folder + "/Other Book.wav", 1);    // one line of four in the user's book: not its audiobook
        writeText(folder + "/no audio.srt", "1\n00:00:00,000 --> 00:00:01,000\nRain fell on the travellers all through the night.\n");
        QCOMPARE(Audiobooks::pairsIn(folder).size(), 2);

        Audiobooks audiobooks(store.path(), folder, dir.filePath("audiobooks.json"));
        audiobooks.scan();
        QTRY_VERIFY(!audiobooks.matching() && audiobooks.revision() == 1);
        QCOMPARE(audiobooks.coverage(id), (QVariantMap{{"chapters", 2}, {"total", total}}));
        QVERIFY(!audiobooks.hasChapter(id, second - 1));
        QVERIFY(audiobooks.hasChapter(id, second));
        QVERIFY(audiobooks.hasChapter(id, second + 1));
        const QVector<Audiobooks::Slice> slices = audiobooks.slices(id, second);
        QVERIFY(!slices.isEmpty());
        QCOMPARE(QFileInfo(slices.first().file).fileName(), QString("vol2 final mix.m4a"));
        QCOMPARE(slices.first().start, 0);    // its spoken heading comes with it

        // Kept: a second look reads what was matched, the same.
        QVERIFY(QFileInfo::exists(dir.filePath("audiobooks.json")));
        Audiobooks again(store.path(), folder, dir.filePath("audiobooks.json"));
        again.scan();
        QTRY_VERIFY(!again.matching() && again.revision() == 1);
        QCOMPARE(again.coverage(id), audiobooks.coverage(id));
        QCOMPARE(again.slices(id, second).size(), slices.size());
    }

    void onlyPublicAddressesAreOpened() {
        for (const char *closed : {"127.0.0.1", "10.1.2.3", "172.20.0.1", "192.168.1.10", "169.254.3.4", "100.64.0.1",
                                   "0.0.0.0", "224.0.0.1", "::1", "fe80::1", "fd12:3456::1", "::ffff:192.168.1.1",
                                   "::192.168.1.1", "64:ff9b::192.168.1.1", "64:ff9b:1::1", "2002:c0a8:101::1",
                                   "2001:0:4136:e378::1", "100::1", "fec0::1"})
            QVERIFY2(!StationCheck::isPublic(QHostAddress(QString(closed))), closed);
        for (const char *open : {"8.8.8.8", "1.1.1.1", "172.32.0.1", "2606:4700::1111", "::ffff:8.8.4.4", "64:ff9b::8.8.8.8"})
            QVERIFY2(StationCheck::isPublic(QHostAddress(QString(open))), open);

        // This computer is never opened: not even to see if it's a station.
        FakeStations stations;
        StationCheck check;
        StationCheck::Result got;
        bool done = false;
        check.probe("radio:here", stations.at("/fast"), [&](const StationCheck::Result &r) { got = r; done = true; });
        QTRY_VERIFY(done);
        QCOMPARE(got.speed, QString("dead"));
        QCOMPARE(got.why, QString("not on the public internet"));
        QCOMPARE(check.speedOf("radio:here"), QString("dead"));
        check.probe("", QUrl("file:///etc/passwd"), [&](const StationCheck::Result &r) { got = r; });
        QTRY_COMPARE(got.why, QString("not a web address"));
    }

    void stationsAreTriedAndTimed() {
        FakeStations stations;
        QTemporaryDir dir;
        StationCheck check(dir.filePath("stations.json"));
        check.allowLocal(true);
        check.setLimits(150, 300, 900);
        QHash<QString, StationCheck::Result> got;
        for (const char *path : {"/fast", "/icy", "/slow", "/moved", "/loop", "/page", "/list.pls", "/trickle", "/silent", "/gone"})
            check.probe(path, stations.at(path), [&got, path](const StationCheck::Result &r) { got.insert(path, r); });
        QTRY_VERIFY_WITH_TIMEOUT(got.size() == 10, 5000);
        QCOMPARE(got.value("/fast").speed, QString("fast"));
        QCOMPARE(got.value("/icy").speed, QString("fast"));        // old Shoutcast's answer is fine
        QCOMPARE(got.value("/slow").speed, QString("slow"));
        QCOMPARE(got.value("/moved").speed, QString("fast"));
        QCOMPARE(got.value("/moved").final, stations.at("/fast"));  // the player gets where it ended
        QCOMPARE(got.value("/loop").speed, QString("dead"));
        QCOMPARE(got.value("/page").why, QString("it's a web page"));
        QCOMPARE(got.value("/list.pls").why, QString("it's a playlist file, not a stream"));
        QCOMPARE(got.value("/trickle").speed, QString("slow"));    // some sound, too slowly
        QCOMPARE(got.value("/silent").speed, QString("dead"));
        QCOMPARE(got.value("/gone").why, QString("it answered 404"));

        // A list is ranked: fast, ok, untested, slow, dead; and kept.
        QCOMPARE(check.rank("/fast"), 0);
        QCOMPARE(check.rank("/never-tried"), 2);
        QVERIFY(check.rank("/slow") > check.rank("/never-tried"));
        QVERIFY(check.rank("/page") > check.rank("/slow"));
        QSignalSpy changed(&check, &StationCheck::changed);
        check.check({{"/fast", stations.at("/fast")}, {"new", stations.at("/icy")}});
        QTRY_COMPARE(changed.size(), 1);    // only the one not known yet
        QCOMPARE(check.speedOf("new"), QString("fast"));
        // Kept for the next run, so lists open already sorted.
        QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(dir.filePath("stations.json")), 5000);
        StationCheck again(dir.filePath("stations.json"));
        QCOMPARE(again.speedOf("new"), QString("fast"));
        QCOMPARE(again.resultOf("/moved").final, stations.at("/fast"));
        QCOMPARE(again.speedOf("/page"), QString("dead"));
    }

    void theBooksListSortsFiltersAndKeepsHisReading() {
        QTemporaryDir dir;
        const QString folder = dir.filePath("music/Books");
        QDir().mkpath(folder);
        const auto words = [](int n, const QString &word) {
            QStringList w;
            for (int i = 0; i < n; ++i)
                w << word;
            return w.join(' ') + '.';
        };
        // 230 words: a minute at the average pace. Gamma: two chapters of 6,000.
        writeText(folder + "/Alpha.txt", words(230, "alpha"));
        writeText(folder + "/Beta.txt", words(460, "beta"));
        QString gamma = "Chapter 1\n\n";
        for (int i = 0; i < 60; ++i)
            gamma += words(100, "gamma") + "\n\n";
        gamma += "Chapter 2\n\n";
        for (int i = 0; i < 60; ++i)
            gamma += words(100, "gamma") + "\n\n";
        writeText(folder + "/Gamma.txt", gamma);
        Store store(dir.filePath("songbook.sqlite3"));
        QVERIFY(store.open());
        Books books(&store, dir.filePath("music"));
        books.scan();
        const auto names = [&books] {
            QStringList out;
            for (const QVariant &v : books.entries())
                out << v.toMap().value("name").toString();
            return out;
        };
        const auto entry = [&books](const QString &name) {
            for (const QVariant &v : books.entries())
                if (v.toMap().value("name") == name)
                    return v.toMap();
            return QVariantMap();
        };
        QTRY_COMPARE(books.entries().size(), 3);
        // Each counted once; what's left at the average pace, until the user's own is known.
        QTRY_VERIFY(entry("Gamma").value("words").toInt() > 0);
        QCOMPARE(entry("Alpha").value("words").toInt(), 230);
        QCOMPARE(entry("Alpha").value("minutesLeft").toInt(), 1);
        QCOMPARE(entry("Beta").value("minutesLeft").toInt(), 2);
        QCOMPARE(books.stats().value("measured").toBool(), false);
        QVERIFY(QFileInfo::exists(dir.filePath("bookwords.json")));

        // Last read first: Beta opened and read in a little.
        const QString beta = entry("Beta").value("contentId").toString();
        QVERIFY(books.openBook(beta));
        books.savePlace(0, 0);
        books.closeBook();
        QCOMPARE(names().first(), QString("Beta"));
        books.cycleSort();
        QCOMPARE(books.sort(), QString("title"));
        QCOMPARE(names(), (QStringList{"Alpha", "Beta", "Gamma"}));
        books.cycleSort();
        QCOMPARE(books.sort(), QString("progress"));
        books.cycleSort();
        QCOMPARE(books.sort(), QString("recent"));
        books.setFilter(" gam ");
        QCOMPARE(names(), QStringList{"Gamma"});
        books.setFilter("");

        // Time read: today, this week, days in a row (a minute each).
        const QString gammaId = entry("Gamma").value("contentId").toString();
        QVERIFY(books.openBook(gammaId));
        books.savePlace(0, 0);
        books.savePlace(0, 30);    // a little on: read
        books.noteTime(90);
        QCOMPARE(books.stats().value("today").toInt(), 90);
        QCOMPARE(books.stats().value("week").toInt(), 90);
        QCOMPARE(books.stats().value("streak").toInt(), 1);
        books.savePlace(1, 59);    // near the end, picked: a jump, not reading
        books.noteTime(30);
        QSqlQuery q(store.db());
        QVERIFY(q.exec("SELECT words FROM reading_days"));
        QVERIFY(q.next());
        const int read = q.value(0).toInt();
        QVERIFY2(read > 2000 && read < 4000, qPrintable(QString::number(read)));    // half a chapter, not the jump too
        books.closeBook();
        const auto day = [](int back) { return QDate::currentDate().addDays(-back).toString(Qt::ISODate); };
        for (const auto &[back, seconds] : QList<QPair<int, int>>{{1, 300}, {2, 120}, {4, 600}})
            QVERIFY(q.exec(QString("INSERT INTO reading_days(day, content_id, seconds, words) VALUES('%1', '%2', %3, 0)")
                               .arg(day(back), beta).arg(seconds)));
        QVERIFY(q.exec(QString("INSERT INTO reading_days(day, content_id, seconds, words) VALUES('%1', '%2', 30, 0)").arg(day(3), beta)));
        books.reload();
        QCOMPARE(books.stats().value("streak").toInt(), 3);    // today, yesterday, the day before; day 3 too short

        // The user's pace, once there are ten minutes of it, sets what's left.
        QVERIFY(q.exec(QString("INSERT INTO reading_days(day, content_id, seconds, words) VALUES('%1', '%2', 600, 4600)").arg(day(5), gammaId)));
        books.reload();
        QVERIFY(books.stats().value("measured").toBool());
        const int pace = books.stats().value("pace").toInt();
        QVERIFY2(pace > 230, qPrintable(QString::number(pace)));
        QCOMPARE(entry("Beta").value("minutesLeft").toInt(), int(std::ceil(460.0 / pace)));

        // Listening (read aloud): its own time, its own words; the user's reading
        // pace is untouched by a narrator's slower one.
        QVERIFY(books.openBook(gammaId));
        books.savePlace(0, 0);
        books.savePlace(0, 20);    // gone on while it was read to the user
        books.noteTime(0, 600);
        books.closeBook();
        QCOMPARE(books.stats().value("todayListened").toInt(), 600);
        QCOMPARE(books.stats().value("today").toInt(), 120);    // the reading before, only
        QCOMPARE(books.stats().value("pace").toInt(), pace);
        QVERIFY(q.exec(QString("SELECT listen_words, listen_seconds FROM reading_days WHERE day = '%1' AND content_id = '%2'")
                           .arg(day(0), gammaId)));
        QVERIFY(q.next());
        QVERIFY(q.value(0).toInt() > 1000);
        QCOMPARE(q.value(1).toInt(), 600);
    }

    void genresAreFoundOnlineForHisSongs() {
        QCOMPARE(Genres::cleanTitle(QString::fromUtf8("Tide Marks (Official Video) [aB3x-Kd9QwE] | 4K ft. Someone")), QString("Tide Marks"));
        QCOMPARE(Genres::cleanTitle(QString::fromUtf8("lantern (slowed) (lyrics)")), QString("lantern"));
        QCOMPARE(Genres::cleanTitle(QString::fromUtf8("Blue Window \xef\xbd\x9c Arlo Penn \xef\xbd\x9c Full Video Song")), QString("Blue Window"));
        QCOMPARE(Genres::cleanTitle("Tide Tide  Official Lyrical Video  Ines Vale"), QString("Tide Tide Ines Vale"));
        QCOMPARE(Genres::cleanTitle(QString::fromUtf8("Road Without Rain \xef\xbc\x82Lonely is a road without rain\xef\xbc\x82")), QString("Road Without Rain"));
        QCOMPARE(Genres::cleanTitle("Senorita Letra"), QString("Senorita"));
        // A YouTube channel isn't the artist; "Artist - Song" says both.
        QCOMPARE(Genres::songOf("Omar Finch - Drift Drift", "SonyMusicVEVO"), qMakePair(QString("Drift Drift"), QString("Omar Finch")));
        QCOMPARE(Genres::songOf("Paperboat", "Mira Sol"), qMakePair(QString("Paperboat"), QString("Mira Sol")));
        QVERIFY(Genres::sameSong("Paper Kite (Lyrics)", "The Fables", "Paper Kite", "The Fables"));
        QVERIFY(!Genres::sameSong("UNDER THE OLD STREET LAMPS", "", "Under The Old Street Lamps", "Arlo Penn"));    // no artist: not taken
        QVERIFY(Genres::sameSong("Grey Harbor", "Stay Out", "Stay Out", "Grey Harbor"));          // a file named the other way round
        QVERIFY(!Genres::sameSong("Tide Marks", "Night Ferry", "Tide Marks (Remix) Club Mix Extended", "Night Ferry"));
        QVERIFY(!Genres::sameSong("Drift Drift", "Nico Vale", "Something Else Entirely", "Nico Vale"));
        // Real cases: anyone's "Imagine", another artist's "Not Enough".
        QVERIFY(!Genres::sameSong("imagine", "", "Imagine", "John Lennon"));
        QVERIFY(!Genres::sameSong("Not Enough", "Marlo", "Not Enough", "Some Rock Band"));
        QVERIFY(Genres::sameSong("Not Enough", "Marlo", "Not Enough", "Marlo & Sam Reed"));

        QTemporaryDir dir;
        QDir().mkpath(dir.filePath("music"));
        Store store(dir.filePath("songbook.sqlite3"));
        QVERIFY(store.open());
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        const auto song = [&](const QString &id, const QString &title, const QString &artist, const QString &file) {
            writeText(dir.filePath("music/" + file), "x");
            QSqlQuery q(store.db());
            q.prepare("INSERT INTO items(content_id, type_id, source_id, title, creator, metadata_json, created_at_ms, updated_at_ms) "
                      "VALUES(?, 'audio.track', 'local', ?, ?, '{}', ?, ?)");
            for (const QVariant &v : QVariantList{id, title, artist, now, now})
                q.addBindValue(v);
            QVERIFY(q.exec());
            q.prepare("INSERT INTO assets(asset_id, content_id, source_id, locator, locator_kind, added_at_ms, last_seen_at_ms) "
                      "VALUES(?, ?, 'local', ?, 'file', ?, ?)");
            for (const QVariant &v : QVariantList{id + "-a", id, Store::locator(dir.filePath("music/" + file)), now, now})
                q.addBindValue(v);
            QVERIFY(q.exec());
        };
        song("sha256:a", "PAPERBOAT (Official Video)", "Mira Sol", "Mira Sol - PAPERBOAT.mp3");
        song("sha256:b", "Totally Different", "Nobody", "Nobody - Totally Different.mp3");
        song("sha256:c", "nightmares", "", "nightmares.mp3");    // no artist: never sent
        FakeApi api;
        api.body = QJsonDocument(QJsonObject{{"results", QJsonArray{
            QJsonObject{{"trackName", "Paperboat"}, {"artistName", "Mira Sol"}, {"primaryGenreName", "Indie Pop"}}}}}).toJson();
        Genres genres(&store, api.address() + "/search", "IT");
        genres.setPause(0);
        QVERIFY(!genres.enabled());    // nothing is sent until switched on
        genres.setEnabled(true);
        QSignalSpy found(&genres, &Genres::found);
        genres.start();
        QCOMPARE(genres.total(), 2);
        QTRY_VERIFY(!genres.running());
        QCOMPARE(genres.done(), 2);
        QCOMPARE(found.size(), 1);
        // Asked by its title (cleaned) and artist, in the user's own country's store.
        QVERIFY(api.asked.filter("term=PAPERBOAT%20Mira%20Sol").size() == 1);
        QVERIFY(api.asked.filter("country=IT").size() == 2);
        QSqlQuery q(store.db());
        QVERIFY(q.exec("SELECT content_id, json_extract(metadata_json, '$.genre'), json_extract(metadata_json, '$.genreTried') "
                       "FROM items ORDER BY content_id"));
        QVERIFY(q.next());
        QCOMPARE(q.value(1).toString(), QString("Indie Pop"));
        QVERIFY(q.next());
        QVERIFY(q.value(1).isNull());           // not that song: no genre given
        QVERIFY(q.value(2).toLongLong() > 0);   // tried, and left for 30 days
        // Nothing left to ask for now.
        genres.start();
        QCOMPARE(genres.total(), 0);
        QCOMPARE(int(api.asked.size()), 2);

        // Search finds it by genre ("indie pop" is an "indie").
        Search search(&store, dir.filePath("music"));
        search.setQuery("genre:indie");
        QTRY_COMPARE(search.results().size(), 1);
        QVERIFY(search.results().at(0).toMap().value("path").toString().endsWith("PAPERBOAT.mp3"));

        // No network at all: three failures in a row, and the round stops
        // (it starts again when the user's library is next read).
        QVERIFY(q.exec("UPDATE items SET metadata_json = '{}'"));
        Genres offline(&store, "http://127.0.0.1:9/search", "IT");
        offline.setPause(0);
        offline.setEnabled(true);
        offline.setRest(10);
        offline.start();
        QTRY_VERIFY_WITH_TIMEOUT(!offline.running(), 5000);
        QVERIFY(q.exec("SELECT COUNT(*) FROM items WHERE json_extract(metadata_json, '$.genreTried') IS NOT NULL") && q.next());
        QCOMPARE(q.value(0).toInt(), 0);    // not marked tried: they were never asked

        // Off: nothing is sent.
        QVERIFY(q.exec("UPDATE items SET metadata_json = '{}'"));
        genres.setEnabled(false);
        genres.start();
        QCOMPARE(genres.total(), 0);
        QCOMPARE(int(api.asked.size()), 2);
    }

    void lastfmTagsJoinApplesGenres() {
        // Kept: the tags many listeners gave, not noise or the artist's name.
        const QByteArray topTags = QJsonDocument(QJsonObject{{"toptags", QJsonObject{{"tag", QJsonArray{
            QJsonObject{{"name", "Indie"}, {"count", 100}}, QJsonObject{{"name", "seen live"}, {"count", 90}},
            QJsonObject{{"name", "Mira Sol"}, {"count", 50}}, QJsonObject{{"name", "chill"}, {"count", 40}},
            QJsonObject{{"name", "my favourites"}, {"count", 30}}, QJsonObject{{"name", "rare"}, {"count", 5}}}}}}}).toJson();
        QCOMPARE(Genres::goodTags(topTags, "Mira Sol"), (QStringList{"indie", "chill"}));

        QTemporaryDir dir;
        QDir().mkpath(dir.filePath("music"));
        Store store(dir.filePath("songbook.sqlite3"));
        QVERIFY(store.open());
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        const auto song = [&](const QString &id, const QString &title, const QString &artist, const QString &file) {
            writeText(dir.filePath("music/" + file), "x");
            QSqlQuery q(store.db());
            q.prepare("INSERT INTO items(content_id, type_id, source_id, title, creator, metadata_json, created_at_ms, updated_at_ms) "
                      "VALUES(?, 'audio.track', 'local', ?, ?, '{}', ?, ?)");
            for (const QVariant &v : QVariantList{id, title, artist, now, now})
                q.addBindValue(v);
            QVERIFY(q.exec());
            q.prepare("INSERT INTO assets(asset_id, content_id, source_id, locator, locator_kind, added_at_ms, last_seen_at_ms) "
                      "VALUES(?, ?, 'local', ?, 'file', ?, ?)");
            for (const QVariant &v : QVariantList{id + "-a", id, Store::locator(dir.filePath("music/" + file)), now, now})
                q.addBindValue(v);
            QVERIFY(q.exec());
        };
        song("sha256:a", "PAPERBOAT (Official Video)", "Mira Sol", "a.mp3");
        song("sha256:b", "Grey Harbor", "Stay Out", "b.mp3");    // named the other way round
        FakeApi apple, lastfm;
        apple.reply = [](const QString &line) {
            return line.contains("PAPERBOAT") ? QJsonDocument(QJsonObject{{"results", QJsonArray{QJsonObject{
                       {"trackName", "Paperboat"}, {"artistName", "Mira Sol"}, {"primaryGenreName", "Indie Pop"}}}}}).toJson()
                                               : QByteArray("{\"results\": []}");
        };
        lastfm.reply = [&topTags](const QString &line) {
            if (line.contains("artist=Mira%20Sol") && line.contains("track=Paperboat"))
                return topTags;
            if (line.contains("artist=Grey%20Harbor") && line.contains("track=Stay%20Out"))
                return QJsonDocument(QJsonObject{{"toptags", QJsonObject{{"tag", QJsonArray{
                    QJsonObject{{"name", "lofi"}, {"count", 100}}}}}}}).toJson();
            return QByteArray("{\"error\": 6, \"message\": \"Track not found\"}");
        };
        Genres genres(&store, apple.address() + "/search", "IT", nullptr, lastfm.address() + "/2.0/");
        genres.setPause(0);
        genres.setEnabled(false);       // the key first, then the round
        genres.setLastfmKey("k123");
        genres.setEnabled(true);
        QTRY_VERIFY(!genres.running());
        QCOMPARE(genres.done(), 2);
        QSqlQuery q(store.db());
        QVERIFY(q.exec("SELECT json_extract(metadata_json, '$.genre'), json_extract(metadata_json, '$.tags') FROM items ORDER BY content_id"));
        QVERIFY(q.next());
        QCOMPARE(q.value(0).toString(), QString("Indie Pop"));
        QCOMPARE(q.value(1).toString(), QString("indie, chill"));    // asked as Apple names it
        QVERIFY(q.next());
        QVERIFY(q.value(0).isNull());                               // Apple doesn't know it
        QCOMPARE(q.value(1).toString(), QString("lofi"));           // Last.fm does, the other way round
        QVERIFY(lastfm.asked.filter("api_key=k123").size() >= 3);

        // Search finds by either.
        Search search(&store, dir.filePath("music"));
        search.setQuery("genre:lofi");
        QTRY_COMPARE(search.results().size(), 1);
        QVERIFY(search.results().at(0).toMap().value("path").toString().endsWith("b.mp3"));
        search.setQuery("genre:chill");
        QTRY_COMPARE(search.results().size(), 1);

        // A key Last.fm refuses: said, and Apple goes on alone.
        QVERIFY(q.exec("UPDATE items SET metadata_json = '{}'"));
        lastfm.reply = [](const QString &) { return QByteArray("{\"error\": 10, \"message\": \"Invalid API key\"}"); };
        Genres refused(&store, apple.address() + "/search", "IT", nullptr, lastfm.address() + "/2.0/");
        refused.setPause(0);
        refused.setEnabled(false);
        refused.setLastfmKey("wrong");
        refused.setEnabled(true);
        QTRY_VERIFY(!refused.running());
        QCOMPARE(refused.lastfmError(), QString("Last.fm didn't take the key: Invalid API key"));
        QVERIFY(q.exec("SELECT json_extract(metadata_json, '$.genre') FROM items WHERE content_id = 'sha256:a'") && q.next());
        QCOMPARE(q.value(0).toString(), QString("Indie Pop"));
    }

    // A Spotify embed page as Spotify writes it: its data in __NEXT_DATA__.
    static QString spotifyPage(int songs, bool episode = false) {
        QJsonArray tracks;
        for (int i = 0; i < songs; ++i)
            tracks << QJsonObject{{"uri", QString("spotify:track:%1").arg(QString::number(i).rightJustified(22, 'A'))},
                                  {"title", QString("Song %1").arg(i)}, {"subtitle", "Artist One, Artist Two"}, {"duration", 201000}};
        if (episode)
            tracks << QJsonObject{{"uri", "spotify:episode:x"}, {"title", "A Podcast"}, {"entityType", "episode"}};
        const QJsonObject data{{"props", QJsonObject{{"pageProps", QJsonObject{{"state", QJsonObject{{"data", QJsonObject{
            {"entity", QJsonObject{{"name", "Late Night"}, {"trackList", tracks}}}}}}}}}}}};
        return "<html><script id=\"__NEXT_DATA__\" type=\"application/json\">"
               + QString::fromUtf8(QJsonDocument(data).toJson(QJsonDocument::Compact)) + "</script></html>";
    }

    void playlistPagesAreRead() {
        QString why;
        // Spotify: its songs, a podcast left out; a playlist of 100 is said to be cut.
        QVariantMap list = Readers::spotifyEmbed(spotifyPage(2, true), "playlist", &why);
        QCOMPARE(list.value("title").toString(), QString("Late Night"));
        QCOMPARE(list.value("songs").toList().size(), 2);
        const QVariantMap first = list.value("songs").toList().at(0).toMap();
        QCOMPARE(first.value("title").toString(), QString("Song 0"));
        QCOMPARE(first.value("artist").toString(), QString("Artist One, Artist Two"));
        QVERIFY(first.value("link").toString().startsWith("https://open.spotify.com/track/"));
        QVERIFY(!list.contains("note"));
        QVERIFY(Readers::spotifyEmbed(spotifyPage(100), "playlist", &why).contains("note"));
        // One song's page.
        const QJsonObject track{{"type", "track"}, {"name", "Paperboat"}, {"id", "4u7EnebtmKWzUH433cf5Qv"},
                                {"duration", 180000}, {"artists", QJsonArray{QJsonObject{{"name", "Mira Sol"}}}}};
        list = Readers::spotifyEmbed("<script id=\"__NEXT_DATA__\" type=\"application/json\">"
                                         + QString::fromUtf8(QJsonDocument(QJsonObject{{"x", track}}).toJson()) + "</script>",
                                     "track", &why);
        QCOMPARE(list.value("songs").toList().at(0).toMap().value("artist").toString(), QString("Mira Sol"));
        // A page that has changed: said so.
        QVERIFY(Readers::spotifyEmbed("<html>nothing</html>", "playlist", &why).isEmpty());
        QVERIFY(why.contains("Spotify's page has changed"));

        // Apple Music: songs in its server data, each once (the page repeats them).
        const QJsonObject song1{{"title", "Paper Plane"}, {"artistName", "Ines Vale"}, {"albumName", "Harbor Lights"}, {"duration", 240000},
                                {"contentDescriptor", QJsonObject{{"kind", "song"}, {"url", "https://music.apple.com/it/song/1"}}}};
        const QJsonObject data{{"header", QJsonObject{{"title", "Today's Hits"}, {"kind", "playlist"}}},
                               {"items", QJsonArray{song1, song1,
                                   QJsonObject{{"title", "Other"}, {"artistName", "Someone"},
                                               {"contentDescriptor", QJsonObject{{"kind", "song"}, {"url", "https://music.apple.com/it/song/2"}}}}}}};
        list = Readers::applePage("<script type=\"application/json\" id=\"serialized-server-data\">"
                                      + QString::fromUtf8(QJsonDocument(data).toJson()) + "</script>", &why);
        QCOMPARE(list.value("title").toString(), QString("Today's Hits"));
        QCOMPARE(list.value("songs").toList().size(), 2);
        QCOMPARE(list.value("songs").toList().at(0).toMap().value("album").toString(), QString("Harbor Lights"));

        // Deezer's tracks; Bandcamp's album; a ListenBrainz playlist.
        const QVariantList deezer = Readers::deezerTracks(QJsonArray{QJsonObject{{"title", "Drift Drift"}, {"duration", 200},
            {"artist", QJsonObject{{"name", "Nico Vale"}}}, {"album", QJsonObject{{"title", "Side Roads"}}}}});
        QCOMPARE(deezer.at(0).toMap().value("artist").toString(), QString("Nico Vale"));
        const QString tralbum = QString::fromUtf8(QJsonDocument(QJsonObject{{"artist", "Band"}, {"url", "https://band.bandcamp.com/album/a"},
            {"current", QJsonObject{{"title", "Album A"}}},
            {"trackinfo", QJsonArray{QJsonObject{{"title", "One & Two"}, {"duration", 99.5}, {"title_link", "/track/one"}}}}}).toJson(QJsonDocument::Compact))
            .replace("&", "&amp;").replace("\"", "&quot;");
        list = Readers::bandcampPage("<div data-tralbum=\"" + tralbum + "\"></div>", &why);
        QCOMPARE(list.value("title").toString(), QString("Album A"));
        QCOMPARE(list.value("songs").toList().at(0).toMap().value("title").toString(), QString("One & Two"));
        QCOMPARE(list.value("songs").toList().at(0).toMap().value("link").toString(), QString("https://band.bandcamp.com/track/one"));
        list = Readers::listenbrainzPlaylist(QJsonObject{{"playlist", QJsonObject{{"title", "Weekly"}, {"track", QJsonArray{
            QJsonObject{{"title", "Song"}, {"creator", "Artist"}, {"identifier", QJsonArray{"https://musicbrainz.org/recording/x"}}}}}}}}, &why);
        QCOMPARE(list.value("title").toString(), QString("Weekly"));
        QCOMPARE(list.value("songs").toList().size(), 1);
    }

    void playlistLinksAreImported() {
        QTemporaryDir dir;
        QDir().mkpath(dir.filePath("music"));
        Store store(dir.filePath("songbook.sqlite3"));
        QVERIFY(store.open());
        FakeApi web;
        const QString spotify = spotifyPage(3);
        web.reply = [&spotify](const QString &line) -> QByteArray {
            const QString path = line.section(' ', 1, 1);
            if (path == "/embed/playlist/37i9dQZF1DXcBWIGoYBM5M")
                return spotify.toUtf8();
            if (path == "/aBcD")    // spotify.link's short link
                return "REDIRECT https://open.spotify.com/playlist/37i9dQZF1DXcBWIGoYBM5M?si=x";
            QJsonArray tracks;
            const auto some = [&tracks](int from, int n) {
                for (int i = from; i < from + n; ++i)
                    tracks << QJsonObject{{"title", QString("Deezer %1").arg(i)}, {"artist", QJsonObject{{"name", "D"}}}};
            };
            if (path == "/playlist/908622995") {
                some(0, 100);
                return QJsonDocument(QJsonObject{{"title", "Deezer Mix"}, {"nb_tracks", 150}, {"tracks", QJsonObject{{"data", tracks}}}}).toJson();
            }
            if (path.startsWith("/playlist/908622995/tracks?index=100")) {
                some(100, 50);
                return QJsonDocument(QJsonObject{{"data", tracks}}).toJson();
            }
            return "{}";
        };
        Imports imports(&store, dir.filePath("music"), QFINDTESTDATA("fixtures/fake-yt-dlp"));
        imports.setFindOnline(true);
        imports.setFetchBase(web.address());
        QSignalSpy imported(&imports, &Imports::imported);
        QSignalSpy failed(&imports, &Imports::failed);
        imports.importAny("https://open.spotify.com/playlist/37i9dQZF1DXcBWIGoYBM5M?si=abc");
        QTRY_COMPARE(imported.size(), 1);
        QCOMPARE(imported.at(0).at(1).toString(), QString("Late Night"));
        QCOMPARE(imported.at(0).at(2).toInt(), 3);
        // A short link: followed to its playlist.
        imports.importAny("https://spotify.link/aBcD");
        QTRY_COMPARE(imported.size(), 2);
        QCOMPARE(imported.at(1).at(2).toInt(), 3);
        // Deezer: a playlist of 150, its songs asked for 100 at a time.
        imports.importAny("https://www.deezer.com/en/playlist/908622995");
        QTRY_COMPARE(imported.size(), 3);
        QCOMPARE(imported.at(2).at(1).toString(), QString("Deezer Mix"));
        QCOMPARE(imported.at(2).at(2).toInt(), 150);
        QCOMPARE(failed.size(), 0);
        // A link from elsewhere: said which kinds are read.
        imports.importAny("https://example.com/my-list");
        QTRY_COMPARE(failed.size(), 1);
        QVERIFY(failed.at(0).at(0).toString().contains("Spotify, Apple Music, Deezer"));
    }

    void lyricsFollowTheSong() {
        // Timed lines: a line may carry two times; in time order.
        const QVariantList lines = Lyrics::parseSynced("[00:20.00] second\n[00:05.50][01:00.00] first and again\n[00:30.00]\nnot timed");
        QCOMPARE(lines.size(), 4);
        QCOMPARE(lines.at(0).toMap().value("ms").toLongLong(), 5500);
        QCOMPARE(lines.at(0).toMap().value("text").toString(), QString("first and again"));
        QCOMPARE(lines.at(2).toMap().value("text").toString(), QString());    // a pause
        QCOMPARE(lines.at(3).toMap().value("ms").toLongLong(), 60000);

        QTemporaryDir dir;
        Store store(dir.filePath("songbook.sqlite3"));
        QVERIFY(store.open());
        store.upsertOnline("yt:paperboat", "PAPERBOAT (Official Video)", "Mira Sol", 207000);
        store.upsertOnline("yt:drift", "Drift Drift", "Nico Vale", 200000);
        store.upsertOnline("yt:noartist", "Under The Old Street Lamps", "", 300000);
        store.upsertOnline("yt:swapped", "Dana Moss", "Lamplight", 212000);    // the file named it the other way round
        FakeApi api;
        const QJsonObject paperboat{{"trackName", "Paperboat"}, {"artistName", "Mira Sol"}, {"duration", 207.0},
                                     {"plainLyrics", "hole se\ndheeme se"}, {"syncedLyrics", "[00:14.86] hole se\n[00:21.60] dheeme se"}};
        api.reply = [&](const QString &line) -> QByteArray {
            if (line.contains("/api/get") && line.contains("track_name=PAPERBOAT"))
                return QJsonDocument(paperboat).toJson();
            if (line.contains("/api/get") && line.contains("track_name=Drift"))    // another artist's song of that name
                return QJsonDocument(QJsonObject{{"trackName", "Drift Drift"}, {"artistName", "Omar Finch"}, {"plainLyrics", "wrong"}}).toJson();
            if (line.contains("/api/search") && line.contains("track_name=Drift"))
                return QJsonDocument(QJsonArray{
                    QJsonObject{{"trackName", "Drift Drift"}, {"artistName", "Omar Finch"}, {"plainLyrics", "wrong"}},
                    QJsonObject{{"trackName", "Drift Drift"}, {"artistName", "Nico Vale"}, {"duration", 199.0}, {"plainLyrics", "right"}},
                    QJsonObject{{"trackName", "Drift Drift"}, {"artistName", "Nico Vale"}, {"duration", 201.0},
                                {"plainLyrics", "right"}, {"syncedLyrics", "[00:01.00] right"}}}).toJson();
            if (line.contains("/api/search") && line.contains("track_name=Lamplight") && line.contains("artist_name=Dana"))
                return QJsonDocument(QJsonArray{QJsonObject{{"trackName", "Lamplight"}, {"artistName", "Dana Moss"},
                                                            {"duration", 212.0}, {"plainLyrics", "telling myself"}}}).toJson();
            if (line.contains("track_name=Under"))
                return QJsonDocument(QJsonArray{QJsonObject{{"trackName", "Under The Old Street Lamps"}, {"artistName", "Arlo Penn"},
                                                            {"duration", 301.0}, {"plainLyrics", "under the"}}}).toJson();
            return "[]";
        };
        Lyrics words(&store, dir.filePath("lyrics.json"), api.address() + "/api");
        words.find("yt:paperboat", "shown", 207000);
        QVERIFY(words.loading());
        QTRY_VERIFY(!words.loading());
        QCOMPARE(words.song(), QString("Mira Sol - PAPERBOAT"));
        QCOMPARE(words.lines().size(), 2);
        QCOMPARE(words.lineAt(10000), -1);
        QCOMPARE(words.lineAt(15000), 0);
        QCOMPARE(words.lineAt(30000), 1);
        QVERIFY(api.asked.filter("artist_name=Mira%20Sol").size() == 1);
        QVERIFY(api.asked.filter("duration=207").size() == 1);
        // Kept: not asked again, now or next time.
        const int asks = int(api.asked.size());
        Lyrics later(&store, dir.filePath("lyrics.json"), api.address() + "/api");
        later.find("yt:paperboat", "shown", 207000);
        QVERIFY(!later.loading());
        QCOMPARE(later.lines().size(), 2);
        QCOMPARE(int(api.asked.size()), asks);

        // Another artist's song of that name: passed over; searched, the user's
        // own found, the timed one first.
        words.find("yt:drift", "shown", 200000);
        QTRY_VERIFY(!words.loading());
        QCOMPARE(words.plain(), QString("right"));
        QCOMPARE(words.lines().size(), 1);
        // Named the other way round in its file: asked again, the right way.
        words.find("yt:swapped", "shown", 212000);
        QTRY_VERIFY(!words.loading());
        QCOMPARE(words.plain(), QString("telling myself"));
        // No artist: only by its very length.
        words.find("yt:noartist", "shown", 300000);
        QTRY_VERIFY(!words.loading());
        QCOMPARE(words.plain(), QString("under the"));
        Lyrics fresh(&store, QString(), api.address() + "/api");
        fresh.find("yt:noartist", "shown", 0);    // its length not known: not taken
        QTRY_VERIFY(!fresh.loading());
        QCOMPARE(fresh.error(), QString("No lyrics found for it"));

        // A station: its song's words shown, not followed.
        words.find("radio:x", "Station", 0, "Mira Sol - PAPERBOAT");
        QVERIFY(!words.loading());
        QCOMPARE(words.lines().size(), 0);
        QCOMPARE(words.plain(), QString("hole se\ndheeme se"));
        words.find("radio:x", "Station", 0, "");
        QCOMPARE(words.error(), QString("This station doesn't say what it plays"));
        // Off: nothing is sent.
        words.setEnabled(false);
        const int before = int(api.asked.size());
        words.find("yt:other", "Some Artist - Some Song", 100000);
        QCOMPARE(words.error(), QString("Lyrics are off (Settings)"));
        QCOMPARE(int(api.asked.size()), before);
    }

    void wordMeaningsAreLookedUpAndKept() {
        QTemporaryDir dir;
        FakeApi api;
        api.bodies.insert("/api/v2/entries/en/serene", QJsonDocument(QJsonArray{
            QJsonObject{{"word", "serene"}, {"phonetic", "/s\u0259\u02c8\u0279i\u02d0n/"},
                        {"meanings", QJsonArray{
                            QJsonObject{{"partOfSpeech", "adjective"}, {"definitions", QJsonArray{
                                QJsonObject{{"definition", "Peaceful, calm, unruffled."}, {"example", "She looked serene."}}}}},
                            QJsonObject{{"partOfSpeech", "noun"}, {"definitions", QJsonArray{
                                QJsonObject{{"definition", "Serenity; calmness."}}}}}}}},
            QJsonObject{{"word", "serene"}, {"meanings", QJsonArray{
                QJsonObject{{"partOfSpeech", "adjective"}, {"definitions", QJsonArray{
                    QJsonObject{{"definition", "Clear, without clouds."}}}}}}}}}).toJson());
        api.body = QJsonDocument(QJsonObject{{"title", "No Definitions Found"}}).toJson();
        const QString cache = dir.filePath("meanings.json");
        Dictionary words(cache, api.address() + "/api/v2/entries/en/");

        QCOMPARE(Dictionary::clean(QString::fromUtf8("\xe2\x80\x9cSerene,\xe2\x80\x9d")), QString("serene"));
        QCOMPARE(Dictionary::clean(QString::fromUtf8("Wasn\xe2\x80\x99t.")), QString("wasn't"));
        QCOMPARE(Dictionary::clean("..."), QString());

        words.lookUp("Serene.");
        QVERIFY(words.loading());
        QTRY_VERIFY(!words.loading());
        QCOMPARE(words.word(), QString("serene"));
        QCOMPARE(words.error(), QString());
        QCOMPARE(words.phonetic(), QString::fromUtf8("/s\xc9\x99\xcb\x88\xc9\xb9i\xcb\x90n/"));
        // A part of speech once, its definitions from every entry together.
        QCOMPARE(words.meanings().size(), 2);
        const QVariantMap adjective = words.meanings().at(0).toMap();
        QCOMPARE(adjective.value("part").toString(), QString("adjective"));
        QCOMPARE(adjective.value("definitions").toList().size(), 2);
        QCOMPARE(adjective.value("definitions").toList().at(0).toMap().value("example").toString(), QString("She looked serene."));

        // Kept: not asked again, now or next time.
        const int asks = int(api.asked.size());
        words.lookUp("serene");
        QVERIFY(!words.loading());
        QCOMPARE(int(api.asked.size()), asks);
        Dictionary later(cache, api.address() + "/api/v2/entries/en/");
        later.lookUp("SERENE");
        QCOMPARE(later.meanings().size(), 2);
        QCOMPARE(int(api.asked.size()), asks);

        // A word it doesn't know; turned off, nothing is sent; no answer at all.
        words.lookUp("zzqxv");
        QTRY_VERIFY(!words.loading());
        QCOMPARE(words.error(), QString("Not in the dictionary"));
        words.setEnabled(false);
        words.lookUp("other");
        QCOMPARE(words.error(), QString("Word meanings are off (Settings)"));
        QCOMPARE(int(api.asked.size()), asks + 1);
        Dictionary away(QString(), "http://127.0.0.1:9/");
        away.lookUp("calm");
        QTRY_VERIFY_WITH_TIMEOUT(!away.loading(), 12000);
        QVERIFY(away.error().startsWith("Couldn't reach the dictionary"));

        // The offline dictionary: downloaded when asked, checked, read, deleted.
        {
            const QString from = dir.filePath("wn-src");
            QDir().mkpath(from + "/oewn");
            const auto file = [&](const QString &name, const QByteArray &body) {
                QFile f(from + "/oewn/" + name);
                if (f.open(QIODevice::WriteOnly))
                    f.write(body);
            };
            const QByteArray first = "00000000 30 v 01 run 0 000 | move fast on foot; \"Don't run in the hall\"  \n";
            file("data.verb", first);
            file("index.verb", "run v 2 0 2 2 00000000 00000000  \n");
            file("verb.exc", "ran run\n");
            file("data.noun", "00000000 05 n 01 box 0 000 | a container  \n");
            file("index.noun", "box n 1 0 1 1 00000000  \nrun n 1 0 1 1 00000000  \n");
            QCOMPARE(QProcess::execute("bsdtar", {"-a", "-cf", from + ".zip", "-C", from, "oewn"}), 0);
            QFile packed(from + ".zip");
            QVERIFY(packed.open(QIODevice::ReadOnly));
            const QByteArray zip = packed.readAll();
            api.bodies.insert("/wn.zip", zip);
            Dictionary own(dir.filePath("own/meanings.json"), "http://127.0.0.1:9/");
            own.setSource("offline");
            own.setOfflinePiece(api.address() + "/wn.zip", QByteArray(64, '0'), zip.size());
            QVERIFY(!own.offlineInstalled());
            own.downloadOffline();
            QTRY_COMPARE(own.downloading(), -1);
            QVERIFY(!own.offlineInstalled() && !own.downloadError().isEmpty());
            own.setOfflinePiece(api.address() + "/wn.zip", QCryptographicHash::hash(zip, QCryptographicHash::Sha256).toHex(), zip.size());
            own.downloadOffline();
            QTRY_COMPARE_WITH_TIMEOUT(own.downloading(), -1, 20000);
            QVERIFY(own.offlineInstalled() && own.downloadError().isEmpty());
            own.lookUp("Ran.");
            QCOMPARE(own.meanings().size(), 1);
            const QVariantMap verb = own.meanings().at(0).toMap();
            QCOMPARE(verb.value("part").toString(), QString::fromUtf8("verb \xc2\xb7 run"));
            const QVariantMap d = verb.value("definitions").toList().at(0).toMap();
            QCOMPARE(d.value("text").toString(), QString("move fast on foot"));
            QCOMPARE(d.value("example").toString(), QString("Don't run in the hall"));
            own.lookUp("run");    // the noun has one meaning, the verb two: the verb first
            QCOMPARE(own.meanings().size(), 2);
            QCOMPARE(own.meanings().at(0).toMap().value("part").toString(), QString("verb"));
            own.lookUp("boxes");
            QCOMPARE(own.meanings().at(0).toMap().value("part").toString(), QString::fromUtf8("noun \xc2\xb7 box"));
            own.removeOffline();
            QVERIFY(!own.offlineInstalled());
        }

        // The word under the pointer in a paragraph, as a Text item lays it out.
        QFont font = QGuiApplication::font();
        font.setPixelSize(20);
        const QFontMetricsF fm(font);
        const QString text = "The quick brown fox jumps";
        QCOMPARE(Dictionary::wordAt(text, 2000, 20, 1.5, fm.horizontalAdvance("The qu"), 5), QString("quick"));
        QCOMPARE(Dictionary::wordAt(text, 2000, 20, 1.5, fm.horizontalAdvance("The quick") + fm.horizontalAdvance(" ") / 2, 5), QString());
        // Wrapped: "fox" begins the second line.
        const qreal narrow = fm.horizontalAdvance("The quick brown ") + 1;
        QCOMPARE(Dictionary::wordAt(text, narrow, 20, 1.5, fm.horizontalAdvance("f"), fm.height() * 1.5 + 3), QString("fox"));
    }

    void anAudiobookWithNoBookIsReadFromItsSubtitles() {
        // abogen's chapter lines start chapters; a bold heading names them.
        const QString lonely =
            "1\n00:00:00,000 --> 00:00:01,000\nVolume 1\n\n"
            "2\n00:00:01,000 --> 00:00:01,500\n#1 Chapter 1: The Start Translate\n\n"
            "2\n00:00:01,500 --> 00:00:02,000\nto\n\n"
            "3\n00:00:02,000 --> 00:00:03,000\n**Chapter 1: The Start**\n\n"
            "4\n00:00:03,000 --> 00:00:05,000\nThe wind blew across the empty field all morning.\n\n"
            "5\n00:00:05,000 --> 00:00:06,000\n#2 Chapter 2: The End\n\n"
            "6\n00:00:06,000 --> 00:00:08,000\nNight came and the lamps were lit one by one.\n";
        const auto chapters = Audiobooks::srtChapters(Audiobooks::parseSrt(lonely));
        QCOMPARE(chapters.size(), 3);
        QCOMPARE(chapters.at(0).first, QString("Volume 1"));
        QCOMPARE(chapters.at(1).first, QString("Chapter 1: The Start"));
        QCOMPARE(chapters.at(1).second, (QStringList{"Chapter 1: The Start Translate", "to", "Chapter 1: The Start",
                                                     "The wind blew across the empty field all morning."}));
        QCOMPARE(chapters.at(2).first, QString("Chapter 2: The End"));
        // Without them: parts of a quarter of an hour.
        const auto parts = Audiobooks::srtChapters(Audiobooks::parseSrt(
            "1\n00:00:00,000 --> 00:00:02,000\nOne line.\n\n2\n00:14:00,000 --> 00:14:02,000\nTwo line.\n\n"
            "3\n00:16:00,000 --> 00:16:02,000\nThree line.\n"));
        QCOMPARE(parts.size(), 2);
        QCOMPARE(parts.at(0).second.size(), 2);

        QTemporaryDir dir;
        const QString folder = dir.filePath("music/Books");
        QDir().mkpath(folder);
        Store store(dir.filePath("songbook.sqlite3"));
        QVERIFY(store.open());
        writeText(folder + "/Lonely Tale.srt", lonely);
        writeSilence(folder + "/Lonely Tale.m4b", 1);
        Books books(&store, dir.filePath("music"));
        books.scan();
        QTest::qWait(300);
        QCOMPARE(books.entries().size(), 0);    // no book of its own yet

        // Its subtitles become a book in the list, with every chapter heard.
        Audiobooks audiobooks(store.path(), folder, dir.filePath("audiobooks.json"));
        connect(&audiobooks, &Audiobooks::booksChanged, &books, &Books::reload);
        QSignalSpy added(&audiobooks, &Audiobooks::booksChanged);
        audiobooks.scan();
        QTRY_COMPARE(added.size(), 1);
        QCOMPARE(books.entries().size(), 1);
        const QVariantMap entry = books.entries().at(0).toMap();
        QCOMPARE(entry.value("name").toString(), QString("Lonely Tale"));
        const QString own = entry.value("contentId").toString();
        QVERIFY(books.openBook(own));
        QCOMPARE(books.chapters(), (QStringList{"Volume 1", "Chapter 1: The Start", "Chapter 2: The End"}));
        QVERIFY(books.showChapter(1));
        QCOMPARE(books.blocks().last(), QString("The wind blew across the empty field all morning."));
        QCOMPARE(audiobooks.coverage(own), (QVariantMap{{"chapters", 3}, {"total", 3}}));
        const auto heard = audiobooks.slices(own, 1);
        QCOMPARE(heard.last().block, 3);    // after the heading, the line cut in two, the bold one
        QCOMPARE(heard.last().start, 3000);
        books.closeBook();

        // Looked at again, nothing changes: no book added twice.
        audiobooks.scan();
        QTRY_VERIFY(!audiobooks.matching() && audiobooks.revision() == 2);
        QCOMPARE(added.size(), 1);

        // Its real book comes: the audio goes to it, and the book read
        // from subtitles leaves the list.
        writeText(folder + "/The Lonely Tale.txt",
                  "Volume 1\n\nChapter 1: The Start\n\nThe wind blew across the empty field all morning.\n\n"
                  "Chapter 2: The End\n\nNight came and the lamps were lit one by one.\n");
        books.scan();
        QTRY_COMPARE(books.entries().size(), 2);
        audiobooks.scan();
        QTRY_COMPARE(added.size(), 2);
        QCOMPARE(books.entries().size(), 1);
        const QString real = books.entries().at(0).toMap().value("contentId").toString();
        QVERIFY(real != own);
        QVERIFY(audiobooks.coverage(real).value("chapters").toInt() >= 2);
        QCOMPARE(audiobooks.coverage(own).value("chapters").toInt(), 0);
    }

    void readAloudFollowsTheAudiobook() {
        QTemporaryDir dir;
        writeSilence(dir.filePath("book.wav"), 4);
        const QString file = dir.filePath("book.wav");
        ReadAloud aloud({dir.filePath("nowhere")}, QString());
        aloud.setMuted(true);
        aloud.setBookAudio(true);
        aloud.setChapterAudio({{file, 0, 1000, 0, 0}, {file, 1000, 2000, 0, 1}, {file, 2000, 3000, 1, 0}});
        QVERIFY(aloud.audiobook());    // heard first where there is one
        QVERIFY(aloud.chapterHasAudio());

        QList<QPair<int, int>> heard;
        connect(&aloud, &ReadAloud::placeChanged, this, [&] { heard.append({aloud.block(), aloud.sentence()}); });
        QSignalSpy ended(&aloud, &ReadAloud::chapterEnded);
        QSignalSpy notes(&aloud, &ReadAloud::note);
        aloud.start({"One. Two.", "Three."}, 0, 0);
        QVERIFY(aloud.listening());
        QVERIFY(aloud.reading());
        QCOMPARE(notes.size(), 1);
        QTRY_VERIFY_WITH_TIMEOUT(ended.size() == 1, 8000);
        QVERIFY(!aloud.reading());
        QCOMPARE(heard, (QList<QPair<int, int>>{{0, 0}, {0, 1}, {1, 0}}));

        // Started from a sentence, it is heard from there; ↓ goes a sentence on.
        heard.clear();
        aloud.start({"One. Two.", "Three."}, 0, 1);
        QCOMPARE(heard.first(), qMakePair(0, 1));
        aloud.skip(1);
        QCOMPARE(qMakePair(aloud.block(), aloud.sentence()), qMakePair(1, 0));
        aloud.skip(-1);
        QCOMPARE(qMakePair(aloud.block(), aloud.sentence()), qMakePair(0, 1));
        aloud.pause();
        QVERIFY(aloud.paused());
        aloud.stop();
        QVERIFY(!aloud.listening());

        // A chapter not in it: said, and with "reading stops", not read.
        aloud.setChapterAudio({});
        aloud.setFillIn(false);
        notes.clear();
        aloud.start({"Four."}, 0, 0);
        QVERIFY(!aloud.reading());
        QCOMPARE(notes.size(), 1);
        QCOMPARE(notes.at(0).at(0).toString(), QString("This chapter isn't in the audiobook"));
        // With the voice to read it, said so; here there is no voice.
        aloud.setFillIn(true);
        notes.clear();
        aloud.start({"Four."}, 0, 0);
        QCOMPARE(notes.at(0).at(0).toString(), QString("This chapter isn't in the audiobook: the voice reads it"));
        QVERIFY(!aloud.error().isEmpty());
    }

    void aVoiceSampleIsNotTheChaptersEnd() {
        QTemporaryDir dir;
        const QString model = fakeVoices(dir.filePath("voices"));
        ReadAloud aloud({dir.filePath("voices")}, QString());
        aloud.setMuted(true);
        QSignalSpy ended(&aloud, &ReadAloud::chapterEnded);
        QSignalSpy state(&aloud, &ReadAloud::stateChanged);
        // Heard to its end: the reader must not take it for a chapter read
        // through, and turn to the next one.
        aloud.preview(model);
        QTRY_VERIFY_WITH_TIMEOUT(state.size() >= 2 && !aloud.reading(), 8000);
        QTest::qWait(300);
        QCOMPARE(ended.size(), 0);
        QCOMPARE(aloud.voice(), model);
    }

    void aNewVoiceIsTheOneHeard() {
        QTemporaryDir dir;
        const QString first = fakeVoices(dir.filePath("voices"));
        const QString second = QFileInfo(first).absolutePath() + "/zz_second.onnx";
        QVERIFY(QFile::copy(first, second) && QFile::copy(first + ".json", second + ".json"));
        const QString args = dir.filePath("args.txt");
        const auto made = [&args](const QString &voice) {
            QFile f(args);
            return f.open(QIODevice::ReadOnly) && f.readAll().contains(voice.toUtf8());
        };
        qputenv("FAKE_PIPER_ARGS", args.toUtf8());
        ReadAloud aloud({dir.filePath("voices")}, first);
        aloud.setMuted(true);
        // Chosen while its sample is still playing: it stays chosen.
        aloud.preview(second);
        aloud.useVoice(second);
        QCOMPARE(aloud.voice(), second);
        QTest::qWait(900);
        QCOMPARE(aloud.voice(), second);
        // Chosen while paused: nothing of the old voice is left to carry on with.
        aloud.useVoice(first);
        QFile::remove(args);
        aloud.start({"One sentence here. And another one."}, 0, 0);
        QTRY_VERIFY(made(first));
        aloud.pause();
        aloud.useVoice(second);
        QVERIFY(!made(second));
        aloud.resume();
        QTRY_VERIFY(made(second));
        aloud.stop();
        qunsetenv("FAKE_PIPER_ARGS");
    }

    void readAloudGoesSentenceBySentenceToTheChaptersEnd() {
        QTemporaryDir dir;
        const QString model = fakeVoices(dir.filePath("voices"));
        qputenv("FAKE_PIPER_LOG", dir.filePath("said.txt").toUtf8());
        ReadAloud aloud({dir.filePath("nowhere"), dir.filePath("voices")}, QString());
        aloud.setMuted(true);
        QCOMPARE(aloud.voices().size(), 1);
        QCOMPARE(aloud.voice(), model);    // the first there is, when none was chosen

        QList<QPair<int, int>> heard;
        connect(&aloud, &ReadAloud::placeChanged, this, [&] { heard.append({aloud.block(), aloud.sentence()}); });
        QSignalSpy ended(&aloud, &ReadAloud::chapterEnded);
        aloud.start({"One. Two.", "", "Three."}, 0, 0);
        QVERIFY(aloud.reading());
        QTRY_VERIFY_WITH_TIMEOUT(ended.size() == 1, 10000);
        QVERIFY(!aloud.reading());
        QCOMPARE(heard, (QList<QPair<int, int>>{{0, 0}, {0, 1}, {2, 0}}));    // the empty paragraph passed over
        QFile said(dir.filePath("said.txt"));
        QVERIFY(said.open(QIODevice::ReadOnly));
        // Each sentence was made once; the next is made while one is heard,
        // so the order they finish in is the processes', not the reading's
        // (that is `heard`, above).
        QStringList made = QString::fromUtf8(said.readAll()).split('\n', Qt::SkipEmptyParts);
        made.sort();
        QCOMPARE(made, QStringList({"One.", "Three.", "Two."}));

        // Paused, it stays; back a sentence goes into the paragraph before.
        aloud.start({"First one. Second one.", "Third one."}, 1, 0);
        aloud.pause();
        QVERIFY(aloud.paused());
        aloud.skip(-1);
        QCOMPARE(aloud.block(), 0);
        QCOMPARE(aloud.sentence(), 1);
        QTest::qWait(600);
        QVERIFY(aloud.reading());
        QCOMPARE(aloud.block(), 0);
        aloud.resume();
        QTRY_VERIFY_WITH_TIMEOUT(ended.size() == 2, 10000);

        // Without a voice it says so, and doesn't pretend to read.
        ReadAloud silent({dir.filePath("nowhere")}, QString());
        if (silent.voices().isEmpty()) {
            silent.start({"Hello."}, 0, 0);
            QVERIFY(!silent.reading());
            QVERIFY(!silent.error().isEmpty());
        }
    }

    void textAndPdfBooksReadAsChapters() {
        QTemporaryDir dir;
        // Plain text: chapters at its headings; a word broken at a line's end is whole again.
        QVERIFY(write(dir.filePath("tale.txt"),
                      "A Tale\n\nChapter 1: The Start\n\nIt was a dark and stor-\nmy night.\nThe rain fell.\n\n"
                      "Chapter 2\n\nMorning came.\n"));
        QString error;
        const Epub::Outline tale = BookFormats::outline(dir.filePath("tale.txt"), &error);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        QCOMPARE(tale.title, QString("tale"));
        QCOMPARE(tale.chapters, QStringList({"Part 1", "Chapter 1: The Start", "Chapter 2"}));
        QCOMPARE(BookFormats::chapter(dir.filePath("tale.txt"), 1, &error).blocks,
                 QStringList({"Chapter 1: The Start", "It was a dark and stormy night. The rain fell."}));

        // Without headings: even parts.
        QString many;
        for (int i = 0; i < 130; ++i)
            many += QString("Paragraph %1.\n\n").arg(i);
        QVERIFY(write(dir.filePath("long.txt"), many.toUtf8()));
        QCOMPARE(BookFormats::outline(dir.filePath("long.txt"), &error).chapters.size(), 3);
        QCOMPARE(BookFormats::chapter(dir.filePath("long.txt"), 2, &error).blocks.size(), 10);

        // A PDF: a page is a chapter, its text reflowed into paragraphs.
        {
            QPdfWriter pdf(dir.filePath("paper.pdf"));
            pdf.setTitle("A Paper");
            pdf.setCreator("Test");
            QPainter p(&pdf);
            p.setFont(QFont("sans", 12));
            p.drawText(QRect(200, 200, 8000, 2000), Qt::TextWordWrap, "First page words here.");
            pdf.newPage();
            p.drawText(QRect(200, 200, 8000, 2000), Qt::TextWordWrap, "Second page words.");
        }
        const Epub::Outline paper = BookFormats::outline(dir.filePath("paper.pdf"), &error);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        QCOMPARE(paper.title, QString("A Paper"));
        QCOMPARE(paper.chapters, QStringList({"Page 1", "Page 2"}));
        QCOMPARE(BookFormats::chapter(dir.filePath("paper.pdf"), 1, &error).blocks, QStringList({"Second page words."}));
        QVERIFY(write(dir.filePath("broken.pdf"), "%PDF-nonsense"));
        BookFormats::outline(dir.filePath("broken.pdf"), &error);
        QVERIFY(!error.isEmpty());
        QVERIFY(BookFormats::isBook("x.PDF") && BookFormats::isBook("y.txt") && !BookFormats::isBook("z.mp3"));
    }

    void radioFindsStationsAndKeepsFavourites() {
        QTemporaryDir dir;
        QVERIFY(tone(dir.filePath("live.opus"), 3));
        StreamServer streams;
        const QUrl stream = streams.serve(dir.filePath("live.opus"), QFileInfo(dir.filePath("live.opus")).size(), "audio/ogg");
        streams.finished(dir.filePath("live.opus"), true);
        FakeApi api;
        // Built, not written out: moc can't read a raw string full of quotes.
        api.body = QJsonDocument(QJsonArray{
            QJsonObject{{"stationuuid", "u-1"}, {"name", "Jazz  Cafe"}, {"url_resolved", stream.toString()},
                        {"country", "France"}, {"codec", "OPUS"}, {"bitrate", 96}, {"tags", "jazz"},
                        {"favicon", "https://example.org/jazz.png"}},
            QJsonObject{{"stationuuid", "u-2"}, {"name", "No Stream"}, {"url_resolved", ""}},
            QJsonObject{{"stationuuid", "u-3"}, {"name", "Bad Scheme"}, {"url_resolved", "file:///etc/passwd"}}}).toJson();
        Store store(dir.filePath("songbook.sqlite3"));
        QVERIFY(store.open());
        Radio radio(&store, api.address());
        radio.search("jazz");
        QVERIFY(radio.searching());
        QTRY_VERIFY(!radio.searching());
        // Asked by name and by genre; each station once, and only those with a web stream.
        QCOMPARE(api.asked.size(), 2);
        QVERIFY(api.asked.at(0).contains("name=jazz") || api.asked.at(1).contains("name=jazz"));
        QVERIFY(api.asked.at(0).contains("tag=jazz") || api.asked.at(1).contains("tag=jazz"));
        QCOMPARE(radio.results().size(), 1);
        const QVariantMap station = radio.results().at(0).toMap();
        QCOMPARE(station.value("name").toString(), QString("Jazz Cafe"));
        QCOMPARE(station.value("source").toString(), QString("France · OPUS · 96 kbps"));
        QCOMPARE(station.value("logo").toString(), QString("https://example.org/jazz.png"));    // its logo, kept
        QCOMPARE(radio.streamOf("radio:u-1"), stream);

        // Played live, then kept as a favourite: it comes back without the directory.
        Player player;
        player.setMuted(true);
        StationCheck check;
        check.allowLocal(true);    // the stand-in directory is on this computer
        radio.setChecker(&check);
        player.setResolver([&radio](const QString &key, std::function<void(const QUrl &, const QString &)> done) {
            radio.resolve(key, std::move(done));
        });
        player.setTitles({{"radio:u-1", "Jazz Cafe"}});
        player.playQueue({"radio:u-1"});
        QVERIFY(player.live());
        QTRY_VERIFY(player.playing());
        player.stop();
        radio.remember("radio:u-1");
        QVERIFY(store.toggleLiked("radio:u-1"));
        Radio later(&store, "http://127.0.0.1:1");
        QCOMPARE(later.saved().size(), 1);
        QVERIFY(later.saved().at(0).toMap().value("liked").toBool());
        QCOMPARE(later.streamOf("radio:u-1"), stream);
        Likes likes(&store);
        QCOMPARE(likes.entries().at(0).toMap().value("source").toString(), QString("Radio"));
        QVERIFY(likes.entries().at(0).toMap().value("playable").toBool());

        // The user's own stream address is a station of its own.
        later.search("https://example.com/live.mp3");
        QCOMPARE(later.results().size(), 1);
        QVERIFY(later.results().at(0).toMap().value("path").toString().startsWith("radio:url-"));
        QCOMPARE(later.streamOf(later.results().at(0).toMap().value("path").toString()), QUrl("https://example.com/live.mp3"));

        // The directory out of reach says so.
        later.search("jazz");
        QTRY_VERIFY(!later.searching());
        QVERIFY(!later.error().isEmpty());
    }

    void commandsAnswerWithoutAWindow() {
        QTemporaryDir dir, music;
        QVERIFY(makeMusic(music.path()));
        Store store(dir.filePath("songbook.sqlite3"));
        QVERIFY(store.open());
        store.upsertOnline("yt:abc", "Far Away", "Some Band", 0);
        QVERIFY(store.toggleLiked("yt:abc"));
        QSqlDatabase db = store.db();
        QVERIFY(!Indexer::indexFile(db, music.filePath("song 2.mp3")).isEmpty());
        auto run = [&](const QStringList &args, QString *out, QString *err) {
            QTextStream o(out), e(err);
            const int code = Cli::run(args, store.path(), music.path(), o, e);
            o.flush();
            e.flush();
            return code;
        };
        QString out, err;
        QVERIFY(Cli::isCommand({"liked"}) && !Cli::isCommand({"/home/x/Music"}) && !Cli::isCommand({}));
        QCOMPARE(run({"liked", "--json"}, &out, &err), 0);
        const QJsonArray liked = QJsonDocument::fromJson(out.toUtf8()).array();
        QCOMPARE(liked.size(), 1);
        QCOMPARE(liked.at(0)["title"].toString(), QString("Far Away"));
        out.clear();
        QCOMPARE(run({"liked"}, &out, &err), 0);
        QCOMPARE(out, QString("Some Band - Far Away\n"));
        out.clear();
        QCOMPARE(run({"search", "song", "2"}, &out, &err), 0);
        QVERIFY(out.trimmed().endsWith("song 2.mp3"));
        out.clear();
        QCOMPARE(run({"now", "--json"}, &out, &err), 0);
        QVERIFY(QJsonDocument::fromJson(out.toUtf8()).object().isEmpty());
        // What can't be done exits 1 and says why.
        QCOMPARE(run({"search"}, &out, &err), 1);
        QVERIFY(err.contains("needs words"));
        err.clear();
        QCOMPARE(run({"nonsense"}, &out, &err), 1);
        QTextStream o(&out), e(&err);
        QCOMPARE(Cli::run({"liked"}, dir.filePath("none.sqlite3"), music.path(), o, e), 1);
    }

    void radioListsPutWorkingStationsFirst() {
        QTemporaryDir dir;
        FakeStations stations;
        FakeApi api;
        const auto station = [&stations](const char *uuid, const char *name, const char *path) {
            return QJsonObject{{"stationuuid", uuid}, {"name", name}, {"url_resolved", stations.at(path).toString()}};
        };
        // The directory's order (by votes): slow, broken, fast, old Shoutcast.
        api.body = QJsonDocument(QJsonArray{station("s", "Slow One", "/slow"), station("p", "Just A Page", "/page"),
                                            station("f", "Fast One", "/fast"), station("i", "Icy One", "/icy")}).toJson();
        Store store(dir.filePath("songbook.sqlite3"));
        QVERIFY(store.open());
        Radio radio(&store, api.address());
        StationCheck check;
        check.allowLocal(true);
        check.setLimits(150, 300, 900);
        radio.setChecker(&check);
        const auto names = [](const QVariantList &rows) {
            QStringList out;
            for (const QVariant &r : rows)
                out << r.toMap().value("name").toString();
            return out;
        };
        QSignalSpy settled(&check, &StationCheck::settled);
        radio.search("anything");
        QTRY_VERIFY(!radio.searching());
        // Shown at once while they are tried (here, on this computer, the
        // broken one may already be found out).
        QVERIFY(radio.results().size() >= 3);
        // Then the ones that start well first, the broken one gone.
        QTRY_VERIFY_WITH_TIMEOUT(settled.size() >= 1 && !check.speedOf("radio:s").isEmpty(), 5000);
        QCOMPARE(names(radio.results()), (QStringList{"Fast One", "Icy One", "Slow One"}));

        // Browsing a country: the same.
        radio.openCountry("FR", "France");
        QTRY_COMPARE(radio.browseRows().size(), 3);
        QCOMPARE(names(radio.browseRows()), (QStringList{"Fast One", "Icy One", "Slow One"}));

        // The user's own station is never hidden, however it does: only marked.
        radio.configure(dir.filePath("radios.toml"), dir.filePath("no-cliamp"), QString());
        QVERIFY(radio.addStation(stations.at("/page").toString(), "Mine Anyway"));
        const QString mine = Radio::keyOf(stations.at("/page").toString());
        QTRY_COMPARE(check.speedOf(mine), QString("dead"));
        QVERIFY(names(radio.home()).contains("Mine Anyway"));
    }

    void aFavouriteRepairsItselfAndDiscoverOffersWorkingOnes() {
        QTemporaryDir dir;
        FakeStations stations;
        FakeApi api;
        const auto station = [&stations](const char *uuid, const char *name, const char *path, const char *country) {
            return QJsonObject{{"stationuuid", uuid}, {"name", name}, {"url_resolved", stations.at(path).toString()},
                               {"countrycode", country}, {"country", country}};
        };
        // The user's favourite moved: its old address is a web page now.
        api.body = QJsonDocument(QJsonArray{station("u-9", "Moved Station", "/page", "FR")}).toJson();
        api.bodies.insert("/json/stations/byuuid/u-9", QJsonDocument(QJsonArray{station("u-9", "Moved Station", "/fast", "FR")}).toJson());
        Store store(dir.filePath("songbook.sqlite3"));
        QVERIFY(store.open());
        Radio radio(&store, api.address());
        StationCheck check;
        check.allowLocal(true);
        check.setLimits(150, 300, 900);
        radio.setChecker(&check);
        radio.search("moved");
        QTRY_VERIFY(!radio.searching());
        radio.remember("radio:u-9");
        QVERIFY(store.toggleLiked("radio:u-9"));

        QUrl played;
        QString why = "unset";
        radio.resolve("radio:u-9", [&](const QUrl &url, const QString &w) { played = url; why = w; });
        QTRY_COMPARE(why, QString());
        QCOMPARE(played, stations.at("/fast"));
        // Kept: it comes back by its new address, without the directory.
        Radio later(&store, "http://127.0.0.1:9");
        QCOMPARE(later.streamOf("radio:u-9"), stations.at("/fast"));
        // Asked for once a run: broken again, it isn't asked twice.
        const int asks = int(api.asked.filter("byuuid").size());
        QCOMPARE(asks, 1);
        api.bodies.insert("/json/stations/byuuid/u-9", QJsonDocument(QJsonArray{station("u-9", "Moved Station", "/silent", "FR")}).toJson());
        why = "unset";
        QSqlQuery move(store.db());
        QVERIFY(move.exec(QString("UPDATE items SET metadata_json = '{\"url\": \"%1\"}' WHERE content_id = 'radio:u-9'").arg(stations.at("/page").toString())));
        Radio again(&store, api.address());
        again.setChecker(&check);
        again.resolve("radio:u-9", [&](const QUrl &, const QString &w) { why = w; });
        QTRY_VERIFY(why != "unset");
        QVERIFY(!why.isEmpty());    // its new address doesn't work either: said so
        QCOMPARE(int(api.asked.filter("byuuid").size()), 2);

        // Discover: three that start well, one of them from the user's country
        // (one station a country, as v1 asks for).
        api.bodies["/json/stations/search"] = QJsonDocument(QJsonArray{
            station("d-7", "Good Home", "/fast", "IT"), station("d-2", "Page Two", "/page", "DE"),
            station("d-3", "Quick Abroad", "/fast", "JP"), station("d-4", "Silent", "/silent", "BR"),
            station("d-5", "Old Shoutcast", "/icy", "US"), station("d-6", "Slowpoke", "/slow", "KE")}).toJson();
        radio.setPins({"IT|Italy"});
        radio.discover();
        QTRY_VERIFY_WITH_TIMEOUT(!radio.searching(), 5000);
        QStringList found;
        for (const QVariant &r : radio.browseRows())
            found << r.toMap().value("name").toString();
        QCOMPARE(found.size(), 3);
        QVERIFY(found.contains("Good Home"));
        QVERIFY(!found.contains("Page Two") && !found.contains("Silent") && !found.contains("Slowpoke"));
    }

    void songsHeardOnTheRadioAreKept() {
        QTemporaryDir dir;
        Store store(dir.filePath("songbook.sqlite3"));
        QVERIFY(store.open());
        Radio radio(&store, "http://127.0.0.1:9");
        radio.configure(dir.filePath("radios.toml"), dir.filePath("no-cliamp"), QString());
        QCOMPARE(Radio::songQuery(QString::fromUtf8("  Artist \xe2\x80\x94 \xef\xbb\xbfSong  ")), QString("Artist - Song"));
        QVERIFY(!radio.keepHeard("   ", "radio:x"));
        QVERIFY(radio.keepHeard("Artist - First", "radio:x"));
        QVERIFY(radio.keepHeard("Artist - Second", "radio:x"));
        QVERIFY(!radio.keepHeard("artist - first", "radio:x"));    // kept already
        // On the radio page, newest first, under its own heading.
        QStringList names;
        bool heading = false;
        for (const QVariant &v : radio.home()) {
            const QVariantMap r = v.toMap();
            heading = heading || (r.value("kind") == "header" && r.value("name") == "Songs kept from the radio");
            if (r.value("kind") == "heard")
                names << r.value("name").toString();
        }
        QVERIFY(heading);
        QCOMPARE(names, (QStringList{"Artist - Second", "Artist - First"}));
        // Kept for the next run; let go of one.
        Radio later(&store, "http://127.0.0.1:9");
        later.configure(dir.filePath("radios.toml"), dir.filePath("no-cliamp"), QString());
        QCOMPARE(later.heard().size(), 2);
        later.forgetHeard(later.heard().at(0).toMap().value("id").toString());
        QCOMPARE(later.heard().size(), 1);
        QCOMPARE(later.heard().at(0).toMap().value("name").toString(), QString("Artist - First"));
    }

    void songbookV1StarsBecomeFavourites() {
        QTemporaryDir dir;
        Store store(dir.filePath("songbook.sqlite3"));
        QVERIFY(store.open());
        writeText(dir.filePath("stars.json"), QString::fromUtf8(QJsonDocument(QJsonArray{
            QJsonObject{{"uuid", ""}, {"name", "Night Owl"}, {"url", "http://stream.example.org/lofi"}},
            QJsonObject{{"uuid", "abc"}, {"name", "Тихий сад"}, {"url", "https://listen.example.org/6262"}},
            QJsonObject{{"uuid", ""}, {"name", "Not A Stream"}, {"url", "file:///etc/passwd"}}}).toJson()));
        Radio radio(&store, "http://127.0.0.1:9");
        // No stars file: nothing to do.
        QCOMPARE(radio.adoptStars(dir.filePath("nothing-here.json")), 0);
        QCOMPARE(radio.adoptStars(dir.filePath("stars.json")), 2);
        QStringList favourites;
        for (const QVariant &v : radio.saved())
            if (v.toMap().value("liked").toBool())
                favourites << v.toMap().value("name").toString();
        favourites.sort();
        QCOMPARE(favourites, (QStringList{"Night Owl", "Тихий сад"}));
        QCOMPARE(radio.streamOf("radio:abc"), QUrl("https://listen.example.org/6262"));
        QCOMPARE(radio.streamOf(Radio::keyOf("http://stream.example.org/lofi")), QUrl("http://stream.example.org/lofi"));
        // Again: nothing new, and nothing unliked.
        QCOMPARE(radio.adoptStars(dir.filePath("stars.json")), 0);
        int liked = 0;
        for (const QVariant &v : radio.saved())
            liked += v.toMap().value("liked").toBool() ? 1 : 0;
        QCOMPARE(liked, 2);
    }

    void theOnlineCacheKeepsToItsLimit() {
        QTemporaryDir dir;
        const QString cache = dir.filePath("cache");
        QDir().mkpath(cache + "/qmlcache");
        writeText(cache + "/qmlcache/keep.qmlc", "Qt's own");
        writeText(cache + "/notes.txt", "not a song");
        // Four songs of 400 KB, heard a day apart (oldest first).
        const QDateTime now = QDateTime::currentDateTime();
        const auto song = [&](const QString &name, int daysAgo) {
            const QString audio = cache + "/" + name + ".webm";
            writeText(audio, QString(400 * 1000, 'x'));
            writeText(cache + "/" + name + ".done", audio);
            QFile done(cache + "/" + name + ".done");
            QVERIFY(done.open(QIODevice::ReadWrite));
            QVERIFY(done.setFileTime(now.addDays(-daysAgo), QFileDevice::FileModificationTime));
        };
        song("yt-oldest", 4);
        song("yt-older", 3);
        song("sc-12345", 2);
        song("yt-newest", 1);
        StreamServer streams;
        Online online(cache, &streams, nullptr, QFINDTESTDATA("fixtures/fake-yt-dlp"));
        QVERIFY(online.trimCache(100LL * 1000 * 1000) == 0);    // under its limit: nothing goes
        QVERIFY(online.cacheBytes() >= 1600LL * 1000);
        // The oldest heard played again: it goes last now.
        QUrl played;
        online.prepare("yt:oldest", [&](const QUrl &url, const QString &) { played = url; });
        QVERIFY(played.isLocalFile());
        // Down to 1 MB: the two heard longest ago go ("older", then the SoundCloud one).
        const qint64 freed = online.trimCache(1000 * 1000);
        QVERIFY(freed >= 800 * 1000);
        QVERIFY(!QFileInfo::exists(cache + "/yt-older.webm") && !QFileInfo::exists(cache + "/yt-older.done"));
        QVERIFY(!QFileInfo::exists(cache + "/sc-12345.webm"));
        QVERIFY(QFileInfo::exists(cache + "/yt-oldest.webm"));
        QVERIFY(QFileInfo::exists(cache + "/yt-newest.webm"));
        QVERIFY(online.cacheBytes() <= 1000 * 1000);
        // Emptied: all but the song kept (playing); Qt's files and others untouched.
        online.setKeep({"yt:newest"});
        online.emptyCache();
        QVERIFY(!QFileInfo::exists(cache + "/yt-oldest.webm"));
        QVERIFY(QFileInfo::exists(cache + "/yt-newest.webm"));
        QVERIFY(QFileInfo::exists(cache + "/qmlcache/keep.qmlc"));
        QVERIFY(QFileInfo::exists(cache + "/notes.txt"));
        // The limit, kept as the user sets it; a lower one trims at once.
        QSignalSpy changed(&online, &Online::cacheChanged);
        online.setKeep({});
        online.setCacheLimitMb(0);
        QVERIFY(changed.size() >= 1);
        QVERIFY(!QFileInfo::exists(cache + "/yt-newest.webm"));
    }

    void aYouTubeMixPlaysOnWithoutEnd() {
        QTemporaryDir dir;
        QVERIFY(tone(dir.filePath("short.opus"), 1));
        Store store(dir.filePath("songbook.sqlite3"));
        QVERIFY(store.open());
        Player player;
        player.setMuted(true);
        player.setResolver([&](const QString &, std::function<void(const QUrl &, const QString &)> done) {
            done(QUrl::fromLocalFile(dir.filePath("short.opus")), QString());
        });
        Mixes mixes(&store, &player, QFINDTESTDATA("fixtures/fake-yt-dlp"), dir.filePath("mixes.json"));
        QSignalSpy started(&mixes, &Mixes::started);
        // From a YouTube song: its mix is the queue, the song first.
        mixes.start("yt:abc", "Seed Song");
        QVERIFY(mixes.busy());
        QTRY_COMPARE(started.size(), 1);
        QCOMPARE(player.queueLength(), 8);
        QCOMPARE(player.path(), QString("yt:abc"));
        QCOMPARE(player.upNext().at(1).toMap().value("name").toString(), QString("Like abc 1"));
        QCOMPARE(mixes.mixes().size(), 1);
        QCOMPARE(mixes.mixes().at(0).toMap().value("name").toString(), QString("Seed Song"));
        // A few from its end: more, from the mix of the song playing; none twice.
        player.jumpTo(3);
        QTRY_VERIFY_WITH_TIMEOUT(player.queueLength() > 8, 5000);
        QTRY_VERIFY(!mixes.busy());
        QCOMPARE(player.queueLength(), 14);    // abc-3's mix: six new (itself and "In Every Mix" heard already)
        QSet<QString> seen;
        for (const QString &k : player.queue()) {
            QVERIFY2(!seen.contains(k), qPrintable(k));
            seen.insert(k);
        }
        // Stopped while more was on its way: the user's queue left as it was.
        player.jumpTo(10);
        QTRY_VERIFY(mixes.busy());
        player.stop();
        QTRY_VERIFY(!mixes.busy());
        QTest::qWait(200);
        QCOMPARE(player.queueLength(), 14);

        // From the user's own song: found on YouTube by its name first.
        mixes.start("/music/Band - First Song.mp3", "Band - First Song");
        QTRY_COMPARE(started.size(), 2);
        QCOMPARE(player.path(), QString("yt:aaa111"));
        QCOMPARE(mixes.mixes().size(), 2);
        QCOMPARE(mixes.mixes().at(0).toMap().value("id").toString(), QString("aaa111"));    // newest first

        // Something else played: the mix is over, nothing more fetched.
        player.playQueue({"yt:elsewhere", "yt:other"});
        QTest::qWait(300);
        QCOMPARE(player.queueLength(), 2);

        // Its songs won't play (each skipped to the end): the mix ends there,
        // nothing more fetched, nothing put in place of the queue.
        Player broken;
        broken.setMuted(true);
        broken.setResolver([](const QString &, std::function<void(const QUrl &, const QString &)> done) {
            QTimer::singleShot(20, [done] { done({}, "no stream"); });
        });
        Mixes stuck(&store, &broken, QFINDTESTDATA("fixtures/fake-yt-dlp"));
        stuck.start("yt:dead", "Dead Song");
        QTRY_VERIFY_WITH_TIMEOUT(!broken.active() && broken.queueLength() > 0 && !stuck.busy(), 10000);
        const int stopped = broken.queueLength();
        QVERIFY2(stopped <= 8 + 2 * 6, qPrintable(QString::number(stopped)));    // two more fetched at most
        QTest::qWait(1500);
        QCOMPARE(broken.queueLength(), stopped);    // and then nothing more
        QVERIFY(!stuck.busy());

        // Kept for next time; let go of one. A song YouTube has no mix for: said.
        Mixes later(&store, &player, QFINDTESTDATA("fixtures/fake-yt-dlp"), dir.filePath("mixes.json"));
        QCOMPARE(later.mixes().size(), 2);
        later.forget("abc");
        QCOMPARE(later.mixes().size(), 1);
        later.start("yt:nomix1", "Lonely");
        QTRY_VERIFY(!later.busy());
        QCOMPARE(later.error(), QString("YouTube gave no mix for it"));
        player.stop();
    }

    void stationsQueueAndADroppedOneIsTriedAgain() {
        QTemporaryDir dir;
        QVERIFY(tone(dir.filePath("short.opus"), 1));
        Player player;
        player.setMuted(true);
        QStringList asked;
        player.setResolver([&](const QString &key, std::function<void(const QUrl &, const QString &)> done) {
            asked << key;
            if (key == "radio:never")
                return done({}, "it isn't working");
            done(QUrl::fromLocalFile(dir.filePath("short.opus")), QString());
        });
        QStringList said;
        connect(&player, &Player::errorChanged, this, [&] { if (!player.error().isEmpty()) said << player.error(); });
        // Picked in the middle of a list: the list is the queue.
        player.playQueueAt({"radio:first", "radio:never", "radio:drops", "radio:last"}, 1);
        QCOMPARE(player.queueLength(), 4);
        // One that never starts: on to the next at once.
        QTRY_COMPARE(player.queueIndex(), 2);
        // One that played and dropped: tried again three times, then on.
        QTRY_VERIFY_WITH_TIMEOUT(player.queueIndex() == 3, 15000);
        QCOMPARE(asked.count("radio:drops"), 4);
        QVERIFY(said.join('\n').contains("trying again (3 of 3)"));
        // A station has no start to go back to: previous is the one before.
        QTest::qWait(300);
        player.previous();
        QCOMPARE(player.queueIndex(), 2);
        player.stop();
    }

    void radioFileReadsAddsAndRemovesKeepingTheRest() {
        const QString text =
            "# my stations\n"
            "[[station]]\n"
            "name = \"Jazz FM\"   # the good one\n"
            "url = \"https://jazz.example.com/stream\"\n"
            "tags = [\"jazz\", 'smooth']\n"
            "\n"
            "[[source]]\n"
            "name = \"Net\"\n"
            "url = \"https://example.com/list.m3u\"\n"
            "\n"
            "[[stations]]\n"
            "name = \"Wrong block\"\n"
            "url = \"https://x.example.com\"\n"
            "\n"
            "[[station]]\n"
            "name = \"No address\"\n"
            "\n"
            "[[station]]\n"
            "name = 'Odd # name'\n"
            "url = \"https://odd.example.com\"\n"
            "bitrate = 128\n"
            "this is not toml\n";
        QStringList problems;
        const QList<RadioFile::Entry> entries = RadioFile::parse(text, &problems);
        QCOMPARE(entries.size(), 3);
        QCOMPARE(entries.at(0).fields.value("name").toString(), QString("Jazz FM"));
        QCOMPARE(entries.at(0).fields.value("tags").toStringList(), QStringList({"jazz", "smooth"}));
        QCOMPARE(entries.at(1).kind, QString("source"));
        QCOMPARE(entries.at(2).fields.value("name").toString(), QString("Odd # name"));
        QCOMPARE(entries.at(2).fields.value("bitrate").toInt(), 128);
        // Each problem says its line; the rest still came through.
        QCOMPARE(problems.size(), 3);
        QVERIFY(problems.at(0).startsWith("line 11:"));
        QVERIFY(problems.join('\n').contains("line 22:"));
        QVERIFY(problems.join('\n').contains("line 15:"));

        // Added at the end; taken out by its address, the rest as it was.
        const QString added = RadioFile::withStation(text, "New \"One\"", "https://new.example.com");
        QStringList again;
        QCOMPARE(RadioFile::parse(added, &again).last().fields.value("name").toString(), QString("New \"One\""));
        const QString removed = RadioFile::withoutStation(added, "https://jazz.example.com/stream");
        QVERIFY(!removed.contains("Jazz FM"));
        QVERIFY(removed.contains("# my stations"));
        QVERIFY(removed.contains("New \\\"One\\\""));
        QCOMPARE(RadioFile::parse(removed, &again).size(), 3);
        // A new file starts with how to use it, and nothing in it yet.
        QVERIFY(RadioFile::parse(RadioFile::starter(), &again).isEmpty());
    }

    void stationListsComeInEveryForm() {
        // Built, not written out: moc can't read a raw string full of quotes.
        const auto cliamp = StationList::parse(QJsonDocument(QJsonObject{{"stations", QJsonArray{
            QJsonObject{{"name", "Lofi"}, {"stream", "https://r.example/lofi/stream"}, {"tracks", 120},
                        {"tracks_url", "https://r.example/lofi/tracks"}, {"genre", "Lofi"}},
            QJsonObject{{"name", "Bad"}, {"stream", "file:///etc/passwd"}}}}}).toJson());
        QCOMPARE(cliamp.size(), 1);
        QCOMPARE(cliamp.at(0).tracks, 120);
        QCOMPARE(cliamp.at(0).tracksUrl, QString("https://r.example/lofi/tracks"));
        const auto m3u = StationList::parse("#EXTM3U\n#EXTINF:-1,Jazz\nhttps://a.example/jazz\nhttp://b.example/plain\n/local/file.mp3\n");
        QCOMPARE(m3u.size(), 2);
        QCOMPARE(m3u.at(0).name, QString("Jazz"));
        QCOMPARE(m3u.at(1).name, QString("http://b.example/plain"));
        const auto pls = StationList::parse("[playlist]\nFile1=https://p.example/one\nTitle1=One\nFile2=https://p.example/two\n");
        QCOMPARE(pls.size(), 2);
        QCOMPARE(pls.at(0).name, QString("One"));
        const auto xspf = StationList::parse("<playlist><trackList><track><location>https://x.example/s</location><title>X &amp; Y</title></track></trackList></playlist>");
        QCOMPARE(xspf.size(), 1);
        QCOMPARE(xspf.at(0).name, QString("X & Y"));
        const auto songs = StationList::tracks(QJsonDocument(QJsonObject{{"tracks", QJsonArray{
            QJsonObject{{"title", "A"}, {"artist", "B"}, {"url", "https://r.example/t/1"}}}}}).toJson());
        QCOMPARE(songs.size(), 1);
        QCOMPARE(songs.at(0).artist, QString("B"));
    }

    // Asleep it asks nothing; woken, as by opening Radio, it reads its lists.
    void aSleepingRadioReadsItsListsWhenWoken() {
        QTemporaryDir dir;
        FakeApi api;
        api.bodies.insert("/stations", QJsonDocument(QJsonObject{{"stations", QJsonArray{
            QJsonObject{{"name", "Lofi"}, {"stream", api.address() + "/lofi/stream"}}}}}).toJson());
        Store store(dir.filePath("songbook.sqlite3"));
        QVERIFY(store.open());
        Radio radio(&store, api.address());
        radio.setAllowLocal(true);
        radio.sleep();
        radio.configure(dir.filePath("radios.toml"), dir.filePath("cliamp"), api.address() + "/stations");
        const auto listed = [&] {
            for (const QVariant &v : radio.home())
                if (v.toMap().value("name") == "Lofi" && v.toMap().value("kind") != "header")
                    return true;
            return false;
        };
        QTest::qWait(200);
        QVERIFY(!listed());
        radio.wake();
        QTRY_VERIFY(listed());
    }

    void radioHomeHasItsSectionsAndChannelsOpenAsSongs() {
        QTemporaryDir dir;
        QVERIFY(tone(dir.filePath("song.opus"), 2));
        StreamServer streams;
        const QUrl song = streams.serve(dir.filePath("song.opus"), QFileInfo(dir.filePath("song.opus")).size(), "audio/ogg");
        streams.finished(dir.filePath("song.opus"), true);
        FakeApi api;
        api.bodies.insert("/stations", QJsonDocument(QJsonObject{{"stations", QJsonArray{
            QJsonObject{{"name", "Omarchy"}, {"stream", api.address() + "/omarchy/stream"}, {"tracks", 2},
                        {"tracks_url", api.address() + "/omarchy/tracks"}, {"genre", "Electronic"}},
            QJsonObject{{"name", "Lofi"}, {"stream", api.address() + "/lofi/stream"}, {"genre", "Lofi"}}}}}).toJson());
        api.bodies.insert("/omarchy/tracks", QJsonDocument(QJsonObject{{"tracks", QJsonArray{
            QJsonObject{{"title", "Song One"}, {"artist", "Someone"}, {"url", song.toString()}},
            QJsonObject{{"title", "Song Two"}, {"artist", "Someone"}, {"url", song.toString() + "?two"}}}}}).toJson());
        api.bodies.insert("/net.m3u", "#EXTM3U\n#EXTINF:-1,Net Station\nhttps://net.example/stream\n");
        const QString file = dir.filePath("config/radios.toml");
        QVERIFY(QDir(dir.path()).mkpath("config") && QDir(dir.path()).mkpath("cliamp"));
        QVERIFY(write(file, QString("# mine\n[[station]]\nname = \"Mine\"\nurl = \"https://mine.example/stream\"\n\n"
                                    "[[source]]\nname = \"Net\"\nurl = \"%1/net.m3u\"\n").arg(api.address()).toUtf8()));
        QVERIFY(write(dir.filePath("cliamp/radios.toml"), "[[station]]\nname = \"From C\"\nurl = \"https://c.example/s\"\n"));
        Store store(dir.filePath("songbook.sqlite3"));
        QVERIFY(store.open());
        Radio radio(&store, api.address());
        // Lists on this computer are refused, until the test allows them.
        radio.configure(file, dir.filePath("cliamp"), api.address() + "/stations");
        QTest::qWait(300);
        for (const QVariant &v : radio.home())
            QVERIFY(v.toMap().value("name") != "Net Station");
        radio.setAllowLocal(true);
        radio.refresh();

        auto headers = [&] {
            QStringList out;
            for (const QVariant &v : radio.home())
                if (v.toMap().value("kind") == "header")
                    out << v.toMap().value("name").toString();
            return out;
        };
        auto row = [&](const QString &name) {
            for (const QVariant &v : radio.home())
                if (v.toMap().value("name") == name)
                    return v.toMap();
            return QVariantMap();
        };
        QTRY_VERIFY(!row("Net Station").isEmpty() && !row("Omarchy").isEmpty());
        QCOMPARE(headers(), QStringList({"Your stations", "cliamp radio", "Net", "From cliamp", "The world"}));
        QVERIFY(row("Mine").value("mine").toBool());
        QVERIFY(!row("From C").value("mine").toBool());
        QCOMPARE(row("Omarchy").value("kind").toString(), QString("channel"));
        QCOMPARE(row("Lofi").value("kind").toString(), QString("song"));

        // A channel opens as its songs: its live stream first, then each song.
        radio.openChannel(row("Omarchy").value("path").toString());
        QCOMPARE(radio.openName(), QString("Omarchy"));
        QTRY_COMPARE(radio.channel().size(), 3);
        const QString first = radio.channel().at(1).toMap().value("path").toString();
        QVERIFY(first.startsWith("web:"));
        QCOMPARE(radio.streamOf(first), song);
        // It plays as a song does: an end, a length, seeking.
        Player player;
        player.setMuted(true);
        StationCheck check;
        check.allowLocal(true);    // the stand-in directory is on this computer
        radio.setChecker(&check);
        player.setResolver([&radio](const QString &key, std::function<void(const QUrl &, const QString &)> done) {
            radio.resolve(key, std::move(done));
        });
        player.playQueue({first});
        QVERIFY(!player.live());
        QTRY_VERIFY(player.playing());
        QTRY_VERIFY(player.duration() > 0);
        player.stop();
        radio.closeChannel();
        QVERIFY(radio.channel().isEmpty());

        // + adds one to the user's file, X takes it out; the user's comment stays.
        QVERIFY(radio.addStation("https://added.example/live", "Added"));
        QVERIFY(!row("Added").isEmpty());
        QVERIFY(!radio.addStation("ftp://nope", "No"));
        QVERIFY(radio.removeStation(row("Added").value("path").toString()));
        QVERIFY(row("Added").isEmpty());
        QFile kept(file);
        QVERIFY(kept.open(QIODevice::ReadOnly));
        QVERIFY(kept.readAll().startsWith("# mine"));
        kept.close();

        // An edit by hand shows a moment later; a mistake in it says its line.
        QVERIFY(write(file, "[[station]]\nname = \"Hand\"\nurl = \"https://hand.example\"\noops\n"));
        QTRY_VERIFY_WITH_TIMEOUT(!row("Hand").isEmpty(), 3000);
        QCOMPARE(radio.problems().size(), 1);
        QVERIFY(radio.problems().first().startsWith("line 4:"));

        // A station liked is a favourite, with its own section.
        radio.remember(row("Lofi").value("path").toString());
        QVERIFY(store.toggleLiked(row("Lofi").value("path").toString()));
        radio.reload();
        QCOMPARE(headers().mid(0, 2), QStringList({"Your stations", "Favourites"}));
    }

    void radioCommandsKeepHisFile() {
        QTemporaryDir dir;
        const QString file = dir.filePath("radios.toml");
        QString out, err;
        QTextStream o(&out), e(&err);
        QCOMPARE(Cli::run({"radio", "add", "https://x.example/live", "Late", "Jazz"}, dir.filePath("none"), dir.path(), o, e, file), 0);
        QCOMPARE(Cli::run({"radio", "list", "--json"}, dir.filePath("none"), dir.path(), o, e, file), 0);
        o.flush();
        const QJsonObject list = QJsonDocument::fromJson(out.section('\n', 1).toUtf8()).object();
        QCOMPARE(list.value("stations").toArray().at(0)["name"].toString(), QString("Late Jazz"));
        QCOMPARE(Cli::run({"radio", "add", "not-an-address"}, dir.filePath("none"), dir.path(), o, e, file), 1);
    }

    void radioSettingsShapeTheDirectorysLists() {
        QTemporaryDir dir;
        FakeStations stations;
        FakeApi api;
        const auto station = [&stations](const char *uuid, const char *path, int kbps, const char *tags) {
            return QJsonObject{{"stationuuid", uuid}, {"name", uuid}, {"url_resolved", stations.at(path).toString()},
                               {"bitrate", kbps}, {"tags", tags}};
        };
        api.body = QJsonDocument(QJsonArray{station("News128", "/fast", 128, "news,talk"), station("Low64", "/fast", 64, "pop"),
                                            station("Unknown", "/icy", 0, "jazz"), station("Jazz128", "/fast", 128, "jazz,Lounge"),
                                            station("Slow128", "/slow", 128, "pop"), station("Page128", "/page", 128, "pop")}).toJson();
        Store store(dir.filePath("songbook.sqlite3"));
        QVERIFY(store.open());
        Radio radio(&store, api.address());
        StationCheck check;
        check.allowLocal(true);
        check.setLimits(150, 300, 900);
        radio.setChecker(&check);
        QSignalSpy settled(&check, &StationCheck::settled);
        const auto names = [&radio] {
            QStringList out;
            for (const QVariant &r : radio.results())
                out << r.toMap().value("name").toString();
            out.sort();
            return out;
        };
        radio.search("x");
        QTRY_VERIFY(!radio.searching());
        QTRY_VERIFY_WITH_TIMEOUT(!check.speedOf("radio:Slow128").isEmpty() && !check.speedOf("radio:Page128").isEmpty(), 5000);
        // As it starts: the one that doesn't work hidden, the slow one kept.
        QCOMPARE(names(), (QStringList{"Jazz128", "Low64", "News128", "Slow128", "Unknown"}));
        QSignalSpy kept(&radio, &Radio::settingsChanged);
        radio.setHideSlow(true);
        radio.setHideBroken(false);
        QCOMPARE(names(), (QStringList{"Jazz128", "Low64", "News128", "Page128", "Unknown"}));
        radio.setHideBroken(true);
        // The lowest quality: an unknown one is given the benefit of the doubt.
        radio.setMinBitrate(128);
        QCOMPARE(names(), (QStringList{"Jazz128", "News128", "Unknown"}));
        // Genres never shown, as the user types them.
        radio.setNeverGenresText(" News, TALK ,, ");
        QCOMPARE(radio.neverGenres(), (QStringList{"news", "talk"}));
        QCOMPARE(names(), (QStringList{"Jazz128", "Unknown"}));
        QCOMPARE(kept.size(), 5);    // each change said, to be kept

        // A station of the directory's starting is told to it, as it asks;
        // not the user's own address, and not when the user turns it off.
        QVERIFY(!radio.reportPlays());    // nothing is told until switched on
        radio.setReportPlays(true);
        radio.reportPlay("radio:Jazz128");
        QTRY_VERIFY(api.asked.filter("/json/url/Jazz128").size() == 1);
        radio.reportPlay("radio:url-1234");
        radio.setReportPlays(false);
        radio.reportPlay("radio:Jazz128");
        QTest::qWait(200);
        QCOMPARE(api.asked.filter("/json/url/").size(), 1);
    }

    void stationsComeInAndGoOutAsPlaylists() {
        QTemporaryDir dir;
        writeText(dir.filePath("from friend.m3u"),
                  "#EXTM3U\n#EXTINF:-1,Friend Jazz\nhttps://jazz.example/live\n#EXTINF:-1,Friend Rock\nhttp://rock.example:8000/stream\n");
        writeText(dir.filePath("old.pls"), "[playlist]\nFile1=https://jazz.example/live\nTitle1=Same Jazz\nFile2=https://pls.example/a\nTitle2=Pls One\nNumberOfEntries=2\n");
        Store store(dir.filePath("songbook.sqlite3"));
        QVERIFY(store.open());
        Radio radio(&store, "http://127.0.0.1:9");
        radio.configure(dir.filePath("radios.toml"), dir.filePath("no-cliamp"), QString());
        QCOMPARE(radio.importStations(QUrl::fromLocalFile(dir.filePath("from friend.m3u")).toString()), 2);
        QCOMPARE(radio.importStations(dir.filePath("old.pls")), 1);    // the jazz one is the user's already
        QCOMPARE(radio.importStations(dir.filePath("from friend.m3u")), 0);
        QCOMPARE(radio.importStations(dir.filePath("missing.m3u")), -1);
        QStringList mine;
        for (const QVariant &v : radio.home())
            if (v.toMap().value("mine").toBool())
                mine << v.toMap().value("name").toString();
        QCOMPARE(mine, (QStringList{"Friend Jazz", "Friend Rock", "Pls One"}));

        // Out, with the user's favourites: an M3U another player reads.
        writeText(dir.filePath("stars.json"), QString::fromUtf8(QJsonDocument(QJsonArray{
            QJsonObject{{"name", "Fav One"}, {"url", "https://fav.example/one"}}}).toJson()));
        radio.adoptStars(dir.filePath("stars.json"));
        const QString written = radio.exportStations(dir.filePath("out/stations.m3u"));
        QCOMPARE(written, dir.filePath("out/stations.m3u"));
        QFile out(written);
        QVERIFY(out.open(QIODevice::ReadOnly));
        const QString m3u = QString::fromUtf8(out.readAll());
        QVERIFY(m3u.startsWith("#EXTM3U"));
        QVERIFY(m3u.contains("#EXTINF:-1,Friend Rock\nhttp://rock.example:8000/stream"));
        QVERIFY(m3u.contains("https://fav.example/one"));
        // And it reads back in: everything there already.
        QCOMPARE(radio.importStations(written), 1);    // only the favourite was not in the user's file

        // The same from the command line.
        QString o, e;
        QTextStream os(&o), es(&e);
        const QString file = dir.filePath("cli.toml");
        QCOMPARE(Cli::run({"radio", "import", dir.filePath("from friend.m3u")}, store.path(), dir.path(), os, es, file), 0);
        QCOMPARE(Cli::run({"radio", "export", dir.filePath("cli.m3u")}, store.path(), dir.path(), os, es, file), 0);
        QFile cli(dir.filePath("cli.m3u"));
        QVERIFY(cli.open(QIODevice::ReadOnly));
        const QString cliM3u = QString::fromUtf8(cli.readAll());
        QVERIFY(cliM3u.contains("Friend Jazz") && cliM3u.contains("https://fav.example/one"));
        QCOMPARE(Cli::run({"radio", "import", dir.filePath("nope.m3u")}, store.path(), dir.path(), os, es, file), 1);
    }

    void radioBrowsesCountriesGenresAndDiscovers() {
        FakeApi api;
        api.bodies.insert("/json/countries", QJsonDocument(QJsonArray{
            QJsonObject{{"name", "The United Arab Emirates"}, {"iso_3166_1", "AE"}, {"stationcount", 650}},
            QJsonObject{{"name", "Andorra"}, {"iso_3166_1", "AD"}, {"stationcount", 8}},
            QJsonObject{{"name", "Italy"}, {"iso_3166_1", "IT"}, {"stationcount", 900}},
            QJsonObject{{"name", "Nowhere"}, {"iso_3166_1", ""}, {"stationcount", 3}},
            QJsonObject{{"name", ""}, {"iso_3166_1", "XX"}, {"stationcount", 1}},
            QJsonObject{{"name", "Uganda"}, {"iso_3166_1", "UG"}, {"stationcount", 40}}}).toJson());
        api.bodies.insert("/json/tags", QJsonDocument(QJsonArray{
            QJsonObject{{"name", "pop"}, {"stationcount", 5000}}, QJsonObject{{"name", "usa"}, {"stationcount", 4900}}}).toJson());
        auto station = [](const QString &id, const QString &cc) {
            return QJsonObject{{"stationuuid", id}, {"name", "S " + id}, {"url_resolved", "https://s.example/" + id},
                               {"countrycode", cc}, {"country", cc}};
        };
        api.bodies.insert("/json/stations/search", QJsonDocument(QJsonArray{
            station("a", "DE"), station("b", "DE"), station("c", "FR"), station("d", "IT"), station("e", "JP"), station("f", "IT")}).toJson());
        Radio radio(nullptr, api.address());
        radio.configure(QString(), QString(), QString());
        auto names = [&] {
            QStringList out;
            for (const QVariant &v : radio.browseRows())
                out << v.toMap().value("name").toString();
            return out;
        };

        // Countries A to Z by name (the directory sorts by code), "The …" under
        // its own word, nameless ones left out, pinned ones marked.
        QVERIFY(radio.togglePin("IT", "Italy"));
        radio.showCountries();
        QTRY_VERIFY(!radio.browseRows().isEmpty());
        QCOMPARE(names(), QStringList({"Andorra", "★ Italy", "Uganda", "The United Arab Emirates"}));
        radio.filterBrowse("ita");
        QCOMPARE(names(), QStringList({"★ Italy"}));

        // A country's stations, sorted the way the user picks; O moves to the next way.
        radio.openCountry("IT", "Italy");
        QTRY_COMPARE(radio.browseRows().size(), 6);
        QVERIFY(api.asked.last().contains("countrycode=IT") && api.asked.last().contains("order=votes"));
        radio.cycleOrder();
        QCOMPARE(radio.order(), QString("clickcount"));
        QTRY_VERIFY(api.asked.last().contains("order=clickcount"));
        radio.browseBack();
        QCOMPARE(radio.browse(), QString("countries"));
        radio.browseBack();
        QCOMPARE(radio.browse(), QString());

        // v1's genres come first, then the directory's tags.
        radio.showTags();
        QTRY_VERIFY(radio.browseRows().size() > Radio::genres.size());
        QCOMPARE(names().first(), QString("lofi"));
        QCOMPARE(names().mid(Radio::genres.size()), QStringList({"pop", "usa"}));
        radio.openTag("jazz");
        QTRY_VERIFY(api.asked.last().contains("tag=jazz") && api.asked.last().contains("tagExact=true"));
        radio.browseBack();
        radio.browseBack();

        // Discover: three, each from a different country, two from the user's pins.
        radio.discover();
        QTRY_COMPARE(radio.browseRows().size(), 3);
        QStringList picked = names();
        QCOMPARE(picked.at(0), QString("S d"));    // the user's pinned Italy first
        QCOMPARE(picked.size(), 3);
        // Pins are A to Z too, on top of the world section at home.
        QVERIFY(radio.togglePin("AD", "Andorra"));
        QCOMPARE(radio.pins(), QStringList({"AD|Andorra", "IT|Italy"}));
        QVERIFY(!radio.togglePin("AD", "Andorra"));
        QCOMPARE(radio.pins(), QStringList({"IT|Italy"}));
    }

    void booksSearchEveryChapterAndKeepBookmarks() {
        QTemporaryDir dir, music;
        QVERIFY(QDir(music.path()).mkpath("Books"));
        QVERIFY(QFile::copy(fixtureBook("sample"), music.filePath("Books/Made Up.epub")));
        Store store(dir.filePath("songbook.sqlite3"));
        QVERIFY(store.open());
        Books books(&store, music.path());
        books.scan();
        QTRY_COMPARE(books.entries().size(), 1);
        const QString id = books.entries().at(0).toMap().value("contentId").toString();
        QVERIFY(books.openBook(id));

        // Every chapter, case aside, with a little of what's around the words.
        books.searchBook("PARAGRAPH");
        QTRY_VERIFY(!books.searching());
        QCOMPARE(books.hits().size(), 3);
        const QVariantMap first = books.hits().at(0).toMap();
        QCOMPARE(first.value("chapter").toInt(), 0);
        QCOMPARE(first.value("block").toInt(), 2);
        QVERIFY(first.value("snippet").toString().contains("First paragraph"));
        QCOMPARE(books.hits().at(2).toMap().value("chapter").toInt(), 1);
        QCOMPARE(books.hits().at(2).toMap().value("chapterTitle").toString(), QString("Chapter 2"));
        books.searchBook("nowhere at all");
        QTRY_VERIFY(!books.searching());
        QVERIFY(books.hits().isEmpty());

        // A bookmark keeps its place, its words and the user's note, after the book closes.
        const QString mark = books.addBookmark(2, 1, "");
        QVERIFY(!mark.isEmpty());
        books.setNote(mark, "  read this   again ");
        QVERIFY(!books.addBookmark(0, 3, "first").isEmpty());
        books.closeBook();
        QVERIFY(books.openBook(id));
        QCOMPARE(books.bookmarks().size(), 2);
        const QVariantMap kept = books.bookmarks().at(1).toMap();    // the book's order: chapter 0 first
        QCOMPARE(kept.value("chapter").toInt(), 2);
        QCOMPARE(kept.value("note").toString(), QString("read this again"));
        QCOMPARE(kept.value("excerpt").toString(), QString("Unbroken word and more."));
        QCOMPARE(kept.value("chapterTitle").toString(), QString("Chapter 3"));
        books.removeBookmark(mark);
        QCOMPARE(books.bookmarks().size(), 1);
    }

    void readAloudGoesAtHisPace() {
        QTemporaryDir dir;
        fakeVoices(dir.filePath("voices"));
        qputenv("FAKE_PIPER_ARGS", dir.filePath("args.txt").toUtf8());
        ReadAloud aloud({dir.filePath("voices")}, QString());
        aloud.setMuted(true);
        QCOMPARE(aloud.speed(), 1.0);
        aloud.faster(5);
        QCOMPARE(aloud.speed(), 1.5);
        aloud.setSpeed(9);
        QCOMPARE(aloud.speed(), 2.0);    // no faster than twice
        aloud.setSpeed(0.1);
        QCOMPARE(aloud.speed(), 0.5);
        aloud.setSpeed(1.25);
        QCOMPARE(aloud.speed(), 1.3);    // in tenths
        QSignalSpy ended(&aloud, &ReadAloud::chapterEnded);
        aloud.start({"Quick."}, 0, 0);
        QTRY_VERIFY_WITH_TIMEOUT(ended.size() == 1, 5000);
        QFile args(dir.filePath("args.txt"));
        QVERIFY(args.open(QIODevice::ReadOnly));
        // Piper's pace is a length: 1 / 1.3.
        QVERIFY(args.readAll().contains("--length_scale 0.769"));
        qunsetenv("FAKE_PIPER_ARGS");
    }

    void aBooksTextIsNeverAnArgumentOfKokoro() {
        // Every user of a computer can read a program's arguments.
        QTemporaryDir dir;
        const QString voices = dir.filePath("voices");
        QVERIFY(QDir().mkpath(voices + "/kokoro/engine/bin"));
        QVERIFY(QDir().mkpath(voices + "/kokoro/full"));
        QVERIFY(write(Kokoro::engineProgram(voices), "#!/bin/sh\n"));
        QVERIFY(write(dir.filePath("helper"), "#!/bin/sh\n"
                                              "echo \"$@\" > \"$(dirname \"$0\")/args\"\n"
                                              "cat > \"$(dirname \"$0\")/text\"\nexit 1\n"));
        const auto run = QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner;
        QVERIFY(QFile(Kokoro::engineProgram(voices)).setPermissions(run));
        QVERIFY(QFile(dir.filePath("helper")).setPermissions(run));
        ReadAloud aloud({voices}, "kokoro:full:am_adam");
        aloud.useKokoroHelper(dir.filePath("helper"));
        aloud.setMuted(true);
        aloud.start({"Secretword."}, 0, 0);
        QTRY_VERIFY(!aloud.error().isEmpty());    // the stand-in makes no sound
        QFile args(dir.filePath("args")), text(dir.filePath("text"));
        QVERIFY(args.open(QIODevice::ReadOnly) && text.open(QIODevice::ReadOnly));
        const QByteArray said = args.readAll();
        QVERIFY(said.startsWith("--kokoro-say "));
        QVERIFY(!said.contains("Secretword"));
        QCOMPARE(text.readAll().trimmed(), QByteArray("Secretword."));
    }

    void sleepStopsAfterItsTimeOrAtTheEnd() {
        QTemporaryDir dir;
        QVERIFY(tone(dir.filePath("a.opus"), 1));
        QVERIFY(tone(dir.filePath("b.opus"), 1));
        fakeVoices(dir.filePath("voices"));
        Player player;
        player.setMuted(true);
        ReadAloud aloud({dir.filePath("voices")}, QString());
        Sleep sleep(&player, &aloud);
        sleep.setMinuteLength(40);
        QSignalSpy fell(&sleep, &Sleep::fell);

        // Off, 15, 30, 45, 60, the end of this one, off again.
        QStringList modes;
        for (int i = 0; i < 6; ++i) {
            sleep.cycle();
            modes << sleep.mode();
        }
        QCOMPARE(modes, QStringList({"15", "30", "45", "60", "end", "off"}));

        // After its minutes: the music pauses.
        player.playQueue({dir.filePath("a.opus"), dir.filePath("b.opus")});
        player.cycleRepeat();    // all: it goes on until the timer stops it
        QTRY_VERIFY(player.playing());
        sleep.set("15");
        QVERIFY(sleep.minutesLeft() > 0);
        QTRY_VERIFY_WITH_TIMEOUT(fell.size() == 1, 3000);
        QTRY_VERIFY(!player.playing());
        QCOMPARE(sleep.mode(), QString("off"));

        // At the end of this one: the song ends and nothing plays after it.
        player.playQueue({dir.filePath("a.opus"), dir.filePath("b.opus")});
        QTRY_VERIFY(player.playing());
        sleep.set("end");
        QTRY_VERIFY_WITH_TIMEOUT(fell.size() == 2, 5000);
        QCOMPARE(player.queueIndex(), 0);
        QTRY_VERIFY(!player.playing());
        QCOMPARE(sleep.mode(), QString("off"));
        QVERIFY(!player.stopAfterCurrent());
        player.stop();
    }

    void voicesComeCheckedOrNotAtAll() {
        QTemporaryDir dir;
        FakeApi api;
        const QByteArray model = "a voice model, in short";
        const QString good = "en/en_GB/good/high/en_GB-good-high", fresh = "en/en_US/new/high/en_US-new-high",
                      broken = "it/it_IT/bad/medium/it_IT-bad-medium";
        auto entry = [](const QString &path, const QString &name, const QString &lang, const QString &country, const QByteArray &md5) {
            return QJsonObject{{"name", name}, {"quality", "high"},
                               {"language", QJsonObject{{"name_english", lang}, {"country_english", country}}},
                               {"files", QJsonObject{{path + ".onnx", QJsonObject{{"size_bytes", 23}, {"md5_digest", QString::fromLatin1(md5)}}},
                                                     {path + ".onnx.json", QJsonObject{{"size_bytes", 10}}}}}};
        };
        const QByteArray md5 = QCryptographicHash::hash(model, QCryptographicHash::Md5).toHex();
        api.bodies.insert("/voices.json", QJsonDocument(QJsonObject{
            {"en_GB-good-high", entry(good, "good", "English", "Great Britain", md5)},
            {"en_US-new-high", entry(fresh, "new", "English", "United States", md5)},
            {"it_IT-bad-medium", entry(broken, "bad", "Italian", "Italy", "0000")},
            // A name that would leave the voices folder: never listed.
            {"../../outside", entry(good, "out", "English", "Nowhere", md5)}}).toJson());
        // A voice this Piper speaks: each sound one letter. The newer kind spells some with two.
        api.bodies.insert("/" + good + ".onnx.json", QJsonDocument(QJsonObject{{"phoneme_id_map", QJsonObject{{"a", 1}, {"ə", 2}}}}).toJson());
        api.bodies.insert("/" + fresh + ".onnx.json", QJsonDocument(QJsonObject{{"phoneme_id_map", QJsonObject{{"aɪ", 1}}}}).toJson());
        api.bodies.insert("/" + broken + ".onnx.json", QJsonDocument(QJsonObject{{"phoneme_id_map", QJsonObject{{"a", 1}}}}).toJson());
        api.bodies.insert("/" + good + ".onnx", model);
        api.bodies.insert("/" + fresh + ".onnx", model);
        api.bodies.insert("/" + broken + ".onnx", model);

        Voices voices(dir.filePath("voices"), api.address() + "/");
        voices.setMuted(true);
        // Kokoro: nothing until asked; each archive checked, unpacked, removable.
        {
            const auto archive = [&](const QString &top, const QString &file, bool program) {
                const QString from = dir.filePath("pack-" + top);
                QDir().mkpath(from + '/' + top + '/' + QFileInfo(file).path());
                QFile f(from + '/' + top + '/' + file);
                if (!f.open(QIODevice::WriteOnly))
                    return Kokoro::Piece{};
                f.write("#!/bin/sh\n");
                f.close();
                if (program)
                    f.setPermissions(f.permissions() | QFileDevice::ExeOwner);
                QProcess::execute("tar", {"-cjf", from + ".tar.bz2", "-C", from, top});
                QFile packed(from + ".tar.bz2");
                if (!packed.open(QIODevice::ReadOnly))
                    return Kokoro::Piece{};
                const QByteArray bytes = packed.readAll();
                api.bodies.insert("/" + top + ".tar.bz2", bytes);
                return Kokoro::Piece{QUrl(api.address() + "/" + top + ".tar.bz2"),
                                     QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex(), bytes.size()};
            };
            Kokoro::Source source;
            source.engine = archive("engine-1", "bin/sherpa-onnx-offline-tts", true);
            source.packs = {{"full", "model.onnx", archive("full-1", "model.onnx", false)},
                            {"small", "model.int8.onnx", archive("small-1", "model.int8.onnx", false)}};
            source.packs[1].piece.sha256 = QByteArray(64, '0');
            voices.setKokoro(source);
            QCOMPARE(voices.packs().size(), 2);
            QVERIFY(!voices.packs().first().toMap().value("installed").toBool());
            QVERIFY(!QDir(dir.filePath("voices/kokoro")).exists());

            QSignalSpy refused(&voices, &Voices::failed);
            voices.download("kokoro-small");
            QTRY_COMPARE_WITH_TIMEOUT(refused.size(), 1, 20000);
            QVERIFY(!QDir(dir.filePath("voices/kokoro/small")).exists());

            QSignalSpy arrived(&voices, &Voices::downloaded);
            voices.download("kokoro-full");
            QTRY_VERIFY_WITH_TIMEOUT(voices.packs().first().toMap().value("installed").toBool(), 20000);
            QTRY_COMPARE(arrived.size(), 1);
            QCOMPARE(arrived.first().at(1).toString(), QString("kokoro:full:af_bella"));
            QVERIFY(voices.downloading().isEmpty());
            ReadAloud reads({dir.filePath("voices")}, "kokoro:full:am_adam");
            QCOMPARE(reads.voice(), QString("kokoro:full:am_adam"));
            QVERIFY(voices.remove("kokoro-full"));
            QVERIFY(!QDir(dir.filePath("voices/kokoro")).exists());
        }
        voices.load();
        QTRY_COMPARE(voices.catalogue().size(), 3);
        voices.setFilter("italy");
        QCOMPARE(voices.catalogue().size(), 1);
        voices.setFilter("");

        QSignalSpy downloaded(&voices, &Voices::downloaded);
        QSignalSpy failed(&voices, &Voices::failed);
        voices.download("en_GB-good-high");
        QTRY_COMPARE(downloaded.size(), 1);
        QVERIFY(QFile::exists(dir.filePath("voices/models/en_GB-good-high.onnx")));
        QVERIFY(QFile::exists(dir.filePath("voices/models/en_GB-good-high.onnx.json")));
        QCOMPARE(voices.catalogue().at(0).toMap().value("key").toString(), QString("en_GB-good-high"));    // the user's first
        QVERIFY(voices.catalogue().at(0).toMap().value("installed").toBool());

        // A newer voice is refused before its model is asked for.
        voices.download("en_US-new-high");
        QTRY_COMPARE(failed.size(), 1);
        QVERIFY(failed.last().at(1).toString().contains("newer Piper"));
        QVERIFY(!api.asked.join('\n').contains(fresh + ".onnx "));
        QVERIFY(!QFile::exists(dir.filePath("voices/models/en_US-new-high.onnx")));

        // One that comes damaged leaves nothing behind.
        voices.download("it_IT-bad-medium");
        QTRY_COMPARE(failed.size(), 2);
        QVERIFY(failed.last().at(1).toString().contains("damaged"));
        QVERIFY(!QFile::exists(dir.filePath("voices/models/it_IT-bad-medium.onnx")));

        QVERIFY(voices.remove("en_GB-good-high"));
        QVERIFY(!QFile::exists(dir.filePath("voices/models/en_GB-good-high.onnx")));
        QVERIFY(!voices.remove("../../etc/passwd"));
    }

    void picturesComeFromFilesFoldersAndYouTube() {
        QTemporaryDir dir, music;
        // A song with a picture inside, one without, in folders with and
        // without their own picture.
        QVERIFY(QDir(music.path()).mkpath("with") && QDir(music.path()).mkpath("bare") && QDir(music.path()).mkpath("art"));
        QImage red(64, 64, QImage::Format_RGB32);
        red.fill(Qt::red);
        QVERIFY(red.save(dir.filePath("red.png")));
        QVERIFY(tone(dir.filePath("plain.mp3"), 1));
        QCOMPARE(QProcess::execute("ffmpeg", {"-loglevel", "error", "-y", "-i", dir.filePath("plain.mp3"), "-i", dir.filePath("red.png"),
                                              "-map", "0", "-map", "1", "-c", "copy", "-id3v2_version", "3",
                                              "-disposition:v", "attached_pic", music.filePath("with/a.mp3")}), 0);
        QVERIFY(QFile::copy(dir.filePath("plain.mp3"), music.filePath("bare/b.mp3")));
        QVERIFY(QFile::copy(dir.filePath("plain.mp3"), music.filePath("art/c.mp3")));
        QImage blue(32, 32, QImage::Format_RGB32);
        blue.fill(Qt::blue);
        QVERIFY(blue.save(music.filePath("art/Cover.jpg")));
        QVERIFY(write(music.filePath("bare/cover.jpg"), "not a picture"));    // one that doesn't open is passed over

        FakeApi api;
        QFile png(dir.filePath("red.png"));
        QVERIFY(png.open(QIODevice::ReadOnly));
        api.body = png.readAll();
        Covers covers(dir.filePath("covers"), "ffmpeg", api.address());
        auto picture = [](const QString &url) { return QImage(QUrl(url).toLocalFile()); };

        // The picture inside the file, taken out and kept small.
        QCOMPARE(covers.url(music.filePath("with/a.mp3")), QString());
        QTRY_VERIFY(!covers.url(music.filePath("with/a.mp3")).isEmpty());
        QCOMPARE(picture(covers.url(music.filePath("with/a.mp3"))).pixelColor(10, 10).red() > 200, true);
        // None inside, none beside: none, noted, so it is asked only once.
        covers.url(music.filePath("bare/b.mp3"));
        QTRY_COMPARE(covers.pending(), 0);
        QCOMPARE(covers.url(music.filePath("bare/b.mp3")), QString());
        Covers again(dir.filePath("covers"), "ffmpeg", api.address());
        QCOMPARE(again.url(music.filePath("bare/b.mp3")), QString());
        QCOMPARE(again.pending(), 0);
        // None inside, but the folder has its own: that.
        covers.url(music.filePath("art/c.mp3"));
        QTRY_COMPARE(QUrl(covers.url(music.filePath("art/c.mp3"))).toLocalFile(), music.filePath("art/Cover.jpg"));
        // A folder: its own picture at once; else its first song's.
        QCOMPARE(QUrl(covers.url(music.filePath("art"))).toLocalFile(), music.filePath("art/Cover.jpg"));
        QCOMPARE(covers.url(music.filePath("with")), covers.url(music.filePath("with/a.mp3")));
        // A folder's mosaic: up to four songs, when it has no picture of its
        // own and two songs or more.
        QVERIFY(QFile::copy(dir.filePath("plain.mp3"), music.filePath("with/b.mp3")));
        QCOMPARE(covers.mosaicOf(music.filePath("with")), QStringList({music.filePath("with/a.mp3"), music.filePath("with/b.mp3")}));
        QVERIFY(covers.mosaicOf(music.filePath("art")).isEmpty());     // its own picture
        QVERIFY(covers.mosaicOf(music.filePath("bare")).isEmpty());    // one song
        // A station's logo, from its address on the web; only http(s).
        // This computer isn't the public internet: a logo there is left alone.
        const int before = api.asked.size();
        QCOMPARE(covers.logo("radio:u-0", api.address() + "/private.png"), QString());
        QTRY_COMPARE(covers.pending(), 0);
        QCOMPARE(api.asked.size(), before);
        covers.allowLocal(true);
        const QString logo = covers.logo("radio:u-1", api.address() + "/logo.png");
        QCOMPARE(logo, QString());
        QTRY_VERIFY(!covers.logo("radio:u-1", api.address() + "/logo.png").isEmpty());
        QVERIFY(api.asked.last().contains("/logo.png"));
        QCOMPARE(covers.logo("radio:u-2", "file:///etc/passwd"), QString());
        QCOMPARE(covers.logo("radio:u-3", "ftp://example.org/a.png"), QString());
        QCOMPARE(covers.pending(), 0);    // refused outright: never fetched (a file:// one would read this computer)
        QTest::qWait(100);
        QCOMPARE(covers.logo("radio:u-2", "file:///etc/passwd"), QString());
        // A book: an EPUB's cover; a PDF's first page; none for a book without.
        QVERIFY(QFile::copy(fixtureBook("covered"), dir.filePath("covered.epub")));
        QVERIFY(QFile::copy(fixtureBook("sample"), dir.filePath("plain.epub")));
        {
            QPdfWriter writer(dir.filePath("green.pdf"));
            QPainter painter(&writer);
            painter.fillRect(QRect(0, 0, writer.width(), writer.height()), Qt::green);
        }
        covers.url(dir.filePath("covered.epub"));
        covers.url(dir.filePath("green.pdf"));
        covers.url(dir.filePath("plain.epub"));
        QTRY_VERIFY(!covers.url(dir.filePath("covered.epub")).isEmpty());
        QCOMPARE(picture(covers.url(dir.filePath("covered.epub"))).pixelColor(5, 5).blue() > 200, true);
        QTRY_VERIFY(!covers.url(dir.filePath("green.pdf")).isEmpty());
        QCOMPARE(picture(covers.url(dir.filePath("green.pdf"))).pixelColor(20, 20).green() > 200, true);
        QTRY_COMPARE(covers.pending(), 0);
        QCOMPARE(covers.url(dir.filePath("plain.epub")), QString());
        // A YouTube song: its thumbnail; a key that isn't an id is never asked for.
        covers.url("yt:abcdef12345");
        QTRY_VERIFY(!covers.url("yt:abcdef12345").isEmpty());
        QVERIFY(api.asked.last().contains("/vi/abcdef12345/mqdefault.jpg"));
        const int asked = api.asked.size();
        QCOMPARE(covers.url("yt:../../x"), QString());
        QCOMPARE(covers.url("radio:abc"), QString());
        QTest::qWait(100);
        QCOMPARE(api.asked.size(), asked);
    }

    void windowBrowsesAndPlaysFromTheKeyboard() {
        // A temp language, theme and library, so the test never depends on the desktop's.
        QTemporaryDir dir, music;
        QVERIFY(makeMusic(music.path()));
        QVERIFY(tone(music.filePath("song 2.mp3"), 2));
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        Store store(dir.filePath("songbook.sqlite3"));
        QVERIFY(store.open());
        Library library(music.path(), &store);
        Likes likes(&store);
        QObject::connect(&likes, &Likes::changed, &library, &Library::refreshMarks);
        Player player;
        player.setMuted(true);

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("library", &library);
        engine.rootContext()->setContextProperty("player", &player);
        Indexer indexer(dir.filePath("unused.sqlite3"));
        engine.rootContext()->setContextProperty("indexer", &indexer);
        engine.rootContext()->setContextProperty("likes", &likes);
        Search search(&store, music.path());
        engine.rootContext()->setContextProperty("search", &search);
        Tags tags(&store);
        engine.rootContext()->setContextProperty("tags", &tags);
        AutoTags autoTags(QString(), music.path());
        engine.rootContext()->setContextProperty("autoTags", &autoTags);
        Lists lists(&store);
        engine.rootContext()->setContextProperty("lists", &lists);
        StreamServer streams;
        Online online(dir.filePath("cache"), &streams, &store, QFINDTESTDATA("fixtures/fake-yt-dlp"));
        engine.rootContext()->setContextProperty("online", &online);
        Downloads downloads(music.path(), &store, QFINDTESTDATA("fixtures/fake-yt-dlp"));
        engine.rootContext()->setContextProperty("downloads", &downloads);
        Imports imports(&store, music.path(), QFINDTESTDATA("fixtures/fake-yt-dlp"));
        imports.setFindOnline(true);
        engine.rootContext()->setContextProperty("imports", &imports);
        // The books in their own place, so the music folder lists as before.
        QVERIFY(QDir(dir.path()).mkpath("Books"));
        QVERIFY(QFile::copy(fixtureBook("sample"), dir.filePath("Books/Made Up.epub")));
        Books books(&store, dir.path());
        engine.rootContext()->setContextProperty("books", &books);
        Prefs prefs(dir.filePath("songbook.conf"));
        engine.rootContext()->setContextProperty("prefs", &prefs);
        fakeVoices(dir.filePath("voices"));
        ReadAloud readAloud({dir.filePath("voices")}, QString());
        readAloud.setMuted(true);
        engine.rootContext()->setContextProperty("readAloud", &readAloud);
        Audiobooks audiobooks(store.path(), books.folder(), dir.filePath("audiobooks.json"));
        engine.rootContext()->setContextProperty("audiobooks", &audiobooks);
        StationCheck stationCheck;
        engine.rootContext()->setContextProperty("stationCheck", &stationCheck);
        Dictionary dictionary;
        engine.rootContext()->setContextProperty("dictionary", &dictionary);
        Genres genres(nullptr);
        engine.rootContext()->setContextProperty("genres", &genres);
        Lyrics lyrics(nullptr);
        engine.rootContext()->setContextProperty("lyrics", &lyrics);
        Mixes mixes(nullptr, &player, QFINDTESTDATA("fixtures/fake-yt-dlp"));
        engine.rootContext()->setContextProperty("mixes", &mixes);
        Covers covers(dir.filePath("covers"), "ffmpeg", "http://127.0.0.1:1");
        engine.rootContext()->setContextProperty("covers", &covers);
        Exports exports(music.path());
        engine.rootContext()->setContextProperty("exports", &exports);
        Backup backup(&store, music.filePath("Exports"));
        engine.rootContext()->setContextProperty("backup", &backup);
        Sleep sleep(&player, &readAloud);
        engine.rootContext()->setContextProperty("sleep", &sleep);
        Voices voices(dir.filePath("voices"), "http://127.0.0.1:1/");
        engine.rootContext()->setContextProperty("voices", &voices);
        Radio radio(&store, "http://127.0.0.1:1");
        radio.configure(dir.filePath("radios.toml"), dir.filePath("no-cliamp"), QString());
        engine.rootContext()->setContextProperty("radio", &radio);
        QString none;
        QVERIFY(AddonRun::writeExample(dir.filePath("addons/librivox"), &none));
        Addons addons(dir.filePath("addons"), &prefs);
        engine.rootContext()->setContextProperty("addons", &addons);
        engine.rootContext()->setContextProperty("placedByShell", false);
        engine.rootContext()->setContextProperty("storeError", QString());
        engine.rootContext()->setContextProperty("guideTopics", guide::topics());
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));

        auto *list = item(window->contentItem(), "list");
        auto *place = item(window->contentItem(), "place");
        QVERIFY(list && place);
        // Your music: a heading and Liked above the folders, the lists below
        // them; the library's rows sit between.
        const int top = window->property("homeTop").toList().size();
        const int bottom = window->property("homeBottom").toList().size();
        QVERIFY(top > 0 && bottom > 0);
        auto home = [&](int rows) { return rows + top + bottom; };
        auto at = [&](int row) { return row + top; };
        auto choose = [&](int row) { list->setProperty("currentIndex", at(row)); };
        QTRY_COMPARE(list->property("count").toInt(), home(3));
        QCOMPARE(place->property("text").toString(), QString("Music"));

        // A folder opens in place, under itself, and stays chosen; ← on a
        // row inside closes it, and the folder is chosen again.
        choose(0);
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_COMPARE(list->property("count").toInt(), home(5));
        QTRY_COMPARE(list->property("currentIndex").toInt(), at(0));
        QVERIFY(!item(window->contentItem(), "crumb")->isVisible());
        QTest::keyClick(window, Qt::Key_Down);
        QCOMPARE(list->property("currentIndex").toInt(), at(1));
        QTest::keyClick(window, Qt::Key_Backspace);
        QTRY_COMPARE(list->property("count").toInt(), home(3));
        QTRY_COMPARE(list->property("currentIndex").toInt(), at(0));
        QCOMPARE(place->property("text").toString(), QString("Music"));
        // With a song chosen, a folder opening above it keeps the song chosen.
        choose(2);
        QCOMPARE(list->property("currentIndex").toInt(), at(2));
        library.enter(0);
        QTRY_COMPARE(list->property("count").toInt(), home(5));
        QTRY_COMPARE(list->property("currentIndex").toInt(), at(4));
        library.toggle(0);
        QTRY_COMPARE(list->property("count").toInt(), home(3));
        QTRY_COMPARE(list->property("currentIndex").toInt(), at(2));

        // Liked, the row above the folders, opens its list with a crumb back;
        // Backspace comes back to Your music with Liked chosen.
        list->setProperty("currentIndex", top - 1);
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_COMPARE(window->property("view").toString(), QString("liked"));
        auto *crumb = item(window->contentItem(), "crumb");
        QTRY_VERIFY(crumb->isVisible());
        QVERIFY(crumb->property("text").toString().contains("Liked"));
        QTest::keyClick(window, Qt::Key_Backspace);
        QTRY_COMPARE(window->property("view").toString(), QString("library"));
        QTRY_COMPARE(list->property("currentIndex").toInt(), top - 1);
        QVERIFY(!crumb->isVisible());

        // Esc, one step back each time: out of Liked; out of a folder; at the
        // top it hides the card (the music would play on), and it comes back.
        list->setProperty("currentIndex", top - 1);
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_COMPARE(window->property("view").toString(), QString("liked"));
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_COMPARE(window->property("view").toString(), QString("library"));
        choose(0);
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_COMPARE(list->property("count").toInt(), home(5));
        QTRY_COMPARE(list->property("currentIndex").toInt(), at(0));    // the list has settled
        QTest::keyClick(window, Qt::Key_Down);
        QTRY_COMPARE(list->property("currentIndex").toInt(), at(1));
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_COMPARE(list->property("count").toInt(), home(3));
        QTRY_COMPARE(list->property("currentIndex").toInt(), at(0));
        QVERIFY(window->isVisible());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!window->isVisible());
        window->show();
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));

        // Made for you: Most played opens as a list with its crumb, and back.
        {
            const QVariantList bottomRows = window->property("homeBottom").toList();
            int most = -1;
            for (int i = 0; i < bottomRows.size(); ++i)
                if (bottomRows.at(i).toMap().value("go") == "most")
                    most = i;
            QVERIFY(most >= 0);
            list->setProperty("currentIndex", list->property("count").toInt() - bottom + most);
        }
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_COMPARE(window->property("view").toString(), QString("most"));
        QVERIFY(crumb->property("text").toString().contains("Most played"));
        QTest::keyClick(window, Qt::Key_Backspace);
        QTRY_COMPARE(window->property("view").toString(), QString("library"));

        // The wheel over the song's strip: softer, then louder again.
        auto *strip = item(window->contentItem(), "seekBar");
        const int loud = player.volume();
        const QPointF over = strip->mapToScene(QPointF(strip->width() / 2, strip->height() / 2));
        QWheelEvent softer(over, window->mapToGlobal(over), QPoint(), QPoint(0, -120), Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
        QGuiApplication::sendEvent(window, &softer);
        QTRY_COMPARE(player.volume(), loud - 5);
        QWheelEvent louder(over, window->mapToGlobal(over), QPoint(), QPoint(0, 120), Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
        QGuiApplication::sendEvent(window, &louder);
        QTRY_COMPARE(player.volume(), loud);

        // The search box: held a second and dragged, it is the volume; a
        // plain click puts the keys in it.
        {
            auto *box = item(window->contentItem(), "volumeArea");
            QVERIFY(box);
            const QPoint from = box->mapToScene(QPointF(box->width() / 2, box->height() / 2)).toPoint();
            const QPoint to = box->mapToScene(QPointF(box->width() / 4, box->height() / 2)).toPoint();
            QTest::mousePress(window, Qt::LeftButton, Qt::NoModifier, from);
            QTRY_VERIFY_WITH_TIMEOUT(box->property("turning").toBool(), 3000);
            QTest::mouseMove(window, to);
            QTRY_VERIFY(qAbs(player.volume() - 25) <= 2);
            QTest::mouseRelease(window, Qt::LeftButton, Qt::NoModifier, to);
            QVERIFY(!item(window->contentItem(), "searchField")->hasActiveFocus());
            QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, from);
            QTRY_VERIFY(item(window->contentItem(), "searchField")->hasActiveFocus());
            QTest::keyClick(window, Qt::Key_Escape);
            player.setVolume(loud);
        }
        choose(0);

        // An empty folder isn't listed: the row after Albums is the first song.
        auto *empty = item(window->contentItem(), "empty");
        QTest::keyClick(window, Qt::Key_Down);
        QCOMPARE(list->property("currentIndex").toInt(), at(1));

        // Enter on a song plays it and the songs after it; Space pauses.
        QTest::keyClick(window, Qt::Key_Return);
        QCOMPARE(player.title(), QString("song 2"));
        QCOMPARE(player.queueLength(), 2);
        QTRY_VERIFY(player.playing());
        QTRY_VERIFY(item(window->contentItem(), "nowPlaying")->isVisible());
        // The round button shows pause while a song plays.
        auto glyphOf = [&](QQuickItem *button) {
            QString shown;
            std::function<void(QQuickItem *)> walk = [&](QQuickItem *i) {
                if (shown.isEmpty() && i->property("text").isValid() && !i->property("text").toString().isEmpty())
                    shown = i->property("text").toString();
                for (QQuickItem *c : i->childItems())
                    walk(c);
            };
            walk(button);
            return shown;
        };
        QTRY_COMPARE(glyphOf(item(window->contentItem(), "playButton")), QString(QChar(0xf04c)));
        QTest::keyClick(window, Qt::Key_Space);
        QTRY_VERIFY(!player.playing());

        // F likes the song under the cursor; 2 shows Liked; F there unlikes it.
        QTest::keyClick(window, Qt::Key_F);
        QCOMPARE(likes.entries().size(), 1);
        QTRY_VERIFY(library.entries().at(1).toMap().value("liked").toBool());
        QTest::keyClick(window, Qt::Key_2);
        QTRY_COMPARE(list->property("count").toInt(), 1);
        QCOMPARE(place->property("text").toString(), QString("1 song"));
        QTest::keyClick(window, Qt::Key_F);
        QTRY_COMPARE(list->property("count").toInt(), 0);
        QTRY_VERIFY(empty->isVisible());
        // An unlike can be undone from the notice.
        QQuickItem *undoLike = nullptr;
        QTRY_VERIFY((undoLike = item(window->contentItem(), "undo")) && undoLike->isVisible());
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier,
                          undoLike->mapToScene(QPointF(undoLike->width() / 2, undoLike->height() / 2)).toPoint());
        QTRY_COMPARE(likes.entries().size(), 1);
        QTest::keyClick(window, Qt::Key_F);
        QTRY_COMPARE(list->property("count").toInt(), 0);
        QTest::keyClick(window, Qt::Key_1);
        QTRY_COMPARE(list->property("count").toInt(), home(3));

        // / searches; letters type into the box, not the shortcuts; Esc leaves.
        QSqlDatabase db = store.db();
        QVERIFY(!Indexer::indexFile(db, music.filePath("song 2.mp3")).isEmpty());
        QVERIFY(!Indexer::indexFile(db, music.filePath("Song 10.opus")).isEmpty());
        search.reload();
        QTest::keyClick(window, '/');
        auto *field = item(window->contentItem(), "searchField");
        QTRY_VERIFY(field->hasActiveFocus());
        for (const char c : QByteArray("song 1"))
            QTest::keyClick(window, c);
        QTRY_COMPARE(search.query(), QString("song 1"));
        QCOMPARE(field->property("text").toString(), QString("song 1"));
        // One list for everything: your music's match at once, under its
        // heading; YouTube and SoundCloud asked once typing pauses.
        auto inGroup = [&](const QString &group) {
            int n = 0;
            for (const QVariant &r : window->property("searchRows").toList())
                n += r.toMap().value("group").toString() == group;
            return n;
        };
        auto headings = [&] {
            QStringList out;
            for (const QVariant &r : window->property("searchRows").toList())
                if (r.toMap().value("kind") == "header")
                    out << r.toMap().value("name").toString();
            return out;
        };
        QTRY_COMPARE(inGroup("mine"), 1);
        QCOMPARE(headings(), QStringList({"Your music", "YouTube", "SoundCloud"}));    // no radio on the song page
        QCOMPARE(window->property("onlineAsked").toString(), QString());    // typed, not sent
        field->forceActiveFocus();
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_COMPARE(window->property("onlineAsked").toString(), QString("song 1"));
        QTRY_VERIFY(inGroup("yt") > 0);
        // A pasted link: the list offers to import it, and Enter does.
        field->setProperty("text", "http://127.0.0.1:1/playlist/1");    // nothing listens: no network used
        QTRY_COMPARE(headings(), QStringList({"A link"}));
        QCOMPARE(window->property("searchRows").toList().at(1).toMap().value("id").toString(), QString("import"));
        QSignalSpy importTried(&imports, &Imports::failed);
        QSignalSpy importNoted(&imports, &Imports::imported);
        field->forceActiveFocus();
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_VERIFY_WITH_TIMEOUT(importTried.size() + importNoted.size() > 0 || imports.reading(), 5000);
        field->setProperty("text", "song 1");
        QTRY_COMPARE(inGroup("mine"), 1);
        field->setProperty("focus", true);
        // The n went into the box, not to the Next shortcut.
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_COMPARE(list->property("count").toInt(), home(3));
        QVERIFY(!field->hasActiveFocus());

        // The mouse alone: a right-click on a song opens its menu, each
        // action with its key; a click on one does it and closes the menu.
        choose(2);
        auto *rowMenu = window->findChild<QObject *>("rowMenu");
        QVERIFY(rowMenu);
        auto centre = [](QQuickItem *i) { return i->mapToScene(QPointF(i->width() / 2, i->height() / 2)).toPoint(); };
        auto *chosen = qvariant_cast<QQuickItem *>(list->property("currentItem"));
        QVERIFY(chosen);
        QTest::mouseClick(window, Qt::RightButton, Qt::NoModifier, centre(chosen));
        QTRY_VERIFY(rowMenu->property("opened").toBool());
        auto *menuItems = qvariant_cast<QQuickItem *>(rowMenu->property("contentItem"));
        QQuickItem *addItem = nullptr;
        QTRY_VERIFY((addItem = item(menuItems, "menu-queue")) != nullptr);
        QVERIFY(item(menuItems, "menu-like") && item(menuItems, "menu-mix") && item(menuItems, "menu-tag"));
        const int queued = player.queueLength();
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, centre(addItem));
        QTRY_COMPARE(player.queueLength(), queued + 1);
        QTRY_VERIFY(!rowMenu->property("visible").toBool());
        // The chosen row's heart button likes it, and again unlikes it (a
        // like makes the rows anew: the row is looked up each time).
        QQuickItem *heart = nullptr;
        auto findHeart = [&] {
            auto *row = qvariant_cast<QQuickItem *>(list->property("currentItem"));
            heart = row ? item(row, "rowAction-like") : nullptr;
            return heart && heart->isVisible();
        };
        QTRY_VERIFY(findHeart());
        // Two buttons and ⋯; the rest is in the menu. Rows are one height.
        {
            auto *row = qvariant_cast<QQuickItem *>(list->property("currentItem"));
            QVERIFY(item(row, "rowAction-play") && item(row, "rowMore"));
            QVERIFY(!item(row, "rowAction-queue") && !item(row, "rowAction-trash"));
            QCOMPARE(qRound(row->height()), 40);
        }
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, centre(heart));
        QTRY_COMPARE(likes.entries().size(), 1);
        QTRY_COMPARE(list->property("currentIndex").toInt(), at(2));    // still the same song
        QTRY_VERIFY(findHeart());
        QTest::qWait(QGuiApplication::styleHints()->mouseDoubleClickInterval() + 50);    // two clicks, not a double one
        QTest::mouseMove(window, centre(heart));
        QTRY_VERIFY(findHeart());
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, centre(heart));
        QTRY_COMPARE(likes.entries().size(), 0);
        // Asked for at the window's foot, the menu opens upward, all of it in.
        {
            QMetaObject::invokeMethod(window, "openRowMenu", Q_ARG(QVariant, at(2)), Q_ARG(QVariant, 40),
                                      Q_ARG(QVariant, window->height() - 20));
            QTRY_VERIFY(rowMenu->property("opened").toBool());
            const qreal y = rowMenu->property("y").toReal(), h = rowMenu->property("height").toReal();
            QVERIFY2(y >= 0 && h > 100 && y + h <= window->height(), qPrintable(QString("%1 %2").arg(y).arg(h)));
            QTest::keyClick(window, Qt::Key_Escape);
            QTRY_VERIFY(!rowMenu->property("visible").toBool());
        }
        // A wide window has two columns; the player keeps its size in the left one.
        {
            const QSize size = window->size();
            auto *strip = item(window->contentItem(), "seekBar");
            auto *side = item(window->contentItem(), "sideList");
            QVERIFY(!side->isVisible());
            for (int width : {900, 1280}) {
                window->resize(width, size.height());
                QTRY_VERIFY(window->property("wide").toBool());
                QTRY_COMPARE(qRound(strip->width()), 344);
                QVERIFY(side->isVisible());
                QTRY_COMPARE(qRound(list->mapToScene({0, 0}).x()), 384);
                QTRY_COMPARE(qRound(list->width()), width - 384);
            }
            window->resize(size);
            QTRY_VERIFY(!window->property("wide").toBool());
            QTRY_COMPARE(qRound(list->width()), size.width());
        }
        // A page of an add-on: a list, a search box, and nothing of its own.
        {
            FakePage fake;
            const int was = list->property("currentIndex").toInt();
            window->setProperty("pages", QVariantList{QVariantMap{{"id", "fake"}, {"name", "Fake"},
                                                                  {"source", QVariant::fromValue<QObject *>(&fake)}}});
            QMetaObject::invokeMethod(window, "show", Q_ARG(QVariant, "page:fake"));
            QTRY_COMPARE(list->property("count").toInt(), 1);
            QVERIFY(item(window->contentItem(), "tab-page:fake"));
            QTest::keyClick(window, Qt::Key_Return);
            QTRY_COMPARE(window->property("crumb").toString(), QString("Fake / A folder"));
            QTest::keyClick(window, Qt::Key_Return);
            QTRY_COMPARE(fake.played, QString("b"));
            QTest::keyClick(window, Qt::Key_Backspace);
            QTRY_COMPARE(window->property("crumb").toString(), QString());
            QTest::keyClick(window, '/');
            QTest::keyClick(window, 'x');
            QTest::keyClick(window, Qt::Key_Return);
            QTRY_COMPARE(fake.searched, QString("x"));
            QMetaObject::invokeMethod(window, "show", Q_ARG(QVariant, "library"));
            window->setProperty("pages", QVariantList());
            QTRY_VERIFY(list->property("count").toInt() > was);
            list->setProperty("currentIndex", was);
        }
        // Ctrl+K knows the tags: for the chosen song, and the page of them.
        {
            QVariant got;
            QMetaObject::invokeMethod(window, "commandList", Q_RETURN_ARG(QVariant, got));
            QStringList names;
            for (const QVariant &c : got.value<QJSValue>().toVariant().toList())
                names << c.toMap().value("name").toString();
            QVERIFY2(names.contains("Show your tags") && names.contains(QString::fromUtf8("Tag the chosen song…")), qPrintable(names.join('|')));
            QVERIFY2(names.contains("Kept from the radio") && names.contains("Rediscover") && names.contains(QString::fromUtf8("Add the chosen song to a list…")),
                     qPrintable(names.join('|')));
            // Your own names are offered once something is typed.
            QObject *box = window->findChild<QObject *>("commands");
            QObject *field = qvariant_cast<QObject *>(window->property("commandField"));
            QVERIFY(box && field);
            const QString mine = lists.create("Night drive");
            QVERIFY(!mine.isEmpty());
            const auto offered = [&](const QString &typed) {
                field->setProperty("text", typed);
                QStringList out;
                for (const QVariant &c : box->property("found").value<QJSValue>().toVariant().toList())
                    out << c.toMap().value("name").toString();
                return out;
            };
            QMetaObject::invokeMethod(box, "open");
            QVERIFY(!offered("").contains("Open Night drive"));
            QVERIFY2(offered("night").contains("Open Night drive"), qPrintable(offered("night").join('|')));
            QMetaObject::invokeMethod(box, "close");
            QTRY_VERIFY(!box->property("visible").toBool());
            field->setProperty("text", "");
            lists.remove(mine);
        }
        // A song kept from the radio is under Your music too.
        {
            const int was = list->property("currentIndex").toInt();
            QVERIFY(radio.keepHeard("Kept - Tune", "radio:x"));
            QMetaObject::invokeMethod(window, "show", Q_ARG(QVariant, "kept"));
            QTRY_COMPARE(list->property("count").toInt(), radio.heard().size());
            QCOMPARE(window->property("crumb").toString(), QString("Your music / Kept from the radio"));
            const QString id = radio.heard().first().toMap().value("id").toString();
            QTest::keyClick(window, Qt::Key_Backspace);
            QTRY_COMPARE(window->property("view").toString(), QString("library"));
            radio.forgetHeard(id);
            list->setProperty("currentIndex", was);
        }
        // Settings is the same size on every tab.
        {
            auto *box = window->findChild<QObject *>("settings");
            QMetaObject::invokeMethod(box, "open");
            QTRY_VERIFY(box->property("opened").toBool());
            QSet<int> heights;
            for (int tab = 0; tab < 6; ++tab) {
                box->setProperty("tab", tab);
                QTest::qWait(30);
                heights << qRound(box->property("height").toReal());
            }
            QCOMPARE(heights.size(), 1);
            QMetaObject::invokeMethod(box, "close");
            QTRY_VERIFY(!box->property("visible").toBool());
        }
        // The Menu key opens the chosen row's menu; Esc closes it.
        QTest::keyClick(window, Qt::Key_Menu);
        QTRY_VERIFY(rowMenu->property("opened").toBool());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!rowMenu->property("visible").toBool());

        // A adds the folder under the cursor to up next; 3 shows it.
        choose(0);
        const int before = player.queueLength();
        QTest::keyClick(window, Qt::Key_A);
        QCOMPARE(player.queueLength(), before + 2);
        QTest::keyClick(window, Qt::Key_3);
        QTRY_COMPARE(list->property("count").toInt(), player.upNext().size());
        QCOMPARE(place->property("text").toString(), QString("%1 songs").arg(player.upNext().size()));
        // X takes a song out of Up next; Undo on the notice puts it back
        // where it was.
        const QStringList order = player.queue();
        list->setProperty("currentIndex", 1);    // the song after the one playing
        QTest::keyClick(window, Qt::Key_X);
        QCOMPARE(player.queueLength(), order.size() - 1);
        auto *undo = item(window->contentItem(), "undo");
        QTRY_VERIFY(undo && undo->isVisible());
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, centre(undo));
        QTRY_COMPARE(player.queue(), order);
        QTRY_VERIFY(!undo->isVisible());
        // W: the lyrics take the list's place, the card above still there;
        // Esc puts the list back, and so does going anywhere.
        auto *lyricsPanel = window->findChild<QObject *>("lyrics");
        QTest::keyClick(window, Qt::Key_W);
        QTRY_VERIFY(lyricsPanel->property("opened").toBool());
        QCOMPARE(lyricsPanel->property("height").toReal(), list->height());
        auto *lyricsItem = qvariant_cast<QQuickItem *>(lyricsPanel->property("contentItem"));
        QVERIFY(lyricsItem);
        QTRY_COMPARE(lyricsItem->mapToScene(QPointF(0, 0)).y(), list->mapToScene(QPointF(0, 0)).y());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!lyricsPanel->property("visible").toBool());
        QTest::keyClick(window, Qt::Key_W);
        QTRY_VERIFY(lyricsPanel->property("opened").toBool());
        QMetaObject::invokeMethod(window, "show", Q_ARG(QVariant, QVariant(QString("liked"))));
        QTRY_VERIFY(!lyricsPanel->property("visible").toBool());
        QTest::keyClick(window, Qt::Key_3);
        // T on a song opens the tag box; a new name and Enter tag it; 4 lists it.
        QTest::keyClick(window, Qt::Key_1);
        QTRY_COMPARE(list->property("count").toInt(), home(3));
        choose(2);
        QTest::keyClick(window, Qt::Key_T);
        auto *tagBox = window->findChild<QObject *>("tagBox");
        QTRY_VERIFY(tagBox->property("opened").toBool());
        for (const char c : QByteArray("chill"))
            QTest::keyClick(window, c);
        QTest::keyClick(window, Qt::Key_Up);     // picks in the box, doesn't move the list
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_COMPARE(tags.entries().size(), 1);
        QCOMPARE(list->property("currentIndex").toInt(), at(2));    // the arrows and Enter stayed in the box
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!tagBox->property("visible").toBool());
        QTest::keyClick(window, Qt::Key_4);
        QTRY_COMPARE(list->property("count").toInt(), 1);
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_COMPARE(tags.open(), QString("chill"));
        QCOMPARE(list->property("count").toInt(), 1);
        QTest::keyClick(window, Qt::Key_Backspace);
        QTRY_COMPARE(tags.open(), QString());
        QTest::keyClick(window, Qt::Key_3);

        // Ctrl+E: the folder chosen goes out as a playlist into Exports.
        QTest::keyClick(window, Qt::Key_1);
        QTRY_COMPARE(list->property("count").toInt(), home(3));
        choose(0);
        QTest::keyClick(window, Qt::Key_E, Qt::ControlModifier);
        QTRY_VERIFY(QFileInfo::exists(music.filePath("Exports/Albums.m3u8")));
        QFile albums(music.filePath("Exports/Albums.m3u8"));
        QVERIFY(albums.open(QIODevice::ReadOnly));
        QCOMPARE(QString::fromUtf8(albums.readAll()).count(".flac") + 0, 1);

        // Tab goes round the bottom buttons' pages and Up next.
        QTest::keyClick(window, Qt::Key_1);
        QTest::keyClick(window, Qt::Key_Tab);
        QTRY_COMPARE(window->property("view").toString(), QString("radio"));
        QTest::keyClick(window, Qt::Key_Tab);
        QTRY_COMPARE(window->property("view").toString(), QString("books"));
        QTest::keyClick(window, Qt::Key_Tab);
        QTRY_COMPARE(window->property("view").toString(), QString("queue"));
        QTest::keyClick(window, Qt::Key_Tab);
        QTRY_COMPARE(window->property("view").toString(), QString("library"));
        QTest::keyClick(window, Qt::Key_3);

        // "-": not for me. The row fades, the song is skipped when it comes
        // up, and "-" again takes it back.
        QTest::keyClick(window, Qt::Key_1);
        QTRY_COMPARE(list->property("count").toInt(), home(3));
        choose(1);
        const QString song2 = QFileInfo(music.filePath("song 2.mp3")).absoluteFilePath();
        QTest::keyClick(window, Qt::Key_Minus);
        QTRY_VERIFY(likes.notForMe().contains(song2));
        QTRY_VERIFY(qvariant_cast<QQuickItem *>(list->property("currentItem"))->property("nope").toBool());
        player.playQueue({song2, music.filePath("Song 10.opus")});
        QTRY_COMPARE_WITH_TIMEOUT(player.path(), music.filePath("Song 10.opus"), 1000);    // skipped, not played out (it lasts 2 s)
        player.stop();
        choose(1);
        QTest::keyClick(window, Qt::Key_Minus);
        QTRY_VERIFY(likes.notForMe().isEmpty());
        QTest::keyClick(window, Qt::Key_3);

        // S shuffles and says so.
        QTest::keyClick(window, Qt::Key_S);
        QVERIFY(player.shuffle());
        QTRY_COMPARE(item(window->contentItem(), "notice")->property("text").toString(), QString("Shuffle on"));

        // 8: the books; Enter opens one in the reader, which takes the keys.
        QTest::keyClick(window, Qt::Key_8);
        // The user's reading atop the list (a line, passed over), then the book.
        QTRY_COMPARE(list->property("count").toInt(), 2);
        QTRY_COMPARE(list->property("currentIndex").toInt(), 1);
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_VERIFY(!books.openId().isEmpty());
        QQuickItem *reader = nullptr;
        QTRY_VERIFY((reader = item(window->contentItem(), "reader")) != nullptr);
        QTRY_VERIFY(reader->hasActiveFocus());
        // Close has its name, and no tool lies under it.
        {
            reader->setProperty("chrome", true);
            auto *close = item(window->contentItem(), "readerClose");
            auto *tools = item(window->contentItem(), "readerTools");
            QVERIFY(close && tools);
            QTRY_VERIFY(tools->mapToScene({tools->width(), 0}).x() <= close->mapToScene({0, 0}).x());
            reader->setProperty("chrome", false);
        }
        QTest::keyClick(window, Qt::Key_C);
        auto *chapterBox = window->findChild<QObject *>("chapters");
        QTRY_VERIFY(chapterBox->property("opened").toBool());
        QTest::keyClick(window, Qt::Key_Down);
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_COMPARE(books.chapter(), 1);
        QTRY_VERIFY(reader->hasActiveFocus());
        QTest::keyClick(window, Qt::Key_Right);              // past this short chapter's end: the next one
        QTRY_COMPARE(books.chapter(), 2);
        // Space reads aloud from the page's first paragraph, and goes on.
        QTest::keyClick(window, Qt::Key_Space);
        QTRY_VERIFY(readAloud.reading());
        QTRY_VERIFY_WITH_TIMEOUT(readAloud.sentence() > 0 || readAloud.block() > 0, 5000);
        // Paused, then another chapter chosen: the reading moves there with
        // it (its own words, still paused), not on through the old one.
        QTest::keyClick(window, Qt::Key_Space);
        QTRY_VERIFY(readAloud.paused());
        const QString said = dir.filePath("said-here.txt");
        qputenv("FAKE_PIPER_LOG", said.toUtf8());
        QTest::keyClick(window, Qt::Key_C);
        QTRY_VERIFY(chapterBox->property("opened").toBool());
        QTest::keyClick(window, Qt::Key_Up);
        QTest::keyClick(window, Qt::Key_Up);
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_COMPARE(books.chapter(), 0);
        QTRY_VERIFY(QFileInfo(said).size() > 0);
        QVERIFY(readAloud.reading() && readAloud.paused());
        QStringList here;
        for (const QString &block : books.blocks())
            here << ReadAloud::sentencesOf(block);
        QFile saidFile(said);
        QVERIFY(saidFile.open(QIODevice::ReadOnly));
        for (const QString &line : QString::fromUtf8(saidFile.readAll()).split('\n', Qt::SkipEmptyParts))
            QVERIFY2(here.contains(line), qPrintable(line));
        qunsetenv("FAKE_PIPER_LOG");
        QTest::keyClick(window, Qt::Key_S);
        QTRY_VERIFY(!readAloud.reading());
        // V: the voice panel; ] there reads faster; Esc closes it.
        QTest::keyClick(window, Qt::Key_V);
        auto *voicePanel = window->findChild<QObject *>("voicePicker");
        QTRY_VERIFY(voicePanel->property("opened").toBool());
        const double pace = readAloud.speed();
        QTest::keyClick(window, Qt::Key_BracketRight);
        QTRY_VERIFY(readAloud.speed() > pace);
        readAloud.setSpeed(pace);
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!voicePanel->property("visible").toBool());
        // O: the display panel; → makes the text bigger.
        QTRY_VERIFY(reader->hasActiveFocus());
        QTest::keyClick(window, Qt::Key_O);
        auto *displayPanel = window->findChild<QObject *>("display");
        QTRY_VERIFY(displayPanel->property("opened").toBool());
        const int size = reader->property("textSize").toInt();
        QTest::keyClick(window, Qt::Key_Right);
        QTRY_COMPARE(reader->property("textSize").toInt(), size + 1);
        QTest::keyClick(window, Qt::Key_Left);
        // The typeface (sans, serif, mono) and the page (the user's theme, paper,
        // sepia, night): kept for next time; the page's colour is the reader's.
        const QColor themed = reader->property("color").value<QColor>();
        for (int i = 0; i < 3; ++i)
            QTest::keyClick(window, Qt::Key_Down);
        QTest::keyClick(window, Qt::Key_Right);
        QTRY_COMPARE(reader->property("typeface").toString(), QString("serif"));
        QTest::keyClick(window, Qt::Key_Down);
        QTest::keyClick(window, Qt::Key_Left);
        QTRY_COMPARE(reader->property("page").toString(), QString("night"));
        QTRY_COMPARE(reader->property("color").value<QColor>(), QColor("#000000"));
        QCOMPARE(prefs.value("reader/typeface").toString(), QString("serif"));
        QCOMPARE(prefs.value("reader/page").toString(), QString("night"));
        // Back as they were.
        QTest::keyClick(window, Qt::Key_Right);
        QTest::keyClick(window, Qt::Key_Up);
        QTest::keyClick(window, Qt::Key_Left);
        QTRY_COMPARE(reader->property("typeface").toString(), QString("sans"));
        QTRY_COMPARE(reader->property("color").value<QColor>(), themed);
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!displayPanel->property("visible").toBool());
        QTRY_VERIFY(reader->hasActiveFocus());

        // W: a word's meaning (looked up online; off here, so nothing is sent).
        dictionary.setEnabled(false);
        QTest::keyClick(window, Qt::Key_W);
        auto *meaningPanel = window->findChild<QObject *>("meaning");
        QTRY_VERIFY(meaningPanel->property("opened").toBool());
        for (const char c : QByteArray("calm"))
            QTest::keyClick(window, c);
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_COMPARE(dictionary.word(), QString("calm"));
        QCOMPARE(dictionary.error(), QString("Word meanings are off (Settings)"));
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!meaningPanel->property("visible").toBool());
        QTRY_VERIFY(reader->hasActiveFocus());

        // / searches the whole book; ↓ and Enter go to what it found.
        QTest::keyClick(window, Qt::Key_Slash);
        auto *finder = window->findChild<QObject *>("finder");
        QTRY_VERIFY(finder->property("opened").toBool());
        for (const char c : QByteArray("first"))
            QTest::keyClick(window, c);
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_VERIFY(!books.searching() && !books.hits().isEmpty());
        QTest::keyClick(window, Qt::Key_Down);
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_VERIFY(!finder->property("visible").toBool());
        QTRY_COMPARE(books.chapter(), 0);
        // M marks the page, with a note; B lists them; X takes one away.
        QTRY_VERIFY(reader->hasActiveFocus());
        QTest::keyClick(window, Qt::Key_M);
        auto *marker = window->findChild<QObject *>("marker");
        QTRY_VERIFY(marker->property("opened").toBool());
        for (const char c : QByteArray("look"))
            QTest::keyClick(window, c);
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_COMPARE(books.bookmarks().size(), 1);
        QCOMPARE(books.bookmarks().at(0).toMap().value("note").toString(), QString("look"));
        QTRY_VERIFY(reader->hasActiveFocus());
        QTest::keyClick(window, Qt::Key_B);
        auto *marks = window->findChild<QObject *>("marks");
        QTRY_VERIFY(marks->property("opened").toBool());
        QTest::keyClick(window, Qt::Key_X);
        QTRY_VERIFY(books.bookmarks().isEmpty());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!marks->property("visible").toBool());
        QTest::keyClick(window, Qt::Key_S);                 // the window's keys are off while reading: no shuffle change
        QCOMPARE(player.shuffle(), true);
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(books.openId().isEmpty());
        QCOMPARE(books.place().value("chapter").toInt(), 0);    // where the search took it
        QTest::keyClick(window, Qt::Key_1);
        QTRY_COMPARE(list->property("count").toInt(), home(3));

        // 9: the radio; the cursor passes over headings; + adds a station of the user's own.
        QTest::keyClick(window, Qt::Key_9);
        QTRY_VERIFY(list->property("count").toInt() >= 3);
        QTest::keyClick(window, Qt::Key_Plus);
        auto *stationBox = window->findChild<QObject *>("stationBox");
        QTRY_VERIFY(stationBox->property("opened").toBool());
        for (const char c : QByteArray("https://mine.example/live"))
            QTest::keyClick(window, c);
        QTest::keyClick(window, Qt::Key_Return);
        for (const char c : QByteArray("My Station"))
            QTest::keyClick(window, c);
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_VERIFY(!stationBox->property("visible").toBool());
        QFile mine(dir.filePath("radios.toml"));
        QVERIFY(mine.open(QIODevice::ReadOnly));
        QVERIFY(mine.readAll().contains("name = \"My Station\""));
        // The cursor lands on it, not on the heading above it.
        const auto onRow = [&] {    // the radio row under the cursor (no mix started yet, so none above)
            const int i = list->property("currentIndex").toInt();
            return i >= 0 && i < radio.home().size() ? radio.home().at(i).toMap().value("name").toString() : QString();
        };
        QTRY_COMPARE(onRow(), QString("My Station"));
        QTest::keyClick(window, Qt::Key_Up);
        QCOMPARE(onRow(), QString("My Station"));
        // A song kept from a station: Enter on it looks for it on YouTube.
        QVERIFY(radio.keepHeard(QString::fromUtf8("Tape Records - \xef\xbb\xbfTern \xe2\x80\x93 Lantern"), "radio:none"));
        int kept = -1;
        QTRY_VERIFY([&] {
            for (int i = 0; i < radio.home().size(); ++i)
                if (radio.home().at(i).toMap().value("kind") == "heard")
                    kept = i;
            return kept >= 0;
        }());
        list->setProperty("currentIndex", kept);
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_COMPARE(field->property("text").toString(), QString("Tape Records - Tern - Lantern"));
        QTRY_VERIFY(!online.searching().value("yt").toBool());
        // Typed in YouTube's box, Enter searches (the Enter shortcut once
        // took the key first and played the row instead).
        QTest::keyClick(window, Qt::Key_1);
        QTest::keyClick(window, Qt::Key_5);
        QTest::keyClick(window, '/');
        QTRY_VERIFY(field->hasActiveFocus());
        for (const char c : QByteArray("calm"))
            QTest::keyClick(window, c);
        QTest::keyClick(window, Qt::Key_Return);
        QCOMPARE(window->property("onlineAsked").toString(), QString("calm"));    // Enter asks at once
        QTRY_VERIFY(!online.searching().value("yt").toBool());
        QVERIFY(!online.results().value("yt").toList().isEmpty());
        QCOMPARE(player.queueLength() > 0 && player.path().startsWith("yt:"), false);    // nothing was played
        // The first YouTube song, under its heading in the one list (once
        // SoundCloud has answered too, so the list is still).
        QTRY_VERIFY(!online.searching().value("sc").toBool());
        QTRY_VERIFY(inGroup("yt") > 0);
        {
            const QVariantList rows = window->property("searchRows").toList();
            for (int i = 0; i < rows.size(); ++i)
                if (rows.at(i).toMap().value("group") == "yt") {
                    list->setProperty("currentIndex", i);
                    break;
                }
        }
        QTest::qWait(200);    // the list scrolls the chosen row into view on its next frame
        // D saves the chosen online song.
        const QString first = online.results().value("yt").toList().at(0).toMap().value("path").toString();
        QVERIFY(tone(dir.filePath("saved.opus"), 1));
        qputenv("FAKE_SONG", dir.filePath("saved.opus").toUtf8());    // what the stand-in yt-dlp hands out
        QSignalSpy saved(&downloads, &Downloads::finished);
        QSignalSpy failedSave(&downloads, &Downloads::failed);
        QVERIFY(QQmlExpression(qmlContext(window), window, QString("radioFound['%1'] = true").arg(first)).evaluate().toBool());
        QTest::keyClick(window, Qt::Key_D);
        QTRY_VERIFY_WITH_TIMEOUT(saved.size() == 1 || failedSave.size() == 1, 10000);
        QTRY_VERIFY_WITH_TIMEOUT(saved.size() == 1, 10000);
        QCOMPARE(saved.at(0).at(0).toString(), first);
        QTRY_VERIFY(tags.tagsAt(saved.at(0).at(1).toString()).contains("Radio"));
        qunsetenv("FAKE_SONG");
        // Shift+Y: a YouTube mix from the song chosen; the radio page keeps it.
        QSignalSpy mixed(&mixes, &Mixes::started);
        QTest::keyClick(window, Qt::Key_Y, Qt::ShiftModifier);
        QTRY_COMPARE(mixed.size(), 1);
        player.stop();    // the stand-in's songs don't play: it would skip on through them
        QCOMPARE(player.queue().first(), first);    // the mix starts with the song chosen
        QVERIFY(player.queueLength() > 1);
        QCOMPARE(mixes.mixes().size(), 1);
        player.stop();
        // From the radio the box searches stations only; one of its rows
        // searches the world's stations, and opens the radio with them.
        QTest::keyClick(window, Qt::Key_Escape);
        QTest::keyClick(window, Qt::Key_9);
        QTest::keyClick(window, '/');
        QTRY_VERIFY(field->hasActiveFocus());
        for (const char c : QByteArray("jazz"))
            QTest::keyClick(window, c);
        QTest::keyClick(window, Qt::Key_Return);
        QCOMPARE(window->property("view").toString(), QString("search"));
        {
            const QVariantList rows = window->property("searchRows").toList();
            int world = -1;
            for (int i = 0; i < rows.size(); ++i)
                if (rows.at(i).toMap().value("id") == "world")
                    world = i;
            QVERIFY(world >= 0);
            list->setProperty("currentIndex", world);
        }
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_COMPARE(window->property("view").toString(), QString("radio"));
        QVERIFY(radio.searched());
        QTRY_VERIFY(!radio.searching());
        radio.clear();
        QTest::keyClick(window, Qt::Key_1);

        // Settings: the radio's, by the keyboard.
        auto *settings = window->findChild<QObject *>("settings");
        QMetaObject::invokeMethod(settings, "open");
        QTRY_VERIFY(settings->property("opened").toBool());
        // Back up your marks: a click writes one into Exports.
        {
            settings->setProperty("tab", 3);
            auto *settingsItems = qvariant_cast<QQuickItem *>(settings->property("contentItem"));
            QQuickItem *backUp = nullptr;
            QTRY_VERIFY((backUp = item(settingsItems, "marks-0")) != nullptr);
            QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier,
                              backUp->mapToScene(QPointF(backUp->width() / 2, backUp->height() / 2)).toPoint());
            QTRY_COMPARE(backup.backups().size(), 1);
            QMetaObject::invokeMethod(settings, "close");
            QTRY_VERIFY(!settings->property("visible").toBool());
            QMetaObject::invokeMethod(settings, "open");    // the keys below start from the top again
            QTRY_VERIFY(settings->property("opened").toBool());
        }
        // Parts can be hidden, one always stays; an add-on gets a button.
        {
            auto shows = [&](const char *id, bool on) {
                QVariant done;
                QMetaObject::invokeMethod(window, "setShown", Q_RETURN_ARG(QVariant, done),
                                          Q_ARG(QVariant, QString(id)), Q_ARG(QVariant, on));
                return done.toBool();
            };
            const QString before = window->property("view").toString();
            auto go = [&](const char *view) { QMetaObject::invokeMethod(window, "show", Q_ARG(QVariant, QString(view))); };
            QVERIFY(shows("song", false));
            QCOMPARE(window->property("view").toString(), QString("radio"));
            go("library");
            QCOMPARE(window->property("view").toString(), QString("radio"));
            QVERIFY(shows("book", false));
            QVERIFY(!shows("radio", false));
            QVERIFY(shows("song", true));
            QVERIFY(shows("book", true));
            go(qPrintable(before));
        }
        settings->setProperty("tab", 1);
        QVERIFY(radio.hideBroken());
        QTest::keyClick(window, Qt::Key_Down);
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_VERIFY(!radio.hideBroken());
        QTest::keyClick(window, Qt::Key_Down);
        QTest::keyClick(window, Qt::Key_Down);
        QTest::keyClick(window, Qt::Key_Return);
        QCOMPARE(radio.minBitrate(), 64);
        QTest::keyClick(window, Qt::Key_Left);
        QCOMPARE(radio.minBitrate(), 0);
        QTest::keyClick(window, Qt::Key_Tab);
        QCOMPARE(settings->property("tab").toInt(), 2);
        QTest::keyClick(window, Qt::Key_Escape);
        if (settings->property("narrow").toBool()) {    // a narrow window goes back to the menu first
            QVERIFY(settings->property("inMenu").toBool());
            QTest::keyClick(window, Qt::Key_Escape);
        }
        QTRY_VERIFY(!settings->property("visible").toBool());

        auto *help = window->findChild<QObject *>("help");
        QTest::keyClick(window, '?');
        QTRY_VERIFY(help->property("opened").toBool());
        // Longer than the card: the keys scroll it to its last rows.
        {
            auto *helpList = window->findChild<QQuickItem *>("helpList");
            QVERIFY(helpList);
            QTRY_VERIFY(helpList->hasActiveFocus());
            QVERIFY(helpList->property("contentHeight").toReal() > helpList->height());
            QTest::keyClick(window, Qt::Key_Down);
            QTRY_VERIFY(helpList->property("contentY").toReal() > 0);
        }
        // A Material popup animates out: `opened` drops at once, `visible` after.
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!help->property("visible").toBool());
        // The title leads to the playing song, its folders opened.
        {
            player.stop();
            QString song;
            for (QDirIterator it(library.root() + "/Albums", {"*.mp3", "*.opus", "*.flac", "*.ogg", "*.m4a", "*.wav"},
                                 QDir::Files, QDirIterator::Subdirectories); it.hasNext() && song.isEmpty();)
                song = it.next();
            QVERIFY(!song.isEmpty());
            library.setOpenFolders({});
            player.restore({{"queue", QJsonArray{song}}, {"index", 0}});
            QQuickItem *title = nullptr;
            QTRY_VERIFY((title = item(window->contentItem(), "titleJump")) != nullptr && title->isVisible() && title->width() > 0);
            QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier,
                              title->mapToScene(QPointF(title->width() / 2, title->height() / 2)).toPoint());
            const auto chosen = [&] {
                const int row = list->property("currentIndex").toInt() - window->property("homeTop").toList().size();
                return row >= 0 && row < library.entries().size() ? library.entries().at(row).toMap().value("path").toString() : QString();
            };
            QCOMPARE(window->property("view").toString(), QString("library"));
            QTRY_COMPARE(chosen(), song);
            player.stop();
        }
        // Each section has its own player.
        {
            const auto shown = [&](const char *name) {
                auto *button = item(window->contentItem(), name);
                return button && button->isVisible();
            };
            // Each player button keeps its place from page to page.
            auto places = [&] {
                QList<int> x;
                for (const char *name : {"sleepMark", "previous", "playButton", "next", "settingsButton"})
                    x << qRound(item(window->contentItem(), name)->mapToScene({0, 0}).x());
                return x;
            };
            QTRY_COMPARE(window->property("slide").toInt(), 0);
            const QList<int> onSong = places();
            QTest::keyClick(window, Qt::Key_9);
            QTRY_COMPARE(window->property("deck").toString(), QString("radio"));
            QTRY_COMPARE(window->property("slide").toInt(), 0);
            QTRY_COMPARE(places(), onSong);
            QVERIFY(!shown("shuffle") && !shown("repeat") && !shown("lyricsButton") && !shown("place-queue"));
            QVERIFY(shown("findSong") && shown("likeButton"));
            QTest::keyClick(window, Qt::Key_8);
            QTRY_COMPARE(window->property("deck").toString(), QString("book"));
            QVERIFY(shown("speed") && shown("back") && shown("forward") && shown("bookmarkButton") && shown("chaptersButton"));
            QTRY_COMPARE(places(), onSong);
            QVERIFY(!shown("shuffle") && !shown("likeButton"));
            // Space listens to the book from the card, the reader out of
            // sight; the place is kept, and the text opens where it got to.
            QTest::keyClick(window, Qt::Key_Space);
            QTRY_VERIFY(readAloud.reading());
            QVERIFY(window->property("quietBook").toBool() && !window->property("reading").toBool());
            QTRY_VERIFY_WITH_TIMEOUT(readAloud.sentence() > 0 || readAloud.block() > 0 || books.chapter() > 0, 5000);
            QTest::keyClick(window, Qt::Key_Space);
            QTRY_VERIFY(readAloud.paused());
            const int chapter = books.chapter(), block = readAloud.block();
            QTRY_COMPARE(books.place().value("block").toInt(), block);
            QCOMPARE(books.place().value("chapter").toInt(), chapter);
            QMetaObject::invokeMethod(window, "showText", Q_ARG(QVariant, QVariant()));
            QVERIFY(window->property("reading").toBool());
            QCOMPARE(books.chapter(), chapter);
            const QString open = books.openId();
            QMetaObject::invokeMethod(window, "shutBook");
            QTRY_VERIFY(!window->property("reading").toBool());
            books.openBook(open);
            QCOMPARE(books.place().value("chapter").toInt(), chapter);
            QMetaObject::invokeMethod(window, "shutBook");
            QTest::keyClick(window, Qt::Key_1);
            QTRY_COMPARE(window->property("deck").toString(), QString("song"));
            QVERIFY(shown("shuffle") && shown("lyricsButton") && !shown("speed") && !shown("findSong"));
        }
        // Up next: a row dragged with the mouse takes the other's place.
        {
            player.setResolver([](const QString &, std::function<void(const QUrl &, const QString &)>) {});
            player.playQueue({"yt:aaaaaaaa", "yt:bbbbbbbb", "yt:cccccccc", "yt:dddddddd"});
            QTest::keyClick(window, Qt::Key_1);
            QTest::keyClick(window, Qt::Key_3);
            QTRY_COMPARE(list->property("count").toInt(), 4);
            QTest::qWait(400);    // the page's slide
            const auto middle = [&](int i) {
                list->setProperty("currentIndex", i);
                QQuickItem *row = qvariant_cast<QQuickItem *>(list->property("currentItem"));
                return row->mapToScene(QPointF(60, row->height() / 2)).toPoint();
            };
            const QPoint to = middle(1), from = middle(3);
            QTest::mousePress(window, Qt::LeftButton, Qt::NoModifier, from);
            for (int step = 1; step <= 8; ++step)
                QTest::mouseMove(window, from + (to - from) * step / 8);
            QTest::mouseRelease(window, Qt::LeftButton, Qt::NoModifier, to);
            QTRY_COMPARE(player.queue(), (QStringList{"yt:aaaaaaaa", "yt:dddddddd", "yt:bbbbbbbb", "yt:cccccccc"}));
            // Saved as a list of the user's own, by name.
            QMetaObject::invokeMethod(window, "saveUpNext");
            auto *listBox = window->findChild<QObject *>("listBox");
            QTRY_VERIFY(listBox->property("opened").toBool());
            for (const char c : QByteArray("keep"))
                QTest::keyClick(window, c);
            QTest::keyClick(window, Qt::Key_Return);
            QTRY_VERIFY(!listBox->property("visible").toBool());
            QCOMPARE(lists.entries().size(), 1);
            QCOMPARE(lists.entries().first().toMap().value("songs").toInt(), 4);
            QTest::keyClick(window, Qt::Key_X, Qt::ShiftModifier);
            QTRY_COMPARE(player.queueLength(), 1);
            player.stop();
            QTest::keyClick(window, Qt::Key_1);
        }
        // The line for adding shows only where there is something to add.
        {
            QTest::keyClick(window, Qt::Key_1);
            QTRY_VERIFY(!item(window->contentItem(), "addBar")->isVisible());
            QMetaObject::invokeMethod(window, "show", Q_ARG(QVariant, "imports"));
            QTRY_VERIFY(item(window->contentItem(), "addBar")->isVisible());
            QTest::keyClick(window, Qt::Key_1);
        }
        // Waiting for sound: the sign comes, and stays while the wait lasts.
        {
            player.setResolver([](const QString &, std::function<void(const QUrl &, const QString &)>) {});
            player.playQueue({"yt:abcdefgh"});
            QTRY_VERIFY(window->property("waitingSound").toBool());
            QTest::qWait(700);
            QVERIFY(window->property("waitingSound").toBool());
            auto *shade = item(window->contentItem(), "waitingShade");
            QVERIFY(shade && shade->isVisible());
            player.stop();
            QTRY_VERIFY(!window->property("waitingSound").toBool());
        }

        player.stop();
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);

        // Ctrl+K: a few letters and Enter do it.
        {
            auto *box = window->findChild<QObject *>("commands");
            window->requestActivate();
            QTest::keyClick(window, Qt::Key_K, Qt::ControlModifier);
            QTRY_VERIFY(box->property("opened").toBool());
            auto *field = window->findChild<QQuickItem *>("commandField");
            QTRY_VERIFY(field->hasActiveFocus());
            for (const char c : QByteArray("all ke"))
                QTest::keyClick(window, c);
            QTest::keyClick(window, Qt::Key_Return);
            QTRY_VERIFY(!box->property("visible").toBool());
            auto *keys = window->findChild<QObject *>("help");
            QTRY_VERIFY(keys->property("opened").toBool());
            QTest::keyClick(window, Qt::Key_Escape);
            QTRY_VERIFY(!keys->property("visible").toBool());
        }

        // An assistant's requests the window answers: settings and pages.
        {
            auto ai = [&](const QJsonObject &r) {
                QVariant done;
                QMetaObject::invokeMethod(window, "aiDo", Q_RETURN_ARG(QVariant, done),
                                          Q_ARG(QVariant, QString::fromUtf8(QJsonDocument(r).toJson(QJsonDocument::Compact))));
                return QJsonDocument::fromJson(done.toString().toUtf8()).object();
            };
            const QString all = ai({{"do", "settings"}}).value("said").toString();
            QVERIFY(all.contains("Hide slow ones: off"));
            QVERIFY(!all.contains("AI control") && !all.contains("Last.fm key"));
            QString slow;
            for (const QString &line : all.split('\n'))
                if (line.contains("Hide slow ones"))
                    slow = line.left(line.lastIndexOf(':'));
            QVERIFY(ai({{"do", "set"}, {"name", slow}, {"value", "on"}}).value("ok").toBool());
            QVERIFY(radio.hideSlow());
            QVERIFY(!ai({{"do", "set"}, {"name", slow}, {"value", "maybe"}}).value("ok").toBool());
            QVERIFY(ai({{"do", "set"}, {"name", slow}, {"value", "off"}}).value("ok").toBool());
            QVERIFY(!radio.hideSlow());
            QVERIFY(!ai({{"do", "set"}, {"name", "General › Add-ons › AI control"}, {"value", "off"}}).value("ok").toBool());
            const int volume = player.volume();
            ai({{"do", "volume"}, {"level", 40}});
            QCOMPARE(player.volume(), 40);
            player.setVolume(volume);
            QVERIFY(ai({{"do", "show"}, {"page", "radio"}}).value("ok").toBool());
            QCOMPARE(window->property("view").toString(), QString("radio"));
            QVERIFY(ai({{"do", "stations"}}).value("ok").toBool());
            QVERIFY(ai({{"do", "pause"}}).isEmpty());    // left to the player
            QVERIFY(!ai({{"do", "play"}, {"ids", QJsonArray{"yt:../../x"}}}).value("ok").toBool());
            // Lists: made when new, played by name, whatever the letters' case.
            const QString song = "yt:aaaaaaaaaaa";
            QVERIFY(ai({{"do", "list_add"}, {"name", "By AI"}, {"ids", QJsonArray{song}}, {"names", QJsonObject{{song, "A tune"}}}}).value("ok").toBool());
            QVERIFY(ai({{"do", "lists"}}).value("said").toString().contains("By AI"));
            QVERIFY(!ai({{"do", "play"}, {"ids", QJsonArray{"list:nobody"}}}).value("ok").toBool());
            QVERIFY(ai({{"do", "books"}}).value("ok").toBool() && ai({{"do", "up_next"}}).value("ok").toBool());
            QVERIFY(ai({{"do", "kept"}}).value("ok").toBool() && ai({{"do", "tags"}}).value("ok").toBool());
            for (const QVariant &l : lists.entries())
                if (l.toMap().value("name") == "By AI")
                    lists.remove(l.toMap().value("id").toString());
            ai({{"do", "show"}, {"page", "songs"}});
        }

        // Enter on a show opens it; Enter on an episode plays it.
        {
            // The bottom row shows every name or none, whatever the width.
            const QSize size = window->size();
            QList<bool> seen;
            for (int width = 320; width <= 900; width += 20) {
                window->resize(width, size.height());
                QTest::qWait(30);
                QList<bool> shown;
                for (const char *id : {"song", "radio", "book"}) {
                    auto *label = item(window->contentItem(), QString("tabName-") + id);
                    if (label)
                        shown << label->isVisible();
                }
                QVERIFY(shown.size() >= 3);
                QVERIFY2(shown.count(shown.first()) == shown.size(), qPrintable(QString::number(width)));
                seen << shown.first();
            }
            QVERIFY(seen.contains(true));
            window->resize(size);
            // The tour ends at the guide, which keeps the keys after the tour is gone.
            auto *tour = window->findChild<QObject *>("tour");
            QVERIFY(tour && QMetaObject::invokeMethod(tour, "open"));
            QTRY_VERIFY(tour->property("opened").toBool());
            for (int i = 0; i < 4; ++i)
                QTest::keyClick(window, Qt::Key_Right);
            QCOMPARE(tour->property("step").toInt(), 4);
            QTest::keyClick(window, Qt::Key_O);
            auto *fromTour = window->findChild<QObject *>("guide");
            QTRY_VERIFY(fromTour->property("opened").toBool() && !tour->property("visible").toBool());
            QTest::keyClick(window, Qt::Key_J);
            QTest::keyClick(window, Qt::Key_J);
            QCOMPARE(fromTour->property("pick").toInt(), 2);
            QTest::keyClick(window, Qt::Key_Escape);
            QTRY_VERIFY(!fromTour->property("visible").toBool());
            // Opened by name (Ctrl+K), it keeps them too.
            auto *byName = window->findChild<QObject *>("commands");
            QVERIFY(byName);
            QTest::keyClick(window, Qt::Key_K, Qt::ControlModifier);
            QTRY_VERIFY(byName->property("opened").toBool());
            for (const Qt::Key key : {Qt::Key_G, Qt::Key_U, Qt::Key_I, Qt::Key_D, Qt::Key_E})
                QTest::keyClick(window, key);
            QTest::keyClick(window, Qt::Key_Return);
            QTRY_VERIFY(fromTour->property("opened").toBool() && !byName->property("visible").toBool());
            QTest::keyClick(window, Qt::Key_J);
            QCOMPARE(fromTour->property("pick").toInt(), 1);
            QTest::keyClick(window, Qt::Key_Escape);
            QTRY_VERIFY(!fromTour->property("visible").toBool());
            // And opened from Settings.
            auto *settings = window->findChild<QObject *>("settings");
            QVERIFY(settings && QMetaObject::invokeMethod(settings, "open"));
            QTRY_VERIFY(settings->property("opened").toBool());
            settings->setProperty("toGuide", true);    // as its Guide row does
            QVERIFY(QMetaObject::invokeMethod(settings, "close"));
            QTRY_VERIFY(fromTour->property("opened").toBool() && !settings->property("visible").toBool());
            QTest::keyClick(window, Qt::Key_J);
            QCOMPARE(fromTour->property("pick").toInt(), 1);
            QTest::keyClick(window, Qt::Key_Escape);
            QTRY_VERIFY(!fromTour->property("visible").toBool());
            // The guide has the keys while it is open: none reaches the list.
            auto *guidePage = window->findChild<QObject *>("guide");
            QVERIFY(guidePage);
            const QString view = window->property("view").toString();
            QVERIFY(QMetaObject::invokeMethod(guidePage, "open"));
            QTRY_VERIFY(guidePage->property("opened").toBool());
            QTest::keyClick(window, Qt::Key_J);
            QCOMPARE(guidePage->property("pick").toInt(), 1);
            QTest::keyClick(window, Qt::Key_Return);
            QCOMPARE(guidePage->property("topic").toInt(), 1);
            QTest::keyClick(window, Qt::Key_Backspace);
            QCOMPARE(guidePage->property("topic").toInt(), -1);
            QTest::keyClick(window, Qt::Key_Slash);
            for (const Qt::Key key : {Qt::Key_M, Qt::Key_A, Qt::Key_R, Qt::Key_K})
                QTest::keyClick(window, key);
            QTRY_VERIFY(guidePage->property("words").toString() == "mark");
            QTest::keyClick(window, Qt::Key_Escape);
            QTRY_VERIFY(!guidePage->property("opened").toBool());
            QCOMPARE(window->property("view").toString(), view);
            // An add-on someone shared: from Settings, looked at, added off, removed.
            auto *sized = qobject_cast<QQuickWindow *>(window);
            const QSize before = sized->size();
            sized->resize(900, 700);
            QTemporaryDir shared;
            for (const char *name : {"addon.json", "main.js"})
                QVERIFY(QFile::copy(QFINDTESTDATA("../src/addon-example/") + name, shared.filePath(name)));
            auto *addonBox = window->findChild<QObject *>("addonBox");
            QVERIFY(addonBox && QMetaObject::invokeMethod(settings, "open"));
            QTRY_VERIFY(settings->property("opened").toBool());
            settings->setProperty("tab", 4);
            QVERIFY(QMetaObject::invokeMethod(addonBox, "open"));
            QTRY_VERIFY(addonBox->property("opened").toBool());
            const int had = addons.all().size();
            for (const QChar &c : shared.path())
                QTest::keyClick(window, c.toLatin1());
            QTest::keyClick(window, Qt::Key_Return);
            QTRY_VERIFY(addons.offer().contains("id"));
            const QString grabs = qEnvironmentVariable("SONGBOOK_GRABS");
            const auto grab = [&](const char *name) {
                if (!grabs.isEmpty()) {
                    QTest::qWait(250);
                    qobject_cast<QQuickWindow *>(window)->grabWindow().save(grabs + "/" + name);
                }
            };
            grab("addon-look.png");
            const QString added = addons.offer().value("id").toString();
            QVERIFY(addons.add());
            QCOMPARE(addons.all().size(), had + 1);
            QTest::keyClick(window, Qt::Key_Escape);
            QTRY_VERIFY(!addonBox->property("visible").toBool());
            QVERIFY(settings->property("opened").toBool());    // back where it was opened

            // Its own page: switched on it is in the menu; removed, it is gone.
            auto *content = qvariant_cast<QQuickItem *>(settings->property("contentItem"));
            const auto click = [&](QQuickItem *on, Qt::MouseButton button) {
                QTest::mouseClick(window, button, Qt::NoModifier, on->mapToScene(QPointF(on->width() / 2, on->height() / 2)).toPoint());
            };
            addons.setOn(added, true);
            const QString entry = "settingsTab-x:" + added;
            QQuickItem *mine = nullptr;
            QTRY_VERIFY((mine = item(content, qPrintable(entry))) != nullptr);
            grab("settings-all.png");
            click(mine, Qt::LeftButton);
            QCOMPARE(settings->property("tab").toInt(), 5);
            QQuickItem *gone = nullptr;
            QTRY_VERIFY((gone = item(content, "addonRemove")) != nullptr);
            grab("settings-one.png");
            QTest::qWait(50);
            click(mine = item(content, qPrintable(entry)), Qt::RightButton);
            auto *menu = window->findChild<QObject *>("rowMenu");
            QTRY_VERIFY(menu->property("opened").toBool());
            grab("settings-menu.png");
            QTest::keyClick(window, Qt::Key_Escape);
            QTRY_VERIFY(!menu->property("visible").toBool());
            QVERIFY(settings->property("opened").toBool());
            const QByteArray data = qgetenv("XDG_DATA_HOME");
            QVERIFY(QDir().mkpath(shared.filePath("data")));
            qputenv("XDG_DATA_HOME", shared.filePath("data").toUtf8());
            const auto back = qScopeGuard([&] { data.isEmpty() ? void(qunsetenv("XDG_DATA_HOME")) : void(qputenv("XDG_DATA_HOME", data)); });
            QTRY_VERIFY((gone = item(content, "addonRemove")) != nullptr);
            click(gone, Qt::LeftButton);
            QCOMPARE(addons.all().size(), had + 1);    // asked first
            QTRY_VERIFY((gone = item(content, "addonRemove")) != nullptr);
            click(gone, Qt::LeftButton);
            QTRY_COMPARE(addons.all().size(), had);
            QCOMPARE(settings->property("tab").toInt(), 4);

            // A narrow window: the menu first, then a page, and back.
            QMetaObject::invokeMethod(settings, "close");
            QTRY_VERIFY(!settings->property("visible").toBool());
            sized->resize(400, 700);
            QTRY_VERIFY(settings->property("narrow").toBool());
            QMetaObject::invokeMethod(settings, "open");
            QTRY_VERIFY(settings->property("opened").toBool() && settings->property("inMenu").toBool());
            grab("settings-narrow.png");
            QTest::keyClick(window, Qt::Key_Down);
            QTest::keyClick(window, Qt::Key_Return);
            QVERIFY(!settings->property("inMenu").toBool());
            grab("settings-narrow-page.png");
            QTest::keyClick(window, Qt::Key_Escape);
            QVERIFY(settings->property("inMenu").toBool() && settings->property("opened").toBool());
            QTest::keyClick(window, Qt::Key_Escape);
            QTRY_VERIFY(!settings->property("visible").toBool());
            sized->resize(before);
        }
    }
};

// Never on the user's desktop, however the tests are started: Omarchy sets
// QT_QPA_PLATFORM to wayland, and a test window would open on the user's screen.
int main(int argc, char **argv) {
    qputenv("QT_QPA_PLATFORM", "offscreen");
    QGuiApplication app(argc, argv);
    app.setAttribute(Qt::AA_Use96Dpi, true);
    SongbookTests tests;
    QTEST_SET_MAIN_SOURCE_PATH
    return QTest::qExec(&tests, argc, argv);
}
#include "songbook_tests.moc"
