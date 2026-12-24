#include "genres.h"
#include "netguard.h"

#include "store.h"

#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QRegularExpression>
#include <QSet>
#include <QSqlQuery>
#include <QUrlQuery>

namespace {

QStringList wordsOf(const QString &text) {
    static const QRegularExpression notWord("[^\\p{L}\\p{N}\\p{M}]+");
    return text.toLower().split(notWord, Qt::SkipEmptyParts);
}

constexpr qint64 kRetryMs = 30LL * 24 * 60 * 60 * 1000;

} // namespace

Genres::Genres(Store *store, const QString &api, const QString &country, QObject *parent, const QString &lastfmApi)
    : QObject(parent), m_store(store), m_api(api), m_lastfmApi(lastfmApi), m_net(new QNetworkAccessManager(this)) {
    m_country = country.isEmpty() ? QLocale::territoryToCode(QLocale::system().territory()) : country;
    if (m_country.isEmpty() || m_country == "AnyTerritory")
        m_country = "US";
    m_pause.setSingleShot(true);
    m_pause.setInterval(3000);    // about 20 a minute, as it asks
    connect(&m_pause, &QTimer::timeout, this, &Genres::next);
}

void Genres::setLastfmKey(const QString &key) {
    if (key.trimmed() == m_lastfmKey)
        return;
    m_lastfmKey = key.trimmed();
    m_lastfmError.clear();
    emit changed();
    start();    // the songs without tags yet, now there is a key
}

QStringList Genres::goodTags(const QByteArray &json, const QString &artist) {
    static const QRegularExpression noise("seen live|favou?rite|\\bfav\\b|\\bmy\\b|\\bloved?\\b|awesome|beautiful|amazing|"
                                          "best|spotify|youtube|albums? i own|under \\d+|\\bcheck\\b",
                                          QRegularExpression::CaseInsensitiveOption);
    const QString who = wordsOf(artist).join(' ');
    QStringList out;
    for (const QJsonValue &v : QJsonDocument::fromJson(json).object().value("toptags").toObject().value("tag").toArray()) {
        const QJsonObject t = v.toObject();
        const QString name = t.value("name").toString().trimmed().toLower();
        // Few listeners gave it (Last.fm counts up to 100): not taken.
        if (t.value("count").toInt() < 10 || name.isEmpty() || name.size() > 30 || noise.match(name).hasMatch()
            || wordsOf(name).join(' ') == who || out.contains(name))
            continue;
        out << name;
        if (out.size() == 5)
            break;
    }
    return out;
}

void Genres::setEnabled(bool on) {
    if (on == m_enabled)
        return;
    m_enabled = on;
    if (!on) {
        m_todo.clear();
        m_pause.stop();
    }
    emit changed();
    if (on)
        start();
}

QString Genres::cleanTitle(const QString &title) {
    static const QRegularExpression brackets("\\s*[\\(\\[\\{][^\\)\\]\\}]*[\\)\\]\\}]");
    static const QRegularExpression after("\\s*(?:\\||\uFF5C|//|\\bft\\.|\\bfeat\\.|\\bfeaturing\\b|\\bprod\\.).*$", QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression clutter("\\b(?:official|lyrical|lyrics?|letra|video|audio|visualizer|music video|full video song|hd|4k|"
                                            "slowed|reverb|and reverb|remastered|re uploaded)\\b", QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression quoted("\\s*(?:\uFF02[^\uFF02]*\uFF02|\"[^\"]*\"|\u201C[^\u201D]*\u201D)");
    QString t = title;
    t.remove(brackets);
    t.remove(quoted);    // a quoted line after the title: "Lonely is a man without love"
    t.remove(after);
    t.remove(clutter);
    t.replace(QChar(0x2013), '-').replace(QChar(0x2014), '-');
    t = t.simplified();
    while (t.endsWith('-') || t.endsWith('.'))
        t = t.chopped(1).trimmed();
    return t;
}

QPair<QString, QString> Genres::songOf(const QString &title, const QString &creator) {
    static const QRegularExpression channel("vevo|records|music|official|topic|\\btv\\b|playlist|channel|studio", QRegularExpression::CaseInsensitiveOption);
    QString artist = channel.match(creator).hasMatch() ? QString() : creator.trimmed();
    QString song = cleanTitle(title);
    const int dash = int(song.indexOf(" - "));
    if (dash > 0 && artist.isEmpty()) {
        artist = song.left(dash).trimmed();
        song = song.mid(dash + 3).trimmed();
    }
    return {song, artist};
}

bool Genres::sameSong(const QString &title, const QString &artist, const QString &foundTitle, const QString &foundArtist) {
    const QStringList found = wordsOf(cleanTitle(foundTitle));
    const QStringList titleWords = wordsOf(cleanTitle(title));
    if (found.isEmpty() || titleWords.isEmpty())
        return false;
    // No artist to go by: it can't be told from a stranger's song of the
    // same name (seen on real lofi snippets), so none is taken.
    if (wordsOf(artist).isEmpty())
        return false;
    // Every word of the title found is in the user's title and artist (either way
    // round), and they are most of the user's title's words…
    const QStringList theirs = titleWords + wordsOf(artist);
    const QSet<QString> mine(theirs.cbegin(), theirs.cend());
    for (const QString &w : found)
        if (!mine.contains(w))
            return false;
    if (found.size() * 2 < std::min(theirs.size(), titleWords.size()))
        return false;
    // …and the artist found is the user's: a word of it (of three letters or more)
    // is in the user's title or artist.
    for (const QString &w : wordsOf(foundArtist))
        if (w.size() >= 3 && mine.contains(w))
            return true;
    return false;
}

void Genres::start() {
    if (!m_store || !m_enabled || running())
        return;
    // The user's own songs (files in the user's library) without a genre (Apple) or, with
    // a Last.fm key, without tags, and not tried within the last 30 days.
    const qint64 old = QDateTime::currentMSecsSinceEpoch() - kRetryMs;
    const bool lastfm = !m_lastfmKey.isEmpty();
    QSqlQuery q(m_store->db());
    q.prepare("SELECT DISTINCT i.content_id, i.title, i.creator, "
              "json_extract(i.metadata_json, '$.genre') IS NULL AND COALESCE(json_extract(i.metadata_json, '$.genreTried'), 0) < ?, "
              "json_extract(i.metadata_json, '$.tags') IS NULL AND COALESCE(json_extract(i.metadata_json, '$.tagsTried'), 0) < ? "
              "FROM items i JOIN assets a ON a.content_id = i.content_id "
              "WHERE i.type_id = 'audio.track' AND i.deleted_at_ms IS NULL AND a.locator LIKE 'file://%'");
    q.addBindValue(old);
    q.addBindValue(old);
    q.exec();
    m_todo.clear();
    // A song with no artist (none in its name either) can't be checked, so
    // it isn't sent.
    while (q.next()) {
        Song song{q.value(0).toString(), q.value(1).toString(), q.value(2).toString(), q.value(3).toBool(), lastfm && q.value(4).toBool()};
        if ((song.needGenre || song.needTags) && !song.title.trimmed().isEmpty() && !songOf(song.title, song.artist).second.isEmpty())
            m_todo.append(song);
    }
    m_done = 0;
    m_total = int(m_todo.size());
    m_foundSince = 0;
    emit changed();
    if (!m_todo.isEmpty())
        next();
}

void Genres::next() {
    if (!m_enabled || m_todo.isEmpty()) {
        if (m_foundSince > 0)
            emit found();
        m_foundSince = 0;
        emit changed();
        return;
    }
    Song song = m_todo.takeFirst();
    song.needTags = song.needTags && !m_lastfmKey.isEmpty() && m_lastfmError.isEmpty();
    m_busy = true;
    if (song.needGenre)
        return askApple(song);
    if (song.needTags) {
        const auto [title, artist] = songOf(song.title, song.artist);
        return askLastfm(song, title, artist, false);
    }
    finish(song, false);
}

void Genres::askApple(const Song &song) {
    const auto [title, artist] = songOf(song.title, song.artist);
    QUrl url(m_api);
    QUrlQuery query;
    query.addQueryItem("term", (title + ' ' + artist).simplified());
    query.addQueryItem("media", "music");
    query.addQueryItem("entity", "song");
    query.addQueryItem("limit", "5");
    query.addQueryItem("country", m_country);
    url.setQuery(query);
    QNetworkRequest request(url);
    request.setHeader(QNetworkRequest::UserAgentHeader, "Songbook/1.0");
    request.setTransferTimeout(15000);
    QNetworkReply *reply = m_net->get(request);
    NetGuard::cap(reply);
    connect(reply, &QNetworkReply::finished, this, [this, reply, song, title, artist] {
        reply->deleteLater();
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (reply->error() != QNetworkReply::NoError) {
            // Too many asked (403, 429) or no network: this one again later,
            // after a rest; three failures in a row (no network at all) and
            // the round stops, to start again when the user's library is next read.
            m_busy = false;
            if (++m_failures >= 3 && status != 403 && status != 429) {
                m_todo.clear();
                m_failures = 0;
                emit changed();
                return;
            }
            m_todo.prepend(song);
            m_pause.start(status == 403 || status == 429 ? 2 * m_rest : m_rest);
            emit changed();
            return;
        }
        m_failures = 0;
        QString genre, foundTitle, foundArtist;
        for (const QJsonValue &v : QJsonDocument::fromJson(reply->readAll()).object().value("results").toArray()) {
            const QJsonObject r = v.toObject();
            if (sameSong(title, artist, r.value("trackName").toString(), r.value("artistName").toString())) {
                genre = r.value("primaryGenreName").toString();
                foundTitle = r.value("trackName").toString();
                foundArtist = r.value("artistName").toString();
                break;
            }
        }
        if (genre.isEmpty())
            keep(song.id, "genreTried", QDateTime::currentMSecsSinceEpoch());
        else
            keep(song.id, "genre", genre);
        if (!genre.isEmpty() && song.needTags)
            ++m_foundSince;    // counted here: Last.fm's answer decides finish's
        // Last.fm next: asked of the song as Apple names it, when it was found.
        if (song.needTags)
            return askLastfm(song, foundTitle.isEmpty() ? title : cleanTitle(foundTitle),
                             foundArtist.isEmpty() ? artist : foundArtist.section(QRegularExpression(",| & "), 0, 0).trimmed(), false);
        finish(song, !genre.isEmpty());
    });
}

void Genres::askLastfm(const Song &song, const QString &title, const QString &artist, bool swapped) {
    QUrl url(m_lastfmApi);
    QUrlQuery query;
    query.addQueryItem("method", "track.gettoptags");
    query.addQueryItem("artist", artist);
    query.addQueryItem("track", title);
    query.addQueryItem("autocorrect", "1");
    query.addQueryItem("api_key", m_lastfmKey);
    query.addQueryItem("format", "json");
    url.setQuery(query);
    QNetworkRequest request(url);
    request.setHeader(QNetworkRequest::UserAgentHeader, "Songbook/1.0");
    request.setTransferTimeout(15000);
    QNetworkReply *reply = m_net->get(request);
    NetGuard::cap(reply);
    connect(reply, &QNetworkReply::finished, this, [this, reply, song, title, artist, swapped] {
        reply->deleteLater();
        const QByteArray body = reply->readAll();
        const QJsonObject o = QJsonDocument::fromJson(body).object();
        const int error = o.value("error").toInt();
        // The key refused (10 invalid, 26 suspended): Apple alone from now on.
        if (error == 10 || error == 26) {
            m_lastfmError = tr("Last.fm didn't take the key: %1").arg(o.value("message").toString());
            finish(song, false);
            return;
        }
        if (error == 29 || (reply->error() != QNetworkReply::NoError && error == 0)) {
            // Too many asked, or no network: Last.fm for this one another time.
            finish(song, false);
            return;
        }
        // Not known so: the file may name them the other way round.
        if (error == 6 && !swapped)
            return askLastfm(song, artist, title, true);
        const QStringList tags = error == 0 ? goodTags(body, artist) : QStringList();
        if (tags.isEmpty())
            keep(song.id, "tagsTried", QDateTime::currentMSecsSinceEpoch());
        else
            keep(song.id, "tags", tags.join(", "));
        finish(song, !tags.isEmpty());
    });
}

void Genres::finish(const Song &, bool foundSomething) {
    m_busy = false;
    ++m_done;
    if (foundSomething)
        ++m_foundSince;
    if (m_foundSince >= 25) {
        emit found();    // search reads them now and then, not at each one
        m_foundSince = 0;
    }
    emit changed();
    m_pause.start();
}

void Genres::keep(const QString &id, const QString &field, const QVariant &value) {
    QSqlQuery q(m_store->db());
    q.prepare(QString("UPDATE items SET metadata_json = json_set(COALESCE(NULLIF(metadata_json, ''), '{}'), '$.%1', ?) "
                      "WHERE content_id = ?").arg(field));
    q.addBindValue(value);
    q.addBindValue(id);
    q.exec();
}
