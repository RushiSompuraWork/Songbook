#include "backup.h"
#include <QDesktopServices>
#include <QDir>
#include <QUrl>

#include "store.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSqlQuery>

namespace {

const qint64 biggest = 20 * 1024 * 1024;    // a backup of marks is far smaller

QVariant orNull(const QSqlQuery &q, int i) {
    return q.value(i).isNull() ? QVariant() : q.value(i);
}

// An id Songbook makes: a song's content hash, a YouTube or SoundCloud key,
// a station; anything else in a backup is dropped.
bool knownId(const QString &id) {
    static const QRegularExpression known(
        "^(sha256:[0-9a-f]{64}|yt:[-\\w]{6,20}|sc:[-\\w./:]{1,200}|radio:[^\\s]{1,300})$");
    return known.match(id).hasMatch();
}

QString capped(const QString &text, int most = 500) {
    return text.simplified().left(most);
}

} // namespace

Backup::Backup(Store *store, const QString &folder, QObject *parent) : QObject(parent), m_store(store), m_folder(folder) {}

QString Backup::write(const QString &name) {
    if (!m_store)
        return {};
    QJsonArray items;
    QSqlQuery q(m_store->db());
    q.exec("SELECT i.content_id, i.type_id, i.source_id, i.title, i.creator, i.metadata_json, "
           "m.liked_at_ms, m.not_interested_at_ms, m.play_count, m.last_played_at_ms "
           "FROM items i LEFT JOIN item_marks m ON m.content_id = i.content_id "
           "WHERE i.type_id IN ('audio.track', 'radio.station') AND (m.liked_at_ms IS NOT NULL "
           "OR m.not_interested_at_ms IS NOT NULL OR m.play_count > 0 OR m.last_played_at_ms IS NOT NULL "
           "OR EXISTS (SELECT 1 FROM item_tags it WHERE it.content_id = i.content_id)) ORDER BY i.content_id");
    while (q.next()) {
        const QString id = q.value(0).toString();
        QJsonObject item{{"id", id}, {"type", q.value(1).toString()}, {"source", q.value(2).toString()},
                         {"title", q.value(3).toString()}, {"creator", q.value(4).toString()},
                         {"liked", QJsonValue::fromVariant(orNull(q, 6))}, {"notForMe", QJsonValue::fromVariant(orNull(q, 7))},
                         {"plays", q.value(8).toInt()}, {"lastPlayed", QJsonValue::fromVariant(orNull(q, 9))},
                         {"tags", QJsonArray::fromStringList(m_store->tagsOf(id))}};
        if (q.value(1).toString() == "radio.station")
            item.insert("station", QJsonDocument::fromJson(q.value(5).toString().toUtf8()).object());
        items.append(item);
    }
    const QJsonObject all{{"songbook", "marks"}, {"version", 1}, {"madeAt", QDateTime::currentMSecsSinceEpoch()}, {"items", items}};

    QDir().mkpath(m_folder);
    const QString base = (name.isEmpty() ? tr("Songbook marks") : name) + ' '
                         + QDateTime::currentDateTime().toString("yyyy-MM-dd HH.mm");
    QString file = m_folder + '/' + base + ".json";
    for (int n = 2; QFileInfo::exists(file); ++n)
        file = m_folder + '/' + base + QString(" (%1).json").arg(n);
    QSaveFile out(file);
    if (!out.open(QIODevice::WriteOnly))
        return {};
    out.write(QJsonDocument(all).toJson(QJsonDocument::Indented));
    return out.commit() ? file : QString();
}

QVariantMap Backup::restore(const QString &file, bool replace) {
    if (!m_store)
        return {{"error", tr("Marks aren't being saved")}};
    QFile in(file);
    if (!in.open(QIODevice::ReadOnly) || in.size() > biggest)
        return {{"error", tr("That file can't be read as a backup")}};
    const QJsonObject all = QJsonDocument::fromJson(in.readAll()).object();
    if (all.value("songbook").toString() != "marks" || !all.value("items").isArray())
        return {{"error", tr("That file isn't a Songbook backup")}};

    // The present, kept first: the restore can be undone from it.
    const QString before = write(tr("Songbook marks before a restore"));
    if (before.isEmpty())
        return {{"error", tr("Couldn't keep a copy of your marks first, so nothing was changed")}};

    QSqlDatabase db = m_store->db();
    db.transaction();
    QSqlQuery q(db);
    if (replace) {
        q.exec("DELETE FROM item_tags WHERE content_id IN (SELECT content_id FROM items WHERE type_id IN ('audio.track', 'radio.station'))");
        q.exec("UPDATE item_marks SET liked_at_ms = NULL, not_interested_at_ms = NULL, play_count = 0, last_played_at_ms = NULL "
               "WHERE content_id IN (SELECT content_id FROM items WHERE type_id IN ('audio.track', 'radio.station'))");
    }
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    int songs = 0, tagged = 0;
    for (const QJsonValue &v : all.value("items").toArray()) {
        const QJsonObject item = v.toObject();
        const QString id = item.value("id").toString();
        const QString type = item.value("type").toString();
        const QString source = item.value("source").toString();
        if (!knownId(id) || (type != "audio.track" && type != "radio.station")
            || !QStringList{"", "local", "yt", "sc"}.contains(source))
            continue;
        // What it is, if this computer doesn't know it yet.
        q.prepare("INSERT OR IGNORE INTO items(content_id, type_id, source_id, title, creator, metadata_json, created_at_ms, updated_at_ms) "
                  "VALUES(?, ?, ?, ?, ?, ?, ?, ?)");
        q.addBindValue(id);
        q.addBindValue(type);
        q.addBindValue(source.isEmpty() ? QVariant() : QVariant(source));
        q.addBindValue(capped(item.value("title").toString()));
        q.addBindValue(capped(item.value("creator").toString()));
        q.addBindValue(type == "radio.station" ? QString::fromUtf8(QJsonDocument(item.value("station").toObject()).toJson(QJsonDocument::Compact))
                                               : QStringLiteral("{}"));
        q.addBindValue(now);
        q.addBindValue(now);
        if (!q.exec())
            continue;
        // Merged: liked or not for me if either says so, the larger count, the later play.
        const auto when = [&](const char *key) {
            const qint64 ms = qint64(item.value(key).toDouble());
            return ms > 0 && ms <= now ? QVariant(ms) : QVariant();
        };
        q.prepare("INSERT OR IGNORE INTO item_marks(content_id, updated_at_ms) VALUES(?, ?)");
        q.addBindValue(id);
        q.addBindValue(now);
        q.exec();
        q.prepare("UPDATE item_marks SET liked_at_ms = COALESCE(liked_at_ms, ?), "
                  "not_interested_at_ms = COALESCE(not_interested_at_ms, ?), play_count = MAX(play_count, ?), "
                  "last_played_at_ms = NULLIF(MAX(COALESCE(last_played_at_ms, 0), COALESCE(?, 0)), 0), updated_at_ms = ? "
                  "WHERE content_id = ?");
        q.addBindValue(when("liked"));
        q.addBindValue(when("notForMe"));
        q.addBindValue(std::clamp(item.value("plays").toInt(), 0, 1000000));
        q.addBindValue(when("lastPlayed"));
        q.addBindValue(now);
        q.addBindValue(id);
        q.exec();
        ++songs;
        const QJsonArray tags = item.value("tags").toArray();
        for (int i = 0; i < std::min<qsizetype>(tags.size(), 50); ++i) {
            const QString tag = capped(tags.at(i).toString(), 100);
            if (!tag.isEmpty()) {
                m_store->addTag(id, tag);
                ++tagged;
            }
        }
    }
    db.commit();
    emit restored();
    return {{"songs", songs}, {"tags", tagged}, {"before", before}};
}

QVariantList Backup::backups() const {
    QVariantList out;
    for (const QFileInfo &info : QDir(m_folder).entryInfoList({"*.json"}, QDir::Files, QDir::Time))
        out.append(QVariantMap{{"path", info.filePath()}, {"name", info.completeBaseName()}});
    return out;
}

bool Backup::openFolder() const {
    return QDir().mkpath(folder()) && QDesktopServices::openUrl(QUrl::fromLocalFile(folder()));
}
