#pragma once

#include <QHash>
#include <QObject>
#include <QStringList>
#include <QVariantList>

class Store;

// Searching the songs in the music folder, by the Python Songbook's rules
// (its blocks/rules.js and engine/labels.py; tests/fixtures/rules_cases.json
// holds the cases all three answer alike):
//   plain words    every one is somewhere in the folder, name, title, artist,
//                  album or genre
//   #tag           the song carries one of the tags given (#night_owl for "night owl")
//   folder:name    the song's folder starts with one of the folders given
//   genre:name     the song's genre holds one of those given, common spellings joined
// Every kind given must match.
class Search : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString query READ query WRITE setQuery NOTIFY resultsChanged)
    Q_PROPERTY(QVariantList results READ results NOTIFY resultsChanged)
    Q_PROPERTY(int matched READ matched NOTIFY resultsChanged)

public:
    struct Query {
        QStringList words, tags, genres, folders;
    };
    struct Rules {
        QHash<QString, QString> aliases;    // normalized spelling -> the common one
        QStringList notGenres;               // YouTube's categories, normalized
    };

    static QString norm(const QString &text);
    static Query parse(const QString &query);
    static const Rules &rules();            // from :/search.json
    static QString genreOf(const QString &genre, const Rules &rules);
    // `song` holds folder, name, title, artist, album, genre.
    static bool matches(const QVariantMap &song, const QStringList &tags, const Query &query, const Rules &rules);

    // The songs come from the store: those under `root` with a file still there.
    explicit Search(Store *store, const QString &root, QObject *parent = nullptr);

    QString query() const { return m_query; }
    void setQuery(const QString &query);
    QVariantList results() const { return m_results; }
    int matched() const { return m_matched; }

    // Read the songs and tags from the store again, then search again.
    Q_INVOKABLE void reload();
    Q_INVOKABLE QStringList songsFrom(int index) const;
    // The user's main genres (the genre found online for each song), most songs
    // first, three songs at least: {genre, name, songs}; and a genre's songs.
    Q_INVOKABLE QVariantList genres(int limit = 3) const;
    Q_INVOKABLE QVariantList genreSongs(const QString &genre) const;
    // The genre found for a song, as it was written ("" when none is known).
    Q_INVOKABLE QString genreFor(const QString &path) const;

    static constexpr int shown = 500;      // at most this many results listed

signals:
    void resultsChanged();

private:
    void run();

    struct Song {
        QVariantMap fields;      // folder, name, title, artist, album, genre
        QString path, contentId;
        bool liked = false;
    };
    Store *m_store;
    QString m_root;
    QList<Song> m_songs;
    QHash<QString, QStringList> m_tags;    // content id -> its tags
    QString m_query;
    QVariantList m_results;
    int m_matched = 0;
};
