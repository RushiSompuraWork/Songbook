#include "library.h"
#include "indexer.h"
#include "trashrecord.h"

#include "store.h"

#include <QFile>
#include <QSqlQuery>
#include <QCollator>
#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QtConcurrent/QtConcurrentRun>

#include <algorithm>
#include <functional>
#include <utility>

namespace {

const QStringList songSuffixes{"mp3", "opus", "ogg", "oga", "flac", "m4a", "aac", "wav", "wma", "webm", "mka"};

} // namespace

Library::Library(const QString &root, Store *store, QObject *parent)
    : QObject(parent),
      m_root(QDir::cleanPath(root.isEmpty() ? QStandardPaths::writableLocation(QStandardPaths::MusicLocation) : root)),
      m_store(store) {
    // The store names files by their real path, as the Python Songbook does,
    // so a Music folder reached through a link still finds its marks.
    if (const QString real = QFileInfo(m_root).canonicalFilePath(); !real.isEmpty())
        m_root = real;
    connect(&m_watcher, &QFutureWatcher<QList<Entry>>::finished, this, &Library::listed);
    reload();
}

Library::~Library() {
    // The listing reads only the disk and keeps nothing of ours, but the
    // watcher must not report to a Library that is gone.
    m_watcher.disconnect();
    m_watcher.waitForFinished();
}

bool Library::isSong(const QString &fileName) {
    return songSuffixes.contains(QFileInfo(fileName).suffix().toLower());
}

bool Library::rootMissing() const {
    return !QFileInfo(m_root).isDir();
}

QString Library::relative(const QString &path) const {
    return path.startsWith(m_root + '/') ? path.mid(m_root.size() + 1) : QString();
}

QList<Library::Entry> Library::list(const QString &folder) {
    QList<Entry> folders, songs;
    const QDir dir(folder);
    for (const QFileInfo &info : dir.entryInfoList(QDir::Dirs | QDir::Files | QDir::NoDotAndDotDot | QDir::Readable)) {
        if (info.isDir()) {
            int count = 0;
            for (QDirIterator it(info.filePath(), QDir::Files | QDir::Readable, QDirIterator::Subdirectories);
                 it.hasNext();) {
                if (isSong(it.next()))
                    ++count;
            }
            // A folder with no song anywhere in it (Books, an empty one) has
            // nothing to play here, and isn't listed.
            if (count > 0)
                folders.append({"folder", info.fileName(), info.filePath(), count, 0, QString()});
        } else if (isSong(info.fileName())) {
            // A download's " [video-id]" tail is no part of the name shown.
            static const QRegularExpression idSuffix(R"(\s*\[[-\w]{6,}\]$)");
            songs.append({"song", info.completeBaseName().remove(idSuffix), info.filePath(), 0, 0, QString()});
        }
    }
    // Names sort as people read them: "Track 2" before "Track 10", case aside.
    QCollator collator;
    collator.setNumericMode(true);
    collator.setCaseSensitivity(Qt::CaseInsensitive);
    const auto byName = [&](const Entry &a, const Entry &b) { return collator.compare(a.name, b.name) < 0; };
    std::sort(folders.begin(), folders.end(), byName);
    std::sort(songs.begin(), songs.end(), byName);
    return folders + songs;
}

QList<Library::Entry> Library::tree(const QString &root, const QStringList &open,
                                    const QHash<QString, qint64> &played) {
    QList<Entry> out;
    const std::function<void(const QString &, int)> add = [&](const QString &folder, int depth) {
        QList<Entry> rows = list(folder);
        if (!played.isEmpty()) {
            // Folders lead the list; only they move, names deciding ties.
            const auto songs = std::find_if(rows.begin(), rows.end(), [](const Entry &e) { return e.kind != "folder"; });
            std::stable_sort(rows.begin(), songs, [&](const Entry &a, const Entry &b) {
                return played.value(a.path) > played.value(b.path);
            });
        }
        for (Entry e : std::as_const(rows)) {
            if (e.kind == "folder" && e.path == root + "/Books")
                continue;    // audio in there is books
            e.depth = depth;
            e.parent = folder;
            out.append(e);
            if (e.kind == "folder" && open.contains(e.path.mid(root.size() + 1)))
                add(e.path, depth + 1);
        }
    };
    add(root, 0);
    return out;
}

void Library::reload() {
    // Counting the songs under every folder walks the whole tree below, which
    // takes a while on a large library, so it runs off the window's thread.
    if (m_watcher.isRunning())
        m_watcher.cancel();
    m_loading = true;
    emit loadingChanged();
    // When each folder was last heard, from the songs anywhere below it.
    QHash<QString, qint64> played;
    if (m_sort == "played" && m_store) {
        QSqlQuery q(m_store->db());
        q.exec("SELECT a.locator, m.last_played_at_ms FROM assets a JOIN item_marks m ON m.content_id = a.content_id "
               "WHERE m.last_played_at_ms IS NOT NULL AND a.locator LIKE 'file://%'");
        while (q.next()) {
            QString folder = q.value(0).toString().mid(7);
            while ((folder = folder.left(folder.lastIndexOf('/'))).size() > m_root.size())
                played[folder] = std::max(played.value(folder), q.value(1).toLongLong());
        }
    }
    m_watcher.setFuture(QtConcurrent::run(&Library::tree, m_root, m_open, played));
}

void Library::setFolderSort(const QString &sort) {
    const QString to = sort == "played" ? sort : QStringLiteral("name");
    if (to == m_sort)
        return;
    m_sort = to;
    emit folderSortChanged();
    reload();
}

namespace {
const QRegularExpression &downloadId() {
    static const QRegularExpression id(R"(\s*\[[-\w]{6,}\]$)");
    return id;
}
} // namespace

bool Library::owns(const QString &path) const {
    return path.startsWith(m_root + '/') && !path.startsWith(m_root + "/Books/") && QFileInfo(path).isFile();
}

QString Library::fileTitle(const QString &path) {
    return QFileInfo(path).completeBaseName().remove(downloadId());
}

QString Library::renameFile(const QString &path, const QString &name) {
    const QString to = name.trimmed();
    if (to.isEmpty() || to.startsWith('.') || to.contains('/'))
        return tr("That can't be a file's name");
    if (!owns(path))
        return tr("That file isn't there any more");
    const QFileInfo info(path);
    const QString id = downloadId().match(info.completeBaseName()).captured(0);
    const QString target = info.absolutePath() + '/' + to + id + '.' + info.suffix();
    if (target == path)
        return {};
    if (QFileInfo::exists(target))
        return tr("There is a file of that name");
    if (!QFile::rename(path, target))
        return tr("The file couldn't be renamed");
    if (m_store) {
        QSqlQuery q(m_store->db());
        q.prepare("UPDATE OR REPLACE assets SET locator = ? WHERE locator = ?");
        q.addBindValue(Store::locator(target));
        q.addBindValue(Store::locator(path));
        q.exec();
        // A song of the user's own is named after its file; an online one keeps its name.
        const auto [title, creator] = Indexer::titleAndCreator(target);
        q.prepare("UPDATE items SET title = ?, creator = ? WHERE content_id LIKE 'sha256:%' "
                  "AND content_id IN (SELECT content_id FROM assets WHERE locator = ?)");
        q.addBindValue(title);
        q.addBindValue(creator.isEmpty() ? QVariant() : QVariant(creator));
        q.addBindValue(Store::locator(target));
        q.exec();
    }
    emit fileRenamed(path, target);
    emit filesChanged();
    reload();
    return {};
}

bool Library::trashFile(const QString &path) {
    QString went;
    if (!owns(path) || !QFile::moveToTrash(path, &went))
        return false;
    m_wasAt = path;
    m_inTrash = went;
    // Its heart, plays and tags stay with the song; only the file's address goes.
    if (m_store) {
        QSqlQuery q(m_store->db());
        q.prepare("DELETE FROM assets WHERE locator = ?");
        q.addBindValue(Store::locator(path));
        q.exec();
    }
    emit fileTrashed(path);
    emit filesChanged();
    reload();
    return true;
}

void Library::undoTrash() {
    if (m_wasAt.isEmpty() || !QFile::rename(m_inTrash, m_wasAt))
        return;
    forgetTrashRecord(m_inTrash);
    if (m_store) {
        QSqlDatabase db = m_store->db();
        Indexer::indexFile(db, m_wasAt);
    }
    m_wasAt.clear();
    emit filesChanged();
    reload();
}

void Library::chooseRoot(const QString &folder) {
    const QString real = QFileInfo(folder).canonicalFilePath();
    if (!real.isEmpty() && QFileInfo(real).isDir() && real != m_root)
        emit rootChosen(real);
}

QString Library::renameFolder(const QString &path, const QString &name) {
    const QString to = name.trimmed();
    const QFileInfo info(path);
    if (to.isEmpty() || to.startsWith('.') || to.contains('/'))
        return tr("That can't be a folder's name");
    if (!info.isDir() || !path.startsWith(m_root + '/'))
        return tr("That folder isn't there any more");
    const QString target = info.absolutePath() + '/' + to;
    if (target == path)
        return {};
    if (path == m_root + "/Books" || target == m_root + "/Books")
        return tr("Books is where audiobooks live");
    if (QFileInfo::exists(target))
        return tr("There is a folder of that name");
    if (!QDir().rename(path, target))
        return tr("The folder couldn't be renamed");
    if (m_store) {
        QSqlQuery q(m_store->db());
        q.prepare("UPDATE OR REPLACE assets SET locator = ? || substr(locator, length(?) + 1) "
                  "WHERE locator >= ? AND locator < ?");
        const QString was = Store::locator(path), prefix = was + '/';
        q.addBindValue(Store::locator(target));
        q.addBindValue(was);
        q.addBindValue(prefix);
        q.addBindValue(prefix + QChar(0xFFFF));
        q.exec();
    }
    const QString before = relative(path), after = relative(target);
    for (QString &folder : m_open)
        if (folder == before || folder.startsWith(before + '/'))
            folder = after + folder.mid(before.size());
    m_open.sort();
    emit placeChanged();
    emit folderRenamed(path, target);
    reload();
    return {};
}

void Library::listed() {
    if (m_watcher.isCanceled())
        return;
    m_listed = m_watcher.result();
    m_entries = withMarks(m_listed);
    m_loading = false;
    emit entriesChanged();
    emit loadingChanged();
    if (!m_cameFrom.isEmpty())
        emit cameBackFrom(std::exchange(m_cameFrom, QString()));
}

QVariantList Library::withMarks(const QList<Entry> &entries) const {
    // The store's marks, read once for each folder on show.
    QHash<QString, QHash<QString, Store::Marks>> marks;
    QVariantList out;
    for (const Entry &e : entries) {
        if (m_store && e.kind == "song" && !marks.contains(e.parent))
            marks.insert(e.parent, m_store->marksIn(e.parent));
        const Store::Marks m = marks.value(e.parent).value(e.path);
        out.append(QVariantMap{{"kind", e.kind}, {"name", e.name}, {"path", e.path}, {"songs", e.songs},
                               {"depth", e.depth}, {"parent", e.parent},
                               {"open", e.kind == "folder" && m_open.contains(relative(e.path))},
                               {"contentId", m.contentId}, {"liked", m.liked}, {"plays", m.plays}, {"notForMe", m.notForMe}});
    }
    return out;
}

void Library::refreshMarks() {
    if (m_loading)
        return;    // the listing on its way reads them itself
    m_entries = withMarks(m_listed);
    emit entriesChanged();
}

namespace {

bool hasSongs(const QString &folder) {
    for (QDirIterator it(folder, QDir::Files | QDir::Readable, QDirIterator::Subdirectories); it.hasNext();)
        if (Library::isSong(it.next()))
            return true;
    return false;
}

} // namespace

void Library::setOpen(QStringList open) {
    open.removeDuplicates();
    open.sort();
    if (open == m_open)
        return;
    m_open = open;
    emit placeChanged();
    reload();
}

void Library::setOpenFolders(const QStringList &folders) {
    QStringList open;
    for (const QString &folder : folders) {
        const QStringList parts = folder.split('/', Qt::SkipEmptyParts);
        // Never outside the music folder, whatever the saved list says; a
        // folder gone since, or with no songs (it isn't listed), stays shut.
        if (parts.isEmpty() || parts.contains("..") || parts.contains("."))
            continue;
        const QString path = m_root + '/' + parts.join('/');
        if (QFileInfo(path).isDir() && hasSongs(path))
            open << parts.join('/');
    }
    setOpen(open);
}

void Library::openPlace(const QString &place) {
    const QStringList parts = place.split('/', Qt::SkipEmptyParts);
    QStringList open;
    for (int i = 1; i <= parts.size(); ++i)
        open << QStringList(parts.mid(0, i)).join('/');
    setOpenFolders(open);
}

QStringList Library::songsFrom(int index) const {
    QStringList paths;
    if (index < 0 || index >= m_entries.size())
        return paths;
    // The songs of the folder the row is in, never those of a folder open
    // inside it or below it.
    const QString parent = m_entries.at(index).toMap().value("parent").toString();
    for (int i = index; i < m_entries.size(); ++i) {
        const QVariantMap e = m_entries.at(i).toMap();
        if (e.value("kind") == "song" && e.value("parent") == parent)
            paths << e.value("path").toString();
    }
    return paths;
}

namespace {

// A folder's own songs, then each folder inside it in turn, as browsing
// would meet them.
QStringList songsUnder(const QString &folder) {
    QStringList paths;
    const QList<Library::Entry> entries = Library::list(folder);
    for (const Library::Entry &e : entries)
        if (e.kind == "song")
            paths << e.path;
    for (const Library::Entry &e : entries)
        if (e.kind == "folder")
            paths += songsUnder(e.path);
    return paths;
}

} // namespace

QStringList Library::songsAt(int index) const {
    if (index < 0 || index >= m_entries.size())
        return {};
    const QVariantMap e = m_entries.at(index).toMap();
    if (e.value("kind") == "song")
        return {e.value("path").toString()};
    return songsUnder(e.value("path").toString());
}

void Library::enter(int index) {
    if (index < 0 || index >= m_entries.size())
        return;
    const QVariantMap e = m_entries.at(index).toMap();
    if (e.value("kind") != "folder" || e.value("open").toBool())
        return;
    setOpen(m_open + QStringList{relative(e.value("path").toString())});
}

void Library::toggle(int index) {
    if (index < 0 || index >= m_entries.size())
        return;
    const QVariantMap e = m_entries.at(index).toMap();
    if (e.value("kind") != "folder")
        return;
    if (e.value("open").toBool()) {
        closeAt(index);
        // A click on the folder itself: the row chosen stays chosen, unlike
        // stepping back out of the folder from a row inside it.
        m_cameFrom.clear();
    } else
        enter(index);
}

void Library::closeAt(int index) {
    if (index < 0 || index >= m_entries.size())
        return;
    const QVariantMap e = m_entries.at(index).toMap();
    // An open folder closes; a row inside one closes the folder it is in.
    const QString path = e.value("kind") == "folder" && e.value("open").toBool() ? e.value("path").toString()
                                                                                    : e.value("parent").toString();
    const QString rel = relative(path);
    if (rel.isEmpty())
        return;
    // The folders open inside it close with it.
    QStringList open;
    for (const QString &o : m_open)
        if (o != rel && !o.startsWith(rel + '/'))
            open << o;
    m_cameFrom = path;
    setOpen(open);
}
