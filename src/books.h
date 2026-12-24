#pragma once

#include <QFutureWatcher>
#include <QJsonObject>
#include <QMap>
#include <QHash>
#include <QObject>
#include <QStringList>
#include <QVariantList>
#include <QVariantMap>

class Store;

// The books in <music>/Books (EPUB), as the Python Songbook keeps them: each a
// book.edition item named book:<sha256>:0, its reading place (chapter,
// paragraph, sentence, whether it was being read aloud) in positions. One book
// is open in the reader at a time.
class Books : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantList entries READ entries NOTIFY entriesChanged)
    Q_PROPERTY(bool scanning READ scanning NOTIFY entriesChanged)
    // Every book, the last read first, whatever the list is showing.
    Q_PROPERTY(QVariantList all READ all NOTIFY entriesChanged)
    // How many books there are, the grey "File missing" row not counted.
    Q_PROPERTY(int count READ count NOTIFY entriesChanged)
    Q_PROPERTY(QString folder READ folder CONSTANT)
    // The open book.
    Q_PROPERTY(QString openId READ openId NOTIFY bookChanged)
    Q_PROPERTY(QString title READ title NOTIFY bookChanged)
    Q_PROPERTY(QString author READ author NOTIFY bookChanged)
    Q_PROPERTY(QStringList chapters READ chapters NOTIFY bookChanged)
    Q_PROPERTY(QVariantMap place READ place NOTIFY bookChanged)
    // The chapter on show.
    Q_PROPERTY(int chapter READ chapter NOTIFY chapterChanged)
    Q_PROPERTY(QStringList blocks READ blocks NOTIFY chapterChanged)
    Q_PROPERTY(QString error READ error NOTIFY bookChanged)
    // The open book's bookmarks, in the book's order: id, chapter, block,
    // chapterTitle, excerpt, note.
    Q_PROPERTY(QVariantList bookmarks READ bookmarks NOTIFY bookmarksChanged)
    // Where the last search found its words: chapter, block, chapterTitle, snippet.
    Q_PROPERTY(QVariantList hits READ hits NOTIFY hitsChanged)
    Q_PROPERTY(bool searching READ searching NOTIFY hitsChanged)
    // The list: sorted by recent (last read first), title or progress; only
    // those holding the filter's letters in their title or author.
    Q_PROPERTY(QString sort READ sort NOTIFY entriesChanged)
    Q_PROPERTY(QString filter READ filter WRITE setFilter NOTIFY entriesChanged)
    // The user's reading: seconds today and this week (read, and listened), days
    // in a row, the user's reading pace in words a minute (measured, or an average
    // until it is; listening has no part in it).
    Q_PROPERTY(QVariantMap stats READ stats NOTIFY statsChanged)

public:
    Books(Store *store, const QString &musicRoot, QObject *parent = nullptr);
    ~Books() override;

    QVariantList entries() const;
    QVariantList all() const;
    bool scanning() const { return m_watcher.isRunning(); }
    QString folder() const { return m_folder; }
    QString openId() const { return m_openId; }
    QString title() const { return m_title; }
    QString author() const { return m_author; }
    QStringList chapters() const { return m_chapters; }
    QVariantMap place() const { return m_place; }
    int chapter() const { return m_chapter; }
    QStringList blocks() const { return m_blocks; }
    QString error() const { return m_error; }
    QVariantList bookmarks() const { return m_bookmarks; }
    QVariantList hits() const { return m_hits; }
    bool searching() const { return m_searchWatcher.isRunning(); }

    static constexpr int mostHits = 300;
    static constexpr int averagePace = 230;    // words a minute, until the user's own is known

    QString sort() const { return m_sort; }
    Q_INVOKABLE void setSort(const QString &sort);
    // Recent, title, progress, and round.
    Q_INVOKABLE void cycleSort();
    QString filter() const { return m_filter; }
    void setFilter(const QString &filter);
    QVariantMap stats() const { return m_stats; }
    // Time spent in the open book (the reader says so while the user is there):
    // reading, and listening to it read aloud, kept apart for today, the
    // words gone through meanwhile with whichever there was more of.
    Q_INVOKABLE void noteTime(int readSeconds, int listenSeconds = 0);

    // A folder of audio in Books is a book too, its files the chapters. What
    // is kept of one (the chapter last played, those heard, bookmarks) is in
    // folderbooks.json beside the store.
    Q_INVOKABLE QStringList filesOf(const QString &contentId) const;
    Q_INVOKABLE int chapterOf(const QString &contentId) const;    // the one last played
    Q_INVOKABLE QVariantList chaptersOf(const QString &contentId) const;    // name, path, heard
    Q_INVOKABLE QString folderBookOf(const QString &path) const;    // the book a file is in
    Q_INVOKABLE void noteFolder(const QString &path, qint64 position, qint64 duration);
    Q_INVOKABLE void markFolder(const QString &contentId, const QString &path, qint64 position);
    Q_INVOKABLE QVariantList marksOf(const QString &contentId) const;    // path, position, name

    int count() const { return int(m_entries.size()); }
    // Books whose file is gone sit under one row at the end; this opens it.
    Q_INVOKABLE void toggleMissing();
    // Off the list (a missing one, or all of them); a file that comes back
    // brings its book back.
    Q_INVOKABLE void forget(const QString &contentId);
    Q_INVOKABLE void forgetMissing();
    // The book and its audio to the trash; undoRemove() brings them back.
    Q_INVOKABLE bool removeBook(const QString &contentId, const QStringList &also = {});
    Q_INVOKABLE void undoRemove();
    Q_INVOKABLE void setFinished(const QString &contentId, bool finished);
    // No longer the book last read, until it is read again.
    Q_INVOKABLE void takeOffContinue(const QString &contentId);
    // name, author, path, progress, size (bytes), files.
    Q_INVOKABLE QVariantMap details(const QString &contentId) const;

    // Collections: groups of books under the user's own names, at the head of the
    // list. A book can be in several; the files don't move.
    Q_INVOKABLE QVariantList collectionsOf(const QString &contentId) const;    // name, in
    Q_INVOKABLE bool addToCollection(const QString &contentId, const QString &name);
    Q_INVOKABLE void takeFromCollection(const QString &contentId, const QString &name);
    Q_INVOKABLE void toggleCollection(const QString &name);    // opened or closed
    Q_INVOKABLE bool renameCollection(const QString &name, const QString &to);
    Q_INVOKABLE void removeCollection(const QString &name);
    Q_INVOKABLE void undoCollection();    // the last one removed

    // Look for new books in the folder, off the window's thread.
    Q_INVOKABLE void scan();
    Q_INVOKABLE void reload();
    // Open a book where it was left; false, with error, when it can't be read.
    Q_INVOKABLE bool openBook(const QString &contentId);
    Q_INVOKABLE void closeBook();
    Q_INVOKABLE bool showChapter(int index);
    // Keep the reading place: chapter, paragraph, sentence, read aloud or not.
    Q_INVOKABLE void savePlace(int chapter, int block, int sentence = 0, bool reading = false);

    // A bookmark at a paragraph, with a note or none; its id.
    Q_INVOKABLE QString addBookmark(int chapter, int block, const QString &note);
    Q_INVOKABLE void setNote(const QString &id, const QString &note);
    Q_INVOKABLE void removeBookmark(const QString &id);
    // Every paragraph of the book holding these words, case aside; off the
    // window's thread, the answer in hits.
    Q_INVOKABLE void searchBook(const QString &words);

signals:
    void entriesChanged();
    void bookChanged();
    void chapterChanged();
    void bookmarksChanged();
    void hitsChanged();
    void statsChanged();
    // The folder was looked through (new books, or ones gone).
    void scanned();

private:
    QString pathOf(const QString &contentId) const;
    void readBookmarks();
    void readStats();
    void readFolders();
    void saveFolders();
    QVariantMap folderEntry(const QString &contentId) const;
    QMap<QString, QStringList> m_folders;    // content id -> its files, in order
    QJsonObject m_heardOf;                   // content id -> what is kept
    bool m_showMissing = false;
    QJsonObject collections() const { return m_heardOf.value("_collections").toObject(); }
    void saveCollections(const QJsonObject &all);
    QString m_goneName;
    QJsonObject m_goneShelf;
    QList<QPair<QString, QString>> m_trashed;    // where it was, where it went
    QString m_trashedId;
    void countWords();
    QString wordsFile() const;

    Store *m_store;
    QString m_folder;
    QVariantList m_entries;
    QFutureWatcher<int> m_watcher;
    QString m_openId, m_path, m_title, m_author, m_error;
    QStringList m_chapters, m_blocks;
    QVariantMap m_place;
    int m_chapter = -1;
    QVariantList m_bookmarks, m_hits;
    QFutureWatcher<QVariantList> m_searchWatcher;
    QString m_sort = QStringLiteral("recent"), m_filter;
    QVariantMap m_stats;
    QHash<QString, int> m_words;    // a book's words, counted once
    QFutureWatcher<QHash<QString, int>> m_countWatcher;
    double m_lastProgress = -1;
    double m_pendingWords = 0;
};
