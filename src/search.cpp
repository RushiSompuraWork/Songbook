#include "search.h"

#include "store.h"

#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSqlQuery>

#include <algorithm>

QString Search::norm(const QString &text) {
    // Lower case, -, _ and / as spaces, spaces single.
    static const QRegularExpression joiners("[-_/]+");
    return text.toLower().replace(joiners, " ").simplified();
}

Search::Query Search::parse(const QString &query) {
    Query out;
    for (const QString &w : query.split(QRegularExpression("\\s+"), Qt::SkipEmptyParts)) {
        const QString lw = w.toLower();
        if (lw.startsWith('#') && lw.size() > 1)
            out.tags << lw.mid(1).replace('_', ' ');
        else if (lw.startsWith("genre:") && lw.size() > 6)
            out.genres << norm(lw.mid(6));
        else if (lw.startsWith("folder:") && lw.size() > 7)
            out.folders << norm(lw.mid(7));
        else
            out.words << norm(lw);
    }
    return out;
}

const Search::Rules &Search::rules() {
    static const Rules loaded = [] {
        Rules r;
        QFile file(":/search.json");
        if (file.open(QIODevice::ReadOnly)) {
            const QJsonObject o = QJsonDocument::fromJson(file.readAll()).object();
            const QJsonObject aliases = o.value("aliases").toObject();
            for (auto it = aliases.begin(); it != aliases.end(); ++it)
                r.aliases.insert(norm(it.key()), it.value().toString());
            for (const QJsonValue &v : o.value("notGenres").toArray())
                r.notGenres << norm(v.toString());
        }
        return r;
    }();
    return loaded;
}

QString Search::genreOf(const QString &genre, const Rules &rules) {
    // YouTube's categories ("Music", "Gaming") say nothing of the genre.
    const QString g = norm(genre);
    if (g.isEmpty() || rules.notGenres.contains(g))
        return QString();
    return norm(rules.aliases.value(g, g));
}

bool Search::matches(const QVariantMap &song, const QStringList &tags, const Query &query, const Rules &rules) {
    const QString genre = genreOf(song.value("genre").toString(), rules);
    QStringList mine;
    for (const QString &t : tags)
        mine << t.toLower();
    if (!query.tags.isEmpty()
        && std::none_of(query.tags.begin(), query.tags.end(), [&](const QString &t) { return mine.contains(t); }))
        return false;
    if (!query.genres.isEmpty()
        && std::none_of(query.genres.begin(), query.genres.end(), [&](const QString &x) { return genre.contains(x); }))
        return false;
    const QString folder = norm(song.value("folder").toString());
    if (!query.folders.isEmpty()
        && std::none_of(query.folders.begin(), query.folders.end(), [&](const QString &x) { return folder.startsWith(x); }))
        return false;
    const QString hay = norm(QStringList{song.value("folder").toString(), song.value("name").toString(),
                                         song.value("title").toString(), song.value("artist").toString(),
                                         song.value("album").toString(), genre}
                                 .join(' '));
    return std::all_of(query.words.begin(), query.words.end(), [&](const QString &w) { return hay.contains(w); });
}

Search::Search(Store *store, const QString &root, QObject *parent)
    : QObject(parent), m_store(store), m_root(QFileInfo(root).canonicalFilePath().isEmpty() ? root : QFileInfo(root).canonicalFilePath()) {
    reload();
}

void Search::reload() {
    m_songs.clear();
    m_tags.clear();
    if (m_store) {
        static const QRegularExpression idSuffix(R"(\s*\[[-\w]{6,}\]$)");
        QSqlQuery q(m_store->db());
        const QString prefix = Store::locator(m_root) + '/';
        q.prepare("SELECT a.locator, a.content_id, i.title, i.creator, m.liked_at_ms, "
                  "TRIM(COALESCE(json_extract(i.metadata_json, '$.genre'), '') || ' ' || "
                  "COALESCE(json_extract(i.metadata_json, '$.tags'), '')), "
                  "COALESCE(json_extract(i.metadata_json, '$.genre'), '') FROM assets a "
                  "JOIN items i ON i.content_id = a.content_id "
                  "LEFT JOIN item_marks m ON m.content_id = a.content_id "
                  "WHERE a.locator >= ? AND a.locator < ?");
        q.addBindValue(prefix);
        q.addBindValue(prefix + QChar(0xFFFF));
        q.exec();
        while (q.next()) {
            const QString path = q.value(0).toString().mid(7);
            // The store remembers files since moved or deleted; search only
            // what can play.
            if (!QFileInfo::exists(path) || path.startsWith(prefix.mid(7) + "Books/"))
                continue;
            const QString relative = path.mid(prefix.size() - 7);
            const QString folder = relative.contains('/') ? relative.section('/', 0, -2) : QString();
            Song s;
            s.path = path;
            s.contentId = q.value(1).toString();
            s.liked = !q.value(4).isNull();
            s.fields = {{"folder", folder},
                        {"name", QFileInfo(path).completeBaseName().remove(idSuffix)},
                        {"title", q.value(2)},
                        {"artist", q.value(3)},
                        {"genre", q.value(5).toString()},    // Apple's genre and Last.fm's tags (Genres)
                        {"mainGenre", q.value(6).toString()}};    // Apple's alone, for lists by genre
            m_songs.append(s);
        }
        q.exec("SELECT it.content_id, t.name FROM item_tags it JOIN tags t ON t.tag_id = it.tag_id");
        while (q.next())
            m_tags[q.value(0).toString()] << q.value(1).toString();
        // Folder by folder, then by name, as the library lists them.
        std::sort(m_songs.begin(), m_songs.end(), [](const Song &a, const Song &b) {
            return a.path.compare(b.path, Qt::CaseInsensitive) < 0;
        });
    }
    run();
}

void Search::setQuery(const QString &query) {
    if (query == m_query)
        return;
    m_query = query;
    run();
}

void Search::run() {
    m_results.clear();
    m_matched = 0;
    const Query parsed = parse(m_query);
    // An empty box lists nothing rather than every song.
    if (!m_query.trimmed().isEmpty()) {
        for (const Song &s : m_songs) {
            if (!matches(s.fields, m_tags.value(s.contentId), parsed, rules()))
                continue;
            if (++m_matched <= shown)
                m_results.append(QVariantMap{{"kind", "song"},
                                             {"name", s.fields.value("name")},
                                             {"path", s.path},
                                             {"contentId", s.contentId},
                                             {"liked", s.liked},
                                             {"source", s.fields.value("folder")}});
        }
    }
    emit resultsChanged();
}

QStringList Search::songsFrom(int index) const {
    QStringList paths;
    for (int i = std::max(index, 0); i < m_results.size(); ++i)
        paths << m_results.at(i).toMap().value("path").toString();
    return paths;
}

QVariantList Search::genres(int limit) const {
    QHash<QString, int> counts;
    QHash<QString, QString> shown;    // the name as first met, for showing
    const Rules &r = rules();
    for (const Song &song : m_songs) {
        const QString raw = song.fields.value("mainGenre").toString().trimmed();
        const QString g = genreOf(raw, r);
        if (g.isEmpty())
            continue;
        ++counts[g];
        if (!shown.contains(g))
            shown.insert(g, raw);
    }
    QList<QPair<int, QString>> order;
    for (auto it = counts.cbegin(); it != counts.cend(); ++it)
        if (it.value() >= 3)    // a list of one or two songs is no list
            order.append({it.value(), it.key()});
    std::sort(order.begin(), order.end(), [](const auto &a, const auto &b) {
        return a.first != b.first ? a.first > b.first : a.second < b.second;
    });
    QVariantList out;
    for (const auto &[count, g] : order.mid(0, limit))
        out.append(QVariantMap{{"genre", g}, {"name", shown.value(g)}, {"songs", count}});
    return out;
}

QString Search::genreFor(const QString &path) const {
    for (const Song &s : m_songs) {
        if (s.path != path)
            continue;
        const QString raw = s.fields.value("mainGenre").toString();
        return genreOf(raw, rules()).isEmpty() ? QString() : raw.simplified();
    }
    return QString();
}

QVariantList Search::genreSongs(const QString &genre) const {
    QVariantList out;
    const Rules &r = rules();
    for (const Song &s : m_songs)
        if (genreOf(s.fields.value("mainGenre").toString(), r) == genre)
            out.append(QVariantMap{{"kind", "song"}, {"name", s.fields.value("name")}, {"path", s.path},
                                   {"contentId", s.contentId}, {"liked", s.liked}, {"source", s.fields.value("folder")}});
    std::sort(out.begin(), out.end(), [](const QVariant &a, const QVariant &b) {
        return QString::localeAwareCompare(a.toMap().value("name").toString(), b.toMap().value("name").toString()) < 0;
    });
    return out;
}
