#include "books.h"
#include "trashrecord.h"

#include "bookformats.h"
#include "indexer.h"
#include "store.h"

#include <QSet>
#include <QJsonArray>
#include <QDirIterator>
#include <QCryptographicHash>
#include <QCollator>
#include <QLocale>
#include <QDate>
#include <QRegularExpression>
#include <QSaveFile>
#include <QFile>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSqlQuery>
#include <QUuid>
#include <QPromise>
#include <QtConcurrent/QtConcurrentRun>

#include <algorithm>
#include <cmath>

Books::Books(Store *store, const QString &musicRoot, QObject *parent)
    : QObject(parent), m_store(store), m_folder(musicRoot + "/Books") {
    connect(&m_watcher, &QFutureWatcher<int>::finished, this, [this] {
        reload();
        emit scanned();
    });
    connect(&m_searchWatcher, &QFutureWatcher<QVariantList>::finished, this, [this] {
        if (!m_searchWatcher.isCanceled())
            m_hits = m_searchWatcher.result();
        emit hitsChanged();
    });
    // Words counted: kept, and the list says how long each book has left.
    connect(&m_countWatcher, &QFutureWatcher<QHash<QString, int>>::finished, this, [this] {
        const QHash<QString, int> counted = m_countWatcher.result();
        for (auto it = counted.cbegin(); it != counted.cend(); ++it)
            m_words.insert(it.key(), it.value());
        QJsonObject kept;
        for (auto it = m_words.cbegin(); it != m_words.cend(); ++it)
            kept.insert(it.key(), it.value());
        QSaveFile out(wordsFile());
        if (!wordsFile().isEmpty() && out.open(QIODevice::WriteOnly)) {
            out.write(QJsonDocument(kept).toJson(QJsonDocument::Compact));
            out.commit();
        }
        emit entriesChanged();
    });
    // The words counted before (by book: a changed file is another book).
    QFile kept(wordsFile());
    if (!wordsFile().isEmpty() && kept.open(QIODevice::ReadOnly)) {
        const QJsonObject o = QJsonDocument::fromJson(kept.readAll()).object();
        for (auto it = o.begin(); it != o.end(); ++it)
            m_words.insert(it.key(), it.value().toInt());
    }
    reload();
}

Books::~Books() {
    m_countWatcher.disconnect();
    m_countWatcher.waitForFinished();
    m_watcher.disconnect();
    m_watcher.waitForFinished();
    m_searchWatcher.disconnect();
    m_searchWatcher.cancel();
    m_searchWatcher.waitForFinished();
}

void Books::scan() {
    if (!m_store || m_watcher.isRunning())
        return;
    const QString storePath = m_store->path(), folder = m_folder;
    m_watcher.setFuture(QtConcurrent::run([storePath, folder] {
        int added = 0;
        StoreSession session(storePath);
        if (!session.isOpen())
            return 0;
        // A book already known by its path isn't read again.
        for (const QFileInfo &info : QDir(folder).entryInfoList(QDir::Files, QDir::Name)) {
            if (!BookFormats::isBook(info.fileName()))
                continue;
            const QString locator = Store::locator(info.absoluteFilePath());
            QSqlQuery q(session.db());
            q.prepare("SELECT 1 FROM assets WHERE locator = ? AND locator_kind = 'file'");
            q.addBindValue(locator);
            if (q.exec() && q.next()) {
                // Its file is there: a book once taken off the list is back.
                q.prepare("UPDATE items SET deleted_at_ms = NULL WHERE deleted_at_ms IS NOT NULL AND content_id IN "
                          "(SELECT content_id FROM assets WHERE locator = ?)");
                q.addBindValue(locator);
                q.exec();
                continue;
            }
            QString error;
            const Epub::Outline outline = BookFormats::outline(info.absoluteFilePath(), &error);
            if (!error.isEmpty())
                continue;    // not a readable EPUB: left out quietly
            const QString id = "book:" + Indexer::contentIdOf(info.absoluteFilePath()).mid(7) + ":0";
            const qint64 now = QDateTime::currentMSecsSinceEpoch();
            q.prepare("INSERT INTO items(content_id, type_id, source_id, title, creator, metadata_json, created_at_ms, updated_at_ms) "
                      "VALUES(?, 'book.edition', 'local', ?, ?, '{}', ?, ?) ON CONFLICT(content_id) DO UPDATE SET "
                      "title = COALESCE(excluded.title, items.title), creator = COALESCE(excluded.creator, items.creator), "
                      "updated_at_ms = excluded.updated_at_ms");
            q.addBindValue(id);
            q.addBindValue(outline.title);
            q.addBindValue(outline.author.isEmpty() ? QVariant() : QVariant(outline.author));
            q.addBindValue(now);
            q.addBindValue(now);
            q.exec();
            q.prepare("INSERT OR IGNORE INTO assets(asset_id, content_id, source_id, locator, locator_kind, added_at_ms, last_seen_at_ms) "
                      "VALUES(?, ?, 'local', ?, 'file', ?, ?)");
            q.addBindValue(QUuid::createUuid().toString(QUuid::Id128));
            q.addBindValue(id);
            q.addBindValue(locator);
            q.addBindValue(now);
            q.addBindValue(now);
            if (q.exec())
                ++added;
        }
        return added;
    }));
    emit entriesChanged();
}

QString Books::pathOf(const QString &contentId) const {
    QSqlQuery q(m_store->db());
    q.prepare("SELECT locator FROM assets WHERE content_id = ? AND locator_kind = 'file' AND locator LIKE 'file://%'");
    q.addBindValue(contentId);
    q.exec();
    while (q.next()) {
        const QString path = q.value(0).toString().mid(7);
        if (QFileInfo(path).isFile())
            return path;
    }
    return QString();
}

namespace {
const QStringList folderAudio{"m4b", "m4a", "mp3", "ogg", "opus", "flac", "wav", "aac"};
}

// Every folder directly in Books that holds audio, its files as people number
// them ("2" before "10"); and every audio file there with no book or subtitles
// of its name, an audiobook by itself.
void Books::readFolders() {
    m_folders.clear();
    QCollator collator;
    collator.setNumericMode(true);
    collator.setCaseSensitivity(Qt::CaseInsensitive);
    for (const QFileInfo &dir : QDir(m_folder).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name)) {
        QStringList files;
        for (QDirIterator it(dir.absoluteFilePath(), QDir::Files | QDir::Readable, QDirIterator::Subdirectories); it.hasNext();) {
            const QString file = it.next();
            if (folderAudio.contains(QFileInfo(file).suffix().toLower()))
                files << file;
        }
        if (files.isEmpty())
            continue;
        std::sort(files.begin(), files.end(), [&](const QString &a, const QString &b) { return collator.compare(a, b) < 0; });
        const QByteArray hash = QCryptographicHash::hash(dir.absoluteFilePath().toUtf8(), QCryptographicHash::Sha1);
        m_folders.insert("folder:" + QString::fromLatin1(hash.toHex()), files);
    }
    const QFileInfoList loose = QDir(m_folder).entryInfoList(QDir::Files | QDir::Readable);
    QSet<QString> taken;
    for (const QFileInfo &file : loose)
        if (BookFormats::isBook(file.fileName()) || file.suffix().toLower() == "srt")
            taken << file.completeBaseName();
    for (const QFileInfo &file : loose) {
        if (!folderAudio.contains(file.suffix().toLower()) || taken.contains(file.completeBaseName()))
            continue;
        const QByteArray hash = QCryptographicHash::hash(file.absoluteFilePath().toUtf8(), QCryptographicHash::Sha1);
        m_folders.insert("folder:" + QString::fromLatin1(hash.toHex()), {file.absoluteFilePath()});
    }
    if (m_heardOf.isEmpty() && m_store) {
        QFile file(QFileInfo(m_store->path()).absolutePath() + "/folderbooks.json");
        if (file.open(QIODevice::ReadOnly))
            m_heardOf = QJsonDocument::fromJson(file.readAll()).object();
    }
}

void Books::saveFolders() {
    if (!m_store)
        return;
    QSaveFile file(QFileInfo(m_store->path()).absolutePath() + "/folderbooks.json");
    if (!file.open(QIODevice::WriteOnly))
        return;
    file.write(QJsonDocument(m_heardOf).toJson());
    file.commit();
}

QVariantMap Books::folderEntry(const QString &contentId) const {
    const QStringList files = m_folders.value(contentId);
    if (files.isEmpty())
        return {};
    const QJsonObject kept = m_heardOf.value(contentId).toObject(), heard = kept.value("heard").toObject();
    int done = 0;
    for (const QString &file : files)
        done += heard.contains(file);
    const QString folder = files.first().mid(m_folder.size() + 1).section('/', 0, 0);
    // One file by itself: how far into it, rather than chapters heard.
    const bool single = files.first() == m_folder + '/' + folder;
    const double progress = kept.isEmpty() ? -1.0 : single && !done ? kept.value("done").toDouble()
                                                                     : double(done) / files.size();
    return {{"kind", "book"}, {"contentId", contentId}, {"name", single ? QFileInfo(folder).completeBaseName() : folder},
            {"folderBook", true}, {"single", single},
            {"source", single ? tr("Audiobook") : tr("%1 of %2 heard").arg(done).arg(files.size())},
            {"progress", progress}, {"lastRead", kept.value("last").toInteger()}, {"path", m_folder + '/' + folder}};
}

QStringList Books::filesOf(const QString &contentId) const {
    return m_folders.value(contentId);
}

int Books::chapterOf(const QString &contentId) const {
    return std::max(0, int(m_folders.value(contentId).indexOf(m_heardOf.value(contentId).toObject().value("file").toString())));
}

QVariantList Books::chaptersOf(const QString &contentId) const {
    const QJsonObject heard = m_heardOf.value(contentId).toObject().value("heard").toObject();
    QVariantList out;
    for (const QString &file : m_folders.value(contentId))
        out << QVariantMap{{"name", QFileInfo(file).completeBaseName()}, {"path", file}, {"heard", heard.contains(file)}};
    return out;
}

QString Books::folderBookOf(const QString &path) const {
    for (auto it = m_folders.begin(); it != m_folders.end(); ++it)
        if (it->contains(path))
            return it.key();
    return QString();
}

void Books::noteFolder(const QString &path, qint64 position, qint64 duration) {
    const QString id = folderBookOf(path);
    if (id.isEmpty())
        return;
    QJsonObject kept = m_heardOf.value(id).toObject(), heard = kept.value("heard").toObject();
    const bool ending = duration > 0 && position >= duration * 97 / 100;
    // Only a change of chapter, one newly heard, or (a single file) another
    // hundredth of it is written down.
    const bool single = QFileInfo(path).absolutePath() == m_folder;
    const double done = duration > 0 ? std::floor(100.0 * position / duration) / 100 : 0;
    if (kept.value("file").toString() == path && (!ending || heard.contains(path))
        && !(single && done > 0 && done != kept.value("done").toDouble()))
        return;
    kept.insert("file", path);
    if (single && done > 0)
        kept.insert("done", done);
    if (ending)
        heard.insert(path, true);
    kept.insert("heard", heard);
    kept.insert("last", QDateTime::currentMSecsSinceEpoch());
    m_heardOf.insert(id, kept);
    saveFolders();
    reload();
}

void Books::markFolder(const QString &contentId, const QString &path, qint64 position) {
    if (!m_folders.value(contentId).contains(path))
        return;
    QJsonObject kept = m_heardOf.value(contentId).toObject();
    QJsonArray marks = kept.value("marks").toArray();
    marks.append(QJsonObject{{"path", path}, {"position", position}});
    kept.insert("marks", marks);
    m_heardOf.insert(contentId, kept);
    saveFolders();
}

QVariantList Books::marksOf(const QString &contentId) const {
    QVariantList out;
    for (const QJsonValue &value : m_heardOf.value(contentId).toObject().value("marks").toArray()) {
        QVariantMap mark = value.toObject().toVariantMap();
        mark.insert("name", QFileInfo(mark.value("path").toString()).completeBaseName());
        out << mark;
    }
    return out;
}

void Books::reload() {
    m_entries.clear();
    readFolders();
    for (auto it = m_folders.begin(); it != m_folders.end(); ++it)
        m_entries.append(folderEntry(it.key()));
    if (m_store) {
        QSqlQuery q(m_store->db());
        q.exec("SELECT i.content_id, i.title, i.creator, p.progress, p.updated_at_ms FROM items i "
               "LEFT JOIN positions p ON p.content_id = i.content_id "
               "WHERE i.type_id = 'book.edition' AND i.deleted_at_ms IS NULL ORDER BY i.title COLLATE NOCASE");
        while (q.next())
            m_entries.append(QVariantMap{{"kind", "book"}, {"contentId", q.value(0)}, {"name", q.value(1)},
                                         {"source", q.value(2)}, {"progress", q.value(3).isNull() ? -1.0 : q.value(3).toDouble()},
                                         {"lastRead", q.value(4).isNull() ? qint64(0) : q.value(4).toLongLong()},
                                         {"path", pathOf(q.value(0).toString())}});
    }
    // One taken off Continue doesn't count as read until it is read again.
    const QJsonObject off = m_heardOf.value("_off").toObject();
    for (QVariant &v : m_entries) {
        QVariantMap e = v.toMap();
        if (e.value("lastRead").toLongLong() <= off.value(e.value("contentId").toString()).toInteger()) {
            e.insert("lastRead", qint64(0));
            v = e;
        }
    }
    readStats();
    countWords();
    emit entriesChanged();
}

void Books::toggleMissing() {
    m_showMissing = !m_showMissing;
    emit entriesChanged();
}

void Books::forget(const QString &contentId) {
    if (!m_store)
        return;
    QSqlQuery q(m_store->db());
    q.prepare("UPDATE items SET deleted_at_ms = ? WHERE content_id = ?");
    q.addBindValue(QDateTime::currentMSecsSinceEpoch());
    q.addBindValue(contentId);
    q.exec();
    reload();
}

void Books::forgetMissing() {
    QStringList gone;
    for (const QVariant &v : std::as_const(m_entries))
        if (v.toMap().value("path").toString().isEmpty())
            gone << v.toMap().value("contentId").toString();
    for (const QString &id : std::as_const(gone))
        forget(id);
}

bool Books::removeBook(const QString &contentId, const QStringList &also) {
    const bool folder = m_folders.contains(contentId);
    const QString path = folder ? folderEntry(contentId).value("path").toString() : m_store ? pathOf(contentId) : QString();
    if (path.isEmpty())
        return false;
    if (contentId == m_openId)
        closeBook();
    QStringList files{path};
    if (!folder) {
        // Its audio and subtitles share its name; left behind they would
        // come back as a book of their own.
        const QFileInfo info(path);
        for (const QFileInfo &beside : info.dir().entryInfoList(QDir::Files))
            if (beside.completeBaseName() == info.completeBaseName() && beside.absoluteFilePath() != path
                && (beside.suffix().toLower() == "srt" || folderAudio.contains(beside.suffix().toLower())))
                files << beside.absoluteFilePath();
        // Audio matched to it by its words, whatever it is called.
        for (const QString &file : also)
            if (file.startsWith(m_folder + '/') && !files.contains(file))
                files << file;
    }
    m_trashed.clear();
    for (const QString &file : std::as_const(files)) {
        QString went;
        if (QFile::moveToTrash(file, &went))
            m_trashed.append({file, went});
    }
    if (m_trashed.isEmpty())
        return false;
    m_trashedId = folder ? QString() : contentId;
    if (folder)
        reload();
    else
        forget(contentId);
    return true;
}

void Books::undoRemove() {
    for (const auto &[was, went] : std::as_const(m_trashed))
        if (QFile::rename(went, was))
            forgetTrashRecord(went);
    m_trashed.clear();
    if (m_store && !m_trashedId.isEmpty()) {
        QSqlQuery q(m_store->db());
        q.prepare("UPDATE items SET deleted_at_ms = NULL WHERE content_id = ?");
        q.addBindValue(m_trashedId);
        q.exec();
    }
    reload();
}

void Books::setFinished(const QString &contentId, bool finished) {
    if (m_folders.contains(contentId)) {
        QJsonObject kept, heard;
        if (finished) {
            for (const QString &file : m_folders.value(contentId))
                heard.insert(file, true);
            kept = m_heardOf.value(contentId).toObject();
            kept.insert("heard", heard);
            kept.insert("last", QDateTime::currentMSecsSinceEpoch());
        } else {
            kept.insert("marks", m_heardOf.value(contentId).toObject().value("marks"));
        }
        m_heardOf.insert(contentId, kept);
        saveFolders();
    } else if (m_store) {
        QSqlQuery q(m_store->db());
        if (finished)
            q.prepare("INSERT INTO positions(content_id, type_id, position_kind, position_json, progress, updated_at_ms) "
                      "VALUES(?, 'book.edition', 'text', '{}', 1.0, ?) ON CONFLICT(content_id) DO UPDATE SET "
                      "progress = 1.0, updated_at_ms = excluded.updated_at_ms");
        else
            q.prepare("DELETE FROM positions WHERE content_id = ?");
        q.addBindValue(contentId);
        if (finished)
            q.addBindValue(QDateTime::currentMSecsSinceEpoch());
        q.exec();
    }
    reload();
}

void Books::takeOffContinue(const QString &contentId) {
    QJsonObject off = m_heardOf.value("_off").toObject();
    off.insert(contentId, QDateTime::currentMSecsSinceEpoch());
    m_heardOf.insert("_off", off);
    saveFolders();
    reload();
}

QVariantMap Books::details(const QString &contentId) const {
    for (const QVariant &v : m_entries) {
        QVariantMap e = v.toMap();
        if (e.value("contentId").toString() != contentId)
            continue;
        const QStringList files = m_folders.value(contentId);
        qint64 size = 0;
        for (const QString &file : files.isEmpty() ? QStringList{e.value("path").toString()} : files)
            size += QFileInfo(file).size();
        e.insert("size", size);
        e.insert("files", int(files.size()));
        e.insert("author", files.isEmpty() ? e.value("source") : QVariant());
        return e;
    }
    return {};
}

QString Books::wordsFile() const {
    return m_store ? QFileInfo(m_store->path()).absolutePath() + "/bookwords.json" : QString();
}

void Books::countWords() {
    if (!m_store || m_countWatcher.isRunning())
        return;
    QList<QPair<QString, QString>> todo;
    for (const QVariant &v : m_entries) {
        const QString id = v.toMap().value("contentId").toString();
        if (!m_words.contains(id)) {
            const QString path = pathOf(id);
            if (!path.isEmpty())
                todo.append({id, path});
        }
    }
    if (todo.isEmpty())
        return;
    m_countWatcher.setFuture(QtConcurrent::run([todo] {
        static const QRegularExpression space("\\s+");
        QHash<QString, int> counted;
        for (const auto &[id, path] : todo) {
            QString error;
            const Epub::Outline outline = BookFormats::outline(path, &error);
            int words = 0;
            for (int c = 0; error.isEmpty() && c < outline.chapters.size(); ++c)
                for (const QString &block : BookFormats::chapter(path, c, &error).blocks)
                    words += int(block.split(space, Qt::SkipEmptyParts).size());
            counted.insert(id, words);
        }
        return counted;
    }));
}

QVariantList Books::entries() const {
    const double pace = m_stats.value("pace", averagePace).toDouble();
    QVariantList out;
    for (const QVariant &v : m_entries) {
        QVariantMap e = v.toMap();
        if (!m_filter.isEmpty() && !e.value("name").toString().contains(m_filter, Qt::CaseInsensitive)
            && !e.value("source").toString().contains(m_filter, Qt::CaseInsensitive))
            continue;
        // How long it has left at the user's pace (-1: not counted yet).
        const int words = m_words.value(e.value("contentId").toString(), -1);
        const double done = std::clamp(e.value("progress").toDouble(), 0.0, 1.0);
        e.insert("words", words);
        e.insert("minutesLeft", words < 0 || pace <= 0 ? -1 : int(std::ceil(words * (1.0 - done) / pace)));
        out << e;
    }
    const auto title = [](const QVariant &a, const QVariant &b) {
        return QString::localeAwareCompare(a.toMap().value("name").toString(), b.toMap().value("name").toString()) < 0;
    };
    if (m_sort == "title") {
        std::stable_sort(out.begin(), out.end(), title);
    } else if (m_sort == "progress") {
        std::stable_sort(out.begin(), out.end(), [](const QVariant &a, const QVariant &b) {
            return a.toMap().value("progress").toDouble() > b.toMap().value("progress").toDouble();
        });
    } else {
        // Last read first; those never opened after, by title.
        std::stable_sort(out.begin(), out.end(), title);
        std::stable_sort(out.begin(), out.end(), [](const QVariant &a, const QVariant &b) {
            return a.toMap().value("lastRead").toLongLong() > b.toMap().value("lastRead").toLongLong();
        });
    }
    QVariantList here, gone;
    for (const QVariant &v : std::as_const(out)) {
        QVariantMap e = v.toMap();
        const bool missing = e.value("path").toString().isEmpty();
        e.insert("missing", missing);
        (missing ? gone : here) << e;
    }
    // The user's collections first, each opening in place; a book in one isn't
    // listed loose as well. While the user narrows the list, it is one plain list.
    const QJsonObject shelves = collections();
    if (m_filter.isEmpty() && !shelves.isEmpty()) {
        QStringList names = shelves.keys();
        std::sort(names.begin(), names.end(), [](const QString &a, const QString &b) { return QString::localeAwareCompare(a, b) < 0; });
        QVariantList grouped;
        QSet<QString> placed;
        for (const QString &name : std::as_const(names)) {
            const QJsonObject shelf = shelves.value(name).toObject();
            const QJsonArray ids = shelf.value("books").toArray();
            const bool open = shelf.value("open").toBool();
            QVariantList members;
            for (const QVariant &v : std::as_const(here)) {
                QVariantMap e = v.toMap();
                if (!ids.contains(e.value("contentId").toString()))
                    continue;
                placed << e.value("contentId").toString();
                e.insert("depth", 1);
                e.insert("shelf", name);
                members << e;
            }
            grouped << QVariantMap{{"kind", "collection"}, {"name", name}, {"open", open}, {"songs", members.size()}};
            if (open)
                grouped << members;
        }
        for (const QVariant &v : std::as_const(here))
            if (!placed.contains(v.toMap().value("contentId").toString()))
                grouped << v;
        here = grouped;
    }
    if (!gone.isEmpty()) {
        here << QVariantMap{{"kind", "missing"}, {"open", m_showMissing},
                            {"name", QString(m_showMissing ? "▾ " : "▸ ") + tr("File missing") + "  ·  " + QString::number(gone.size())}};
        if (m_showMissing)
            here << gone;
    }
    return here;
}

QVariantList Books::all() const {
    QVariantList out = m_entries;
    std::stable_sort(out.begin(), out.end(), [](const QVariant &a, const QVariant &b) {
        return a.toMap().value("lastRead").toLongLong() > b.toMap().value("lastRead").toLongLong();
    });
    return out;
}

void Books::saveCollections(const QJsonObject &all) {
    m_heardOf.insert("_collections", all);
    saveFolders();
    emit entriesChanged();
}

QVariantList Books::collectionsOf(const QString &contentId) const {
    const QJsonObject shelves = collections();
    QStringList names = shelves.keys();
    std::sort(names.begin(), names.end(), [](const QString &a, const QString &b) { return QString::localeAwareCompare(a, b) < 0; });
    QVariantList out;
    for (const QString &name : std::as_const(names))
        out << QVariantMap{{"name", name}, {"in", shelves.value(name).toObject().value("books").toArray().contains(contentId)}};
    return out;
}

bool Books::addToCollection(const QString &contentId, const QString &name) {
    QString clean = name.simplified();
    if (!m_store || clean.isEmpty() || contentId.isEmpty())
        return false;
    QJsonObject shelves = collections();
    for (const QString &there : shelves.keys())
        if (there.compare(clean, Qt::CaseInsensitive) == 0)
            clean = there;
    const bool made = !shelves.contains(clean);
    QJsonObject shelf = shelves.value(clean).toObject();
    QJsonArray ids = shelf.value("books").toArray();
    if (!ids.contains(contentId))
        ids.append(contentId);
    shelf.insert("books", ids);
    if (made)
        shelf.insert("open", true);    // a new one is shown with its book
    shelves.insert(clean, shelf);
    saveCollections(shelves);
    return true;
}

void Books::takeFromCollection(const QString &contentId, const QString &name) {
    QJsonObject shelves = collections();
    if (!shelves.contains(name))
        return;
    QJsonObject shelf = shelves.value(name).toObject();
    QJsonArray ids = shelf.value("books").toArray();
    for (int i = ids.size() - 1; i >= 0; --i)
        if (ids.at(i).toString() == contentId)
            ids.removeAt(i);
    shelf.insert("books", ids);
    shelves.insert(name, shelf);
    saveCollections(shelves);
}

void Books::toggleCollection(const QString &name) {
    QJsonObject shelves = collections();
    if (!shelves.contains(name))
        return;
    QJsonObject shelf = shelves.value(name).toObject();
    shelf.insert("open", !shelf.value("open").toBool());
    shelves.insert(name, shelf);
    saveCollections(shelves);
}

bool Books::renameCollection(const QString &name, const QString &to) {
    const QString clean = to.simplified();
    QJsonObject shelves = collections();
    if (clean.isEmpty() || !shelves.contains(name))
        return false;
    for (const QString &there : shelves.keys())
        if (there != name && there.compare(clean, Qt::CaseInsensitive) == 0)
            return false;
    const QJsonValue shelf = shelves.take(name);
    shelves.insert(clean, shelf);
    saveCollections(shelves);
    return true;
}

void Books::removeCollection(const QString &name) {
    QJsonObject shelves = collections();
    if (!shelves.contains(name))
        return;
    m_goneName = name;
    m_goneShelf = shelves.take(name).toObject();
    saveCollections(shelves);
}

void Books::undoCollection() {
    if (m_goneName.isEmpty())
        return;
    QJsonObject shelves = collections();
    shelves.insert(m_goneName, m_goneShelf);
    m_goneName.clear();
    saveCollections(shelves);
}

void Books::setSort(const QString &sort) {
    if (sort == m_sort || !QStringList{"recent", "title", "progress"}.contains(sort))
        return;
    m_sort = sort;
    emit entriesChanged();
}

void Books::cycleSort() {
    const QStringList order{"recent", "title", "progress"};
    setSort(order.at((order.indexOf(m_sort) + 1) % order.size()));
}

void Books::setFilter(const QString &filter) {
    if (filter.trimmed() == m_filter)
        return;
    m_filter = filter.trimmed();
    emit entriesChanged();
}

void Books::readStats() {
    QVariantMap stats{{"today", 0}, {"week", 0}, {"todayListened", 0}, {"weekListened", 0},
                      {"streak", 0}, {"pace", averagePace}, {"measured", false}};
    if (m_store) {
        const QDate today = QDate::currentDate();
        const QDate weekStart = today.addDays(-((today.dayOfWeek() - int(QLocale().firstDayOfWeek()) + 7) % 7));
        QSqlQuery q(m_store->db());
        q.exec("SELECT day, SUM(seconds), SUM(listen_seconds) FROM reading_days GROUP BY day ORDER BY day DESC");
        QHash<QString, int> seconds;    // read and listened: a day counts for either
        int todaySeconds = 0, weekSeconds = 0, todayListened = 0, weekListened = 0;
        while (q.next()) {
            const QDate day = QDate::fromString(q.value(0).toString(), Qt::ISODate);
            const int read = q.value(1).toInt(), listened = q.value(2).toInt();
            seconds.insert(q.value(0).toString(), read + listened);
            if (day == today) {
                todaySeconds += read;
                todayListened += listened;
            }
            if (day >= weekStart && day <= today) {
                weekSeconds += read;
                weekListened += listened;
            }
        }
        // Days in a row, a minute or more each: to today, or to yesterday
        // while today is still to come.
        int streak = 0;
        QDate day = seconds.value(today.toString(Qt::ISODate)) >= 60 ? today : today.addDays(-1);
        while (seconds.value(day.toString(Qt::ISODate)) >= 60) {
            ++streak;
            day = day.addDays(-1);
        }
        // The user's pace, from the last 30 days, once there are ten minutes of it.
        q.prepare("SELECT SUM(words), SUM(seconds) FROM reading_days WHERE day >= ? AND words > 0");
        q.addBindValue(today.addDays(-30).toString(Qt::ISODate));
        if (q.exec() && q.next() && q.value(1).toInt() >= 600) {
            stats.insert("pace", std::max(60, int(q.value(0).toDouble() / (q.value(1).toDouble() / 60.0))));
            stats.insert("measured", true);
        }
        stats.insert("today", todaySeconds);
        stats.insert("week", weekSeconds);
        stats.insert("todayListened", todayListened);
        stats.insert("weekListened", weekListened);
        stats.insert("streak", streak);
    }
    if (stats != m_stats) {
        m_stats = stats;
        emit statsChanged();
    }
}

void Books::noteTime(int readSeconds, int listenSeconds) {
    readSeconds = std::max(0, readSeconds);
    listenSeconds = std::max(0, listenSeconds);
    if (!m_store || m_openId.isEmpty() || readSeconds + listenSeconds <= 0)
        return;
    const int words = int(std::round(m_pendingWords));
    m_pendingWords -= words;
    const bool listened = listenSeconds > readSeconds;
    QSqlQuery q(m_store->db());
    q.prepare("INSERT INTO reading_days(day, content_id, seconds, words, listen_seconds, listen_words) VALUES(?, ?, ?, ?, ?, ?) "
              "ON CONFLICT(day, content_id) DO UPDATE SET seconds = seconds + excluded.seconds, words = words + excluded.words, "
              "listen_seconds = listen_seconds + excluded.listen_seconds, listen_words = listen_words + excluded.listen_words");
    q.addBindValue(QDate::currentDate().toString(Qt::ISODate));
    q.addBindValue(m_openId);
    q.addBindValue(readSeconds);
    q.addBindValue(listened ? 0 : words);
    q.addBindValue(listenSeconds);
    q.addBindValue(listened ? words : 0);
    q.exec();
    readStats();
}

bool Books::openBook(const QString &contentId) {
    m_error.clear();
    const QString path = m_store ? pathOf(contentId) : QString();
    if (path.isEmpty()) {
        m_error = tr("That book's file is missing");
        emit bookChanged();
        return false;
    }
    const Epub::Outline outline = BookFormats::outline(path, &m_error);
    if (!m_error.isEmpty()) {
        emit bookChanged();
        return false;
    }
    m_openId = contentId;
    m_path = path;
    m_title = outline.title;
    m_author = outline.author;
    m_chapters = outline.chapters;
    // Where it was left; the Python Songbook's shape, {chapter, block, sentence, reading}.
    m_place = {{"chapter", 0}, {"block", 0}, {"sentence", 0}, {"reading", 0}};
    m_pendingWords = 0;
    m_lastProgress = -1;
    QSqlQuery q(m_store->db());
    q.prepare("SELECT position_kind, position_json, progress FROM positions WHERE content_id = ?");
    q.addBindValue(contentId);
    if (q.exec() && q.next() && q.value(0).toString() == "text") {
        m_lastProgress = q.value(2).isNull() ? -1 : q.value(2).toDouble();
        const QJsonObject saved = QJsonDocument::fromJson(q.value(1).toString().toUtf8()).object();
        for (const QString k : {"chapter", "block", "sentence", "reading"})
            m_place.insert(k, saved.value(k).toInt());
    }
    if (m_place.value("chapter").toInt() >= m_chapters.size())
        m_place.insert("chapter", 0);
    m_hits.clear();
    emit hitsChanged();
    emit bookChanged();
    readBookmarks();
    showChapter(m_place.value("chapter").toInt());
    return true;
}

void Books::closeBook() {
    m_openId.clear();
    m_path.clear();
    m_chapters.clear();
    m_blocks.clear();
    m_chapter = -1;
    emit bookChanged();
    emit chapterChanged();
    reload();
}

bool Books::showChapter(int index) {
    if (m_path.isEmpty() || index < 0 || index >= m_chapters.size())
        return false;
    QString error;
    const Epub::Chapter chapter = BookFormats::chapter(m_path, index, &error);
    m_chapter = index;
    m_blocks = error.isEmpty() ? chapter.blocks : QStringList{tr("This chapter can't be read: %1").arg(error)};
    emit chapterChanged();
    return error.isEmpty();
}

void Books::savePlace(int chapter, int block, int sentence, bool reading) {
    if (!m_store || m_openId.isEmpty())
        return;
    const QJsonObject place{{"chapter", chapter}, {"block", block}, {"sentence", sentence}, {"reading", reading ? 1 : 0}};
    // How far through the book, for the list: chapters done, and this one's share.
    const double progress = m_chapters.isEmpty() ? 0
        : (chapter + (m_blocks.isEmpty() ? 0.0 : double(block) / double(m_blocks.size()))) / double(m_chapters.size());
    QSqlQuery q(m_store->db());
    q.prepare("INSERT INTO positions(content_id, type_id, position_kind, position_json, progress, updated_at_ms) "
              "VALUES(?, 'book.edition', 'text', ?, ?, ?) ON CONFLICT(content_id) DO UPDATE SET "
              "position_kind = excluded.position_kind, position_json = excluded.position_json, "
              "progress = excluded.progress, updated_at_ms = excluded.updated_at_ms");
    q.addBindValue(m_openId);
    q.addBindValue(QString::fromUtf8(QJsonDocument(place).toJson(QJsonDocument::Compact)));
    q.addBindValue(progress);
    q.addBindValue(QDateTime::currentMSecsSinceEpoch());
    q.exec();
    // The words read since the last place: for the user's pace. A big jump (a
    // chapter picked, a search) is a jump, not reading.
    const int words = m_words.value(m_openId, -1);
    if (m_lastProgress >= 0 && words > 0) {
        const double read = (progress - m_lastProgress) * words;
        if (read > 0 && read <= 5000)
            m_pendingWords += read;
    }
    m_lastProgress = progress;
    for (const QString &k : place.keys())
        m_place.insert(k, place.value(k).toInt());
}

// ---- bookmarks ----

void Books::readBookmarks() {
    m_bookmarks.clear();
    if (m_store && !m_openId.isEmpty()) {
        QSqlQuery q(m_store->db());
        q.prepare("SELECT bookmark_id, chapter, block, excerpt, note FROM bookmarks WHERE content_id = ? ORDER BY chapter, block, created_at_ms");
        q.addBindValue(m_openId);
        q.exec();
        while (q.next())
            m_bookmarks.append(QVariantMap{{"id", q.value(0)}, {"chapter", q.value(1).toInt()}, {"block", q.value(2).toInt()},
                                           {"chapterTitle", m_chapters.value(q.value(1).toInt())},
                                           {"excerpt", q.value(3)}, {"note", q.value(4)}});
    }
    emit bookmarksChanged();
}

QString Books::addBookmark(int chapter, int block, const QString &note) {
    if (!m_store || m_openId.isEmpty())
        return {};
    // The words there, so the list says what was marked.
    QString excerpt;
    if (chapter == m_chapter)
        excerpt = m_blocks.value(block);
    else {
        QString error;
        excerpt = BookFormats::chapter(m_path, chapter, &error).blocks.value(block);
    }
    const QString id = QUuid::createUuid().toString(QUuid::Id128);
    QSqlQuery q(m_store->db());
    q.prepare("INSERT INTO bookmarks(bookmark_id, content_id, chapter, block, excerpt, note, created_at_ms) VALUES(?, ?, ?, ?, ?, ?, ?)");
    q.addBindValue(id);
    q.addBindValue(m_openId);
    q.addBindValue(chapter);
    q.addBindValue(block);
    q.addBindValue(excerpt.simplified().left(200));
    q.addBindValue(note.simplified().left(500));
    q.addBindValue(QDateTime::currentMSecsSinceEpoch());
    if (!q.exec())
        return {};
    readBookmarks();
    return id;
}

void Books::setNote(const QString &id, const QString &note) {
    QSqlQuery q(m_store->db());
    q.prepare("UPDATE bookmarks SET note = ? WHERE bookmark_id = ?");
    q.addBindValue(note.simplified().left(500));
    q.addBindValue(id);
    q.exec();
    readBookmarks();
}

void Books::removeBookmark(const QString &id) {
    QSqlQuery q(m_store->db());
    q.prepare("DELETE FROM bookmarks WHERE bookmark_id = ?");
    q.addBindValue(id);
    q.exec();
    readBookmarks();
}

// ---- searching the book ----

void Books::searchBook(const QString &words) {
    if (m_searchWatcher.isRunning())
        m_searchWatcher.cancel();
    m_hits.clear();
    const QString wanted = words.simplified();
    if (wanted.isEmpty() || m_path.isEmpty()) {
        emit hitsChanged();
        return;
    }
    const QString path = m_path;
    const QStringList titles = m_chapters;
    m_searchWatcher.setFuture(QtConcurrent::run([path, titles, wanted](QPromise<QVariantList> &promise) {
        QVariantList hits;
        for (int c = 0; c < titles.size() && hits.size() < mostHits; ++c) {
            if (promise.isCanceled())
                return;
            QString error;
            const QStringList blocks = BookFormats::chapter(path, c, &error).blocks;
            for (int b = 0; b < blocks.size() && hits.size() < mostHits; ++b) {
                const qsizetype at = blocks.at(b).indexOf(wanted, 0, Qt::CaseInsensitive);
                if (at < 0)
                    continue;
                // A little before and after the words, so the user sees where they are.
                const qsizetype from = std::max<qsizetype>(0, at - 60);
                QString snippet = blocks.at(b).mid(from, wanted.size() + 140).simplified();
                if (from > 0)
                    snippet.prepend("… ");
                hits.append(QVariantMap{{"chapter", c}, {"block", b}, {"chapterTitle", titles.at(c)},
                                        {"snippet", snippet}, {"words", wanted}});
            }
        }
        promise.addResult(hits);
    }));
    emit hitsChanged();
}
