#include "store.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QSqlError>
#include <QSqlQuery>
#include <QStandardPaths>
#include <QUuid>

namespace {

QString uniqueName() {
    return "songbook-" + QUuid::createUuid().toString(QUuid::WithoutBraces);
}

QSqlDatabase connect(const QString &name, const QString &path, bool readOnly = false) {
    QSqlDatabase db = QSqlDatabase::addDatabase("QSQLITE", name);
    db.setDatabaseName(path);
    // Waits for another writer rather than failing at once, as the Python
    // engine does (busy_timeout 5000).
    db.setConnectOptions(QString("QSQLITE_BUSY_TIMEOUT=5000") + (readOnly ? ";QSQLITE_OPEN_READONLY" : ""));
    if (db.open() && !readOnly) {
        QSqlQuery q(db);
        q.exec("PRAGMA foreign_keys=ON");
        q.exec("PRAGMA journal_mode=WAL");
        q.exec("PRAGMA synchronous=NORMAL");
    }
    return db;
}

// The statements of an SQL file, split at the semicolons that end them: not
// one inside a quoted string, and comments dropped. The migrations have no
// triggers, whose bodies would hold semicolons of their own.
QStringList statements(const QString &sql) {
    QStringList out;
    QString current;
    for (qsizetype i = 0; i < sql.size(); ++i) {
        const QChar c = sql[i];
        if (c == '-' && i + 1 < sql.size() && sql[i + 1] == '-') {
            while (i < sql.size() && sql[i] != '\n')
                ++i;
            current += '\n';
        } else if (c == '\'') {
            current += c;
            for (++i; i < sql.size(); ++i) {
                current += sql[i];
                if (sql[i] == '\'')
                    break;
            }
        } else if (c == ';') {
            if (!current.trimmed().isEmpty())
                out << current.trimmed();
            current.clear();
        } else {
            current += c;
        }
    }
    if (!current.trimmed().isEmpty())
        out << current.trimmed();
    return out;
}

} // namespace

Store::Store(const QString &path) : m_path(path), m_connection(uniqueName()) {}

Store::~Store() {
    if (QSqlDatabase::contains(m_connection)) {
        QSqlDatabase::database(m_connection, false).close();
        QSqlDatabase::removeDatabase(m_connection);
    }
}

QString Store::defaultPath() {
    return QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation) + "/songbook.sqlite3";
}

QString Store::legacyPath() {
    QString state = qEnvironmentVariable("XDG_STATE_HOME");
    if (state.isEmpty())
        state = QDir::homePath() + "/.local/state";
    return state + "/rushi.songbook-v2/songbook.sqlite3";
}

QString Store::locator(const QString &absolutePath) {
    return "file://" + absolutePath;
}

QSqlDatabase Store::db() const {
    return QSqlDatabase::database(m_connection, false);
}

bool Store::open(const QString &legacy, QString *error) {
    auto fail = [&](const QString &why) {
        if (error)
            *error = why;
        return false;
    };
    if (!QDir().mkpath(QFileInfo(m_path).absolutePath()))
        return fail(QString("can't make the folder for %1").arg(m_path));

    if (!QFileInfo::exists(m_path) && !legacy.isEmpty() && QFileInfo::exists(legacy)) {
        // VACUUM INTO writes a whole, consistent copy even while the Python
        // Songbook has the file open, and never changes the original. Read-only
        // first; a database in WAL mode may need its side files, so a normal
        // connection is the fallback, and the copy still leaves it untouched.
        for (const bool readOnly : {true, false}) {
            const QString name = uniqueName();
            {
                QSqlDatabase old = connect(name, legacy, readOnly);
                QSqlQuery q(old);
                const QString target = QString(m_path).replace('\'', "''");
                m_copied = old.isOpen() && q.exec("VACUUM INTO '" + target + "'");
                old.close();
            }
            QSqlDatabase::removeDatabase(name);
            if (m_copied)
                break;
            QFile::remove(m_path);
        }
    }

    QSqlDatabase db = connect(m_connection, m_path);
    if (!db.isOpen())
        return fail(db.lastError().text());
    return migrate(error);
}

bool Store::migrate(QString *error) {
    QSqlDatabase db = this->db();
    QSqlQuery q(db);
    if (!q.exec("CREATE TABLE IF NOT EXISTS schema_migrations ("
                "version INTEGER PRIMARY KEY, applied_at_ms INTEGER NOT NULL, app_version TEXT NOT NULL)")) {
        if (error)
            *error = q.lastError().text();
        return false;
    }
    QSet<int> done;
    q.exec("SELECT version FROM schema_migrations");
    while (q.next())
        done << q.value(0).toInt();

    QDir migrations(":/migrations");
    for (const QString &file : migrations.entryList({"*.sql"}, QDir::Files, QDir::Name)) {
        const int version = file.section('_', 0, 0).toInt();
        if (done.contains(version))
            continue;
        QFile sql(migrations.filePath(file));
        if (!sql.open(QIODevice::ReadOnly))
            continue;
        // One migration is one transaction: all of it and its version row, or none.
        db.transaction();
        bool ok = true;
        for (const QString &statement : statements(QString::fromUtf8(sql.readAll()))) {
            if (!q.exec(statement)) {
                ok = false;
                if (error)
                    *error = file + ": " + q.lastError().text();
                break;
            }
        }
        if (ok) {
            q.prepare("INSERT INTO schema_migrations(version, applied_at_ms, app_version) VALUES(?, ?, 'songbook-qt')");
            q.addBindValue(version);
            q.addBindValue(QDateTime::currentMSecsSinceEpoch());
            ok = q.exec();
        }
        if (!ok) {
            db.rollback();
            return false;
        }
        db.commit();
    }
    return true;
}

QHash<QString, Store::Marks> Store::marksIn(const QString &folder) const {
    QHash<QString, Marks> out;
    QSqlQuery q(db());
    // A range on the locator uses its index; the files in folders below are
    // left out after.
    const QString prefix = locator(folder) + '/';
    q.prepare("SELECT a.locator, a.content_id, m.liked_at_ms, m.play_count, m.not_interested_at_ms FROM assets a "
              "LEFT JOIN item_marks m ON m.content_id = a.content_id "
              "WHERE a.locator >= ? AND a.locator < ?");
    q.addBindValue(prefix);
    q.addBindValue(prefix + QChar(0xFFFF));
    if (!q.exec())
        return out;
    while (q.next()) {
        const QString path = q.value(0).toString().mid(7);
        if (path.indexOf('/', prefix.size() - 7) >= 0)
            continue;
        out.insert(path, {q.value(1).toString(), !q.value(2).isNull(), q.value(3).toInt(), !q.value(4).isNull()});
    }
    return out;
}

void Store::upsertOnline(const QString &key, const QString &title, const QString &creator, qint64 durationMs) {
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    auto orNull = [](const QString &v) { return v.isEmpty() ? QVariant() : QVariant(v); };
    QSqlQuery q(db());
    q.prepare("INSERT INTO items(content_id, type_id, source_id, source_item_id, title, creator, duration_ms, "
              "metadata_json, created_at_ms, updated_at_ms) VALUES(?, 'audio.track', ?, ?, ?, ?, ?, '{}', ?, ?) "
              "ON CONFLICT(content_id) DO UPDATE SET title = COALESCE(excluded.title, items.title), "
              "creator = COALESCE(excluded.creator, items.creator), "
              "duration_ms = COALESCE(excluded.duration_ms, items.duration_ms), updated_at_ms = excluded.updated_at_ms");
    q.addBindValue(key);
    q.addBindValue(key.left(2));
    q.addBindValue(key.mid(3));
    q.addBindValue(orNull(title));
    q.addBindValue(orNull(creator));
    q.addBindValue(durationMs > 0 ? QVariant(durationMs) : QVariant());
    q.addBindValue(now);
    q.addBindValue(now);
    q.exec();
}

void Store::addAlias(const QString &alias, const QString &contentId) {
    if (alias.isEmpty() || alias == contentId)
        return;
    QSqlQuery q(db());
    q.prepare("INSERT OR IGNORE INTO item_aliases(alias_id, content_id, alias_kind, verified_at_ms) VALUES(?, ?, 'byte_hash', ?)");
    q.addBindValue(alias);
    q.addBindValue(contentId);
    q.addBindValue(QDateTime::currentMSecsSinceEpoch());
    q.exec();
}

bool Store::toggleLiked(const QString &contentId) {
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    QSqlQuery q(db());
    q.prepare("INSERT OR IGNORE INTO item_marks(content_id, updated_at_ms) VALUES(?, ?)");
    q.addBindValue(contentId);
    q.addBindValue(now);
    q.exec();
    q.prepare("UPDATE item_marks SET liked_at_ms = CASE WHEN liked_at_ms IS NULL THEN ? END, updated_at_ms = ? "
              "WHERE content_id = ? RETURNING liked_at_ms IS NOT NULL");
    q.addBindValue(now);
    q.addBindValue(now);
    q.addBindValue(contentId);
    return q.exec() && q.next() && q.value(0).toBool();
}

bool Store::toggleNotForMe(const QString &contentId) {
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    QSqlQuery q(db());
    q.prepare("INSERT OR IGNORE INTO item_marks(content_id, updated_at_ms) VALUES(?, ?)");
    q.addBindValue(contentId);
    q.addBindValue(now);
    q.exec();
    q.prepare("UPDATE item_marks SET not_interested_at_ms = CASE WHEN not_interested_at_ms IS NULL THEN ? END, updated_at_ms = ? "
              "WHERE content_id = ? RETURNING not_interested_at_ms IS NOT NULL");
    q.addBindValue(now);
    q.addBindValue(now);
    q.addBindValue(contentId);
    return q.exec() && q.next() && q.value(0).toBool();
}

QSet<QString> Store::notForMe() const {
    QSet<QString> out;
    QSqlQuery q(db());
    q.exec("SELECT m.content_id, a.locator FROM item_marks m LEFT JOIN assets a ON a.content_id = m.content_id "
           "AND a.locator LIKE 'file://%' WHERE m.not_interested_at_ms IS NOT NULL");
    while (q.next()) {
        out << q.value(0).toString();
        if (!q.value(1).isNull())
            out << q.value(1).toString().mid(7);
    }
    return out;
}

namespace {

// A song with a file on disk plays from it, whatever its source.
const char *const localFile =
    "(SELECT a.locator FROM assets a WHERE a.content_id = i.content_id AND a.locator LIKE 'file://%' "
    " ORDER BY a.last_seen_at_ms DESC LIMIT 1)";

QList<Store::LikedSong> songsOf(QSqlQuery &q) {
    QList<Store::LikedSong> out;
    while (q.next())
        out.append({q.value(0).toString(), q.value(1).toString(), q.value(2).toString(), q.value(3).toString(),
                    q.value(4).isNull() ? QString() : q.value(4).toString().mid(7)});
    return out;
}

} // namespace

QList<Store::LikedSong> Store::liked() const {
    QSqlQuery q(db());
    q.exec(QString("SELECT m.content_id, i.title, i.creator, i.source_id, %1 "
                   "FROM item_marks m LEFT JOIN items i ON i.content_id = m.content_id "
                   "WHERE m.liked_at_ms IS NOT NULL ORDER BY m.liked_at_ms DESC").arg(localFile));
    return songsOf(q);
}

QList<Store::LikedSong> Store::mostPlayed(int limit) const {
    QSqlQuery q(db());
    q.prepare(QString("SELECT m.content_id, i.title, i.creator, i.source_id, %1 "
                      "FROM item_marks m LEFT JOIN items i ON i.content_id = m.content_id "
                      "WHERE m.play_count > 0 AND m.content_id NOT LIKE 'radio:%' AND m.not_interested_at_ms IS NULL "
                      "ORDER BY m.play_count DESC, m.last_played_at_ms DESC LIMIT ?").arg(localFile));
    q.addBindValue(limit);
    q.exec();
    return songsOf(q);
}

QList<Store::LikedSong> Store::notHeardSince(qint64 sinceMs, int limit) const {
    QSqlQuery q(db());
    q.prepare(QString("SELECT m.content_id, i.title, i.creator, i.source_id, %1 "
                      "FROM item_marks m LEFT JOIN items i ON i.content_id = m.content_id "
                      "WHERE m.liked_at_ms IS NOT NULL AND m.content_id NOT LIKE 'radio:%' AND m.not_interested_at_ms IS NULL "
                      "AND (m.last_played_at_ms IS NULL OR m.last_played_at_ms < ?) "
                      "ORDER BY COALESCE(m.last_played_at_ms, 0), m.liked_at_ms LIMIT ?").arg(localFile));
    q.addBindValue(sinceMs);
    q.addBindValue(limit);
    q.exec();
    return songsOf(q);
}

QList<Store::LikedSong> Store::rediscover(qint64 sinceMs, int limit) const {
    QSqlQuery q(db());
    q.prepare(QString("SELECT i.content_id, i.title, i.creator, i.source_id, %1 AS file "
                      "FROM items i LEFT JOIN item_marks m ON m.content_id = i.content_id "
                      "WHERE i.type_id = 'audio.track' AND i.deleted_at_ms IS NULL AND file IS NOT NULL "
                      "AND (m.last_played_at_ms IS NULL OR m.last_played_at_ms < ?) AND m.not_interested_at_ms IS NULL "
                      "ORDER BY RANDOM() LIMIT ?").arg(localFile));
    q.addBindValue(sinceMs);
    q.addBindValue(limit);
    q.exec();
    return songsOf(q);
}

void Store::addTag(const QString &contentId, const QString &name) {
    const QString clean = name.simplified();
    if (clean.isEmpty() || contentId.isEmpty())
        return;
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    QSqlQuery q(db());
    q.prepare("INSERT OR IGNORE INTO tags(tag_id, name, created_at_ms, updated_at_ms) VALUES(?, ?, ?, ?)");
    q.addBindValue(QUuid::createUuid().toString(QUuid::Id128));
    q.addBindValue(clean);
    q.addBindValue(now);
    q.addBindValue(now);
    q.exec();
    q.prepare("INSERT OR IGNORE INTO item_tags(content_id, tag_id, added_at_ms) "
              "SELECT ?, tag_id, ? FROM tags WHERE name = ?");
    q.addBindValue(contentId);
    q.addBindValue(now);
    q.addBindValue(clean);
    q.exec();
}

void Store::removeTag(const QString &contentId, const QString &name) {
    QSqlQuery q(db());
    q.prepare("DELETE FROM item_tags WHERE content_id = ? AND tag_id = (SELECT tag_id FROM tags WHERE name = ?)");
    q.addBindValue(contentId);
    q.addBindValue(name.simplified());
    q.exec();
}

QStringList Store::tagsOf(const QString &contentId) const {
    QStringList out;
    QSqlQuery q(db());
    q.prepare("SELECT t.name FROM item_tags it JOIN tags t ON t.tag_id = it.tag_id WHERE it.content_id = ? "
              "ORDER BY t.name COLLATE NOCASE");
    q.addBindValue(contentId);
    q.exec();
    while (q.next())
        out << q.value(0).toString();
    return out;
}

QList<QPair<QString, int>> Store::tagsWithCounts() const {
    QList<QPair<QString, int>> out;
    QSqlQuery q(db());
    // A tag no song carries any more stays out of the list.
    q.exec("SELECT t.name, COUNT(it.content_id) FROM tags t JOIN item_tags it ON it.tag_id = t.tag_id "
           "GROUP BY t.tag_id ORDER BY t.name COLLATE NOCASE");
    while (q.next())
        out.append({q.value(0).toString(), q.value(1).toInt()});
    return out;
}

QList<Store::LikedSong> Store::taggedSongs(const QString &name) const {
    QSqlQuery q(db());
    q.prepare(QString("SELECT i.content_id, i.title, i.creator, i.source_id, %1 FROM item_tags it "
                      "JOIN tags t ON t.tag_id = it.tag_id JOIN items i ON i.content_id = it.content_id "
                      "WHERE t.name = ? ORDER BY it.added_at_ms, i.title COLLATE NOCASE").arg(localFile));
    q.addBindValue(name.simplified());
    q.exec();
    return songsOf(q);
}

QList<Store::LikedSong> Store::listSongs(const QString &queueId) const {
    QSqlQuery q(db());
    q.prepare(QString("SELECT i.content_id, i.title, i.creator, i.source_id, %1 FROM queue_entries e "
                      "JOIN items i ON i.content_id = e.content_id WHERE e.queue_id = ? ORDER BY e.ordinal").arg(localFile));
    q.addBindValue(queueId);
    q.exec();
    return songsOf(q);
}

void Store::saveSession(const QJsonObject &state, bool playing) {
    const bool any = state.value("index").toInt(-1) >= 0;
    QSqlQuery q(db());
    q.prepare("INSERT INTO active_session(singleton, state, type_id, state_json, updated_at_ms) "
              "VALUES(1, ?, 'audio.track', ?, ?) ON CONFLICT(singleton) DO UPDATE SET state = excluded.state, "
              "content_id = NULL, asset_id = NULL, queue_id = NULL, queue_entry_id = NULL, type_id = excluded.type_id, state_json = excluded.state_json, updated_at_ms = excluded.updated_at_ms");
    q.addBindValue(!any ? "stopped" : playing ? "playing" : "paused");
    q.addBindValue(QString::fromUtf8(QJsonDocument(state).toJson(QJsonDocument::Compact)));
    q.addBindValue(QDateTime::currentMSecsSinceEpoch());
    q.exec();
}

QJsonObject Store::loadSession() const {
    QSqlQuery q(db());
    // The Python Songbook keeps a session of its own shape in this row; only
    // one with a queue is the app's.
    if (!q.exec("SELECT state_json FROM active_session WHERE singleton = 1") || !q.next())
        return {};
    const QJsonObject state = QJsonDocument::fromJson(q.value(0).toString().toUtf8()).object();
    return state.value("queue").isArray() ? state : QJsonObject();
}

void Store::notePlayed(QSqlDatabase &db, const QString &contentId) {
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    QSqlQuery q(db);
    q.prepare("INSERT OR IGNORE INTO item_marks(content_id, updated_at_ms) VALUES(?, ?)");
    q.addBindValue(contentId);
    q.addBindValue(now);
    q.exec();
    q.prepare("UPDATE item_marks SET play_count = play_count + 1, last_played_at_ms = ?, updated_at_ms = ? "
              "WHERE content_id = ?");
    q.addBindValue(now);
    q.addBindValue(now);
    q.addBindValue(contentId);
    q.exec();
}

StoreSession::StoreSession(const QString &path) : m_name(uniqueName()), m_db(connect(m_name, path)) {}

StoreSession::~StoreSession() {
    m_db.close();
    m_db = QSqlDatabase();
    QSqlDatabase::removeDatabase(m_name);
}
