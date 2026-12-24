#pragma once

#include <QFutureWatcher>
#include <QObject>
#include <QStringList>
#include <QVariantList>

class Store;

// The music folder as a tree that opens in place: its folders first, each
// with how many songs it holds anywhere below it, then its songs; an open
// folder's own folders and songs follow it, one step in. The user's files are
// only read, never changed.
class Library : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString root READ root CONSTANT)
    Q_PROPERTY(QStringList openFolders READ openFolders NOTIFY placeChanged)
    Q_PROPERTY(QVariantList entries READ entries NOTIFY entriesChanged)
    Q_PROPERTY(bool loading READ loading NOTIFY loadingChanged)
    Q_PROPERTY(bool rootMissing READ rootMissing NOTIFY entriesChanged)
    // How folders are ordered: "name", or "played" (last heard first).
    Q_PROPERTY(QString folderSort READ folderSort WRITE setFolderSort NOTIFY folderSortChanged)

public:
    // An empty root means the system's Music folder. With a store, each song
    // also carries what the store knows of it (liked, plays).
    explicit Library(const QString &root = QString(), Store *store = nullptr, QObject *parent = nullptr);
    ~Library() override;

    QString root() const { return m_root; }
    // The open folders, each as a path inside the music folder ("Albums/one").
    QStringList openFolders() const { return m_open; }
    QVariantList entries() const { return m_entries; }
    bool loading() const { return m_loading; }
    bool rootMissing() const;
    QString folderSort() const { return m_sort; }
    void setFolderSort(const QString &sort);
    // Rename a folder on disk, its songs keeping their hearts, plays and tags.
    // "" when done, else why not.
    Q_INVOKABLE QString renameFolder(const QString &path, const QString &name);
    // Whether this is a file of the music folder, one that can be renamed or
    // put in the trash.
    Q_INVOKABLE bool owns(const QString &path) const;
    // The name a file is renamed from: without its ending or a download's id.
    Q_INVOKABLE static QString fileTitle(const QString &path);
    // "" when done, else why not. A download's id and the ending are kept.
    Q_INVOKABLE QString renameFile(const QString &path, const QString &name);
    Q_INVOKABLE bool trashFile(const QString &path);
    Q_INVOKABLE void undoTrash();
    // Another music folder; Songbook opens again with it.
    Q_INVOKABLE void chooseRoot(const QString &folder);

    // Each entry is a map: kind ("folder" or "song"), name, path, depth (0 at
    // the top), parent (the folder it is in), and for a folder its song count
    // and whether it is open.
    struct Entry {
        QString kind, name, path;
        int songs = 0;
        int depth = 0;
        QString parent;
    };
    static QList<Entry> list(const QString &folder);
    // The folder and, under each open folder, what it holds; open names
    // folders by their path inside root.
    static QList<Entry> tree(const QString &root, const QStringList &open,
                             const QHash<QString, qint64> &played = {});
    static bool isSong(const QString &fileName);

    // The songs at index and after it in the same folder, for the queue.
    Q_INVOKABLE QStringList songsFrom(int index) const;
    // The song at index, or every song anywhere in the folder at index, in
    // the order the library lists them; for up next.
    Q_INVOKABLE QStringList songsAt(int index) const;
    // Open the folder at index (nothing for a song or an open folder),
    // close it, or the one or the other.
    Q_INVOKABLE void enter(int index);
    Q_INVOKABLE void toggle(int index);
    // Close the open folder at index; on a row inside a folder, close that
    // folder (cameBackFrom then names it, so the view can choose it).
    Q_INVOKABLE void closeAt(int index);
    Q_INVOKABLE void reload();
    // Open these folders again, as openFolders gave them; one gone since, or
    // with no songs, or reaching outside the music folder, is left out.
    Q_INVOKABLE void setOpenFolders(const QStringList &folders);
    // The older way the open place was saved, "Albums/one": opens each
    // folder down to it that is still there.
    Q_INVOKABLE void openPlace(const QString &place);
    // Read the store's marks again for the songs on show.
    Q_INVOKABLE void refreshMarks();

signals:
    void placeChanged();
    void entriesChanged();
    void loadingChanged();
    void folderSortChanged();
    void folderRenamed(const QString &from, const QString &to);
    void fileRenamed(const QString &from, const QString &to);
    void fileTrashed(const QString &path);
    void filesChanged();
    void rootChosen(const QString &folder);
    // After closeAt(), the folder just closed (its path), so the view can
    // keep it chosen.
    void cameBackFrom(const QString &path);

private:
    QString relative(const QString &path) const;
    void setOpen(QStringList open);
    void listed();
    QVariantList withMarks(const QList<Entry> &entries) const;

    QString m_root;
    Store *m_store = nullptr;
    QList<Entry> m_listed;
    QStringList m_open;
    QString m_sort = "name";
    QString m_wasAt, m_inTrash;    // the last file trashed, for Undo
    QVariantList m_entries;
    bool m_loading = false;
    QString m_cameFrom;
    QFutureWatcher<QList<Entry>> m_watcher;
};
