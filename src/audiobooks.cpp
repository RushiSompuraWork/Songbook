#include "audiobooks.h"

#include "bookformats.h"
#include "readaloud.h"
#include "indexer.h"
#include "store.h"

#include <QDateTime>
#include <QMutex>
#include <QUuid>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSqlQuery>
#include <QtConcurrent/QtConcurrentRun>

#include <algorithm>

namespace {

const QStringList audioKinds{"m4b", "m4a", "mp3", "ogg", "opus", "flac", "wav", "aac"};

// A paragraph as matching sees it: its words, and where each of its
// sentences sits among them.
struct Para {
    int chapter = 0, block = 0;
    QString words;
    struct Part { int sentence, from, to; };
    QVector<Part> parts;
};

Para paraOf(int chapter, int block, const QString &text) {
    Para p{chapter, block, QString(), {}};
    const QStringList sentences = ReadAloud::sentencesOf(text);
    for (int i = 0; i < sentences.size(); ++i) {
        const QString words = Audiobooks::normalized(sentences.at(i));
        if (words.isEmpty())
            continue;
        if (!p.words.isEmpty())
            p.words += ' ';
        p.parts.append({i, int(p.words.size()), int(p.words.size() + words.size())});
        p.words += words;
    }
    return p;
}

// What changes when a file does: its size and when it was written.
QString signatureOf(const QString &path) {
    const QFileInfo info(path);
    return QString("%1:%2").arg(info.size()).arg(info.lastModified().toMSecsSinceEpoch());
}

} // namespace

Audiobooks::Audiobooks(const QString &storePath, const QString &folder, const QString &cacheFile, QObject *parent)
    : QObject(parent), m_storePath(storePath), m_folder(folder), m_cacheFile(cacheFile) {
    connect(&m_watcher, &QFutureWatcher<Found>::finished, this, [this] {
        take(m_watcher.result());
        if (m_again) {
            m_again = false;
            scan();
        }
    });
}

Audiobooks::~Audiobooks() {
    m_watcher.disconnect();
    m_watcher.waitForFinished();
}

QVector<Audiobooks::Cue> Audiobooks::parseSrt(const QString &text) {
    static const QRegularExpression times("(\\d+):(\\d+):(\\d+)[,.](\\d+)\\s*-->\\s*(\\d+):(\\d+):(\\d+)[,.](\\d+)");
    static const QRegularExpression tags("<[^>]*>|\\{[^}]*\\}");
    static const QRegularExpression blank("\\n\\s*\\n");
    QString t = text;
    t.replace("\r\n", "\n");
    QVector<Cue> cues;
    for (const QString &chunk : t.split(blank, Qt::SkipEmptyParts)) {
        QStringList lines = chunk.trimmed().split('\n');
        int at = -1;
        for (int i = 0; i < std::min<qsizetype>(2, lines.size()); ++i)
            if (lines.at(i).contains("-->"))
                at = i;
        if (at < 0)
            continue;
        const auto m = times.match(lines.at(at));
        if (!m.hasMatch())
            continue;
        const auto ms = [&m](int first) {
            return ((m.captured(first).toLongLong() * 60 + m.captured(first + 1).toLongLong()) * 60
                    + m.captured(first + 2).toLongLong()) * 1000 + m.captured(first + 3).leftJustified(3, '0').left(3).toLongLong();
        };
        Cue cue{ms(1), ms(5), lines.mid(at + 1).join(' ').remove(tags).trimmed()};
        if (!cue.text.isEmpty())
            cues.append(cue);
    }
    return cues;
}

QString Audiobooks::normalized(const QString &text) {
    QString out;
    out.reserve(text.size());
    bool space = true;
    for (const QChar c : text) {
        if (c.isLetterOrNumber() || c.isMark()) {
            out += c.toLower();
            space = false;
        } else if (!space) {
            out += ' ';
            space = true;
        }
    }
    if (out.endsWith(' '))
        out.chop(1);
    return out;
}

Audiobooks::Match Audiobooks::match(const QVector<Cue> &cues, const QVector<QStringList> &chapters, const QString &audioFile) {
    QVector<Para> paras;
    QHash<QString, int> whole;
    for (int c = 0; c < chapters.size(); ++c)
        for (int b = 0; b < chapters.at(c).size(); ++b) {
            Para p = paraOf(c, b, chapters.at(c).at(b));
            if (p.words.isEmpty())
                continue;
            whole.insert(p.words, int(paras.size()));
            paras.append(p);
        }

    Match result;
    result.cues = int(cues.size());
    // A quick look first: long lines from all through it, found in this
    // book? If too few are, it is another book's, and isn't searched line
    // by line.
    if (cues.size() > 40) {
        int tried = 0, seen = 0;
        for (qsizetype i = 0; i < cues.size() && tried < 24; i += std::max<qsizetype>(1, cues.size() / 60)) {
            const QString words = normalized(cues.at(i).text);
            if (words.size() < 40)
                continue;
            ++tried;
            if (whole.contains(words) || std::any_of(paras.cbegin(), paras.cend(), [&words](const Para &p) { return p.words.contains(words); }))
                ++seen;
        }
        if (tried >= 6 && seen * 3 < tried)
            return result;
    }
    QVector<Cue> waiting;    // lines not found in the book: heard with what follows them
    int at = -1;
    const auto add = [&result, &audioFile](const Para &p, int sentence, qint64 start, qint64 end) {
        auto &slices = result.chapters[p.chapter];
        // Heard straight on in the same sentence: one stretch.
        if (!slices.isEmpty() && slices.last().block == p.block && slices.last().sentence == sentence
            && start - slices.last().end < 2000) {
            slices.last().end = std::max(slices.last().end, end);
            return;
        }
        slices.append(Slice{audioFile, start, end, p.block, sentence});
    };
    for (const Cue &cue : cues) {
        const QString words = normalized(cue.text);
        int found = -1, offset = -1;
        if (words.size() >= 2) {
            // Where the last line was, and a little on.
            if (at >= 0)
                for (int p = at; p < std::min<int>(at + 80, paras.size()) && found < 0; ++p)
                    if ((offset = int(paras.at(p).words.indexOf(words))) >= 0)
                        found = p;
            // A whole paragraph, anywhere; else a long enough line, anywhere.
            if (found < 0 && whole.contains(words)) {
                found = whole.value(words);
                offset = 0;
            }
            if (found < 0 && words.size() >= 20)
                for (int p = 0; p < paras.size() && found < 0; ++p)
                    if ((offset = int(paras.at(p).words.indexOf(words))) >= 0)
                        found = p;
        }
        if (found < 0) {
            waiting.append(cue);
            continue;
        }
        ++result.matched;
        at = found;
        const Para &p = paras.at(found);
        const int from = offset, to = offset + int(words.size());
        // Its sentences, each given time for its share of the words.
        QVector<std::pair<int, int>> shares;
        int total = 0;
        for (const Para::Part &part : p.parts) {
            const int overlap = std::min(to, part.to) - std::max(from, part.from);
            if (overlap > 0) {
                shares.append({part.sentence, overlap});
                total += overlap;
            }
        }
        if (shares.isEmpty()) {
            shares.append({p.parts.isEmpty() ? 0 : p.parts.first().sentence, 1});
            total = 1;
        }
        for (const Cue &w : std::as_const(waiting))
            add(p, shares.first().first, w.start, w.end);
        waiting.clear();
        qint64 start = cue.start;
        for (int i = 0; i < shares.size(); ++i) {
            const qint64 end = i + 1 == shares.size() ? cue.end
                : start + (cue.end - cue.start) * shares.at(i).second / total;
            add(p, shares.at(i).first, start, end);
            start = end;
        }
    }
    // Lines after the last one found stay with it.
    if (at >= 0)
        for (const Cue &w : std::as_const(waiting)) {
            const Para &p = paras.at(at);
            auto &slices = result.chapters[p.chapter];
            if (!slices.isEmpty())
                slices.last().end = std::max(slices.last().end, w.end);
        }
    return result;
}

QHash<QString, QString> Audiobooks::pairsIn(const QString &folder) {
    QHash<QString, QString> pairs;
    const QDir dir(folder);
    for (const QFileInfo &srt : dir.entryInfoList({"*.srt", "*.SRT"}, QDir::Files, QDir::Name)) {
        for (const QString &kind : audioKinds) {
            const QFileInfo audio(dir.filePath(srt.completeBaseName() + '.' + kind));
            if (audio.isFile()) {
                pairs.insert(srt.absoluteFilePath(), audio.absoluteFilePath());
                break;
            }
        }
    }
    return pairs;
}

QVector<QPair<QString, QStringList>> Audiobooks::srtChapters(const QVector<Cue> &cues) {
    static const QRegularExpression mark("^#\\d+\\s+(.+)$");
    const auto clean = [](QString t) { return t.remove("**").simplified(); };
    QVector<QPair<QString, QStringList>> out;
    const bool marked = std::any_of(cues.cbegin(), cues.cend(), [&](const Cue &c) { return mark.match(clean(c.text)).hasMatch(); });
    qint64 partEnds = -1;
    for (int i = 0; i < cues.size(); ++i) {
        const QString text = clean(cues.at(i).text);
        if (text.isEmpty())
            continue;
        if (marked) {
            const auto m = mark.match(text);
            if (m.hasMatch()) {
                // A heading in bold said just after is the chapter's own name
                // (abogen's line is sometimes cut in two before it).
                QString title = m.captured(1);
                for (int j = i + 1; j < std::min<int>(i + 4, cues.size()); ++j) {
                    if (mark.match(clean(cues.at(j).text)).hasMatch())
                        break;
                    if (cues.at(j).text.trimmed().startsWith("**")) {
                        title = clean(cues.at(j).text);
                        break;
                    }
                }
                out.append({title, {m.captured(1)}});
                continue;
            }
            if (out.isEmpty())
                out.append({text.left(80), {}});    // what is said before the first chapter
        } else if (out.isEmpty() || cues.at(i).start >= partEnds) {
            out.append({QObject::tr("Part %1").arg(out.size() + 1), {}});
            partEnds = cues.at(i).start + 15 * 60 * 1000;
        }
        out.last().second << text;
    }
    return out;
}

QVector<QPair<QString, QStringList>> Audiobooks::srtBook(const QString &path, QString *error) {
    // Opening a chapter reads the whole file: read once, kept while unchanged.
    static QMutex lock;
    static QHash<QString, QPair<QString, QVector<QPair<QString, QStringList>>>> kept;
    const QString signature = signatureOf(path);
    {
        QMutexLocker locked(&lock);
        if (kept.contains(path) && kept.value(path).first == signature)
            return kept.value(path).second;
    }
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        *error = QObject::tr("That book's file is missing");
        return {};
    }
    if (file.size() > 20 * 1024 * 1024) {
        *error = QObject::tr("That book has no text");
        return {};
    }
    const auto chapters = srtChapters(parseSrt(QString::fromUtf8(file.readAll())));
    if (chapters.isEmpty()) {
        *error = QObject::tr("That book has no text");
        return {};
    }
    QMutexLocker locked(&lock);
    kept.insert(path, {signature, chapters});
    return chapters;
}

void Audiobooks::scan() {
    if (m_watcher.isRunning()) {
        m_again = true;
        return;
    }
    const QString storePath = m_storePath, folder = m_folder, cacheFile = m_cacheFile;
    m_watcher.setFuture(QtConcurrent::run([storePath, folder, cacheFile] {
        Found result;
        const QHash<QString, QString> pairs = pairsIn(folder);
        StoreSession session(storePath);
        if (!session.isOpen())
            return result;
        // The books the user has: id -> file. Those read from subtitles are kept
        // apart: an audiobook is matched to a real book first.
        QMap<QString, QString> books, real;
        QHash<QString, QString> fromSubtitles;    // srt path -> its book's id
        {
            QSqlQuery q(session.db());
            q.exec("SELECT i.content_id, a.locator FROM items i JOIN assets a ON a.content_id = i.content_id "
                   "WHERE i.type_id = 'book.edition' AND i.deleted_at_ms IS NULL AND a.locator LIKE 'file://%'");
            while (q.next()) {
                const QString path = q.value(1).toString().mid(7);
                if (!QFileInfo(path).isFile())
                    continue;
                books.insert(q.value(0).toString(), path);
                if (path.endsWith(".srt", Qt::CaseInsensitive))
                    fromSubtitles.insert(path, q.value(0).toString());
                else
                    real.insert(q.value(0).toString(), path);
            }
        }
        const QString bookList = QStringList(real.keys()).join(',');
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        const auto setGone = [&session, now, &result](const QString &id, bool gone) {
            QSqlQuery q(session.db());
            q.prepare(gone ? "UPDATE items SET deleted_at_ms = ? WHERE content_id = ? AND deleted_at_ms IS NULL"
                           : "UPDATE items SET deleted_at_ms = NULL WHERE content_id = ? AND deleted_at_ms IS NOT NULL");
            if (gone)
                q.addBindValue(now);
            q.addBindValue(id);
            if (q.exec() && q.numRowsAffected() > 0)
                result.booksChanged = true;
        };
        // A book read from subtitles whose audio has gone is let go.
        for (auto it = fromSubtitles.cbegin(); it != fromSubtitles.cend(); ++it)
            if (!pairs.contains(it.key()))
                setGone(it.value(), true);

        QFile cache(cacheFile);
        const QJsonObject kept = cache.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(cache.readAll()).object().value("files").toObject()
                                                                : QJsonObject();
        cache.close();
        QJsonObject keep;
        QHash<QString, QVector<QStringList>> texts;    // a book's chapters, read once
        const auto textOf = [&texts](const QString &id, const QString &path) {
            if (!texts.contains(id)) {
                QString error;
                const Epub::Outline outline = BookFormats::outline(path, &error);
                QVector<QStringList> chapters;
                for (int c = 0; error.isEmpty() && c < outline.chapters.size(); ++c)
                    chapters.append(BookFormats::chapter(path, c, &error).blocks);
                texts.insert(id, chapters);
            }
            return texts.value(id);
        };
        for (auto it = pairs.cbegin(); it != pairs.cend(); ++it) {
            const QString signature = signatureOf(it.key()) + '|' + it.value() + '|' + signatureOf(it.value());
            const QJsonObject before = kept.value(it.key()).toObject();
            Known known;
            const QString was = before.value("book").toString();
            const bool wasReal = real.contains(was);
            // Matched before and unchanged: as it was. Matched to its own
            // subtitles: tried again when the user's books change (its book may
            // have come).
            if (before.value("signature").toString() == signature
                && (wasReal || (books.contains(was) && before.value("books").toString() == bookList))) {
                known.contentId = was;
                known.total = before.value("total").toInt();
                const QJsonObject chapters = before.value("chapters").toObject();
                for (auto c = chapters.begin(); c != chapters.end(); ++c)
                    for (const QJsonValue &v : c.value().toArray()) {
                        const QJsonArray s = v.toArray();
                        known.chapters[c.key().toInt()].append(Slice{it.value(), qint64(s.at(0).toDouble()), qint64(s.at(1).toDouble()),
                                                                     s.at(2).toInt(), s.at(3).toInt()});
                    }
                keep.insert(it.key(), before);
                result.files.insert(it.key(), known);
                continue;
            }
            QFile srt(it.key());
            if (!srt.open(QIODevice::ReadOnly))
                continue;
            const QVector<Cue> cues = parseSrt(QString::fromUtf8(srt.readAll()));
            Match best;
            QString bestId;
            for (auto b = real.cbegin(); b != real.cend(); ++b) {
                const Match m = match(cues, textOf(b.key(), b.value()), it.value());
                if (m.matched > best.matched) {
                    best = m;
                    bestId = b.key();
                }
            }
            // Most of its lines found in the book, or it isn't that book's.
            const bool fits = best.matched >= 2 && best.matched * 2 >= best.cues;
            if (fits) {
                // Its real book is here: the one read from its subtitles goes.
                if (fromSubtitles.contains(it.key()))
                    setGone(fromSubtitles.value(it.key()), true);
            } else {
                // No book of its own: its subtitles become one, found again
                // by its file when it was one before.
                QString id;
                QSqlQuery q(session.db());
                q.prepare("SELECT content_id FROM assets WHERE locator = ? AND locator_kind = 'file'");
                q.addBindValue(Store::locator(it.key()));
                if (q.exec() && q.next())
                    id = q.value(0).toString();
                if (id.isEmpty()) {
                    id = "book:" + Indexer::contentIdOf(it.key()).mid(7) + ":0";
                    q.prepare("INSERT OR IGNORE INTO items(content_id, type_id, source_id, title, creator, metadata_json, created_at_ms, updated_at_ms) "
                              "VALUES(?, 'book.edition', 'local', ?, NULL, '{}', ?, ?)");
                    q.addBindValue(id);
                    q.addBindValue(QFileInfo(it.key()).completeBaseName());
                    q.addBindValue(now);
                    q.addBindValue(now);
                    q.exec();
                    q.prepare("INSERT OR IGNORE INTO assets(asset_id, content_id, source_id, locator, locator_kind, added_at_ms, last_seen_at_ms) "
                              "VALUES(?, ?, 'local', ?, 'file', ?, ?)");
                    q.addBindValue(QUuid::createUuid().toString(QUuid::Id128));
                    q.addBindValue(id);
                    q.addBindValue(Store::locator(it.key()));
                    q.addBindValue(now);
                    q.addBindValue(now);
                    if (q.exec())
                        result.booksChanged = true;
                } else {
                    setGone(id, false);
                }
                bestId = id;
                best = match(cues, textOf(id, it.key()), it.value());
            }
            QJsonObject entry{{"signature", signature}, {"books", bookList}, {"book", bestId}};
            known.contentId = bestId;
            known.total = int(texts.value(bestId).size());
            known.chapters = best.chapters;
            QJsonObject chapters;
            for (auto c = best.chapters.cbegin(); c != best.chapters.cend(); ++c) {
                QJsonArray slices;
                for (const Slice &s : c.value())
                    slices.append(QJsonArray{double(s.start), double(s.end), s.block, s.sentence});
                chapters.insert(QString::number(c.key()), slices);
            }
            entry.insert("total", known.total);
            entry.insert("chapters", chapters);
            result.files.insert(it.key(), known);
            keep.insert(it.key(), entry);
        }
        QDir().mkpath(QFileInfo(cacheFile).absolutePath());
        QSaveFile out(cacheFile);
        if (out.open(QIODevice::WriteOnly)) {
            out.write(QJsonDocument(QJsonObject{{"version", 2}, {"files", keep}}).toJson(QJsonDocument::Compact));
            out.commit();
        }
        return result;
    }));
    emit changed();
}

void Audiobooks::take(const Found &found) {
    m_files = found.files;
    ++m_revision;
    emit changed();
    if (found.booksChanged)
        emit booksChanged();
}

QVariantMap Audiobooks::coverage(const QString &contentId) const {
    QSet<int> chapters;
    int total = 0;
    for (const Known &k : m_files)
        if (k.contentId == contentId) {
            for (auto it = k.chapters.cbegin(); it != k.chapters.cend(); ++it)
                chapters.insert(it.key());
            total = std::max(total, k.total);
        }
    return {{"chapters", int(chapters.size())}, {"total", total}};
}

QStringList Audiobooks::filesOf(const QString &contentId) const {
    QStringList out;
    const QHash<QString, QString> pairs = pairsIn(m_folder);
    for (auto it = m_files.cbegin(); it != m_files.cend(); ++it) {
        if (it->contentId != contentId || it->chapters.isEmpty())
            continue;
        out << it.key();
        if (pairs.contains(it.key()))
            out << pairs.value(it.key());
    }
    return out;
}

bool Audiobooks::hasChapter(const QString &contentId, int chapter) const {
    for (const Known &k : m_files)
        if (k.contentId == contentId && k.chapters.contains(chapter))
            return true;
    return false;
}

QVector<Audiobooks::Slice> Audiobooks::slices(const QString &contentId, int chapter) const {
    // Where two files have the chapter, the one with more of it.
    QVector<Slice> best;
    for (const Known &k : m_files)
        if (k.contentId == contentId && k.chapters.value(chapter).size() > best.size())
            best = k.chapters.value(chapter);
    return best;
}
