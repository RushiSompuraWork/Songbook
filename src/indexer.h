#pragma once

#include <QFileSystemWatcher>
#include <QFutureWatcher>
#include <QObject>
#include <QSqlDatabase>
#include <QTimer>

// Brings the songs under the music folder into the store, off the window's
// thread: each new or changed file is read once for its sha256 name, and a
// file whose size and time are as recorded is skipped without reading it.
class Indexer : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool running READ running NOTIFY runningChanged)
    Q_PROPERTY(int done READ done NOTIFY progressChanged)
    Q_PROPERTY(int total READ total NOTIFY progressChanged)

public:
    explicit Indexer(const QString &storePath, QObject *parent = nullptr);
    ~Indexer() override;

    bool running() const { return m_watcher.isRunning(); }
    int done() const { return m_done; }
    int total() const { return m_total; }

    struct Counts {
        int added = 0, updated = 0, unchanged = 0, failed = 0;
    };
    Counts last() const { return m_last; }

    Q_INVOKABLE void start(const QString &root);
    // start(), and again whenever something in the folder is added or taken.
    void watch(const QString &root);

    // One file into the store; its content id, or an empty string when it
    // can't be read. Used by a scan and by a play of a file not yet indexed.
    static QString indexFile(QSqlDatabase &db, const QString &path, bool *added = nullptr);
    // `sha256:<hex>` of the whole file, as the Python Songbook names it.
    static QString contentIdOf(const QString &path);
    // Title and artist from a file name: "Artist - Title [id]".
    static QPair<QString, QString> titleAndCreator(const QString &path);

signals:
    void runningChanged();
    void progressChanged();
    void finished();
    // Something changed under the watched folder; a scan follows.
    void changedOnDisk();

private:
    QString m_storePath;
    int m_done = 0, m_total = 0;
    Counts m_last;
    QFutureWatcher<Counts> m_watcher;
    void watchFolders();
    QString m_watched;
    QFileSystemWatcher m_folders;
    QTimer m_again, m_late;
};
