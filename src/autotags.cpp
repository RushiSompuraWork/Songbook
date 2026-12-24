#include "autotags.h"

#include <QDateTime>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QProcess>
#include <QRegularExpression>
#include <QSqlQuery>
#include <QStandardPaths>
#include <QUuid>
#include <QtConcurrentRun>

#include "search.h"
#include "store.h"

namespace {

// "R&B/Soul" and "R&B & Soul" are one genre.
QString alike(const QString &genre) {
    static const QRegularExpression other("[^\\p{L}\\p{N}]+");
    return genre.toLower().remove(other);
}

// The genre written in a file, when it says something of the music.
QString genreInFile(const QString &ffprobe, const QString &path) {
    if (ffprobe.isEmpty())
        return QString();
    QProcess process;
    process.start(ffprobe, {"-v", "quiet", "-show_entries", "format_tags=genre:stream_tags=genre", "-of",
                            "default=nw=1:nk=1", path});
    if (!process.waitForFinished(10000))
        return QString();
    const QString genre = QString::fromUtf8(process.readAllStandardOutput()).section('\n', 0, 0).simplified();
    if (genre.contains(',') || genre.size() > 30 || Search::genreOf(genre, Search::rules()).isEmpty())
        return QString();
    return genre;
}

struct Song {
    QString id, genre, fileGenre, file;
    bool fileRead = false;
    QJsonArray given;
};

int tagSongs(const QString &storePath, const QString &root, bool byGenre, bool bySource) {
    StoreSession session(storePath);
    if (!session.isOpen())
        return 0;
    QSqlDatabase db = session.db();
    QSqlQuery q(db);

    // Where each imported song's list came from.
    QHash<QString, QString> imported;
    q.exec("SELECT r.matched_content_id, COALESCE(r.link, ''), i.source_label FROM import_rows r "
           "JOIN imports i ON i.import_id = r.import_id WHERE r.status = 'found' ORDER BY i.created_at_ms DESC");
    while (q.next()) {
        QString service = AutoTags::serviceOf(q.value(1).toString());
        if (service.isEmpty())
            service = AutoTags::serviceOf(q.value(2).toString());
        imported.insert(q.value(0).toString(), service);    // the oldest list wins
    }

    // The user's songs: files in the library, and online ones the user has liked, listed
    // or imported (not everything ever searched for).
    QHash<QString, Song> songs;
    const QString prefix = root + '/';
    q.exec("SELECT i.content_id, COALESCE(json_extract(i.metadata_json, '$.genre'), ''), "
           "json_extract(i.metadata_json, '$.fileGenre'), COALESCE(json_extract(i.metadata_json, '$.autoTags'), '[]'), "
           "a.locator, EXISTS(SELECT 1 FROM item_marks m WHERE m.content_id = i.content_id AND m.liked_at_ms IS NOT NULL) "
           "OR EXISTS(SELECT 1 FROM queue_entries e WHERE e.content_id = i.content_id) "
           "FROM items i LEFT JOIN assets a ON a.content_id = i.content_id AND a.locator LIKE 'file://%' "
           "WHERE i.type_id = 'audio.track' AND i.deleted_at_ms IS NULL");
    while (q.next()) {
        const QString id = q.value(0).toString();
        QString file = q.value(4).toString().mid(7);
        if (!file.startsWith(prefix) || file.startsWith(prefix + "Books/") || !QFileInfo::exists(file))
            file.clear();
        const bool online = id.startsWith("yt:") || id.startsWith("sc:");
        if (file.isEmpty() && !(online && (q.value(5).toBool() || imported.contains(id))))
            continue;
        Song &song = songs[id];
        song.id = id;
        song.genre = q.value(1).toString().simplified();
        song.fileRead = !q.value(2).isNull();
        song.fileGenre = q.value(2).toString();
        song.given = QJsonDocument::fromJson(q.value(3).toString().toUtf8()).array();
        if (!file.isEmpty())
            song.file = file;
    }

    const QString ffprobe = QStandardPaths::findExecutable("ffprobe");
    QHash<QString, QString> names;    // a tag already there, by its likeness
    q.exec("SELECT name FROM tags ORDER BY created_at_ms DESC");
    while (q.next())
        names.insert(alike(q.value(0).toString()), q.value(0).toString());
    int added = 0;
    for (Song &song : songs) {
        // Only SoundCloud's own genre is worth reading: YouTube writes its
        // categories ("Music") into a file, and other files anything at all.
        if (byGenre && !song.fileRead && !song.file.isEmpty()) {
            song.fileGenre = AutoTags::serviceOfFile(song.file) == "SoundCloud" ? genreInFile(ffprobe, song.file) : QString();
            q.prepare("UPDATE items SET metadata_json = json_set(COALESCE(NULLIF(metadata_json, ''), '{}'), '$.fileGenre', ?) "
                      "WHERE content_id = ?");
            q.addBindValue(song.fileGenre);
            q.addBindValue(song.id);
            q.exec();
        }
        QStringList wanted;
        if (bySource) {
            QString service = imported.value(song.id);
            if (service.isEmpty() && (song.id.startsWith("yt:") || song.id.startsWith("sc:")))
                service = song.id.startsWith("yt:") ? QStringLiteral("YouTube") : QStringLiteral("SoundCloud");
            if (service.isEmpty() && !song.file.isEmpty())
                service = AutoTags::serviceOfFile(song.file);
            if (!service.isEmpty())
                wanted << service;
        }
        if (byGenre) {
            if (!song.genre.isEmpty())
                wanted << song.genre;
            if (!song.fileGenre.isEmpty() && alike(song.fileGenre) != alike(song.genre))
                wanted << song.fileGenre;
        }
        QSet<QString> had;
        for (const QJsonValue &v : std::as_const(song.given))
            had << alike(v.toString());
        bool more = false;
        for (const QString &want : std::as_const(wanted)) {
            if (had.contains(alike(want)))
                continue;
            had << alike(want);
            const QString tag = names.value(alike(want), want);
            names.insert(alike(want), tag);
            if (!more)
                db.transaction();
            more = true;
            const qint64 now = QDateTime::currentMSecsSinceEpoch();
            q.prepare("INSERT OR IGNORE INTO tags(tag_id, name, created_at_ms, updated_at_ms) VALUES(?, ?, ?, ?)");
            q.addBindValue(QUuid::createUuid().toString(QUuid::Id128));
            q.addBindValue(tag);
            q.addBindValue(now);
            q.addBindValue(now);
            q.exec();
            q.prepare("INSERT OR IGNORE INTO item_tags(content_id, tag_id, added_at_ms) SELECT ?, tag_id, ? FROM tags WHERE name = ?");
            q.addBindValue(song.id);
            q.addBindValue(now);
            q.addBindValue(tag);
            q.exec();
            song.given.append(tag);
            ++added;
        }
        if (more) {
            q.prepare("UPDATE items SET metadata_json = json_set(COALESCE(NULLIF(metadata_json, ''), '{}'), '$.autoTags', json(?)) "
                      "WHERE content_id = ?");
            q.addBindValue(QString::fromUtf8(QJsonDocument(song.given).toJson(QJsonDocument::Compact)));
            q.addBindValue(song.id);
            q.exec();
            db.commit();
        }
    }
    return added;
}
}

AutoTags::AutoTags(const QString &storePath, const QString &root, QObject *parent)
    : QObject(parent), m_storePath(storePath), m_root(root) {
    connect(&m_watcher, &QFutureWatcher<int>::finished, this, [this] {
        if (m_watcher.result() > 0)
            emit changed();
        if (m_again) {
            m_again = false;
            run();
        }
    });
}

AutoTags::~AutoTags() {
    m_watcher.waitForFinished();
}

void AutoTags::run() {
    if (m_storePath.isEmpty() || (!m_byGenre && !m_bySource))
        return;
    if (m_watcher.isRunning()) {
        m_again = true;
        return;
    }
    m_watcher.setFuture(QtConcurrent::run(tagSongs, m_storePath, m_root, m_byGenre, m_bySource));
}

void AutoTags::setByGenre(bool on) {
    if (on == m_byGenre)
        return;
    m_byGenre = on;
    emit settingsChanged();
    if (on)
        run();
}

void AutoTags::setBySource(bool on) {
    if (on == m_bySource)
        return;
    m_bySource = on;
    emit settingsChanged();
    if (on)
        run();
}

QString AutoTags::serviceOf(const QString &link) {
    const QString l = link.toLower();
    return l.contains("spotify") ? "Spotify" : l.contains("music.apple") || l.contains("apple music") ? "Apple Music"
         : l.contains("deezer") ? "Deezer" : l.contains("soundcloud") ? "SoundCloud"
         : l.contains("youtube") || l.contains("youtu.be") ? "YouTube" : QString();
}

// yt-dlp's names end in [id]: eleven characters from YouTube, a number from
// SoundCloud.
QString AutoTags::serviceOfFile(const QString &path) {
    static const QRegularExpression sc("\\[\\d{6,12}\\]$"), yt("\\[[A-Za-z0-9_-]{11}\\]$");
    const QString name = QFileInfo(path).completeBaseName();
    return sc.match(name).hasMatch() ? "SoundCloud" : yt.match(name).hasMatch() ? "YouTube" : QString();
}
