#pragma once

#include <QFutureWatcher>
#include <QHash>
#include <QObject>
#include <QString>
#include <QVariantMap>
#include <QVector>

// Audiobooks made from the user's books (with abogen, or anything that writes an
// audio file and an .srt of what it says beside it): each subtitle line is
// found in the book's paragraphs, so the audio can be followed sentence by
// sentence in the reader. A file is matched by what it says, not by its
// name, so a second volume in a file of its own joins the same book. The
// matching is done once, in the background, and kept.
class Audiobooks : public QObject {
    Q_OBJECT
    // Goes up each time what is known changes: bindings read it to look again.
    Q_PROPERTY(int revision READ revision NOTIFY changed)
    Q_PROPERTY(bool matching READ matching NOTIFY changed)

public:
    // A stretch of audio heard while one sentence is shown.
    struct Slice {
        QString file;
        qint64 start = 0, end = 0;    // milliseconds into the file
        int block = 0, sentence = 0;
    };
    // One subtitle line.
    struct Cue {
        qint64 start = 0, end = 0;
        QString text;
    };
    // What a set of subtitles matched in a book: chapter -> its slices.
    struct Match {
        int matched = 0, cues = 0;
        QHash<int, QVector<Slice>> chapters;
    };

    // `folder`: where the books and their audio are; `cacheFile`: where the
    // matching is kept; `storePath`: the database the books are listed in.
    Audiobooks(const QString &storePath, const QString &folder, const QString &cacheFile, QObject *parent = nullptr);
    ~Audiobooks() override;

    int revision() const { return m_revision; }
    bool matching() const { return m_watcher.isRunning(); }

    // Look in the folder again (when books were added, say).
    Q_INVOKABLE void scan();
    // How many of a book's chapters have audio, of how many: {chapters, total}.
    Q_INVOKABLE QVariantMap coverage(const QString &contentId) const;
    Q_INVOKABLE bool hasChapter(const QString &contentId, int chapter) const;
    // The subtitles matched to a book, and the audio beside them.
    Q_INVOKABLE QStringList filesOf(const QString &contentId) const;
    QVector<Slice> slices(const QString &contentId, int chapter) const;

    // The parts, open for the tests.
    static QVector<Cue> parseSrt(const QString &text);
    static QString normalized(const QString &text);
    // Match subtitles to a book's chapters (each a list of paragraphs).
    static Match match(const QVector<Cue> &cues, const QVector<QStringList> &chapters, const QString &audioFile);
    // The audio files beside subtitles in a folder: srt path -> audio path.
    static QHash<QString, QString> pairsIn(const QString &folder);
    // An audiobook with no book of its own is read from its subtitles: its
    // lines as paragraphs, in chapters where abogen said "#1 Chapter …" (or
    // parts of a quarter of an hour). Title and paragraphs of each chapter.
    static QVector<QPair<QString, QStringList>> srtChapters(const QVector<Cue> &cues);
    // The same from a file, read once while it stays the same.
    static QVector<QPair<QString, QStringList>> srtBook(const QString &path, QString *error);

signals:
    void changed();
    // A book was added or taken away: an audiobook with no book of its own
    // became one, or found its book and was one no more.
    void booksChanged();

private:
    struct Known {
        QString contentId;
        int total = 0;
        QHash<int, QVector<Slice>> chapters;
    };
    struct Found {
        QHash<QString, Known> files;
        bool booksChanged = false;
    };
    void take(const Found &found);

    QString m_storePath, m_folder, m_cacheFile;
    int m_revision = 0;
    bool m_again = false;
    QHash<QString, Known> m_files;    // srt path -> what it matched
    QFutureWatcher<Found> m_watcher;
};
