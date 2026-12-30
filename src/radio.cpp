#include "radio.h"
#include "netguard.h"

#include "stationcheck.h"

#include <QProcess>
#include <QPointer>

#include <algorithm>
#include <memory>

#include "radiofile.h"
#include "stationlist.h"
#include "store.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QLocale>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>
#include <QSqlQuery>
#include <QStandardPaths>
#include <QUrlQuery>

namespace {

QNetworkRequest requestFor(const QUrl &url) {
    QNetworkRequest request(url);
    // A directory or list asks to know which program asks; nothing about the user.
    request.setHeader(QNetworkRequest::UserAgentHeader, "Songbook/0.1");
    request.setTransferTimeout(15000);
    return request;
}

QString readAll(const QString &path) {
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
}

} // namespace

const QStringList Radio::genres{"lofi", "chillout", "jazz", "pop", "rock", "classical", "electronic", "hip hop", "ambient",
                                "bollywood", "jpop", "kpop", "anime", "lounge", "soundtrack", "news"};

Radio::Radio(Store *store, const QString &api, QObject *parent)
    : QObject(parent), m_store(store), m_api(api), m_net(new QNetworkAccessManager(this)) {
    // An edit to the user's file shows a moment after it is saved.
    m_reread.setSingleShot(true);
    m_reread.setInterval(200);
    connect(&m_reread, &QTimer::timeout, this, [this] {
        readFiles();
        watch();
        build();
    });
    connect(&m_watcher, &QFileSystemWatcher::fileChanged, &m_reread, qOverload<>(&QTimer::start));
    connect(&m_watcher, &QFileSystemWatcher::directoryChanged, &m_reread, qOverload<>(&QTimer::start));
    reload();
}

QString Radio::defaultStationsFile(const QString &dataDir) {
    if (!dataDir.isEmpty())
        return dataDir + "/radios.toml";
    return QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) + "/songbook/radios.toml";
}

QString Radio::keyOf(const QString &url, const QString &scheme) {
    return scheme + QString::fromLatin1(QCryptographicHash::hash(url.toUtf8(), QCryptographicHash::Sha1).toHex().left(16));
}

void Radio::configure(const QString &stationsFile, const QString &cliampDir, const QString &builtIn) {
    m_file = stationsFile;
    m_cliampDir = cliampDir;
    m_builtIn = builtIn;
    readHeard();
    readFiles();
    watch();
    build();
}

void Radio::watch() {
    // The file is replaced, not written in place, by most editors, so its
    // folder is watched too, and the file again each time.
    if (!m_watcher.files().isEmpty())
        m_watcher.removePaths(m_watcher.files());
    if (!m_watcher.directories().isEmpty())
        m_watcher.removePaths(m_watcher.directories());
    for (const QString &path : {m_file, m_cliampDir + "/radios.toml", m_cliampDir + "/radio_favorites.toml"})
        if (!path.isEmpty() && QFileInfo::exists(path))
            m_watcher.addPath(path);
    for (const QString &dir : {QFileInfo(m_file).absolutePath(), m_cliampDir})
        if (!dir.isEmpty() && QFileInfo(dir).isDir())
            m_watcher.addPath(dir);
}

void Radio::readFiles() {
    m_mine.clear();
    m_fromCliamp.clear();
    m_problems.clear();
    QList<QPair<QString, QString>> sources;
    if (!m_builtIn.isEmpty())
        sources.append({tr("cliamp radio"), m_builtIn});
    if (!m_file.isEmpty()) {
        for (const RadioFile::Entry &e : RadioFile::parse(readAll(m_file), &m_problems)) {
            const QString url = e.fields.value("url").toString();
            const QString name = e.fields.value("name").toString().simplified();
            if (e.kind == "source") {
                sources.append({name.isEmpty() ? QUrl(url).host() : name, url});
                continue;
            }
            QVariantMap s{{"name", name.isEmpty() ? QUrl(url).host() : name.left(200)}, {"url", url},
                          {"country", e.fields.value("country").toString()},
                          {"tags", e.fields.value("tags").toStringList().join(", ")}, {"mine", true}};
            const QString key = keyOf(url);
            s.insert("key", key);
            m_stations.insert(key, s);
            m_mine << s;
        }
    }
    // The user's cliamp stations and favourites, read only, whatever their block is called.
    static const QRegularExpression anyTable("^\\s*\\[\\[\\s*\\w+\\s*\\]\\]", QRegularExpression::MultilineOption);
    QSet<QString> seen;
    for (const QString &file : {QStringLiteral("radios.toml"), QStringLiteral("radio_favorites.toml")}) {
        if (m_cliampDir.isEmpty())
            break;
        QString text = readAll(m_cliampDir + '/' + file);
        QStringList ignored;
        for (const RadioFile::Entry &e : RadioFile::parse(text.replace(anyTable, "[[station]]"), &ignored)) {
            const QString url = e.fields.value("url").toString();
            if (seen.contains(url))
                continue;
            seen << url;
            QVariantMap s{{"name", e.fields.value("name").toString().simplified().left(200)}, {"url", url},
                          {"country", e.fields.value("country").toString()}};
            if (s.value("name").toString().isEmpty())
                s.insert("name", QUrl(url).host());
            s.insert("key", keyOf(url));
            m_stations.insert(s.value("key").toString(), s);
            m_fromCliamp << s;
        }
    }
    // Sources kept that are still listed; new ones fetched.
    QList<Source> kept;
    for (const auto &[name, url] : sources) {
        auto it = std::find_if(m_sources.begin(), m_sources.end(), [&](const Source &s) { return s.url == url; });
        Source s = it != m_sources.end() ? *it : Source{name, url, {}, false, {}};
        s.name = name;
        kept << s;
    }
    m_sources = kept;
    // A source not read yet is read now; one read already keeps its list.
    for (const Source &src : kept)
        if (m_awake && src.stations.isEmpty() && !src.loading && src.error.isEmpty())
            fetchSource(src.name, src.url);
}

void Radio::wake() {
    if (m_awake)
        return;
    m_awake = true;
    readFiles();    // fetches the lists not read yet
    build();        // and tries what is shown
}

void Radio::refresh() {
    for (Source &s : m_sources) {
        s.error.clear();
        fetchSource(s.name, s.url);
    }
    build();
}

// A list names its own addresses, so each one, and each place it redirects
// to, has to be on the public internet before it is asked.
void Radio::fetchPublic(const QUrl &url, std::function<void(const QByteArray &, const QString &)> done, int hops) {
    const auto go = [this, url, done, hops](bool allowed) {
        if (!allowed || (url.scheme() != "http" && url.scheme() != "https"))
            return done(QByteArray(), tr("its address isn't on the public internet"));
        QNetworkRequest request = requestFor(url);
        request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
        QNetworkReply *reply = m_net->get(request);
        NetGuard::cap(reply);
        connect(reply, &QNetworkReply::finished, this, [this, reply, url, done, hops] {
            reply->deleteLater();
            const QString to = QString::fromUtf8(reply->rawHeader("Location"));
            if (!to.isEmpty() && hops < 5)
                return fetchPublic(url.resolved(QUrl(to)), done, hops + 1);
            const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            if (reply->error() != QNetworkReply::NoError || status >= 300)
                return done(QByteArray(), reply->errorString());
            done(reply->readAll(), QString());
        });
    };
    if (m_allowLocal)
        return go(true);
    NetGuard::whenPublic(url, this, go);
}

void Radio::fetchSource(const QString &name, const QString &url) {
    auto it = std::find_if(m_sources.begin(), m_sources.end(), [&](const Source &s) { return s.url == url; });
    if (it == m_sources.end())
        return;
    it->loading = true;
    fetchPublic(QUrl(url), [this, url, name](const QByteArray &body, const QString &why) {
        auto it = std::find_if(m_sources.begin(), m_sources.end(), [&](const Source &s) { return s.url == url; });
        if (it == m_sources.end())
            return;
        it->loading = false;
        if (!why.isEmpty()) {
            it->error = why;
            build();
            return;
        }
        it->stations.clear();
        for (const StationList::Listed &l : StationList::parse(body)) {
            QVariantMap s{{"name", l.name}, {"url", l.url}, {"genre", l.genre}, {"tracks", l.tracks},
                          {"tracksUrl", l.tracksUrl}, {"key", keyOf(l.url)}};
            m_stations.insert(s.value("key").toString(), s);
            it->stations << s;
        }
        if (it->stations.isEmpty())
            it->error = tr("no stations in it");
        build();
    });
}

QVariantMap Radio::rowOf(const QString &key, const QVariantMap &s, bool liked) const {
    QStringList about;
    for (const QString k : {"country", "codec"})
        if (!s.value(k).toString().isEmpty())
            about << s.value(k).toString();
    if (s.value("bitrate").toInt() > 0)
        about << QString("%1 kbps").arg(s.value("bitrate").toInt());
    if (about.isEmpty() && !s.value("tags").toString().isEmpty())
        about << s.value("tags").toString();
    // Its logo, when the directory gave one on the web.
    const QString favicon = s.value("favicon").toString();
    const QString logo = favicon.startsWith("https://") || favicon.startsWith("http://") ? favicon : QString();
    return {{"kind", "song"}, {"name", s.value("name")}, {"path", key}, {"contentId", key}, {"liked", liked},
            {"source", about.join(" · ")}, {"playable", true}, {"mine", s.value("mine").toBool()}, {"logo", logo}};
}

QVariantMap Radio::header(const QString &title) const {
    return {{"kind", "header"}, {"name", title}};
}

QVariantMap Radio::hint(const QString &text, bool problem) const {
    return {{"kind", "hint"}, {"name", text}, {"problem", problem}};
}

void Radio::reload() {
    m_saved.clear();
    if (m_store) {
        QSqlQuery q(m_store->db());
        // Favourites first, newest liked first; then the rest the user played, newest first.
        q.exec("SELECT i.content_id, i.title, i.metadata_json, m.liked_at_ms FROM items i "
               "JOIN item_marks m ON m.content_id = i.content_id WHERE i.type_id = 'radio.station' "
               "AND (m.liked_at_ms IS NOT NULL OR m.last_played_at_ms IS NOT NULL) "
               "ORDER BY m.liked_at_ms IS NULL, m.liked_at_ms DESC, m.last_played_at_ms DESC LIMIT 200");
        while (q.next()) {
            QVariantMap s = QJsonDocument::fromJson(q.value(2).toString().toUtf8()).object().toVariantMap();
            s.insert("name", q.value(1).toString());
            if (!m_stations.contains(q.value(0).toString()))
                m_stations.insert(q.value(0).toString(), s);
            m_saved.append(rowOf(q.value(0).toString(), s, !q.value(3).isNull()));
        }
    }
    build();
}

void Radio::build() {
    QSet<QString> liked;
    for (const QVariant &v : m_saved)
        if (v.toMap().value("liked").toBool())
            liked << v.toMap().value("path").toString();
    QVariantList home;

    home << header(tr("Your stations"));
    for (const QString &p : m_problems)
        home << hint(tr("In radios.toml, %1").arg(p), true);
    for (const QVariantMap &s : m_mine)
        home << rowOf(s.value("key").toString(), s, liked.contains(s.value("key").toString()));
    if (m_mine.isEmpty())
        home << hint(tr("+ adds a station of your own; E opens the file it is kept in"));

    QVariantList favourites, recent;
    for (const QVariant &v : m_saved)
        (v.toMap().value("liked").toBool() ? favourites : recent) << v;
    if (!favourites.isEmpty()) {
        home << header(tr("Favourites"));
        home += favourites;
    }
    // Songs the user kept while a station played them: Enter finds one on YouTube.
    if (!m_heard.isEmpty()) {
        home << header(tr("Songs kept from the radio"));
        home += heard();
    }

    for (const Source &src : m_sources) {
        home << header(src.name);
        if (src.loading && src.stations.isEmpty())
            home << hint(tr("Loading…"));
        else if (!src.error.isEmpty() && src.stations.isEmpty())
            home << hint(tr("Couldn't load it: %1").arg(src.error), true);
        for (const QVariantMap &s : src.stations) {
            const QString key = s.value("key").toString();
            // A channel that is also a list of songs opens as one.
            if (!s.value("tracksUrl").toString().isEmpty())
                home << QVariantMap{{"kind", "channel"}, {"name", s.value("name")}, {"path", key}, {"contentId", key},
                                    {"songs", s.value("tracks")}, {"source", tr("%Ln songs", "", s.value("tracks").toInt())}};
            else {
                QVariantMap row = rowOf(key, s, liked.contains(key));
                row.insert("source", s.value("genre").toString().isEmpty() ? tr("live") : s.value("genre").toString());
                home << row;
            }
        }
    }

    if (!m_fromCliamp.isEmpty()) {
        home << header(tr("From cliamp"));
        for (const QVariantMap &s : m_fromCliamp)
            home << rowOf(s.value("key").toString(), s, liked.contains(s.value("key").toString()));
    }
    if (!recent.isEmpty()) {
        home << header(tr("Recent"));
        home += recent.mid(0, 10);
    }
    home << header(tr("The world"));
    home << QVariantMap{{"kind", "browse"}, {"action", "discover"}, {"name", tr("Discover")},
                        {"source", tr("three stations from around the world")}};
    for (const QString &pin : m_pins)
        home << QVariantMap{{"kind", "browse"}, {"action", "country"}, {"code", pin.section('|', 0, 0)},
                            {"name", "★ " + pin.section('|', 1)}, {"source", tr("pinned")}};
    home << QVariantMap{{"kind", "browse"}, {"action", "countries"}, {"name", tr("All countries")}, {"source", tr("A to Z")}};
    home << QVariantMap{{"kind", "browse"}, {"action", "tags"}, {"name", tr("Genres & tags")}};
    home << hint(tr("/ searches every station in the world, by name or genre"));
    m_home = home;
    // The user's own, favourites, cliamp's and recent: tried, to be marked (never hidden).
    checkRows(home);
    emit changed();
}

void Radio::clear() {
    ++m_generation;
    m_results.clear();
    m_searched = false;
    m_pending = 0;
    m_error.clear();
    emit changed();
}

void Radio::search(const QString &query) {
    clear();
    const QString q = query.trimmed();
    if (q.isEmpty())
        return;
    m_searched = true;
    // A stream of the user's own: played as it is, kept by its address.
    if (q.startsWith("http://") || q.startsWith("https://")) {
        const QString key = keyOf(q);
        const QVariantMap s{{"name", QUrl(q).host()}, {"url", q}};
        m_stations.insert(key, s);
        m_results << rowOf(key, s, false);
        emit changed();
        return;
    }
    // By name and by genre; the two answers together, each station once.
    m_query = q;
    ask("/json/stations/search", "name");
    ask("/json/stations/search", "tag");
}

bool Radio::isYouTube(const QUrl &url) {
    const QString host = url.host();
    return host == "youtu.be" || host == "youtube.com" || host.endsWith(".youtube.com");
}

void Radio::searchYouTube(const QString &query) {
    clear();
    const QString q = query.trimmed();
    if (q.isEmpty())
        return;
    m_searched = true;
    const QString ytdlp = m_ytdlp.isEmpty() ? QStandardPaths::findExecutable("yt-dlp") : m_ytdlp;
    if (ytdlp.isEmpty()) {
        m_error = tr("Online songs need yt-dlp, which isn't installed");
        emit changed();
        return;
    }
    m_query = q;
    ++m_pending;
    emit changed();
    auto *process = new QProcess(this);
    const int generation = m_generation;
    connect(process, &QProcess::finished, this, [this, process, generation](int code, QProcess::ExitStatus) {
        process->deleteLater();
        if (generation != m_generation)
            return;
        --m_pending;
        for (const QByteArray &line : process->readAllStandardOutput().split('\n')) {
            const QJsonObject o = QJsonDocument::fromJson(line).object();
            const QString id = o.value("id").toString();
            if (id.isEmpty() || o.value("live_status").toString() != "is_live")
                continue;
            const QString url = "https://www.youtube.com/watch?v=" + id;
            const QString key = keyOf(url);
            const QVariantMap s{{"name", o.value("title").toString().simplified()}, {"url", url},
                                {"tags", "YouTube · " + o.value("channel").toString(o.value("uploader").toString())}};
            m_stations.insert(key, s);
            m_results << rowOf(key, s, false);
        }
        if (code != 0 && m_results.isEmpty())
            m_error = tr("YouTube couldn't be searched");
        emit changed();
    });
    // YouTube's own "live" filter on its results page.
    const QString page = "https://www.youtube.com/results?search_query="
        + QString::fromLatin1(QUrl::toPercentEncoding(q)) + "&sp=EgJAAQ%253D%253D";
    process->start(ytdlp, {"--flat-playlist", "-j", "--no-warnings", "--playlist-end", "30", page});
}

void Radio::ask(const QString &path, const QString &field) {
    QUrl url(m_api + path);
    QUrlQuery query;
    query.addQueryItem(field, m_query);
    query.addQueryItem("limit", "50");
    query.addQueryItem("hidebroken", "true");
    query.addQueryItem("order", "clickcount");
    query.addQueryItem("reverse", "true");
    url.setQuery(query);
    ++m_pending;
    emit changed();
    QNetworkReply *reply = m_net->get(requestFor(url));
    NetGuard::cap(reply);
    const int generation = m_generation;
    connect(reply, &QNetworkReply::finished, this, [this, reply, generation] {
        reply->deleteLater();
        if (generation != m_generation)
            return;
        --m_pending;
        if (reply->error() != QNetworkReply::NoError) {
            m_error = reply->errorString();
            emit changed();
            return;
        }
        QSet<QString> have;
        for (const QVariant &r : m_results)
            have << r.toMap().value("path").toString();
        QSet<QString> liked;
        for (const QVariant &s : m_saved)
            if (s.toMap().value("liked").toBool())
                liked << s.toMap().value("path").toString();
        for (const QJsonValue &v : QJsonDocument::fromJson(reply->readAll()).array()) {
            const QJsonObject o = v.toObject();
            const QString uuid = o.value("stationuuid").toString();
            const QString stream = o.value("url_resolved").toString(o.value("url").toString());
            if (uuid.isEmpty() || stream.isEmpty() || !(stream.startsWith("http://") || stream.startsWith("https://")))
                continue;
            const QString key = "radio:" + uuid;
            if (have.contains(key) || m_results.size() >= 80)
                continue;
            have << key;
            const QVariantMap s{{"name", o.value("name").toString().simplified().left(200)}, {"url", stream}, {"favicon", o.value("favicon").toString().left(500)},
                                {"country", o.value("country").toString()}, {"tags", o.value("tags").toString()},
                                {"codec", o.value("codec").toString()}, {"bitrate", o.value("bitrate").toInt()}};
            m_stations.insert(key, s);
            m_results << rowOf(key, s, liked.contains(key));
        }
        if (!m_results.isEmpty())
            m_error.clear();
        checkRows(m_results);
        emit changed();
    });
}

void Radio::openChannel(const QString &key) {
    const QVariantMap s = m_stations.value(key);
    const QString tracksUrl = s.value("tracksUrl").toString();
    if (tracksUrl.isEmpty())
        return;
    m_open = key;
    m_openName = s.value("name").toString();
    // Its live stream first, then its songs, as they load.
    QVariantMap live = rowOf(key, QVariantMap{{"name", tr("Live: %1").arg(m_openName)}, {"url", s.value("url")}}, false);
    live.insert("source", tr("live"));
    m_channel = {live};
    emit changed();
    fetchPublic(QUrl(tracksUrl), [this, key](const QByteArray &body, const QString &why) {
        if (m_open != key)
            return;
        if (!why.isEmpty()) {
            m_channel << hint(tr("Couldn't load its songs: %1").arg(why), true);
            emit changed();
            return;
        }
        for (const StationList::Track &t : StationList::tracks(body)) {
            const QString song = keyOf(t.url, "web:");
            m_stations.insert(song, QVariantMap{{"name", t.title}, {"creator", t.artist}, {"url", t.url}, {"song", true}});
            m_channel << QVariantMap{{"kind", "song"}, {"name", t.title}, {"path", song}, {"contentId", song},
                                     {"source", t.artist}, {"playable", true}};
        }
        emit changed();
    });
}

void Radio::closeChannel() {
    m_open.clear();
    m_openName.clear();
    m_channel.clear();
    emit changed();
}

bool Radio::addStation(const QString &url, const QString &name) {
    const QString u = url.trimmed();
    if (m_file.isEmpty() || !(u.startsWith("http://") || u.startsWith("https://"))) {
        m_error = tr("A station's address starts with http:// or https://");
        emit changed();
        return false;
    }
    QDir().mkpath(QFileInfo(m_file).absolutePath());
    QSaveFile file(m_file);
    file.setDirectWriteFallback(false);
    const QString title = name.trimmed().isEmpty() ? QUrl(u).host() : name.trimmed();
    if (!file.open(QIODevice::WriteOnly) || file.write(RadioFile::withStation(readAll(m_file), title, u).toUtf8()) < 0
        || !file.commit()) {
        m_error = tr("Can't write %1").arg(m_file);
        emit changed();
        return false;
    }
    m_error.clear();
    readFiles();
    watch();
    build();
    return true;
}

QUrl Radio::fileToEdit() {
    if (!QFileInfo::exists(m_file)) {
        QDir().mkpath(QFileInfo(m_file).absolutePath());
        QSaveFile file(m_file);
        if (file.open(QIODevice::WriteOnly)) {
            file.write(RadioFile::starter().toUtf8());
            file.commit();
        }
        watch();
    }
    return QUrl::fromLocalFile(m_file);
}

bool Radio::removeStation(const QString &key) {
    const auto it = std::find_if(m_mine.begin(), m_mine.end(), [&](const QVariantMap &s) { return s.value("key") == key; });
    if (it == m_mine.end())
        return false;
    QSaveFile file(m_file);
    file.setDirectWriteFallback(false);
    if (!file.open(QIODevice::WriteOnly)
        || file.write(RadioFile::withoutStation(readAll(m_file), it->value("url").toString()).toUtf8()) < 0 || !file.commit())
        return false;
    readFiles();
    watch();
    build();
    return true;
}

void Radio::remember(const QString &key) {
    if (!m_store || !m_stations.contains(key))
        return;
    QVariantMap s = m_stations.value(key);
    const QString name = s.take("name").toString();
    const QString creator = s.take("creator").toString();
    const bool song = isWebSong(key);
    for (const QString drop : {"key", "mine", "tracks", "tracksUrl", "song"})
        s.remove(drop);
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    QSqlQuery q(m_store->db());
    q.prepare("INSERT INTO items(content_id, type_id, title, creator, metadata_json, created_at_ms, updated_at_ms) "
              "VALUES(?, ?, ?, ?, ?, ?, ?) ON CONFLICT(content_id) DO UPDATE SET title = excluded.title, "
              "creator = COALESCE(excluded.creator, items.creator), "
              "metadata_json = excluded.metadata_json, updated_at_ms = excluded.updated_at_ms");
    q.addBindValue(key);
    q.addBindValue(song ? "audio.track" : "radio.station");
    q.addBindValue(name);
    q.addBindValue(creator.isEmpty() ? QVariant() : QVariant(creator));
    q.addBindValue(QString::fromUtf8(QJsonDocument(QJsonObject::fromVariantMap(s)).toJson(QJsonDocument::Compact)));
    q.addBindValue(now);
    q.addBindValue(now);
    q.exec();
}

QString Radio::songQuery(const QString &title) {
    QString t = title;
    t.remove(QChar(0xFEFF));
    t.replace(QChar(0x2013), '-').replace(QChar(0x2014), '-');
    return t.simplified();
}

QString Radio::heardFile() const {
    return m_file.isEmpty() ? QString() : QFileInfo(m_file).absolutePath() + "/heard.json";
}

void Radio::readHeard() {
    m_heard.clear();
    QFile file(heardFile());
    if (heardFile().isEmpty() || !file.open(QIODevice::ReadOnly))
        return;
    for (const QJsonValue &v : QJsonDocument::fromJson(file.readAll()).array())
        m_heard << v.toObject().toVariantMap();
}

void Radio::writeHeard() {
    if (heardFile().isEmpty())
        return;
    QJsonArray list;
    for (const QVariantMap &h : m_heard)
        list << QJsonObject::fromVariantMap(h);
    QDir().mkpath(QFileInfo(heardFile()).absolutePath());
    QSaveFile out(heardFile());
    if (out.open(QIODevice::WriteOnly)) {
        out.write(QJsonDocument(list).toJson(QJsonDocument::Indented));
        out.commit();
    }
}

bool Radio::keepHeard(const QString &title, const QString &stationKey) {
    const QString song = songQuery(title);
    if (song.isEmpty())
        return false;
    for (const QVariantMap &h : m_heard)
        if (h.value("title").toString().compare(song, Qt::CaseInsensitive) == 0)
            return false;    // kept already
    QString station = m_stations.value(stationKey).value("name").toString();
    if (station.isEmpty())
        for (const QVariant &v : m_saved)
            if (v.toMap().value("path").toString() == stationKey)
                station = v.toMap().value("name").toString();
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    m_heard.prepend({{"id", QString::number(now)}, {"title", song}, {"station", station}, {"at", now}});
    writeHeard();
    build();
    return true;
}

void Radio::forgetHeard(const QString &id) {
    for (int i = 0; i < m_heard.size(); ++i)
        if (m_heard.at(i).value("id").toString() == id) {
            m_heard.removeAt(i);
            writeHeard();
            build();
            return;
        }
}

QVariantList Radio::heard() const {
    QVariantList rows;
    for (const QVariantMap &h : m_heard) {
        const QString when = QLocale().toString(QDateTime::fromMSecsSinceEpoch(h.value("at").toLongLong()).date(), QLocale::ShortFormat);
        const QString station = h.value("station").toString();
        rows << QVariantMap{{"kind", "heard"}, {"name", h.value("title")}, {"id", h.value("id")},
                            {"path", "heard:" + h.value("id").toString()},
                            {"source", station.isEmpty() ? when : station + " · " + when}};
    }
    return rows;
}

namespace {
QString localPath(const QString &pathOrUrl) {
    return pathOrUrl.startsWith("file:") ? QUrl(pathOrUrl).toLocalFile() : pathOrUrl;
}
} // namespace

QList<QPair<QString, QString>> Radio::favouritesIn(const QSqlDatabase &db) {
    QList<QPair<QString, QString>> out;
    QSqlQuery q(db);
    q.exec("SELECT i.title, i.metadata_json FROM items i JOIN item_marks m ON m.content_id = i.content_id "
           "WHERE i.type_id = 'radio.station' AND m.liked_at_ms IS NOT NULL ORDER BY m.liked_at_ms DESC");
    while (q.next()) {
        const QString url = QJsonDocument::fromJson(q.value(1).toString().toUtf8()).object().value("url").toString();
        if (!url.isEmpty())
            out.append({q.value(0).toString(), url});
    }
    return out;
}

QList<QPair<QString, QString>> Radio::stationsIn(const QString &path, bool *readable) {
    QList<QPair<QString, QString>> out;
    QFile file(path);
    *readable = file.open(QIODevice::ReadOnly);
    if (!*readable)
        return out;
    const QByteArray data = file.readAll();
    if (path.endsWith(".toml", Qt::CaseInsensitive)) {
        QStringList problems;
        for (const RadioFile::Entry &e : RadioFile::parse(QString::fromUtf8(data), &problems))
            if (e.kind == "station")
                out.append({e.fields.value("name").toString(), e.fields.value("url").toString()});
        return out;
    }
    for (const StationList::Listed &l : StationList::parse(data))
        out.append({l.name, l.url});
    return out;
}

int Radio::importStations(const QString &pathOrUrl) {
    bool readable = false;
    const auto stations = stationsIn(localPath(pathOrUrl), &readable);
    if (!readable || m_file.isEmpty())
        return -1;
    int added = 0;
    const QString text = RadioFile::withStations(readAll(m_file), stations, &added);
    if (added > 0) {
        QDir().mkpath(QFileInfo(m_file).absolutePath());
        QSaveFile file(m_file);
        file.setDirectWriteFallback(false);
        if (!file.open(QIODevice::WriteOnly) || file.write(text.toUtf8()) < 0 || !file.commit())
            return -1;
        readFiles();
        watch();
        build();
    }
    return added;
}

QString Radio::exportStations(const QString &pathOrUrl) {
    const QString path = localPath(pathOrUrl);
    QList<QPair<QString, QString>> stations;
    QSet<QString> have;
    for (const QVariantMap &s : m_mine)
        if (!have.contains(s.value("url").toString())) {
            have << s.value("url").toString();
            stations.append({s.value("name").toString(), s.value("url").toString()});
        }
    if (m_store)
        for (const auto &f : favouritesIn(m_store->db()))
            if (!have.contains(f.second)) {
                have << f.second;
                stations.append(f);
            }
    QDir().mkpath(QFileInfo(path).absolutePath());
    QSaveFile out(path);
    if (!out.open(QIODevice::WriteOnly) || out.write(RadioFile::m3uOf(stations).toUtf8()) < 0 || !out.commit())
        return QString();
    return path;
}

int Radio::adoptStars(const QString &starsFile) {
    QFile file(starsFile);
    if (!m_store || !file.open(QIODevice::ReadOnly))
        return 0;
    int added = 0;
    for (const QJsonValue &v : QJsonDocument::fromJson(file.readAll()).array()) {
        const QJsonObject o = v.toObject();
        const QString url = o.value("url").toString();
        if (!(url.startsWith("http://") || url.startsWith("https://")))
            continue;
        const QString uuid = o.value("uuid").toString();
        const QString key = uuid.isEmpty() ? keyOf(url) : "radio:" + uuid;
        QVariantMap s{{"name", o.value("name").toString(QUrl(url).host())}, {"url", url}};
        for (const QString k : {"country", "tags"})
            if (!o.value(k).toString().isEmpty())
                s.insert(k, o.value(k).toString());
        if (!m_stations.contains(key))
            m_stations.insert(key, s);
        remember(key);
        // Liked once: one the user already likes is left as it is.
        QSqlQuery q(m_store->db());
        q.prepare("SELECT liked_at_ms IS NOT NULL FROM item_marks WHERE content_id = ?");
        q.addBindValue(key);
        if (q.exec() && q.next() && q.value(0).toBool())
            continue;
        m_store->toggleLiked(key);
        ++added;
    }
    reload();
    return added;
}

QUrl Radio::streamOf(const QString &key) const {
    if (m_stations.contains(key))
        return QUrl(m_stations.value(key).value("url").toString());
    if (!m_store)
        return {};
    QSqlQuery q(m_store->db());
    q.prepare("SELECT metadata_json FROM items WHERE content_id = ?");
    q.addBindValue(key);
    if (q.exec() && q.next())
        return QUrl(QJsonDocument::fromJson(q.value(0).toString().toUtf8()).object().value("url").toString());
    return {};
}

void Radio::setChecker(StationCheck *check) {
    m_check = check;
    // Lists re-sort when a round of trying is done, not at each answer.
    connect(check, &StationCheck::settled, this, &Radio::changed);
    build();
}

QVariantList Radio::ranked(const QVariantList &rows) const {
    QVariantList out;
    for (const QVariant &v : rows) {
        const QString key = v.toMap().value("path").toString();
        const bool fromDirectory = key.startsWith("radio:") && !key.startsWith("radio:url-");
        if (fromDirectory) {
            const QString speed = m_check ? m_check->speedOf(key) : QString();
            if ((speed == "dead" && m_hideBroken) || (speed == "slow" && m_hideSlow))
                continue;
            const QVariantMap s = m_stations.value(key);
            const int kbps = s.value("bitrate").toInt();
            if (m_minBitrate > 0 && kbps > 0 && kbps < m_minBitrate)
                continue;    // unknown quality is given the benefit of the doubt
            const QStringList tags = s.value("tags").toString().toLower().split(',', Qt::SkipEmptyParts);
            if (std::any_of(tags.cbegin(), tags.cend(), [this](const QString &t) { return m_neverGenres.contains(t.trimmed()); }))
                continue;
        }
        out << v;
    }
    if (!m_check)
        return out;
    std::stable_sort(out.begin(), out.end(), [this](const QVariant &a, const QVariant &b) {
        return m_check->rank(a.toMap().value("path").toString()) < m_check->rank(b.toMap().value("path").toString());
    });
    return out;
}

void Radio::checkRows(const QVariantList &rows) {
    if (!m_check || !m_awake)
        return;
    QList<QPair<QString, QUrl>> stations;
    for (const QVariant &v : rows) {
        const QString key = v.toMap().value("path").toString();
        if (isStation(key))
            stations.append({key, streamOf(key)});
    }
    stations.removeIf([](const QPair<QString, QUrl> &station) { return isYouTube(station.second); });
    m_check->check(stations);
}

void Radio::resolve(const QString &key, std::function<void(const QUrl &, const QString &)> done) {
    if (!m_stations.contains(key))
        wake();    // one from a list not read yet
    const QUrl stream = streamOf(key);
    if (stream.isEmpty())
        return done({}, tr("This station's address isn't known any more"));
    if (!m_check || isYouTube(stream))
        return done(stream, QString());
    QPointer<Radio> self(this);
    m_check->probe(key, stream, [self, key, stream, done = std::move(done)](const StationCheck::Result &r) mutable {
        if (r.speed != "dead")
            return done(r.final, QString());
        if (self && key.startsWith("radio:") && !key.startsWith("radio:url-") && !self->m_repaired.contains(key)) {
            self->m_repaired.insert(key);
            return self->repair(key, stream, r.why, std::move(done));
        }
        done({}, tr("it isn't working (%1)").arg(r.why));
    });
}

void Radio::repair(const QString &key, const QUrl &old, const QString &why, std::function<void(const QUrl &, const QString &)> done) {
    QNetworkReply *reply = m_net->get(requestFor(QUrl(m_api + "/json/stations/byuuid/" + key.mid(6))));
    NetGuard::cap(reply);
    connect(reply, &QNetworkReply::finished, this, [this, reply, key, old, why, done = std::move(done)]() mutable {
        reply->deleteLater();
        const QJsonObject o = QJsonDocument::fromJson(reply->readAll()).array().first().toObject();
        const QUrl now(o.value("url_resolved").toString(o.value("url").toString()));
        if (reply->error() != QNetworkReply::NoError || now.isEmpty() || now == old
            || !(now.scheme() == "http" || now.scheme() == "https"))
            return done({}, tr("it isn't working (%1)").arg(why));
        // Its new address, kept with it (a favourite comes back by it).
        QVariantMap s = m_stations.value(key);
        if (s.isEmpty() && m_store) {
            QSqlQuery q(m_store->db());
            q.prepare("SELECT title, metadata_json FROM items WHERE content_id = ?");
            q.addBindValue(key);
            if (q.exec() && q.next()) {
                s = QJsonDocument::fromJson(q.value(1).toString().toUtf8()).object().toVariantMap();
                s.insert("name", q.value(0).toString());
            }
        }
        s.insert("url", now.toString());
        m_stations.insert(key, s);
        remember(key);
        m_check->probe(key, now, [now, why, done = std::move(done)](const StationCheck::Result &r) {
            if (r.speed == "dead")
                done({}, tr("it isn't working (%1)").arg(why));
            else
                done(r.final, QString());
        });
    });
}

// ---- the user's settings ----

void Radio::setHideBroken(bool on) {
    if (on == m_hideBroken)
        return;
    m_hideBroken = on;
    emit settingsChanged();
    emit changed();
}

void Radio::setHideSlow(bool on) {
    if (on == m_hideSlow)
        return;
    m_hideSlow = on;
    emit settingsChanged();
    emit changed();
}

void Radio::setMinBitrate(int kbps) {
    kbps = std::max(0, kbps);
    if (kbps == m_minBitrate)
        return;
    m_minBitrate = kbps;
    emit settingsChanged();
    emit changed();
}

void Radio::setNeverGenres(const QStringList &genres) {
    QStringList clean;
    for (const QString &g : genres)
        if (!g.trimmed().isEmpty() && !clean.contains(g.trimmed().toLower()))
            clean << g.trimmed().toLower();
    if (clean == m_neverGenres)
        return;
    m_neverGenres = clean;
    emit settingsChanged();
    emit changed();
}

void Radio::setNeverGenresText(const QString &text) {
    setNeverGenres(text.split(',', Qt::SkipEmptyParts));
}

void Radio::setReportPlays(bool on) {
    if (on == m_reportPlays)
        return;
    m_reportPlays = on;
    emit settingsChanged();
}

void Radio::reportPlay(const QString &key) {
    // RadioBrowser asks to be told when one of its stations starts; only
    // its own (an address of the user's has nothing to count).
    if (!m_reportPlays || !key.startsWith("radio:") || key.startsWith("radio:url-"))
        return;
    QNetworkReply *reply = m_net->get(requestFor(QUrl(m_api + "/json/url/" + key.mid(6))));
    NetGuard::cap(reply);
    connect(reply, &QNetworkReply::finished, reply, &QObject::deleteLater);
}

// ---- browsing the world ----

void Radio::setPins(const QStringList &pins) {
    if (pins == m_pins)
        return;
    m_pins = pins;
    build();
    emit pinsChanged();
}

bool Radio::togglePin(const QString &code, const QString &name) {
    const QString entry = code.toUpper() + '|' + name;
    QStringList pins = m_pins;
    const auto it = std::find_if(pins.begin(), pins.end(), [&](const QString &p) { return p.section('|', 0, 0) == code.toUpper(); });
    const bool pinned = it == pins.end();
    if (pinned)
        pins << entry;
    else
        pins.erase(it);
    // Pinned ones are in A to Z order too, on top.
    std::sort(pins.begin(), pins.end(), [](const QString &a, const QString &b) {
        return QString::localeAwareCompare(a.section('|', 1), b.section('|', 1)) < 0;
    });
    setPins(pins);
    return pinned;
}

void Radio::askList(const QString &path, const QString &kind) {
    ++m_generation;
    ++m_pending;
    m_browseAll.clear();
    m_filter.clear();
    emit changed();
    QNetworkReply *reply = m_net->get(requestFor(QUrl(m_api + path)));
    NetGuard::cap(reply);
    const int generation = m_generation;
    connect(reply, &QNetworkReply::finished, this, [this, reply, generation, kind] {
        reply->deleteLater();
        if (generation != m_generation)
            return;
        m_pending = 0;
        if (reply->error() != QNetworkReply::NoError) {
            m_error = reply->errorString();
            emit changed();
            return;
        }
        QVariantList rows;
        for (const QJsonValue &v : QJsonDocument::fromJson(reply->readAll()).array()) {
            const QJsonObject o = v.toObject();
            const int count = o.value("stationcount").toInt();
            if (kind == "country") {
                const QString code = o.value("iso_3166_1").toString();
                if (code.isEmpty() || count < 1 || o.value("name").toString().trimmed().isEmpty())
                    continue;
                const bool pinned = std::any_of(m_pins.begin(), m_pins.end(), [&](const QString &p) { return p.section('|', 0, 0) == code; });
                rows << QVariantMap{{"kind", "country"}, {"code", code}, {"name", (pinned ? "★ " : "") + o.value("name").toString()},
                                    {"plain", o.value("name").toString()}, {"songs", count}, {"pinned", pinned}};
            } else {
                const QString tag = o.value("name").toString().trimmed();
                if (tag.isEmpty() || count < 1)
                    continue;
                rows << QVariantMap{{"kind", "tag"}, {"name", tag}, {"plain", tag}, {"songs", count}};
            }
        }
        if (kind == "country") {
            // A to Z by name, as the user reads them (the directory sorts by code),
            // and "The Netherlands" under N, where one looks for it.
            auto key = [](const QVariant &v) {
                const QString name = v.toMap().value("plain").toString();
                return name.startsWith("The ", Qt::CaseInsensitive) ? name.mid(4) : name;
            };
            std::sort(rows.begin(), rows.end(), [&](const QVariant &a, const QVariant &b) {
                return QString::localeAwareCompare(key(a), key(b)) < 0;
            });
        } else {
            // v1's genre row first; then every tag, the most-used first.
            QVariantList picked;
            for (const QString &g : genres)
                picked << QVariantMap{{"kind", "tag"}, {"name", g}, {"plain", g}, {"genre", true}};
            rows = picked + rows;
        }
        m_browseAll = rows;
        m_error.clear();
        emit changed();
    });
}

void Radio::showCountries() {
    m_browse = "countries";
    m_browseTitle = tr("All countries");
    askList("/json/countries?hidebroken=true", "country");
}

void Radio::showTags() {
    m_browse = "tags";
    m_browseTitle = tr("Genres & tags");
    askList("/json/tags?order=stationcount&reverse=true&hidebroken=true&limit=500", "tag");
}

QVariantList Radio::browseRows() const {
    if (m_browse == "stations")
        return ranked(m_browseAll);
    if (m_filter.isEmpty() || (m_browse != "countries" && m_browse != "tags"))
        return m_browseAll;
    QVariantList out;
    for (const QVariant &v : m_browseAll)
        if (v.toMap().value("plain").toString().contains(m_filter, Qt::CaseInsensitive))
            out << v;
    return out;
}

void Radio::filterBrowse(const QString &text) {
    m_filter = text.trimmed();
    emit changed();
}

void Radio::askStations(const QUrlQuery &base) {
    m_browseQuery = base;
    QUrlQuery query = base;
    query.addQueryItem("order", m_order);
    query.addQueryItem("reverse", m_order == "name" ? "false" : "true");
    query.addQueryItem("hidebroken", "true");
    query.addQueryItem("limit", "200");
    QUrl url(m_api + "/json/stations/search");
    url.setQuery(query);
    ++m_generation;
    m_pending = 1;
    m_browseAll.clear();
    emit changed();
    QNetworkReply *reply = m_net->get(requestFor(url));
    NetGuard::cap(reply);
    const int generation = m_generation;
    connect(reply, &QNetworkReply::finished, this, [this, reply, generation] {
        reply->deleteLater();
        if (generation != m_generation)
            return;
        m_pending = 0;
        if (reply->error() != QNetworkReply::NoError) {
            m_error = reply->errorString();
            emit changed();
            return;
        }
        QSet<QString> liked;
        for (const QVariant &s : m_saved)
            if (s.toMap().value("liked").toBool())
                liked << s.toMap().value("path").toString();
        QVariantList rows;
        for (const QJsonValue &v : QJsonDocument::fromJson(reply->readAll()).array()) {
            const QJsonObject o = v.toObject();
            const QString uuid = o.value("stationuuid").toString();
            const QString stream = o.value("url_resolved").toString(o.value("url").toString());
            if (uuid.isEmpty() || !(stream.startsWith("http://") || stream.startsWith("https://")))
                continue;
            const QString key = "radio:" + uuid;
            const QVariantMap s{{"name", o.value("name").toString().simplified().left(200)}, {"url", stream}, {"favicon", o.value("favicon").toString().left(500)},
                                {"country", o.value("country").toString()}, {"countrycode", o.value("countrycode").toString()},
                                {"tags", o.value("tags").toString()}, {"codec", o.value("codec").toString()},
                                {"bitrate", o.value("bitrate").toInt()}, {"votes", o.value("votes").toInt()}};
            m_stations.insert(key, s);
            rows << rowOf(key, s, liked.contains(key));
        }
        m_browseAll = rows;
        m_error.clear();
        checkRows(rows);
        emit changed();
    });
}

void Radio::openCountry(const QString &code, const QString &name) {
    m_parent = m_browse == "countries" ? "countries" : QString();
    m_browse = "stations";
    m_browseTitle = name;
    QUrlQuery q;
    q.addQueryItem("countrycode", code.toUpper());
    askStations(q);
}

void Radio::openTag(const QString &tag) {
    m_parent = m_browse == "tags" ? "tags" : QString();
    m_browse = "stations";
    m_browseTitle = tag;
    QUrlQuery q;
    q.addQueryItem("tag", tag);
    q.addQueryItem("tagExact", "true");
    askStations(q);
}

void Radio::cycleOrder() {
    static const QStringList orders{"votes", "clickcount", "clicktrend", "name", "random"};
    m_order = orders.value((orders.indexOf(m_order) + 1) % orders.size());
    if (m_browse == "stations")
        askStations(m_browseQuery);
    else
        emit changed();
}

void Radio::discover() {
    m_parent.clear();
    m_browse = "discover";
    m_browseTitle = tr("Discover");
    ++m_generation;
    m_pending = 1;
    m_browseAll.clear();
    emit changed();
    // v1's Discover: a random handful, one per country; two of the three from
    // the user's pinned countries when the user has some, one from anywhere.
    QStringList codes;
    for (const QString &p : m_pins)
        codes << p.section('|', 0, 0);
    QUrl url(m_api + "/json/stations/search");
    QUrlQuery query;
    query.addQueryItem("order", "random");
    query.addQueryItem("hidebroken", "true");
    query.addQueryItem("limit", "60");
    url.setQuery(query);
    QNetworkReply *reply = m_net->get(requestFor(url));
    NetGuard::cap(reply);
    const int generation = m_generation;
    connect(reply, &QNetworkReply::finished, this, [this, reply, generation, codes] {
        reply->deleteLater();
        if (generation != m_generation)
            return;
        m_pending = 0;
        if (reply->error() != QNetworkReply::NoError) {
            m_error = reply->errorString();
            emit changed();
            return;
        }
        QVariantList ours, others;
        QSet<QString> countries;
        for (const QJsonValue &v : QJsonDocument::fromJson(reply->readAll()).array()) {
            const QJsonObject o = v.toObject();
            const QString stream = o.value("url_resolved").toString(o.value("url").toString());
            const QString country = o.value("countrycode").toString();
            if (o.value("stationuuid").toString().isEmpty() || !(stream.startsWith("http://") || stream.startsWith("https://"))
                || countries.contains(country))
                continue;
            countries << country;
            const QString key = "radio:" + o.value("stationuuid").toString();
            const QVariantMap s{{"name", o.value("name").toString().simplified().left(200)}, {"url", stream}, {"favicon", o.value("favicon").toString().left(500)},
                                {"country", o.value("country").toString()}, {"codec", o.value("codec").toString()},
                                {"bitrate", o.value("bitrate").toInt()}};
            m_stations.insert(key, s);
            (codes.contains(country) ? ours : others) << rowOf(key, s, false);
        }
        m_error.clear();
        if (codes.isEmpty())
            ours.clear();
        pickWorking(ours, others);
    });
}

void Radio::pickWorking(const QVariantList &ours, const QVariantList &others) {
    const auto pick = [ours, others](const QSet<QString> &good, int wantOurs) {
        QVariantList picked;
        for (const QVariant &v : ours)
            if (picked.size() < wantOurs && good.contains(v.toMap().value("path").toString()))
                picked << v;
        for (const QVariant &v : others)
            if (picked.size() < 3 && good.contains(v.toMap().value("path").toString()))
                picked << v;
        for (const QVariant &v : ours)    // too few from elsewhere: more of the user's
            if (picked.size() < 3 && good.contains(v.toMap().value("path").toString()) && !picked.contains(v))
                picked << v;
        return picked;
    };
    const int wantOurs = ours.isEmpty() ? 0 : 2;
    if (!m_check) {
        QSet<QString> all;
        for (const QVariant &v : ours + others)
            all << v.toMap().value("path").toString();
        m_browseAll = pick(all, wantOurs);
        emit changed();
        return;
    }
    // v1: tried, and done as soon as three start well (two of the user's, when the user
    // has pinned countries, and one from anywhere).
    struct Round {
        QSet<QString> good;
        int left = 0;
        bool done = false;
    };
    auto round = std::make_shared<Round>();
    const QVariantList tried = ours.mid(0, 8) + others.mid(0, 10);
    round->left = int(tried.size());
    m_pending = 1;
    emit changed();
    const int generation = m_generation;
    QPointer<Radio> self(this);
    const auto finish = [self, round, pick, wantOurs, generation, ours, others] {
        if (!self || round->done || generation != self->m_generation)
            return;
        const QVariantList picked = pick(round->good, wantOurs);
        int fromOurs = 0, fromOthers = 0;
        for (const QVariant &v : picked)
            (ours.contains(v) ? fromOurs : fromOthers) += 1;
        const bool enough = picked.size() >= 3 && fromOurs >= std::min<int>(wantOurs, ours.size()) && (wantOurs == 0 || fromOthers >= 1);
        if (!enough && round->left > 0)
            return;
        round->done = true;
        self->m_pending = 0;
        self->m_browseAll = picked;
        emit self->changed();
    };
    if (tried.isEmpty())
        return finish();
    for (const QVariant &v : tried) {
        const QString key = v.toMap().value("path").toString();
        m_check->probe(key, streamOf(key), [round, key, finish](const StationCheck::Result &r) {
            --round->left;
            if (r.speed == "fast" || r.speed == "ok")
                round->good.insert(key);
            finish();
        });
    }
}

void Radio::browseBack() {
    ++m_generation;
    m_pending = 0;
    m_filter.clear();
    if (m_browse == "stations" && m_parent == "countries")
        showCountries();
    else if (m_browse == "stations" && m_parent == "tags")
        showTags();
    else {
        m_browse.clear();
        m_browseTitle.clear();
        m_browseAll.clear();
        emit changed();
    }
}
