#include "likes.h"

#include "indexer.h"
#include "online.h"
#include "store.h"

#include <QDateTime>
#include <QSet>

#include <algorithm>

Likes::Likes(Store *store, QObject *parent) : QObject(parent), m_store(store) {
    reload();
}

QVariantMap Likes::entryOf(const Store::LikedSong &s, bool liked) {
    const QString title = s.title.isEmpty() ? tr("Unknown song") : s.title;
    const bool station = s.contentId.startsWith("radio:");
    const QString source = s.source == "yt" ? QStringLiteral("YouTube")
                         : s.source == "sc" ? QStringLiteral("SoundCloud")
                         : station ? tr("Radio")
                                   : QString();
    // An online song without a file plays from its source, by its name.
    const bool online = Online::isRemote(s.contentId);
    const QString path = s.path.isEmpty() && online ? s.contentId : s.path;
    return {{"kind", "song"},
            {"name", s.creator.isEmpty() ? title : s.creator + " - " + title},
            {"path", path},
            {"contentId", s.contentId},
            {"liked", liked},
            {"source", source},
            {"playable", !path.isEmpty()}};
}

void Likes::reload() {
    m_entries.clear();
    if (m_store) {
        for (const Store::LikedSong &s : m_store->liked())
            m_entries.append(entryOf(s, true));
        m_notForMe.clear();
        for (const QString &key : m_store->notForMe())
            m_notForMe.insert(key, true);
    }
    emit changed();
}

bool Likes::toggle(const QString &path, const QString &contentId) {
    if (!m_store)
        return false;
    QString id = contentId;
    if (id.isEmpty() && Online::isRemote(path))
        id = path;
    if (id.isEmpty() && !path.isEmpty()) {
        QSqlDatabase db = m_store->db();
        id = Indexer::indexFile(db, path);
    }
    if (id.isEmpty())
        return false;
    const bool liked = m_store->toggleLiked(id);
    reload();
    return liked;
}

bool Likes::toggleNotForMe(const QString &path, const QString &contentId) {
    if (!m_store)
        return false;
    QString id = contentId;
    if (id.isEmpty() && Online::isRemote(path))
        id = path;
    if (id.isEmpty() && !path.isEmpty()) {
        QSqlDatabase db = m_store->db();
        id = Indexer::indexFile(db, path);
    }
    if (id.isEmpty())
        return false;
    const bool on = m_store->toggleNotForMe(id);
    reload();
    return on;
}

QVariantList Likes::songs() const {
    QVariantList out;
    for (const QVariant &v : m_entries)
        // (nor a song whose file is gone: there is nothing to play)
        if (!v.toMap().value("contentId").toString().startsWith("radio:") && !v.toMap().value("path").toString().isEmpty())
            out << v;
    return out;
}

QStringList Likes::playableFrom(int index) const {
    const QVariantList liked = songs();
    QStringList paths;
    for (int i = std::max(index, 0); i < liked.size(); ++i) {
        const QString path = liked.at(i).toMap().value("path").toString();
        if (!path.isEmpty())
            paths << path;
    }
    return paths;
}

QVariantList Likes::madeForYou(const QString &which) const {
    QVariantList rows;
    if (!m_store)
        return rows;
    const qint64 month = qint64(30) * 24 * 3600 * 1000;
    const QList<Store::LikedSong> songs = which == "most" ? m_store->mostPlayed()
                                        : which == "lately" ? m_store->notHeardSince(QDateTime::currentMSecsSinceEpoch() - month)
                                        : which == "rediscover" ? m_store->rediscover(QDateTime::currentMSecsSinceEpoch() - month)
                                                            : QList<Store::LikedSong>();
    const QSet<QString> liked = [&] {
        QSet<QString> ids;
        for (const QVariant &e : m_entries)
            ids << e.toMap().value("contentId").toString();
        return ids;
    }();
    for (const Store::LikedSong &s : songs)
        rows.append(entryOf(s, liked.contains(s.contentId)));
    return rows;
}
