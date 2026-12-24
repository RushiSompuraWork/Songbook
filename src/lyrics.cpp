#include "lyrics.h"
#include "netguard.h"

#include "genres.h"
#include "store.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSqlQuery>
#include <QUrlQuery>

#include <algorithm>
#include <cmath>

namespace {

QString words(const QString &text) {
    static const QRegularExpression notWord("[^\\p{L}\\p{N}\\p{M}]+");
    return text.toLower().split(notWord, Qt::SkipEmptyParts).join(' ');
}

// Is what lrclib found this song? Title and artist as genres take them; a
// song with no artist only by its very title and a length within 2 seconds.
bool isSong(const QString &title, const QString &artist, int seconds, const QJsonObject &found) {
    const double length = found.value("duration").toDouble();
    if (seconds > 0 && length > 0 && std::abs(length - seconds) > 5)
        return false;
    if (artist.isEmpty())
        return seconds > 0 && length > 0 && std::abs(length - seconds) <= 2
               && words(Genres::cleanTitle(found.value("trackName").toString())) == words(Genres::cleanTitle(title));
    return Genres::sameSong(title, artist, found.value("trackName").toString(), found.value("artistName").toString());
}

} // namespace

Lyrics::Lyrics(Store *store, const QString &cacheFile, const QString &api, QObject *parent)
    : QObject(parent), m_store(store), m_cacheFile(cacheFile), m_api(api), m_net(new QNetworkAccessManager(this)) {
    QFile kept(cacheFile);
    if (!cacheFile.isEmpty() && kept.open(QIODevice::ReadOnly)) {
        const QJsonObject o = QJsonDocument::fromJson(kept.readAll()).object();
        for (auto it = o.begin(); it != o.end(); ++it)
            m_kept.insert(it.key(), it.value().toObject().toVariantMap());
    }
}

void Lyrics::setEnabled(bool on) {
    if (on == m_enabled)
        return;
    m_enabled = on;
    emit enabledChanged();
}

QVariantList Lyrics::parseSynced(const QString &text) {
    static const QRegularExpression stamp("\\[(\\d+):(\\d+(?:\\.\\d+)?)\\]");
    QList<QPair<qint64, QString>> found;
    for (const QString &line : text.split('\n')) {
        QList<qint64> times;
        int rest = 0;
        for (auto it = stamp.globalMatch(line); it.hasNext();) {
            const auto m = it.next();
            if (m.capturedStart() != rest)
                break;    // stamps only at the start of a line
            times << qint64(std::llround((m.captured(1).toDouble() * 60 + m.captured(2).toDouble()) * 1000));
            rest = int(m.capturedEnd());
        }
        const QString words = line.mid(rest).trimmed();
        for (qint64 t : times)
            found.append({t, words});
    }
    std::stable_sort(found.begin(), found.end(), [](const auto &a, const auto &b) { return a.first < b.first; });
    QVariantList out;
    for (const auto &[ms, words] : found)
        out << QVariantMap{{"ms", ms}, {"text", words}};
    return out;
}

QVariantMap Lyrics::besideSong(const QString &path) {
    if (!path.startsWith('/'))
        return {};
    const QFileInfo song(path);
    const QString base = song.absolutePath() + '/' + song.completeBaseName();
    for (const QString &suffix : {QStringLiteral("lrc"), QStringLiteral("srt"), QStringLiteral("vtt"), QStringLiteral("txt")}) {
        QFile file(base + '.' + suffix);
        if (!file.open(QIODevice::ReadOnly) || file.size() > 1024 * 1024)
            continue;
        QString text = QString::fromUtf8(file.readAll()).remove('\r').remove(QChar(0xFEFF));
        if (suffix == "srt" || suffix == "vtt") {
            // Each cue's words at its start, written as .lrc lines.
            static const QRegularExpression cue("(?:(\\d+):)?(\\d+):(\\d+)[,.](\\d+)\\s*-->.*\\n((?:.+\\n?)+)");
            static const QRegularExpression mark("<[^>]*>");
            QString lines;
            for (auto it = cue.globalMatch(text); it.hasNext();) {
                const auto m = it.next();
                const int minutes = m.captured(1).toInt() * 60 + m.captured(2).toInt();
                lines += QString("[%1:%2.%3]%4\n").arg(minutes).arg(m.captured(3), m.captured(4),
                                                               m.captured(5).remove(mark).simplified());
            }
            text = lines;
        }
        if (text.trimmed().isEmpty())
            continue;
        const bool timed = !parseSynced(text).isEmpty();
        return {{timed ? "syncedLyrics" : "plainLyrics", text}};
    }
    return {};
}

int Lyrics::lineAt(qint64 ms) const {
    int at = -1;
    for (int i = 0; i < m_lines.size(); ++i) {
        if (m_lines.at(i).toMap().value("ms").toLongLong() > ms)
            break;
        at = i;
    }
    return at;
}

QPair<QString, QString> Lyrics::songOf(const QString &path, const QString &shown, const QString &stationSays) const {
    if (path.startsWith("radio:"))
        return Genres::songOf(stationSays, QString());
    // What the user's library knows of it: its title and artist.
    if (m_store) {
        QSqlQuery q(m_store->db());
        if (path.contains(':') && !path.startsWith('/')) {
            q.prepare("SELECT title, creator FROM items WHERE content_id = ?");
            q.addBindValue(path);
        } else {
            q.prepare("SELECT i.title, i.creator FROM items i JOIN assets a ON a.content_id = i.content_id WHERE a.locator = ?");
            q.addBindValue(Store::locator(path));
        }
        if (q.exec() && q.next() && !q.value(0).toString().isEmpty())
            return Genres::songOf(q.value(0).toString(), q.value(1).toString());
    }
    return Genres::songOf(shown, QString());
}

void Lyrics::find(const QString &path, const QString &shown, qint64 durationMs, const QString &stationSays) {
    ++m_generation;
    const auto [title, artist] = songOf(path, shown, stationSays);
    // A station's song: how far into it the station is isn't known, so its
    // words are shown, not followed.
    const bool timed = !path.startsWith("radio:");
    m_song = artist.isEmpty() ? title : artist + " - " + title;
    m_plain.clear();
    m_lines.clear();
    m_error.clear();
    m_loading = false;
    if (title.isEmpty() && besideSong(path).isEmpty()) {
        m_error = path.startsWith("radio:") ? tr("This station doesn't say what it plays") : tr("Nothing playing");
        emit changed();
        return;
    }
    // A file beside the song is the user's own: it comes first, and needs no network.
    if (const QVariantMap own = besideSong(path); !own.isEmpty()) {
        show(own, timed);
        return;
    }
    const QString key = words(artist) + '|' + words(title);
    // Kept: shown at once (none found is asked again after 30 days, as
    // lrclib grows).
    const qint64 month = 30LL * 24 * 60 * 60 * 1000;
    if (m_kept.contains(key)
        && (!m_kept.value(key).contains("missing") || QDateTime::currentMSecsSinceEpoch() - m_kept.value(key).value("missing").toLongLong() < month)) {
        show(m_kept.value(key), timed);
        return;
    }
    if (!m_enabled) {
        m_error = tr("Lyrics are off (Settings)");
        emit changed();
        return;
    }
    m_loading = true;
    emit changed();
    ask(key, title, artist, int(durationMs / 1000), timed);
}

void Lyrics::ask(const QString &key, const QString &title, const QString &artist, int seconds, bool timed) {
    QUrl url(m_api + "/get");
    QUrlQuery query;
    query.addQueryItem("track_name", title);
    if (!artist.isEmpty())
        query.addQueryItem("artist_name", artist);
    if (seconds > 0)
        query.addQueryItem("duration", QString::number(seconds));
    url.setQuery(query);
    QNetworkRequest request(url);
    request.setHeader(QNetworkRequest::UserAgentHeader, "Songbook/1.0");
    request.setTransferTimeout(15000);
    QNetworkReply *reply = m_net->get(request);
    NetGuard::cap(reply);
    const int generation = m_generation;
    connect(reply, &QNetworkReply::finished, this, [this, reply, key, title, artist, seconds, timed, generation] {
        reply->deleteLater();
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (reply->error() != QNetworkReply::NoError && status != 404) {
            if (generation == m_generation) {
                m_loading = false;
                m_error = tr("Couldn't reach lrclib: %1").arg(reply->errorString());
                emit changed();
            }
            return;
        }
        const QJsonObject found = QJsonDocument::fromJson(reply->readAll()).object();
        if (status != 404 && isSong(title, artist, seconds, found)
            && (!found.value("plainLyrics").toString().isEmpty() || !found.value("syncedLyrics").toString().isEmpty()
                || found.value("instrumental").toBool())) {
            keep(key, found.toVariantMap());
            if (generation == m_generation)
                show(found.toVariantMap(), timed);
            return;
        }
        // Not under that name exactly: a search, each answer checked.
        search(key, title, artist, seconds, timed);
    });
}

void Lyrics::search(const QString &key, const QString &title, const QString &artist, int seconds, bool timed, bool swapped) {
    QUrl url(m_api + "/search");
    QUrlQuery query;
    query.addQueryItem("track_name", title);
    if (!artist.isEmpty())
        query.addQueryItem("artist_name", artist);
    url.setQuery(query);
    QNetworkRequest request(url);
    request.setHeader(QNetworkRequest::UserAgentHeader, "Songbook/1.0");
    request.setTransferTimeout(15000);
    QNetworkReply *reply = m_net->get(request);
    NetGuard::cap(reply);
    const int generation = m_generation;
    connect(reply, &QNetworkReply::finished, this, [this, reply, key, title, artist, seconds, timed, swapped, generation] {
        reply->deleteLater();
        if (reply->error() != QNetworkReply::NoError) {
            if (generation == m_generation) {
                m_loading = false;
                m_error = tr("Couldn't reach lrclib: %1").arg(reply->errorString());
                emit changed();
            }
            return;
        }
        // The song's, timed ones first.
        QJsonObject best;
        for (const QJsonValue &v : QJsonDocument::fromJson(reply->readAll()).array()) {
            const QJsonObject o = v.toObject();
            if (!isSong(title, artist, seconds, o) || (o.value("plainLyrics").toString().isEmpty() && o.value("syncedLyrics").toString().isEmpty()))
                continue;
            if (best.isEmpty() || (best.value("syncedLyrics").toString().isEmpty() && !o.value("syncedLyrics").toString().isEmpty()))
                best = o;
        }
        // None: the file may name them the other way round ("Lamplight -
        // Dana Moss" is Dana Moss's "Lamplight").
        if (best.isEmpty() && !swapped && !artist.isEmpty())
            return search(key, artist, title, seconds, timed, true);
        QVariantMap found = best.toVariantMap();
        if (found.isEmpty())
            found.insert("missing", QDateTime::currentMSecsSinceEpoch());
        keep(key, found);
        if (generation == m_generation)
            show(found, timed);
    });
}

void Lyrics::show(const QVariantMap &found, bool timed) {
    m_loading = false;
    m_error.clear();
    m_lines = timed ? parseSynced(found.value("syncedLyrics").toString()) : QVariantList();
    m_plain = found.value("plainLyrics").toString().trimmed();
    if (m_plain.isEmpty() && !found.value("syncedLyrics").toString().isEmpty()) {
        QStringList text;
        for (const QVariant &l : parseSynced(found.value("syncedLyrics").toString()))
            text << l.toMap().value("text").toString();
        m_plain = text.join('\n').trimmed();
    }
    if (found.value("instrumental").toBool() && m_plain.isEmpty())
        m_error = tr("It has no words: an instrumental");
    else if (m_plain.isEmpty() && m_lines.isEmpty())
        m_error = tr("No lyrics found for it");
    emit changed();
}

void Lyrics::keep(const QString &key, const QVariantMap &found) {
    // Only what is shown is kept (not lrclib's whole answer).
    QVariantMap slim;
    for (const QString k : {"plainLyrics", "syncedLyrics", "instrumental", "missing", "trackName", "artistName"})
        if (found.contains(k))
            slim.insert(k, found.value(k));
    m_kept.insert(key, slim);
    if (m_cacheFile.isEmpty())
        return;
    QJsonObject all;
    for (auto it = m_kept.cbegin(); it != m_kept.cend(); ++it)
        all.insert(it.key(), QJsonObject::fromVariantMap(it.value()));
    QDir().mkpath(QFileInfo(m_cacheFile).absolutePath());
    QSaveFile out(m_cacheFile);
    if (out.open(QIODevice::WriteOnly)) {
        out.write(QJsonDocument(all).toJson(QJsonDocument::Compact));
        out.commit();
    }
}
