#include "imports.h"
#include "netguard.h"

#include <memory>

#include <QRegularExpression>

#include <QNetworkReply>

#include <QNetworkAccessManager>

#include "matching.h"
#include "online.h"
#include "readers.h"
#include "store.h"

#include <QDateTime>
#include <QDir>
#include <cmath>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QSqlQuery>
#include <QStandardPaths>
#include <QUrl>
#include <QUrlQuery>
#include <QUuid>

namespace {

constexpr qint64 mostFileBytes = 20 * 1024 * 1024;

QVariantMap songOfRow(const QSqlQuery &q) {
    // ordinal, title, artist, album, duration_ms, link
    QVariantMap song{{"title", q.value(1).toString()}};
    if (!q.value(2).isNull())
        song.insert("artist", q.value(2).toString());
    if (!q.value(3).isNull())
        song.insert("album", q.value(3).toString());
    if (q.value(4).toLongLong() > 0)
        song.insert("duration", q.value(4).toLongLong() / 1000.0);
    return song;
}

} // namespace

Imports::Imports(Store *store, const QString &musicRoot, const QString &ytdlp, QObject *parent)
    : QObject(parent), m_store(store), m_root(musicRoot),
      m_ytdlp(ytdlp.isEmpty() ? QStandardPaths::findExecutable("yt-dlp") : ytdlp) {
    reload();
    // Imports left matching last time go on.
    matchNext();
}

Imports::~Imports() {
    for (QProcess *p : {m_search, m_reading, m_other}) {
        if (p) {
            p->disconnect(this);
            p->kill();
        }
    }
}

void Imports::announce(const QString &id) {
    for (const QVariant &e : m_entries)
        if (e.toMap().value("id") == id)
            emit imported(id, e.toMap().value("name").toString(), e.toMap().value("songs").toInt());
}

QString Imports::openName() const {
    for (const QVariant &e : m_entries)
        if (e.toMap().value("id") == m_open)
            return e.toMap().value("name").toString();
    return QString();
}

void Imports::reload() {
    m_entries.clear();
    m_rows.clear();
    if (!m_store) {
        emit changed();
        return;
    }
    QSqlQuery q(m_store->db());
    q.exec("SELECT i.import_id, i.name, i.source_label, "
           "SUM(r.status = 'found'), SUM(r.status = 'unsure'), SUM(r.status = 'none'), SUM(r.status = 'pending'), COUNT(r.ordinal) "
           "FROM imports i LEFT JOIN import_rows r ON r.import_id = i.import_id "
           "GROUP BY i.import_id ORDER BY i.created_at_ms DESC");
    while (q.next())
        m_entries.append(QVariantMap{{"kind", "import"}, {"id", q.value(0)}, {"name", q.value(1)}, {"source", q.value(2)},
                                     {"found", q.value(3).toInt() + q.value(4).toInt()}, {"none", q.value(5).toInt()},
                                     {"pending", q.value(6).toInt()}, {"songs", q.value(7).toInt()}});
    for (QVariant &v : m_entries) {
        QVariantMap e = v.toMap();
        const QString label = e.value("source").toString();
        if (!label.startsWith("http"))
            continue;
        const QString host = QUrl(label).host().toLower();
        const QString from = host.endsWith("youtube.com") || host == "youtu.be" ? "yt" : host.endsWith("soundcloud.com") ? "sc" : QString();
        e.insert("link", label);
        e.insert("from", from);
        e.insert("source", from.isEmpty() ? host : Online::sourceName(from));
        v = e;
    }
    // A pasted list has no name of its own: it is told apart by its first song.
    for (QVariant &v : m_entries) {
        QVariantMap e = v.toMap();
        if (e.value("name").toString() != "Pasted songs")
            continue;
        q.prepare("SELECT COALESCE(i.title, r.title), COALESCE(i.creator, r.artist) FROM import_rows r "
                  "LEFT JOIN items i ON i.content_id = r.matched_content_id WHERE r.import_id = ? ORDER BY r.ordinal LIMIT 1");
        q.addBindValue(e.value("id"));
        if (!q.exec() || !q.next() || q.value(0).toString().isEmpty())
            continue;
        const QString artist = q.value(1).toString(), title = q.value(0).toString();
        QString name = artist.isEmpty() ? title : artist + " - " + title;
        const int more = e.value("songs").toInt() - 1;
        if (more > 0)
            name += "  +" + QString::number(more);
        e.insert("name", name);
        v = e;
    }
    if (!m_open.isEmpty()) {
        // A matched song shows what it matched; it plays from a file of the user's
        // when it has one, else from its source.
        q.prepare("SELECT r.ordinal, r.title, r.artist, r.status, r.matched_content_id, i.title, i.creator, "
                  "(SELECT a.locator FROM assets a WHERE a.content_id = r.matched_content_id AND a.locator LIKE 'file://%' LIMIT 1), "
                  "m.liked_at_ms "
                  "FROM import_rows r LEFT JOIN items i ON i.content_id = r.matched_content_id "
                  "LEFT JOIN item_marks m ON m.content_id = r.matched_content_id "
                  "WHERE r.import_id = ? ORDER BY r.ordinal");
        q.addBindValue(m_open);
        q.exec();
        while (q.next()) {
            const QString status = q.value(3).toString();
            const QString id = q.value(4).toString();
            const QString file = q.value(7).isNull() ? QString() : q.value(7).toString().mid(7);
            const QString path = !file.isEmpty() ? file : Online::isOnline(id) ? id : QString();
            const bool playable = (status == "found" || status == "unsure") && !path.isEmpty();
            const QString wanted = q.value(2).isNull() ? q.value(1).toString() : q.value(2).toString() + " - " + q.value(1).toString();
            m_rows.append(QVariantMap{{"kind", "song"}, {"name", wanted}, {"ordinal", q.value(0).toInt()}, {"status", status}, {"path", playable ? path : QString()},
                                      {"contentId", id}, {"playable", playable}, {"liked", !q.value(8).isNull()},
                                      {"source", playable ? q.value(5).toString() : QString()}});
        }
    }
    emit changed();
}

void Imports::insertRows(const QString &id, const QVariantList &songs, int from) {
    QSqlQuery q(m_store->db());
    for (int i = 0; i < std::min<int>(int(songs.size()), Readers::mostSongs); ++i) {
        const QVariantMap s = songs.at(i).toMap();
        const QString title = s.value("title").toString().trimmed();
        if (title.isEmpty())
            continue;
        const double duration = s.value("duration").toDouble();
        // A YouTube link, or a song a playlist link listed, is found at once.
        const QString key = s.value("key").toString().isEmpty() && !s.value("id").toString().isEmpty()
            ? "yt:" + s.value("id").toString() : s.value("key").toString();
        q.prepare("INSERT INTO import_rows(import_id, ordinal, title, artist, album, duration_ms, link, status, matched_content_id) "
                  "VALUES(?, ?, ?, ?, ?, ?, ?, ?, ?)");
        q.addBindValue(id);
        q.addBindValue(from + i);
        q.addBindValue(title.left(300));
        q.addBindValue(s.value("artist").toString().isEmpty() ? QVariant() : s.value("artist"));
        q.addBindValue(s.value("album").toString().isEmpty() ? QVariant() : s.value("album"));
        q.addBindValue(duration > 0 ? QVariant(qint64(std::round(duration * 1000))) : QVariant());
        q.addBindValue(s.value("link").toString().isEmpty() ? QVariant() : s.value("link"));
        if (!key.isEmpty()) {
            m_store->upsertOnline(key, title == "YouTube video" ? QString() : title, s.value("artist").toString(),
                                  qint64(duration * 1000));
            q.addBindValue("found");
            q.addBindValue(key);
        } else {
            q.addBindValue("pending");
            q.addBindValue(QVariant());
        }
        q.exec();
    }
}

void Imports::deliver(const QString &name, const QString &label, const QVariantList &songs) {
    const QString id = std::exchange(m_refreshing, QString());
    if (id.isEmpty())
        return announce(create(name, "link", label, songs));
    // Only what the import doesn't have yet, after what it has.
    QSet<QString> have;
    int last = -1;
    QSqlQuery q(m_store->db());
    q.prepare("SELECT ordinal, title, matched_content_id FROM import_rows WHERE import_id = ?");
    q.addBindValue(id);
    q.exec();
    while (q.next()) {
        last = std::max(last, q.value(0).toInt());
        have << q.value(1).toString().toLower() << q.value(2).toString();
    }
    QVariantList fresh;
    for (const QVariant &v : songs) {
        const QVariantMap s = v.toMap();
        const QString key = !s.value("key").toString().isEmpty() ? s.value("key").toString()
                          : !s.value("id").toString().isEmpty() ? "yt:" + s.value("id").toString() : QString();
        const QString title = s.value("title").toString().trimmed().left(300).toLower();
        if (key.isEmpty() ? !have.contains(title) : !have.contains(key))
            fresh << s;
    }
    if (!fresh.isEmpty()) {
        insertRows(id, fresh, last + 1);
        localPass(id);
    }
    reload();
    matchNext();
    emit noted(fresh.isEmpty() ? tr("Nothing new at that link") : tr("%n new songs", "", int(fresh.size())));
}

void Imports::refresh(const QString &id) {
    for (const QVariant &v : std::as_const(m_entries)) {
        const QVariantMap e = v.toMap();
        const QString link = e.value("link").toString();
        if (e.value("id") != id || link.isEmpty() || reading())
            continue;
        m_refreshing = id;
        importLink(link);
        if (!m_reading && !m_pageBusy)    // it failed before it began
            m_refreshing.clear();
        return;
    }
}

QStringList Imports::toDownload(const QString &id) const {
    QStringList out;
    if (!m_store)
        return out;
    QSqlQuery q(m_store->db());
    q.prepare("SELECT DISTINCT r.matched_content_id FROM import_rows r WHERE r.import_id = ? AND r.status IN ('found', 'unsure') "
              "AND NOT EXISTS (SELECT 1 FROM assets a WHERE a.content_id = r.matched_content_id AND a.locator LIKE 'file://%') "
              "ORDER BY r.ordinal");
    q.addBindValue(id);
    q.exec();
    while (q.next())
        if (Online::isOnline(q.value(0).toString()))
            out << q.value(0).toString();
    return out;
}

void Imports::findOthers(int row) {
    if (m_open.isEmpty() || row < 0 || row >= m_rows.size() || !QFileInfo(m_ytdlp).isExecutable())
        return;
    if (m_other) {
        m_other->disconnect(this);
        m_other->kill();
        m_other->deleteLater();
    }
    m_other = new QProcess(this);
    const QString wanted = m_rows.at(row).toMap().value("name").toString();
    connect(m_other, &QProcess::finished, this, [this, row](int, QProcess::ExitStatus) {
        QProcess *done = std::exchange(m_other, nullptr);
        done->deleteLater();
        QVariantList results;
        for (const QByteArray &line : done->readAllStandardOutput().split('\n')) {
            const QJsonObject o = QJsonDocument::fromJson(line).object();
            if (!o.value("id").toString().isEmpty())
                results << QVariantMap{{"id", o.value("id").toString()}, {"title", o.value("title").toString()},
                                       {"artist", o.value("uploader").toString(o.value("channel").toString())},
                                       {"duration", o.value("duration").toDouble()}};
        }
        emit others(row, results);
    });
    m_other->start(m_ytdlp, {"--flat-playlist", "-j", "--no-warnings", "ytsearch6:" + wanted});
}

void Imports::pick(int row, const QVariantMap &result) {
    if (m_open.isEmpty() || row < 0 || row >= m_rows.size() || result.value("id").toString().isEmpty())
        return;
    const QString key = "yt:" + result.value("id").toString();
    m_store->upsertOnline(key, result.value("title").toString(), result.value("artist").toString(),
                          qint64(result.value("duration").toDouble() * 1000));
    QSqlQuery q(m_store->db());
    q.prepare("UPDATE import_rows SET status = 'found', matched_content_id = ? WHERE import_id = ? AND ordinal = ?");
    q.addBindValue(key);
    q.addBindValue(m_open);
    q.addBindValue(m_rows.at(row).toMap().value("ordinal"));
    q.exec();
    reload();
}

QStringList Imports::newInDownloads() const {
    static const QStringList wanted{"*.mp3", "*.opus", "*.m4a", "*.flac", "*.ogg", "*.wav", "*.aac",
                                    "*.m3u", "*.m3u8", "*.pls", "*.xspf", "*.csv"};
    QStringList out;
    if (m_downloads.isEmpty() || QDir(m_downloads) == QDir(m_root))
        return out;
    for (const QFileInfo &f : QDir(m_downloads).entryInfoList(wanted, QDir::Files, QDir::Name)) {
        const QFileInfo there(m_root + "/Song/" + f.fileName());
        if (!there.exists() || there.size() != f.size())
            out << f.absoluteFilePath();
    }
    return out;
}

int Imports::takeDownloads() {
    static const QStringList lists{"m3u", "m3u8", "pls", "xspf", "csv"};
    const QString folder = m_root + "/Song";
    int songs = 0;
    QStringList files;
    for (const QString &from : newInDownloads()) {
        const QFileInfo f(from);
        const bool isList = lists.contains(f.suffix().toLower());
        // A list goes in as an import; its copy marks it as taken.
        const QString to = folder + '/' + f.fileName();
        if (!QDir().mkpath(folder) || QFileInfo::exists(to) || !QFile::copy(from, to))
            continue;
        if (isList)
            files << from;
        else
            ++songs;
    }
    for (const QString &file : files)
        importFile(file);
    emit filesAdded();
    emit changed();
    return songs;
}

QString Imports::create(const QString &name, const QString &kind, const QString &label, const QVariantList &songs) {
    const QString id = "imp_" + QUuid::createUuid().toString(QUuid::Id128).left(16);
    QSqlDatabase db = m_store->db();
    db.transaction();
    QSqlQuery q(db);
    q.prepare("INSERT INTO imports(import_id, name, source_kind, source_label, created_at_ms) VALUES(?, ?, ?, ?, ?)");
    q.addBindValue(id);
    q.addBindValue(name.isEmpty() ? QStringLiteral("Imported list") : name.left(200));
    q.addBindValue(kind);
    q.addBindValue(label.left(200));
    q.addBindValue(QDateTime::currentMSecsSinceEpoch());
    q.exec();
    insertRows(id, songs, 0);
    db.commit();
    localPass(id);
    reload();
    matchNext();
    return id;
}

void Imports::localPass(const QString &importId) {
    // The user's files, as the matcher sees them: the words of title and artist.
    QList<Matching::Local> local;
    QSqlQuery q(m_store->db());
    q.exec("SELECT DISTINCT i.content_id, i.title, i.creator, i.duration_ms FROM items i "
           "JOIN assets a ON a.content_id = i.content_id WHERE a.locator LIKE 'file://%'");
    while (q.next()) {
        QSet<QString> words;
        for (const QString &w : Matching::words(q.value(1).toString()) + Matching::words(q.value(2).toString()))
            words << w;
        local << Matching::Local{q.value(0).toString(), words, q.value(3).toLongLong() / 1000.0};
    }
    if (local.isEmpty())
        return;
    q.prepare("SELECT ordinal, title, artist, album, duration_ms, link FROM import_rows WHERE import_id = ? AND status = 'pending'");
    q.addBindValue(importId);
    q.exec();
    QList<QPair<int, QString>> found;
    while (q.next()) {
        const QString id = Matching::matchLocal(songOfRow(q), local);
        if (!id.isEmpty())
            found.append({q.value(0).toInt(), id});
    }
    for (const auto &[ordinal, id] : found) {
        QSqlQuery u(m_store->db());
        u.prepare("UPDATE import_rows SET status = 'found', matched_content_id = ? WHERE import_id = ? AND ordinal = ?");
        u.addBindValue(id);
        u.addBindValue(importId);
        u.addBindValue(ordinal);
        u.exec();
    }
}

void Imports::setFindOnline(bool on) {
    if (on == m_findOnline)
        return;
    m_findOnline = on;
    if (!on)
        m_asked.clear();
    emit changed();
    matchNext();
}

int Imports::openPending() const {
    for (const QVariant &e : m_entries)
        if (e.toMap().value("id") == m_open)
            return e.toMap().value("pending").toInt();
    return 0;
}

void Imports::findOpen() {
    if (m_open.isEmpty())
        return;
    if (!m_asked.contains(m_open))
        m_asked << m_open;
    m_waiting.clear();
    emit changed();
    matchNext();
}

void Imports::matchNext() {
    if ((!m_findOnline && m_asked.isEmpty()) || !m_store || m_search || !m_waiting.isEmpty() || !QFileInfo(m_ytdlp).isExecutable())
        return;
    QSqlQuery q(m_store->db());
    const QString only = m_findOnline ? QString()
        : "AND r.import_id IN (" + QStringList(m_asked.size(), "?").join(',') + ") ";
    q.prepare("SELECT r.ordinal, r.title, r.artist, r.album, r.duration_ms, r.link, r.import_id FROM import_rows r "
              "JOIN imports i ON i.import_id = r.import_id WHERE r.status = 'pending' " + only +
              "ORDER BY i.created_at_ms, r.ordinal LIMIT 1");
    if (!m_findOnline)
        for (const QString &id : std::as_const(m_asked))
            q.addBindValue(id);
    q.exec();
    if (!q.next())
        return;
    const QVariantMap song = songOfRow(q);
    const int ordinal = q.value(0).toInt();
    const QString importId = q.value(6).toString();
    m_search = new QProcess(this);
    emit changed();
    connect(m_search, &QProcess::finished, this, [this, song, ordinal, importId](int code, QProcess::ExitStatus) {
        QProcess *done = std::exchange(m_search, nullptr);
        done->deleteLater();
        QVariantList results;
        for (const QByteArray &line : done->readAllStandardOutput().split('\n')) {
            const QJsonObject o = QJsonDocument::fromJson(line).object();
            if (!o.value("id").toString().isEmpty())
                results << QVariantMap{{"id", o.value("id").toString()}, {"title", o.value("title").toString()},
                                       {"artist", o.value("uploader").toString(o.value("channel").toString())},
                                       {"duration", o.value("duration").toDouble()}};
        }
        if (code != 0 && results.isEmpty()) {
            // Offline or turned away: the row stays pending; matching waits.
            const QStringList err = QString::fromUtf8(done->readAllStandardError()).trimmed().split('\n');
            m_waiting = err.last().isEmpty() ? tr("yt-dlp stopped without saying why") : err.last().left(200);
            reload();
            return;
        }
        const Matching::Verdict v = Matching::judge(song, results);
        QString key;
        if (!v.id.isEmpty()) {
            key = "yt:" + v.id;
            for (const QVariant &r : results)
                if (r.toMap().value("id") == v.id)
                    m_store->upsertOnline(key, r.toMap().value("title").toString(), r.toMap().value("artist").toString(),
                                          qint64(r.toMap().value("duration").toDouble() * 1000));
        }
        QStringList others;
        for (const QString &o : v.others)
            others << "yt:" + o;
        QSqlQuery u(m_store->db());
        u.prepare("UPDATE import_rows SET status = ?, matched_content_id = ?, others_json = ? WHERE import_id = ? AND ordinal = ?");
        u.addBindValue(v.status);
        u.addBindValue(key.isEmpty() ? QVariant() : QVariant(key));
        u.addBindValue(QString::fromUtf8(QJsonDocument(QJsonArray::fromStringList(others)).toJson(QJsonDocument::Compact)));
        u.addBindValue(importId);
        u.addBindValue(ordinal);
        u.exec();
        reload();
        matchNext();
    });
    m_search->start(m_ytdlp, {"--flat-playlist", "-j", "--no-warnings", "ytsearch6:" + Matching::query(song)});
}

void Imports::resume() {
    m_waiting.clear();
    matchNext();
    emit changed();
}

// The playlist a YouTube link is in ("watch?v=…&list=…" names both the song
// and its list), as the list's own address. A mix (RD…) is made up as it
// plays, and the private lists need signing in: those stay a single song.
static QString playlistOf(const QString &link) {
    const QUrl url(link);
    const QString host = url.host().toLower(), id = QUrlQuery(url).queryItemValue("list");
    if (!(host.endsWith("youtube.com") || host == "youtu.be") || id.isEmpty() || id.startsWith("RD")
        || id == "WL" || id == "LL")
        return {};
    return "https://www.youtube.com/playlist?list=" + id;
}

void Imports::importAny(const QString &text) {
    const QString t = text.trimmed();
    const QString playlist = t.contains('\n') ? QString() : playlistOf(t);
    if (!playlist.isEmpty())
        importLink(playlist);
    else if (t.isEmpty())
        emit failed(tr("Paste songs, a playlist link, or a file's path"));
    else if (!t.contains('\n') && (t.startsWith("http://") || t.startsWith("https://")) && Readers::youtubeId(t).isEmpty())
        importLink(t);
    else if (!t.contains('\n') && (QFileInfo(t).isFile() || QUrl(t).isLocalFile()))
        importFile(QUrl(t).isLocalFile() ? QUrl(t).toLocalFile() : t);
    else
        importText(text);
}

void Imports::fetch(const QUrl &url, std::function<void(const QByteArray &, const QUrl &, const QString &)> done, int hops) {
    if (!m_net)
        m_net = new QNetworkAccessManager(this);
    QUrl asked = url;
    if (!m_fetchBase.isEmpty()) {
        const QUrl base(m_fetchBase);
        asked.setScheme(base.scheme());
        asked.setHost(base.host());
        asked.setPort(base.port());
    }
    QNetworkRequest request(asked);
    // As a browser asks, so the page is the one people see.
    request.setHeader(QNetworkRequest::UserAgentHeader,
                      "Mozilla/5.0 (X11; Linux x86_64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/130.0 Safari/537.36");
    // Redirects followed here (a short link's), each fetched as the first was.
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    request.setTransferTimeout(20000);
    QNetworkReply *reply = m_net->get(request);
    NetGuard::cap(reply);
    connect(reply, &QNetworkReply::finished, this, [this, reply, url, hops, done = std::move(done)]() mutable {
        reply->deleteLater();
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const QString to = reply->rawHeader("Location");
        if (status >= 300 && status < 400 && !to.isEmpty()) {
            if (hops >= 5)
                return done({}, url, tr("too many redirects"));
            const QUrl next = url.resolved(QUrl(to));
            if (next.scheme() != "https" && next.scheme() != "http")
                return done({}, url, tr("it leads somewhere that isn't a web page"));
            // The tests stand in their own server for every site.
            if (!m_fetchBase.isEmpty())
                return fetch(next, std::move(done), hops + 1);
            return NetGuard::whenPublic(next, this, [this, next, url, hops, done = std::move(done)](bool allowed) mutable {
                if (!allowed)
                    return done({}, url, tr("it leads somewhere that isn't a web page"));
                fetch(next, std::move(done), hops + 1);
            });
        }
        const QString error = reply->error() == QNetworkReply::NoError ? QString() : reply->errorString();
        done(reply->readAll(), url, error);
    });
}

void Imports::importPage(const QUrl &link) {
    if (m_reading || m_pageBusy)
        return emit failed(tr("Still reading the last link"));
    m_pageBusy = true;
    emit changed();
    const QString host = link.host().toLower();
    // A short link: where it leads, first.
    if (host == "spotify.link" || host == "link.deezer.com" || host == "deezer.page.link") {
        fetch(link, [this](const QByteArray &, const QUrl &landed, const QString &error) {
            m_pageBusy = false;
            emit changed();
            if (!error.isEmpty() || landed.host() == "spotify.link" || landed.host().endsWith("deezer.page.link")
                || landed.host() == "link.deezer.com")
                return m_refreshing.clear(), emit failed(tr("Couldn't follow that short link: %1").arg(error.isEmpty() ? tr("it led nowhere known") : error));
            importPage(landed);
        });
        return;
    }
    static const QRegularExpression spotify("^/(?:intl-[a-z-]+/)?(playlist|album|track)/([A-Za-z0-9]+)");
    static const QRegularExpression deezer("^/(?:[a-z]{2}/)?(playlist|album|track)/(\\d+)");
    static const QRegularExpression brainz("^/playlist/([0-9a-f-]{36})");
    const QString path = link.path();
    if (host == "open.spotify.com") {
        const auto m = spotify.match(path);
        if (!m.hasMatch())
            return pageRead(link, {}, tr("That isn't a Spotify playlist, album or song"));
        const QString kind = m.captured(1);
        fetch(QUrl(QString("https://open.spotify.com/embed/%1/%2").arg(kind, m.captured(2))),
              [this, link, kind](const QByteArray &page, const QUrl &, const QString &error) {
            QString why = error;
            const QVariantMap list = why.isEmpty() ? Readers::spotifyEmbed(QString::fromUtf8(page), kind, &why) : QVariantMap();
            pageRead(link, list, why);
        });
    } else if (host == "www.deezer.com" || host == "deezer.com") {
        const auto m = deezer.match(path);
        if (!m.hasMatch())
            return pageRead(link, {}, tr("That isn't a Deezer playlist, album or song"));
        const QString kind = m.captured(1), id = m.captured(2);
        fetch(QUrl(QString("https://api.deezer.com/%1/%2").arg(kind, id)),
              [this, link, kind, id](const QByteArray &body, const QUrl &, const QString &error) {
            const QJsonObject d = QJsonDocument::fromJson(body).object();
            if (!error.isEmpty() || d.contains("error"))
                return pageRead(link, {}, error.isEmpty() ? d.value("error").toObject().value("message").toString() : error);
            if (kind == "track")
                return pageRead(link, Readers::makeList(d.value("title").toString(), Readers::deezerTracks(QJsonArray{d})), {});
            // A playlist's songs come 100 at a time: the rest asked for.
            auto items = std::make_shared<QJsonArray>(d.value("tracks").toObject().value("data").toArray());
            const int all = d.value("nb_tracks").toInt(int(items->size()));
            const QString title = d.value("title").toString();
            auto more = std::make_shared<std::function<void()>>();
            *more = [this, link, kind, id, items, all, title, more] {
                if (kind != "playlist" || items->size() >= std::min(all, Readers::mostSongs))
                    return pageRead(link, Readers::makeList(title, Readers::deezerTracks(*items)), {});
                fetch(QUrl(QString("https://api.deezer.com/playlist/%1/tracks?index=%2&limit=100").arg(id).arg(items->size())),
                      [this, link, items, more, title](const QByteArray &body, const QUrl &, const QString &) {
                    const QJsonArray next = QJsonDocument::fromJson(body).object().value("data").toArray();
                    if (next.isEmpty())    // no more given: what there is
                        return pageRead(link, Readers::makeList(title, Readers::deezerTracks(*items)), {});
                    for (const QJsonValue &v : next)
                        items->append(v);
                    (*more)();
                });
            };
            (*more)();
        });
    } else if (host == "music.apple.com") {
        fetch(link, [this, link](const QByteArray &page, const QUrl &, const QString &error) {
            QString why = error;
            const QVariantMap list = why.isEmpty() ? Readers::applePage(QString::fromUtf8(page), &why) : QVariantMap();
            pageRead(link, list, why);
        });
    } else if (host.endsWith(".bandcamp.com")) {
        fetch(link, [this, link](const QByteArray &page, const QUrl &, const QString &error) {
            QString why = error;
            const QVariantMap list = why.isEmpty() ? Readers::bandcampPage(QString::fromUtf8(page), &why) : QVariantMap();
            pageRead(link, list, why);
        });
    } else if (host == "listenbrainz.org") {
        const auto m = brainz.match(path);
        if (!m.hasMatch())
            return pageRead(link, {}, tr("That isn't a ListenBrainz playlist"));
        fetch(QUrl("https://api.listenbrainz.org/1/playlist/" + m.captured(1)),
              [this, link](const QByteArray &body, const QUrl &, const QString &error) {
            QString why = error;
            const QVariantMap list = why.isEmpty() ? Readers::listenbrainzPlaylist(QJsonDocument::fromJson(body).object(), &why) : QVariantMap();
            pageRead(link, list, why);
        });
    } else {    // a short link that led somewhere else
        pageRead(link, {}, tr("it led nowhere known"));
    }
}

void Imports::pageRead(const QUrl &link, const QVariantMap &list, const QString &error) {
    m_pageBusy = false;
    emit changed();
    if (!error.isEmpty() || list.value("songs").toList().isEmpty())
        m_refreshing.clear();
    if (!error.isEmpty())
        return emit failed(tr("Couldn't read that link: %1").arg(error));
    if (list.value("songs").toList().isEmpty())
        return emit failed(tr("No songs found at that link"));
    // Each song then found in the user's music, or on YouTube, as pasted songs are.
    deliver(list.value("title").toString(), link.toString(), list.value("songs").toList());
    if (list.contains("note"))
        emit noted(list.value("note").toString());
}

void Imports::importText(const QString &text) {
    if (!m_store)
        return emit failed(tr("Imports aren't being saved"));
    const QVariantMap list = Readers::readText(text);
    if (list.value("songs").toList().isEmpty())
        return emit failed(tr("No songs found in that text"));
    announce(create(list.value("title").toString(), "text", "pasted", list.value("songs").toList()));
}

void Imports::importFile(const QString &path) {
    if (!m_store)
        return emit failed(tr("Imports aren't being saved"));
    QFile file(path);
    const QString name = QFileInfo(path).fileName();
    if (!file.open(QIODevice::ReadOnly))
        return emit failed(tr("Can't open %1").arg(name));
    if (file.size() > mostFileBytes)
        return emit failed(tr("%1 is too big to be a playlist").arg(name));
    QString error;
    const QVariantList lists = Readers::readFile(file.readAll(), name, &error);
    QString first;
    for (const QVariant &l : lists) {
        if (l.toMap().value("songs").toList().isEmpty())
            continue;
        const QString id = create(l.toMap().value("title").toString(), "file", name, l.toMap().value("songs").toList());
        if (first.isEmpty())
            first = id;
    }
    if (first.isEmpty())
        return emit failed(error.isEmpty() ? tr("No songs found in %1").arg(name) : error);
    announce(first);
}

void Imports::importLink(const QString &url) {
    if (!m_store)
        return emit failed(tr("Imports aren't being saved"));
    const QString host = QUrl(url).host().toLower();
    const QString source = host.endsWith("youtube.com") || host == "youtu.be" ? "yt"
                         : host.endsWith("soundcloud.com") ? "sc" : QString();
    if (source.isEmpty()) {
        static const QStringList pages{"open.spotify.com", "spotify.link", "music.apple.com", "www.deezer.com", "deezer.com",
                                       "link.deezer.com", "deezer.page.link", "listenbrainz.org"};
        if (pages.contains(host) || host.endsWith(".bandcamp.com"))
            return importPage(QUrl(url));
        return emit failed(tr("Playlist links can come from YouTube, SoundCloud, Spotify, Apple Music, Deezer, Bandcamp or ListenBrainz"));
    }
    if (!QFileInfo(m_ytdlp).isExecutable())
        return emit failed(tr("Online songs need yt-dlp, which isn't installed"));
    if (m_reading)
        return emit failed(tr("Still reading the last link"));
    // The playlist's songs, each with its own id, so found at once.
    m_reading = new QProcess(this);
    emit changed();
    connect(m_reading, &QProcess::finished, this, [this, source, url](int code, QProcess::ExitStatus) {
        QProcess *done = std::exchange(m_reading, nullptr);
        done->deleteLater();
        emit changed();
        if (code != 0) {
            m_refreshing.clear();
            const QStringList err = QString::fromUtf8(done->readAllStandardError()).trimmed().split('\n');
            return emit failed(err.last().isEmpty() ? tr("yt-dlp stopped without saying why") : err.last().left(300));
        }
        const QJsonObject list = QJsonDocument::fromJson(done->readAllStandardOutput()).object();
        QVariantList songs;
        for (const QJsonValue &e : list.value("entries").toArray()) {
            const QJsonObject o = e.toObject();
            const QString id = o.value("id").toVariant().toString();
            if (id.isEmpty() || o.value("title").toString().isEmpty())
                continue;
            songs << QVariantMap{{"title", Readers::plain(o.value("title").toString())},
                                 {"artist", Readers::plain(o.value("uploader").toString(o.value("channel").toString()))},
                                 {"duration", o.value("duration").toDouble()}, {"key", source + ':' + id}};
        }
        if (songs.isEmpty())
            m_refreshing.clear();
        if (songs.isEmpty())
            return emit failed(tr("That playlist has no songs Songbook can read"));
        deliver(Readers::plain(list.value("title").toString()), url, songs);
    });
    m_reading->start(m_ytdlp, {"--flat-playlist", "-J", "--no-warnings", url});
}

void Imports::openImport(const QString &id) {
    m_open = id;
    reload();
}

void Imports::closeImport() {
    m_open.clear();
    reload();
}

void Imports::remove(const QString &id) {
    QSqlQuery q(m_store->db());
    m_gone.clear();
    m_goneRows.clear();
    for (const auto &[table, kept] : {std::pair{"imports", &m_gone}, std::pair{"import_rows", &m_goneRows}}) {
        q.prepare(QString("SELECT * FROM %1 WHERE import_id = ?").arg(table));
        q.addBindValue(id);
        q.exec();
        while (q.next())
            kept->append(q.record());
    }
    q.prepare("DELETE FROM import_rows WHERE import_id = ?");
    q.addBindValue(id);
    q.exec();
    q.prepare("DELETE FROM imports WHERE import_id = ?");
    q.addBindValue(id);
    q.exec();
    if (m_open == id)
        m_open.clear();
    reload();
}

void Imports::undo() {
    const auto put = [this](const char *table, const QList<QSqlRecord> &records) {
        for (const QSqlRecord &record : records) {
            QStringList names, marks;
            for (int i = 0; i < record.count(); ++i) {
                names << record.fieldName(i);
                marks << "?";
            }
            QSqlQuery q(m_store->db());
            q.prepare(QString("INSERT INTO %1 (%2) VALUES (%3)").arg(table, names.join(", "), marks.join(", ")));
            for (int i = 0; i < record.count(); ++i)
                q.addBindValue(record.value(i));
            q.exec();
        }
    };
    put("imports", m_gone);
    put("import_rows", m_goneRows);
    m_gone.clear();
    m_goneRows.clear();
    reload();
}

QStringList Imports::playableFrom(int index) const {
    QStringList out;
    for (int i = std::max(index, 0); i < m_rows.size(); ++i) {
        const QVariantMap r = m_rows.at(i).toMap();
        if (r.value("playable").toBool())
            out << r.value("path").toString();
    }
    return out;
}
