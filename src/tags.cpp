#include "tags.h"

#include "indexer.h"
#include "likes.h"
#include "online.h"
#include "store.h"

#include <QSqlQuery>
#include <QDateTime>
#include <QSet>

#include <algorithm>

Tags::Tags(Store *store, QObject *parent) : QObject(parent), m_store(store) {
    reload();
}

void Tags::reload() {
    m_entries.clear();
    m_songs.clear();
    if (m_store) {
        QSqlQuery at(m_store->db());
        at.exec("SELECT COALESCE(a.locator, it.content_id), t.name FROM item_tags it JOIN tags t ON t.tag_id = it.tag_id "
                "LEFT JOIN assets a ON a.content_id = it.content_id AND a.locator LIKE 'file://%' "
                "ORDER BY t.name COLLATE NOCASE");
        m_byPath.clear();
        while (at.next()) {
            const QString where = at.value(0).toString();
            m_byPath[where.startsWith("file://") ? where.mid(7) : where] << at.value(1).toString();
        }
        for (const auto &[name, count] : m_store->tagsWithCounts())
            m_entries.append(QVariantMap{{"kind", "tag"}, {"name", name}, {"songs", count}});
        if (!m_open.isEmpty()) {
            QSet<QString> liked;
            for (const Store::LikedSong &s : m_store->liked())
                liked << s.contentId;
            for (const Store::LikedSong &s : m_store->taggedSongs(m_open))
                m_songs.append(Likes::entryOf(s, liked.contains(s.contentId)));
        }
    }
    ++m_revision;
    emit changed();
}

QStringList Tags::contentIds(const QStringList &paths) {
    QStringList ids;
    if (!m_store)
        return ids;
    QSqlDatabase db = m_store->db();
    for (const QString &path : paths) {
        const QString id = Online::isRemote(path) ? path : Indexer::indexFile(db, path);
        if (!id.isEmpty())
            ids << id;
    }
    return ids;
}

QVariantList Tags::tagsFor(const QStringList &paths) {
    QHash<QString, int> carried;
    const QStringList ids = contentIds(paths);
    for (const QString &id : ids)
        for (const QString &tag : m_store->tagsOf(id))
            ++carried[tag.toLower()];
    QVariantList out;
    if (!m_store)
        return out;
    for (const auto &[name, count] : m_store->tagsWithCounts()) {
        const int n = carried.value(name.toLower());
        out.append(QVariantMap{{"name", name}, {"all", !ids.isEmpty() && n == ids.size()}, {"some", n > 0}});
    }
    return out;
}

bool Tags::toggle(const QStringList &paths, const QString &name) {
    const QString clean = name.simplified();
    const QStringList ids = contentIds(paths);
    if (clean.isEmpty() || ids.isEmpty())
        return false;
    const bool all = std::all_of(ids.begin(), ids.end(), [&](const QString &id) {
        const QStringList tags = m_store->tagsOf(id);
        return std::any_of(tags.begin(), tags.end(), [&](const QString &t) { return t.compare(clean, Qt::CaseInsensitive) == 0; });
    });
    m_store->db().transaction();
    for (const QString &id : ids) {
        if (all)
            m_store->removeTag(id, clean);
        else
            m_store->addTag(id, clean);
    }
    m_store->db().commit();
    reload();
    return !all;
}

bool Tags::rename(const QString &name, const QString &to) {
    const QString clean = to.simplified();
    if (!m_store || clean.isEmpty() || name.isEmpty())
        return false;
    QSqlQuery q(m_store->db());
    q.prepare("SELECT t.tag_id, o.tag_id FROM tags t LEFT JOIN tags o ON o.name = ? COLLATE NOCASE AND o.tag_id != t.tag_id "
              "WHERE t.name = ?");
    q.addBindValue(clean);
    q.addBindValue(name);
    if (!q.exec() || !q.next())
        return false;
    const QString from = q.value(0).toString(), onto = q.value(1).toString();
    m_store->db().transaction();
    if (onto.isEmpty()) {
        q.prepare("UPDATE tags SET name = ?, updated_at_ms = ? WHERE tag_id = ?");
        q.addBindValue(clean);
        q.addBindValue(QDateTime::currentMSecsSinceEpoch());
        q.addBindValue(from);
        q.exec();
    } else {
        q.prepare("INSERT OR IGNORE INTO item_tags(content_id, tag_id, added_at_ms) "
                  "SELECT content_id, ?, added_at_ms FROM item_tags WHERE tag_id = ?");
        q.addBindValue(onto);
        q.addBindValue(from);
        q.exec();
        for (const char *sql : {"DELETE FROM item_tags WHERE tag_id = ?", "DELETE FROM tags WHERE tag_id = ?"}) {
            q.prepare(sql);
            q.addBindValue(from);
            q.exec();
        }
    }
    m_store->db().commit();
    if (m_open.compare(name, Qt::CaseInsensitive) == 0)
        m_open = clean;
    reload();
    return true;
}

void Tags::remove(const QString &name) {
    if (!m_store)
        return;
    QSqlQuery q(m_store->db());
    q.prepare("SELECT it.content_id, it.added_at_ms FROM item_tags it JOIN tags t ON t.tag_id = it.tag_id WHERE t.name = ?");
    q.addBindValue(name);
    q.exec();
    m_goneName = name;
    m_goneSongs.clear();
    while (q.next())
        m_goneSongs.append({q.value(0).toString(), q.value(1).toLongLong()});
    for (const auto &[id, when] : std::as_const(m_goneSongs))
        m_store->removeTag(id, name);
    if (m_open.compare(name, Qt::CaseInsensitive) == 0)
        m_open.clear();
    reload();
}

void Tags::undo() {
    if (!m_store || m_goneName.isEmpty())
        return;
    for (const auto &[id, when] : std::as_const(m_goneSongs)) {
        m_store->addTag(id, m_goneName);
        QSqlQuery q(m_store->db());
        q.prepare("UPDATE item_tags SET added_at_ms = ? WHERE content_id = ? AND tag_id = (SELECT tag_id FROM tags WHERE name = ?)");
        q.addBindValue(when);
        q.addBindValue(id);
        q.addBindValue(m_goneName);
        q.exec();
    }
    m_goneName.clear();
    reload();
}

void Tags::openTag(const QString &name) {
    m_open = name;
    reload();
}

void Tags::closeTag() {
    m_open.clear();
    reload();
}

QStringList Tags::playableFrom(int index) const {
    QStringList paths;
    for (int i = std::max(index, 0); i < m_songs.size(); ++i) {
        const QString path = m_songs.at(i).toMap().value("path").toString();
        if (!path.isEmpty())
            paths << path;
    }
    return paths;
}
