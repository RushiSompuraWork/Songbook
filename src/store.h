#pragma once

#include <QHash>
#include <QJsonObject>
#include <QSqlDatabase>
#include <QSet>
#include <QString>

// The app's own bookkeeping in one SQLite file: what each song is, likes, play
// counts, reading places, imports. The music and books themselves stay plain
// files on disk and are only read.
//
// The layout is the Python Songbook's (src/migrations, the same files), and a
// song is named the same way, `sha256:<hex>` of its bytes, so the data of one
// reads in the other. On its first start the app copies that database, when
// there is one, and leaves the original as it was.
class Store {
public:
    explicit Store(const QString &path = defaultPath());
    ~Store();
    Store(const Store &) = delete;
    Store &operator=(const Store &) = delete;

    // <app data>/songbook.sqlite3: ~/.local/share/songbook on Linux.
    static QString defaultPath();
    // The Python Songbook's database, where it would be on Linux.
    static QString legacyPath();

    // Creates the file, or copies `legacy` first when the file isn't there
    // yet, then brings the layout up to date. False, with the reason, when
    // it can't.
    bool open(const QString &legacy = QString(), QString *error = nullptr);
    QString path() const { return m_path; }
    bool copiedFromLegacy() const { return m_copied; }
    // The window thread's connection, once open() has succeeded.
    QSqlDatabase db() const;

    // A file as the layout names it: file:// and the plain absolute path,
    // not percent-encoded, as the Python Songbook writes it.
    static QString locator(const QString &absolutePath);

    struct Marks {
        QString contentId;
        bool liked = false;
        int plays = 0;
        bool notForMe = false;
    };
    // What the store knows of the songs directly in `folder`, by file path.
    QHash<QString, Marks> marksIn(const QString &folder) const;

    // An online song (yt:<id>, sc:<id>) in the items table, so it can be
    // liked, tagged and counted; what's known already is kept when a field
    // is empty.
    void upsertOnline(const QString &key, const QString &title, const QString &creator, qint64 durationMs);

    // Another name for a song: a downloaded file's byte hash, for the
    // online song it is a copy of.
    void addAlias(const QString &alias, const QString &contentId);

    // Like it, or unlike it if it was; the new state.
    bool toggleLiked(const QString &contentId);

    struct LikedSong {
        QString contentId, title, creator, source, path;    // path: a local file, if one
    };
    // "Not for me" (👎): on or off, saying which it is now; and every song so
    // marked, by its id and by its files' paths.
    bool toggleNotForMe(const QString &contentId);
    QSet<QString> notForMe() const;
    // Every liked song, newest first, wherever it is from.
    QList<LikedSong> liked() const;
    // Made for the user: the songs played most (most first), and liked songs
    // not played since a time (longest unheard first). Stations aside.
    QList<LikedSong> mostPlayed(int limit = 25) const;
    QList<LikedSong> notHeardSince(qint64 sinceMs, int limit = 25) const;
    // Rediscover: songs with a file of the user's, not played since then (or
    // never), not marked not for me, picked at random.
    QList<LikedSong> rediscover(qint64 sinceMs, int limit = 25) const;

    // Tags, shared by every song wherever it is from; names are one per
    // spelling, case aside. Adding one a song has, or removing one it
    // hasn't, changes nothing.
    void addTag(const QString &contentId, const QString &name);
    void removeTag(const QString &contentId, const QString &name);
    QStringList tagsOf(const QString &contentId) const;
    // Every tag, by name, and how many songs carry it.
    QList<QPair<QString, int>> tagsWithCounts() const;
    // The songs carrying a tag, in the order they were tagged.
    QList<LikedSong> taggedSongs(const QString &name) const;
    // A saved list's songs, in its order.
    QList<LikedSong> listSongs(const QString &queueId) const;

    // What is playing, kept in the layout's one-row active_session table so it
    // opens again where it was: `state` is the player's, `playing` whether
    // it was playing or paused.
    void saveSession(const QJsonObject &state, bool playing);
    QJsonObject loadSession() const;

    // One more play of a song, now.
    static void notePlayed(QSqlDatabase &db, const QString &contentId);

private:
    bool migrate(QString *error);

    QString m_path;
    QString m_connection;
    bool m_copied = false;
};

// A connection of its own for work on another thread, closed when it goes
// out of scope. SQLite in WAL mode lets these read while another one writes.
class StoreSession {
public:
    explicit StoreSession(const QString &path);
    ~StoreSession();
    StoreSession(const StoreSession &) = delete;
    StoreSession &operator=(const StoreSession &) = delete;

    QSqlDatabase &db() { return m_db; }
    bool isOpen() const { return m_db.isOpen(); }

private:
    QString m_name;
    QSqlDatabase m_db;
};
