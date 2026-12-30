#include "indexer.h"

#include "library.h"
#include "store.h"

#include <QElapsedTimer>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QPromise>
#include <QRegularExpression>
#include <QSqlQuery>
#include <QUuid>
#include <QtConcurrent/QtConcurrentRun>

Indexer::Indexer(const QString &storePath, QObject *parent) : QObject(parent), m_storePath(storePath) {
    connect(&m_watcher, &QFutureWatcher<Counts>::progressRangeChanged, this, [this](int, int maximum) {
        m_total = maximum;
        emit progressChanged();
    });
    connect(&m_watcher, &QFutureWatcher<Counts>::progressValueChanged, this, [this](int value) {
        m_done = value;
        emit progressChanged();
    });
    connect(&m_watcher, &QFutureWatcher<Counts>::finished, this, [this] {
        if (!m_watcher.isCanceled() && m_watcher.future().resultCount() > 0)
            m_last = m_watcher.result();
        emit runningChanged();
        emit finished();
        watchFolders();
    });
    // A moment for a copy to settle; and once more later, for a slow one.
    m_again.setSingleShot(true);
    m_again.setInterval(2000);
    m_late.setSingleShot(true);
    m_late.setInterval(30000);
    connect(&m_folders, &QFileSystemWatcher::directoryChanged, this, [this] {
        m_again.start();
        m_late.start();
    });
    const auto rescan = [this] {
        if (m_watcher.isRunning())
            return m_again.start();
        emit changedOnDisk();
        start(m_watched);
    };
    connect(&m_again, &QTimer::timeout, this, rescan);
    connect(&m_late, &QTimer::timeout, this, rescan);
}

void Indexer::watch(const QString &root) {
    m_watched = root;
    watchFolders();
    start(root);
}

void Indexer::watchFolders() {
    if (m_watched.isEmpty() || !QFileInfo(m_watched).isDir())
        return;
    QStringList folders{m_watched};
    for (QDirIterator it(m_watched, QDir::Dirs | QDir::NoDotAndDotDot, QDirIterator::Subdirectories); it.hasNext();)
        folders << it.next();
    m_folders.addPaths(folders);
}

Indexer::~Indexer() {
    // A scan stops between files; its connection closes with it.
    m_watcher.disconnect();
    m_watcher.cancel();
    m_watcher.waitForFinished();
}

QString Indexer::contentIdOf(const QString &path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return QString();
    QCryptographicHash hash(QCryptographicHash::Sha256);
    if (!hash.addData(&file))
        return QString();
    return "sha256:" + QString::fromLatin1(hash.result().toHex());
}

QPair<QString, QString> Indexer::titleAndCreator(const QString &path) {
    // A download's " [video-id]" tail is no part of the name.
    static const QRegularExpression idSuffix(R"(\s*\[[-\w]{6,}\]$)");
    const QString base = QFileInfo(path).completeBaseName().remove(idSuffix).trimmed();
    const qsizetype dash = base.indexOf(" - ");
    if (dash < 0)
        return {base, QString()};
    const QString artist = base.left(dash).trimmed(), title = base.mid(dash + 3).trimmed();
    return {title.isEmpty() ? base : title, artist};
}

QString Indexer::indexFile(QSqlDatabase &db, const QString &path, bool *added) {
    const QFileInfo info(path);
    const QString locator = Store::locator(info.absoluteFilePath());
    const qint64 mtime = info.lastModified().toMSecsSinceEpoch();
    QSqlQuery q(db);
    q.prepare("SELECT content_id, mtime_ms, byte_size FROM assets WHERE locator = ?");
    q.addBindValue(locator);
    q.exec();
    const bool known = q.next();
    if (added)
        *added = !known;
    if (known && q.value(1).toLongLong() == mtime && q.value(2).toLongLong() == info.size())
        return q.value(0).toString();

    const QString hash = contentIdOf(path);
    if (hash.isEmpty())
        return QString();
    // A downloaded copy of an online song belongs to that song.
    QString contentId = hash;
    q.prepare("SELECT content_id FROM item_aliases WHERE alias_id = ?");
    q.addBindValue(hash);
    if (q.exec() && q.next())
        contentId = q.value(0).toString();

    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (contentId == hash) {
        const auto [title, creator] = titleAndCreator(path);
        q.prepare("INSERT INTO items(content_id, type_id, source_id, title, creator, metadata_json, created_at_ms, updated_at_ms) "
                  "VALUES(?, 'audio.track', 'local', ?, ?, '{}', ?, ?) "
                  "ON CONFLICT(content_id) DO UPDATE SET title = COALESCE(excluded.title, items.title), "
                  "creator = COALESCE(excluded.creator, items.creator), updated_at_ms = excluded.updated_at_ms");
        q.addBindValue(contentId);
        q.addBindValue(title);
        q.addBindValue(creator.isEmpty() ? QVariant() : QVariant(creator));
        q.addBindValue(now);
        q.addBindValue(now);
        if (!q.exec())
            return QString();
    }
    // A changed file is another song now: its copy moves to the new name.
    q.prepare("INSERT INTO assets(asset_id, content_id, source_id, locator, locator_kind, byte_hash, byte_size, mtime_ms, "
              "added_at_ms, last_seen_at_ms) VALUES(?, ?, 'local', ?, 'file', ?, ?, ?, ?, ?) "
              "ON CONFLICT(locator) DO UPDATE SET content_id = excluded.content_id, byte_hash = excluded.byte_hash, "
              "byte_size = excluded.byte_size, mtime_ms = excluded.mtime_ms, last_seen_at_ms = excluded.last_seen_at_ms");
    q.addBindValue(QUuid::createUuid().toString(QUuid::Id128));
    q.addBindValue(contentId);
    q.addBindValue(locator);
    q.addBindValue(hash);
    q.addBindValue(info.size());
    q.addBindValue(mtime);
    q.addBindValue(now);
    q.addBindValue(now);
    return q.exec() ? contentId : QString();
}

void Indexer::start(const QString &root) {
    if (m_watcher.isRunning())
        return;
    m_done = m_total = 0;
    emit progressChanged();
    const QString storePath = m_storePath;
    m_watcher.setFuture(QtConcurrent::run([storePath, root](QPromise<Counts> &promise) {
        Counts counts;
        const QString base = QFileInfo(root).canonicalFilePath();
        QStringList files;
        if (!base.isEmpty()) {
            for (QDirIterator it(base, QDir::Files | QDir::Readable, QDirIterator::Subdirectories); it.hasNext();) {
                const QString file = it.next();
                if (Library::isSong(file))
                    files << file;
            }
        }
        promise.setProgressRange(0, int(files.size()));
        StoreSession session(storePath);
        if (!session.isOpen()) {
            promise.addResult(counts);
            return;
        }
        // Written in batches: one transaction per file would make a first
        // scan of a large library wait on the disk for every song.
        session.db().transaction();
        QElapsedTimer held;
        held.start();
        const auto letOthersWrite = [&] {
            session.db().commit();
            session.db().transaction();
            held.restart();
        };
        for (int i = 0; i < files.size(); ++i) {
            if (promise.isCanceled())
                break;
            QSqlQuery q(session.db());
            q.prepare("SELECT mtime_ms, byte_size FROM assets WHERE locator = ?");
            q.addBindValue(Store::locator(files[i]));
            q.exec();
            const bool known = q.next();
            const QFileInfo info(files[i]);
            const bool same = known && q.value(0).toLongLong() == info.lastModified().toMSecsSinceEpoch()
                && q.value(1).toLongLong() == info.size();
            q.finish();
            // Reading a big file takes seconds: nothing is held across it.
            if (!same && (info.size() > 8 * 1024 * 1024 || held.elapsed() > 250))
                letOthersWrite();
            if (same) {
                ++counts.unchanged;
            } else if (indexFile(session.db(), files[i]).isEmpty()) {
                ++counts.failed;
            } else {
                ++(known ? counts.updated : counts.added);
            }
            if (held.elapsed() > 250)
                letOthersWrite();
            promise.setProgressValue(i + 1);
        }
        session.db().commit();
        promise.addResult(counts);
    }));
    emit runningChanged();
}
