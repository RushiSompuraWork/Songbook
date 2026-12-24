#include "lists.h"

#include <QDateTime>
#include <QSet>
#include <QSqlQuery>
#include <QUuid>

#include "indexer.h"
#include "likes.h"
#include "online.h"
#include "store.h"

Lists::Lists(Store *store, QObject *parent) : QObject(parent), m_store(store) {
    reload();
}

QString Lists::openName() const {
    for (const QVariant &v : m_entries)
        if (v.toMap().value("id").toString() == m_open)
            return v.toMap().value("name").toString();
    return QString();
}

void Lists::reload() {
    m_entries.clear();
    m_songs.clear();
    if (m_store) {
        QSqlQuery q(m_store->db());
        q.exec("SELECT q.queue_id, q.name, COUNT(e.entry_id) FROM queues q "
               "LEFT JOIN queue_entries e ON e.queue_id = q.queue_id "
               "WHERE q.queue_kind = 'saved' GROUP BY q.queue_id ORDER BY q.name COLLATE NOCASE");
        bool there = false;
        while (q.next()) {
            m_entries.append(QVariantMap{{"kind", "list"}, {"id", q.value(0)}, {"name", q.value(1)}, {"songs", q.value(2)}});
            there = there || q.value(0).toString() == m_open;
        }
        if (!there)
            m_open.clear();
        if (!m_open.isEmpty()) {
            QSet<QString> liked;
            for (const Store::LikedSong &s : m_store->liked())
                liked << s.contentId;
            for (const Store::LikedSong &s : m_store->listSongs(m_open))
                m_songs.append(Likes::entryOf(s, liked.contains(s.contentId)));
        }
    }
    emit changed();
}

QString Lists::create(const QString &name) {
    const QString clean = name.simplified();
    if (!m_store || clean.isEmpty())
        return QString();
    for (const QVariant &v : std::as_const(m_entries))
        if (v.toMap().value("name").toString().compare(clean, Qt::CaseInsensitive) == 0)
            return v.toMap().value("id").toString();
    const QString id = "list:" + QUuid::createUuid().toString(QUuid::Id128);
    QSqlQuery q(m_store->db());
    q.prepare("INSERT INTO queues(queue_id, name, queue_kind, updated_at_ms) VALUES(?, ?, 'saved', ?)");
    q.addBindValue(id);
    q.addBindValue(clean);
    q.addBindValue(QDateTime::currentMSecsSinceEpoch());
    const bool made = q.exec();
    reload();
    return made ? id : QString();
}

bool Lists::rename(const QString &id, const QString &name) {
    const QString clean = name.simplified();
    if (!m_store || clean.isEmpty())
        return false;
    for (const QVariant &v : std::as_const(m_entries))
        if (v.toMap().value("id").toString() != id && v.toMap().value("name").toString().compare(clean, Qt::CaseInsensitive) == 0)
            return false;    // two lists of one name can't be told apart
    QSqlQuery q(m_store->db());
    q.prepare("UPDATE queues SET name = ? WHERE queue_id = ? AND queue_kind = 'saved'");
    q.addBindValue(clean);
    q.addBindValue(id);
    const bool done = q.exec() && q.numRowsAffected() == 1;
    reload();
    return done;
}

QStringList Lists::idsOf(const QString &list) const {
    QStringList ids;
    if (!m_store)
        return ids;
    QSqlQuery q(m_store->db());
    q.prepare("SELECT content_id FROM queue_entries WHERE queue_id = ? ORDER BY ordinal");
    q.addBindValue(list);
    q.exec();
    while (q.next())
        ids << q.value(0).toString();
    return ids;
}

// The whole list written again, in this order: lists are the user's size, not a
// library's.
void Lists::write(const QString &list, const QStringList &ids) {
    m_store->db().transaction();
    QSqlQuery q(m_store->db());
    q.prepare("DELETE FROM queue_entries WHERE queue_id = ?");
    q.addBindValue(list);
    q.exec();
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    for (int i = 0; i < ids.size(); ++i) {
        q.prepare("INSERT INTO queue_entries(entry_id, queue_id, content_id, ordinal, added_at_ms) VALUES(?, ?, ?, ?, ?)");
        q.addBindValue(QUuid::createUuid().toString(QUuid::Id128));
        q.addBindValue(list);
        q.addBindValue(ids.at(i));
        q.addBindValue(i);
        q.addBindValue(now);
        q.exec();
    }
    touch(list);
    m_store->db().commit();
}

void Lists::touch(const QString &list) {
    QSqlQuery q(m_store->db());
    q.prepare("UPDATE queues SET updated_at_ms = ? WHERE queue_id = ?");
    q.addBindValue(QDateTime::currentMSecsSinceEpoch());
    q.addBindValue(list);
    q.exec();
}

int Lists::add(const QString &id, const QStringList &paths) {
    if (!m_store || id.isEmpty())
        return 0;
    QStringList ids = idsOf(id);
    const int before = int(ids.size());
    QSqlDatabase db = m_store->db();
    for (const QString &path : paths) {
        const QString song = Online::isRemote(path) ? path : Indexer::indexFile(db, path);
        if (!song.isEmpty() && !ids.contains(song))
            ids << song;
    }
    if (ids.size() > before)
        write(id, ids);
    reload();
    return int(ids.size()) - before;
}

void Lists::keepForUndo(const QString &list) {
    m_undoId = list;
    m_undoSongs = idsOf(list);
    QSqlQuery q(m_store->db());
    q.prepare("SELECT name FROM queues WHERE queue_id = ?");
    q.addBindValue(list);
    m_undoName = q.exec() && q.next() ? q.value(0).toString() : QString();
}

void Lists::remove(const QString &id) {
    if (!m_store)
        return;
    keepForUndo(id);
    write(id, {});
    QSqlQuery q(m_store->db());
    q.prepare("DELETE FROM queues WHERE queue_id = ? AND queue_kind = 'saved'");
    q.addBindValue(id);
    q.exec();
    reload();
}

void Lists::removeAt(int index) {
    QStringList ids = idsOf(m_open);
    if (index < 0 || index >= ids.size())
        return;
    keepForUndo(m_open);
    ids.removeAt(index);
    write(m_open, ids);
    reload();
}

bool Lists::move(int from, int to) {
    QStringList ids = idsOf(m_open);
    if (from == to || from < 0 || to < 0 || from >= ids.size() || to >= ids.size())
        return false;
    ids.move(from, to);
    write(m_open, ids);
    reload();
    return true;
}

void Lists::undo() {
    if (!m_store || m_undoId.isEmpty())
        return;
    QSqlQuery q(m_store->db());
    q.prepare("INSERT OR IGNORE INTO queues(queue_id, name, queue_kind, updated_at_ms) VALUES(?, ?, 'saved', ?)");
    q.addBindValue(m_undoId);
    q.addBindValue(m_undoName);
    q.addBindValue(QDateTime::currentMSecsSinceEpoch());
    q.exec();
    write(m_undoId, m_undoSongs);
    m_undoId.clear();
    reload();
}

void Lists::openList(const QString &id) {
    m_open = id;
    reload();
}

void Lists::closeList() {
    m_open.clear();
    reload();
}

QStringList Lists::playableFrom(int index) const {
    QStringList paths;
    for (int i = std::max(index, 0); i < m_songs.size(); ++i) {
        const QString path = m_songs.at(i).toMap().value("path").toString();
        if (!path.isEmpty())
            paths << path;
    }
    return paths;
}
