#include "readers.h"

#include <functional>

#include <QSet>

#include <QJsonArray>

#include <QJsonObject>

#include <QJsonDocument>

#include <QRegularExpression>
#include <QStringDecoder>
#include <QTextDocumentFragment>
#include <QUrl>
#include <QUrlQuery>

#include <algorithm>
#include <cmath>

namespace Readers {

namespace {

const QStringList csvTitle{"track name", "title", "song", "track", "name", "song name"};
const QStringList csvArtist{"artist name(s)", "artist name", "artist", "artists", "artist(s)", "creator"};
const QStringList csvAlbum{"album name", "album", "album title"};
const QStringList csvList{"playlist name", "playlist", "list"};
const QStringList csvLink{"track uri", "spotify uri", "link", "url", "uri"};

bool isYoutubeId(const QString &id) {
    static const QRegularExpression ytId("^[A-Za-z0-9_-]{11}$");
    return ytId.match(id).hasMatch();
}

QVariantMap song(const QString &title, const QString &artist = {}, const QString &album = {}, double duration = 0,
                 const QString &id = {}, const QString &link = {}) {
    const QString t = plain(title);
    if (t.isEmpty())
        return {};
    QVariantMap out{{"title", t}};
    if (const QString a = plain(artist); !a.isEmpty())
        out.insert("artist", a);
    if (const QString a = plain(album); !a.isEmpty())
        out.insert("album", a);
    if (const QString l = plain(link, 500); !l.isEmpty())
        out.insert("link", l);
    if (duration > 0)
        out.insert("duration", duration);
    if (isYoutubeId(id))
        out.insert("id", id);
    return out;
}

QVariantMap aList(const QString &title, const QVariantList &songs) {
    QVariantList kept;
    int all = 0;
    for (const QVariant &s : songs) {
        if (s.toMap().isEmpty())
            continue;
        if (++all <= mostSongs)
            kept << s;
    }
    QVariantMap out{{"title", plain(title).isEmpty() ? QStringLiteral("Imported list") : plain(title)}, {"songs", kept}};
    if (all > mostSongs)
        out.insert("left", all - mostSongs);
    return out;
}

QPair<QString, QString> artistTitle(const QString &line) {
    static const QRegularExpression dash(R"(^(.+?)\s+[-–—]\s+(.+)$)");
    const auto m = dash.match(line);
    return m.hasMatch() ? qMakePair(m.captured(1), m.captured(2)) : qMakePair(QString(), line);
}

QString spotifyLink(const QString &uri) {
    static const QRegularExpression track("^spotify:track:([A-Za-z0-9]{22})$");
    const auto m = track.match(uri);
    return m.hasMatch() ? "https://open.spotify.com/track/" + m.captured(1) : QString();
}

QString decode(const QByteArray &data) {
    // UTF-16 only when the file says so; else UTF-8; else byte by byte.
    if (data.startsWith("\xff\xfe") || data.startsWith("\xfe\xff"))
        return QStringDecoder(QStringDecoder::Utf16)(data);
    QStringDecoder utf8(QStringDecoder::Utf8, QStringDecoder::Flag::Stateless | QStringDecoder::Flag::ConvertInitialBom);
    const QString text = utf8(data);
    if (!utf8.hasError())
        return text.startsWith(QChar(0xFEFF)) ? text.mid(1) : text;
    return QString::fromLatin1(data);
}

QString unquote(const QString &s) {
    return QUrl::fromPercentEncoding(s.toUtf8());
}

// One line of CSV, quotes and doubled quotes as Python's csv module reads them.
QList<QStringList> csvRows(const QString &text, QChar delimiter) {
    QList<QStringList> rows;
    QStringList row;
    QString field;
    bool quoted = false, any = false;
    for (qsizetype i = 0; i < text.size(); ++i) {
        const QChar c = text[i];
        if (quoted) {
            if (c == '"' && i + 1 < text.size() && text[i + 1] == '"') {
                field += '"';
                ++i;
            } else if (c == '"') {
                quoted = false;
            } else {
                field += c;
            }
        } else if (c == '"' && field.isEmpty()) {
            quoted = any = true;
        } else if (c == delimiter) {
            row << field;
            field.clear();
            any = true;
        } else if (c == '\n' || c == '\r') {
            if (c == '\r' && i + 1 < text.size() && text[i + 1] == '\n')
                ++i;
            if (any || !field.isEmpty()) {
                row << field;
                rows << row;
            }
            row.clear();
            field.clear();
            any = false;
        } else {
            field += c;
            any = true;
        }
    }
    if (any || !field.isEmpty()) {
        row << field;
        rows << row;
    }
    return rows;
}

QVariantList readCsv(const QString &text, const QString &name, QString *error) {
    QStringList lines = text.split(QRegularExpression("\r\n|\n|\r"));
    // Takeout once put lines above the header.
    for (int i = 0; i < std::min<int>(20, int(lines.size())); ++i) {
        const QString low = lines[i].toLower();
        if (low.contains("video id") || std::any_of(csvTitle.begin(), csvTitle.end(), [&](const QString &k) { return low.contains(k); })) {
            lines = lines.mid(i);
            break;
        }
    }
    const QList<QStringList> rows = csvRows(lines.join('\n'), name.toLower().endsWith(".tsv") ? '\t' : ',');
    if (rows.isEmpty()) {
        *error = QObject::tr("%1 is empty").arg(stem(name));
        return {};
    }
    QStringList head;
    for (const QString &h : rows.first())
        head << h.trimmed().toLower();
    auto col = [&](const QStringList &names) {
        for (const QString &n : names)
            if (head.contains(n))
                return int(head.indexOf(n));
        return -1;
    };
    const int cTitle = col(csvTitle), cArtist = col(csvArtist), cAlbum = col(csvAlbum), cList = col(csvList),
              cLink = col(csvLink), cVid = col({"video id"}),
              cMs = col({"track duration (ms)", "duration (ms)", "duration_ms", "duration ms"}),
              cLen = col({"duration", "length", "time"});
    if (cTitle < 0 && cVid < 0) {
        *error = QObject::tr("%1 has no title column Songbook knows").arg(stem(name));
        return {};
    }
    QMap<QString, QVariantList> lists;
    QStringList order;
    QString fileTitle = stem(name);
    fileTitle.remove(QRegularExpression("-videos$"));
    for (int n = 1; n < rows.size() && n <= mostSongs * 4; ++n) {
        const QStringList &r = rows[n];
        auto get = [&](int c) { return c >= 0 && c < r.size() ? r[c] : QString(); };
        QString listName = plain(get(cList));
        if (listName.isEmpty())
            listName = fileTitle;
        if (!lists.contains(listName)) {
            if (lists.size() >= mostLists)
                continue;
            lists.insert(listName, {});
            order << listName;
        }
        const QString vid = get(cVid).trimmed();
        if (cVid >= 0 && isYoutubeId(vid)) {
            lists[listName] << song("YouTube video", {}, {}, 0, vid, "https://www.youtube.com/watch?v=" + vid);
            continue;
        }
        const QString link = get(cLink);
        const double dur = cMs >= 0 ? seconds(get(cMs), 0.001) : seconds(get(cLen));
        QString keep = spotifyLink(link);
        if (keep.isEmpty() && link.startsWith("https://"))
            keep = link;
        lists[listName] << song(get(cTitle), get(cArtist), get(cAlbum), dur, youtubeId(link), keep);
    }
    QVariantList out;
    for (const QString &k : order)
        out << aList(k, lists.value(k));
    if (out.isEmpty())
        *error = QObject::tr("%1 holds no songs").arg(stem(name));
    return out;
}

QVariantMap readM3u(const QString &text, const QString &name) {
    QVariantList songs;
    bool haveInfo = false;
    double infoDuration = 0;
    QString infoLabel;
    static const QRegularExpression extinf(R"(^#EXTINF:\s*(-?\d+(?:\.\d+)?)[^,]*,(.*)$)", QRegularExpression::CaseInsensitiveOption);
    const QStringList lines = text.split(QRegularExpression("\r\n|\n|\r"));
    for (int i = 0; i < std::min<int>(int(lines.size()), mostSongs * 3); ++i) {
        const QString line = lines[i].trimmed();
        if (line.toUpper().startsWith("#EXTINF:")) {
            const auto m = extinf.match(line);
            haveInfo = true;
            infoDuration = m.hasMatch() ? seconds(m.captured(1)) : 0;
            infoLabel = m.hasMatch() ? m.captured(2) : QString();
            continue;
        }
        if (line.isEmpty() || line.startsWith('#'))
            continue;
        const double dur = haveInfo ? infoDuration : 0;
        const QString label = haveInfo ? infoLabel : QString();
        haveInfo = false;
        const QString vid = youtubeId(line);
        const auto [artist, title] = label.isEmpty() ? qMakePair(QString(), stem(unquote(line))) : artistTitle(plain(label));
        songs << song(title, artist, {}, dur, vid, vid.isEmpty() ? QString() : line);
    }
    return aList(stem(name), songs);
}

QVariantMap readPls(const QString &text, const QString &name) {
    QMap<int, QHash<QString, QString>> entries;
    static const QRegularExpression entry(R"(^(File|Title|Length)(\d{1,5})=(.*)$)", QRegularExpression::CaseInsensitiveOption);
    const QStringList lines = text.split(QRegularExpression("\r\n|\n|\r"));
    for (int i = 0; i < std::min<int>(int(lines.size()), mostSongs * 4); ++i) {
        const auto m = entry.match(lines[i].trimmed());
        if (m.hasMatch())
            entries[m.captured(2).toInt()].insert(m.captured(1).toLower(), m.captured(3));
    }
    QVariantList songs;
    int n = 0;
    for (auto it = entries.begin(); it != entries.end() && n < mostSongs; ++it, ++n) {
        const QString where = it->value("file");
        const auto [artist, title] = it->value("title").isEmpty() ? qMakePair(QString(), stem(unquote(where)))
                                                                  : artistTitle(plain(it->value("title")));
        const QString vid = youtubeId(where);
        songs << song(title, artist, {}, seconds(it->value("length")), vid, vid.isEmpty() ? QString() : where);
    }
    return aList(stem(name), songs);
}

QString unescapeHtml(const QString &s) {
    return QTextDocumentFragment::fromHtml(s).toPlainText();
}

QVariantMap readXspf(const QString &text, const QString &name) {
    // Plain tag matching only, without an XML parser's entities.
    static const QRegularExpression listTitle(R"(<playlist[^>]*>.*?<title>(.*?)</title>)", QRegularExpression::DotMatchesEverythingOption);
    static const QRegularExpression track(R"(<track>(.*?)</track>)", QRegularExpression::DotMatchesEverythingOption);
    QVariantList songs;
    int n = 0;
    for (auto it = track.globalMatch(text); it.hasNext() && n < mostSongs; ++n) {
        const QString t = it.next().captured(1);
        auto tag = [&t](const QString &tagName) {
            const QRegularExpression re(QString("<%1>(.*?)</%1>").arg(tagName), QRegularExpression::DotMatchesEverythingOption);
            const auto m = re.match(t);
            return m.hasMatch() ? unescapeHtml(m.captured(1)) : QString();
        };
        const QString where = unquote(tag("location"));
        const QString vid = youtubeId(where);
        const QString title = tag("title");
        songs << song(title.isEmpty() ? stem(where) : title, tag("creator"), tag("album"), seconds(tag("duration"), 0.001),
                      vid, vid.isEmpty() ? QString() : where);
    }
    const auto m = listTitle.match(text.left(5000));
    return aList(m.hasMatch() ? unescapeHtml(m.captured(1)) : stem(name), songs);
}

bool looksCsv(const QString &text) {
    const QString first = text.trimmed().section('\n', 0, 0).toLower();
    return first.count(',') >= 1 && (first.contains("video id")
                                     || std::any_of(csvTitle.begin(), csvTitle.end(), [&](const QString &k) { return first.contains(k); }));
}

} // namespace

QString plain(const QString &text, int most) {
    static const QRegularExpression control(R"([\x{00}-\x{1f}\x{7f}\x{200b}-\x{200f}\x{2028}\x{2029}\x{202a}-\x{202e}\x{2060}-\x{2069}\x{feff}])");
    QString t = text;
    return t.replace(control, " ").simplified().left(most);
}

double seconds(const QString &value, double unit) {
    const QString v = value.trimmed();
    static const QRegularExpression clock(R"(^\d{1,3}(:\d{2}){1,2}$)");
    if (clock.match(v).hasMatch()) {
        int n = 0;
        for (const QString &part : v.split(':'))
            n = n * 60 + part.toInt();
        return n > 0 && n < 24 * 3600 ? double(n) : 0;
    }
    bool ok = false;
    const double d = v.toDouble(&ok);
    if (!ok || !std::isfinite(d) || d <= 0)
        return 0;
    const double s = std::round(d * unit * 1000) / 1000;
    return s < 24 * 3600 ? s : 0;
}

QString youtubeId(const QString &link) {
    const QUrl url(link);
    const QString host = url.host().toLower();
    QString v;
    if (host == "www.youtube.com" || host == "youtube.com" || host == "m.youtube.com" || host == "music.youtube.com")
        v = QUrlQuery(url).queryItemValue("v");
    else if (host == "youtu.be")
        v = url.path().remove('/');
    return isYoutubeId(v) ? v : QString();
}

QString stem(const QString &name) {
    QString base = name.section(QRegularExpression(R"([\\/])"), -1);
    base.remove(QRegularExpression(R"(\.[A-Za-z0-9]{1,8}$)"));
    const QString p = plain(base);
    return p.isEmpty() ? QStringLiteral("Imported list") : p;
}

QVariantMap readText(const QString &text) {
    QVariantList songs;
    const QStringList lines = text.split(QRegularExpression("\r\n|\n|\r"));
    for (int i = 0; i < std::min<int>(int(lines.size()), mostSongs * 4); ++i) {
        const QString line = plain(lines[i], 1000);
        if (line.isEmpty() || line.startsWith('#'))
            continue;
        if (const QString vid = youtubeId(line); !vid.isEmpty()) {
            songs << song("YouTube video", {}, {}, 0, vid, line);
            continue;
        }
        const auto [artist, title] = artistTitle(line);
        songs << song(title, artist);
    }
    return aList("Pasted songs", songs);
}

QVariantList readFile(const QByteArray &data, const QString &name, QString *error) {
    const QString lower = name.toLower();
    if (data.startsWith("PK\x03\x04")) {
        *error = QObject::tr("Zip files, like Spotify's data download, can't be read yet");
        return {};
    }
    const QString text = decode(data);
    const QString start = text.left(2000);
    if (lower.endsWith(".pls") || text.trimmed().toLower().startsWith("[playlist]"))
        return {readPls(text, name)};
    if (lower.endsWith(".json") || QRegularExpression(R"(^\s*(\{|\[\s*[\[{\]]))").match(text).hasMatch()) {
        *error = QObject::tr("JSON lists, like Spotify's data download, can't be read yet");
        return {};
    }
    if ((lower.endsWith(".xml") || lower.endsWith(".plist")) && start.contains("<plist")) {
        *error = QObject::tr("Apple Music's library file can't be read yet");
        return {};
    }
    if (lower.endsWith(".xspf") || (start.contains("<playlist") && start.contains("xspf")))
        return {readXspf(text, name)};
    if (lower.endsWith(".m3u") || lower.endsWith(".m3u8") || text.trimmed().startsWith("#EXTM3U"))
        return {readM3u(text, name)};
    if (lower.endsWith(".csv") || lower.endsWith(".tsv") || looksCsv(text))
        return readCsv(text, name, error);
    QVariantMap list = readText(text);
    list.insert("title", stem(name));
    return {list};
}

// ---- pages (a link's) ----

namespace {

// The first object (depth first) that passes the test.
QJsonObject findObject(const QJsonValue &v, const std::function<bool(const QJsonObject &)> &test, int depth = 0) {
    if (depth > 40)
        return {};
    if (v.isObject()) {
        const QJsonObject o = v.toObject();
        if (test(o))
            return o;
        for (const QJsonValue &c : o)
            if (const QJsonObject found = findObject(c, test, depth + 1); !found.isEmpty())
                return found;
    } else if (v.isArray()) {
        for (const QJsonValue &c : v.toArray())
            if (const QJsonObject found = findObject(c, test, depth + 1); !found.isEmpty())
                return found;
    }
    return {};
}

QString scriptJson(const QString &page, const QString &openTag) {
    const int start = int(page.indexOf(openTag));
    if (start < 0)
        return {};
    const int from = start + int(openTag.size());
    const int end = int(page.indexOf("</script>", from));
    return end < 0 ? QString() : page.mid(from, end - from);
}

} // namespace

QVariantMap makeList(const QString &title, const QVariantList &songs) {
    return aList(title, songs);
}

QVariantMap spotifyEmbed(const QString &page, const QString &kind, QString *error) {
    const QString json = scriptJson(page, "<script id=\"__NEXT_DATA__\" type=\"application/json\">");
    const QJsonValue data = QJsonDocument::fromJson(json.toUtf8()).object();
    const QJsonObject entity = findObject(data, [](const QJsonObject &o) { return o.value("trackList").isArray(); });
    static const QRegularExpression trackId("^[A-Za-z0-9]{22}$");
    if (entity.isEmpty()) {
        if (kind == "track") {
            const QJsonObject t = findObject(data, [](const QJsonObject &o) {
                return o.value("type").toString() == "track" && !o.value("name").toString().isEmpty();
            });
            if (!t.isEmpty()) {
                QStringList artists;
                for (const QJsonValue &a : t.value("artists").toArray())
                    artists << a.toObject().value("name").toString();
                return aList(t.value("name").toString(), {song(t.value("name").toString(), artists.join(", "), {},
                                                               t.value("duration").toDouble() / 1000.0, {},
                                                               "https://open.spotify.com/track/" + t.value("id").toString())});
            }
        }
        *error = QObject::tr("Spotify's page has changed: use your Spotify data download");
        return {};
    }
    QVariantList songs;
    for (const QJsonValue &v : entity.value("trackList").toArray()) {
        const QJsonObject t = v.toObject();
        if (t.isEmpty() || t.value("entityType").toString("track") != "track")
            continue;
        const QString id = t.value("uri").toString().section(':', -1);
        songs << song(t.value("title").toString(), t.value("subtitle").toString(), {}, t.value("duration").toDouble() / 1000.0, {},
                      trackId.match(id).hasMatch() ? "https://open.spotify.com/track/" + id : QString());
    }
    QVariantMap list = aList(entity.value("name").toString(entity.value("title").toString()), songs);
    // Spotify's embed shows a playlist's first 100 only.
    if (songs.size() >= 100 && kind == "playlist")
        list.insert("note", QObject::tr("Spotify shows only the first 100 songs of a playlist; for all of them, use your Spotify data download"));
    return list;
}

QVariantMap applePage(const QString &page, QString *error) {
    const QString json = scriptJson(page, "<script type=\"application/json\" id=\"serialized-server-data\">");
    const QJsonValue data = QJsonDocument::fromJson(json.toUtf8()).isArray()
        ? QJsonValue(QJsonDocument::fromJson(json.toUtf8()).array()) : QJsonValue(QJsonDocument::fromJson(json.toUtf8()).object());
    QVariantList songs;
    QSet<QString> seen;
    QString title;
    std::function<void(const QJsonValue &)> walk = [&](const QJsonValue &v) {
        if (v.isObject()) {
            const QJsonObject o = v.toObject();
            const QJsonObject desc = o.value("contentDescriptor").toObject();
            if (o.contains("title") && o.contains("artistName") && desc.value("kind").toString() == "song") {
                const QString link = desc.value("url").toString();
                const QString key = link.isEmpty() ? o.value("title").toString() + '|' + o.value("artistName").toString() : link;
                if (!seen.contains(key)) {    // the page names a song in more than one place
                    seen << key;
                    songs << song(o.value("title").toString(), o.value("artistName").toString(), o.value("albumName").toString(),
                                  o.value("duration").toDouble() / 1000.0, {}, link);
                }
            }
            if (title.isEmpty() && o.value("title").isString()
                && (o.value("kind").toString() == "playlist" || o.value("kind").toString() == "album"
                    || o.value("itemKind").toString() == "containerDetailHeaderLockup"))
                title = o.value("title").toString();
            for (const QJsonValue &c : o)
                walk(c);
        } else if (v.isArray()) {
            for (const QJsonValue &c : v.toArray())
                walk(c);
        }
    };
    walk(data);
    if (songs.isEmpty()) {
        *error = QObject::tr("Apple Music's page has changed: use a file");
        return {};
    }
    if (title.isEmpty()) {
        static const QRegularExpression pageTitle("<title>(.*?)</title>", QRegularExpression::DotMatchesEverythingOption);
        const auto m = pageTitle.match(page);
        title = m.hasMatch() ? unescapeHtml(m.captured(1)).section(" - ", 0, 0).section(" by ", 0, 0) : QStringLiteral("Apple Music");
    }
    return aList(title, songs);
}

QVariantList deezerTracks(const QJsonArray &items) {
    QVariantList songs;
    for (const QJsonValue &v : items) {
        const QJsonObject t = v.toObject();
        if (!t.isEmpty())
            songs << song(t.value("title").toString(), t.value("artist").toObject().value("name").toString(),
                          t.value("album").toObject().value("title").toString(), t.value("duration").toDouble(), {},
                          t.value("link").toString());
    }
    return songs;
}

QVariantMap bandcampPage(const QString &page, QString *error) {
    static const QRegularExpression album("data-tralbum=\"([^\"]+)\"");
    const auto m = album.match(page);
    const QJsonObject d = m.hasMatch() ? QJsonDocument::fromJson(unescapeHtml(m.captured(1)).toUtf8()).object() : QJsonObject();
    if (d.isEmpty()) {
        *error = QObject::tr("Bandcamp's page has changed: use a file");
        return {};
    }
    const QString artist = d.value("artist").toString();
    const QJsonObject info = d.value("current").toObject();
    const QString host = QUrl(d.value("url").toString()).host();
    QVariantList songs;
    for (const QJsonValue &v : d.value("trackinfo").toArray()) {
        const QJsonObject t = v.toObject();
        const QString path = t.value("title_link").toString();
        songs << song(t.value("title").toString(), artist, info.value("title").toString(), t.value("duration").toDouble(), {},
                      !path.isEmpty() && !host.isEmpty() ? "https://" + host + path : QString());
    }
    return aList(info.value("title").toString("Bandcamp"), songs);
}

QVariantMap listenbrainzPlaylist(const QJsonObject &answer, QString *error) {
    const QJsonObject p = answer.value("playlist").toObject();
    if (p.isEmpty()) {
        *error = QObject::tr("ListenBrainz didn't give a playlist");
        return {};
    }
    QVariantList songs;
    for (const QJsonValue &v : p.value("track").toArray()) {
        const QJsonObject t = v.toObject();
        const QJsonValue ids = t.value("identifier");
        const QString link = ids.isArray() ? ids.toArray().first().toString() : ids.toString();
        songs << song(t.value("title").toString(), t.value("creator").toString(), t.value("album").toString(),
                      t.value("duration").toDouble() / 1000.0, {}, link.startsWith("https://") ? link : QString());
    }
    return aList(p.value("title").toString(), songs);
}

} // namespace Readers
