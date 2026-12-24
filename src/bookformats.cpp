#include "bookformats.h"

#include "audiobooks.h"

#include <QFile>
#include <QFileInfo>
#include <QPdfBookmarkModel>
#include <QPdfDocument>
#include <QPdfSelection>
#include <QRegularExpression>
#include <QStringDecoder>

namespace BookFormats {

namespace {

constexpr qint64 mostText = 40 * 1024 * 1024;
constexpr int partSize = 60;    // paragraphs in a chapter of a book without headings

QString suffix(const QString &path) {
    return QFileInfo(path).suffix().toLower();
}

QString readText(const QString &path, QString *error) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        *error = QObject::tr("That book's file is missing");
        return {};
    }
    if (file.size() > mostText) {
        *error = QObject::tr("That book is too large to open safely");
        return {};
    }
    const QByteArray data = file.readAll();
    QStringDecoder utf8(QStringDecoder::Utf8, QStringDecoder::Flag::Stateless);
    const QString text = utf8(data);
    return utf8.hasError() ? QString::fromLatin1(data) : (text.startsWith(QChar(0xFEFF)) ? text.mid(1) : text);
}

// A plain text book's chapters: (title, its paragraphs).
QList<QPair<QString, QStringList>> textChapters(const QString &text) {
    static const QRegularExpression heading(R"(^(chapter|part|book|prologue|epilogue)\b.{0,80}$)",
                                            QRegularExpression::CaseInsensitiveOption);
    const QStringList paragraphs = paragraphsOf(text);
    QList<QPair<QString, QStringList>> out;
    for (const QString &p : paragraphs) {
        if (heading.match(p).hasMatch() || out.isEmpty())
            out.append({heading.match(p).hasMatch() ? p.left(80) : QString(), {}});
        out.last().second << p;
    }
    // No headings: even parts, so a chapter is a sitting's worth.
    if (out.size() == 1 && paragraphs.size() > partSize) {
        out.clear();
        for (int i = 0; i < paragraphs.size(); i += partSize)
            out.append({QString(), paragraphs.mid(i, partSize)});
    }
    return out;
}

struct Pdf {
    QPdfDocument doc;
    bool open(const QString &path, QString *error) {
        if (doc.load(path) != QPdfDocument::Error::None || doc.pageCount() <= 0) {
            *error = QObject::tr("That file is not a readable PDF");
            return false;
        }
        return true;
    }
    // Page -> the outline's title for it, the first one that starts there.
    QHash<int, QString> titles() {
        QHash<int, QString> out;
        QPdfBookmarkModel model;
        model.setDocument(&doc);
        std::function<void(const QModelIndex &)> walk = [&](const QModelIndex &parent) {
            for (int r = 0; r < model.rowCount(parent); ++r) {
                const QModelIndex i = model.index(r, 0, parent);
                const int page = model.data(i, int(QPdfBookmarkModel::Role::Page)).toInt();
                const QString title = model.data(i, int(QPdfBookmarkModel::Role::Title)).toString().simplified();
                if (!out.contains(page) && !title.isEmpty())
                    out.insert(page, title.left(120));
                walk(i);
            }
        };
        walk(QModelIndex());
        return out;
    }
};

} // namespace

QStringList paragraphsOf(const QString &text) {
    // An ordinary literal, not a raw one: the catalog test reads the sources
    // and would lose its way at a quote inside a raw string.
    static const QRegularExpression ends("[.!?:\"\u201D\u2019)\u00BB]\\s*$");
    static const QRegularExpression hyphen(R"((\p{L})-$)", QRegularExpression::UseUnicodePropertiesOption);
    QStringList out;
    QString current;
    auto flush = [&] {
        const QString p = current.simplified();
        if (!p.isEmpty())
            out << p;
        current.clear();
    };
    const QStringList lines = QString(text).replace("\r\n", "\n").replace('\r', '\n').split('\n');
    for (int i = 0; i < lines.size(); ++i) {
        const QString line = lines.at(i).trimmed();
        if (line.isEmpty()) {
            flush();
            continue;
        }
        if (current.isEmpty())
            current = line;
        else if (hyphen.match(current).hasMatch()) {
            current.chop(1);    // a word broken at the line's end
            current += line;
        } else {
            current += ' ' + line;
        }
        // A sentence's end, then an indented line or one starting a new
        // sentence, is a paragraph's end in text without blank lines.
        const QString next = i + 1 < lines.size() ? lines.at(i + 1) : QString();
        if (ends.match(line).hasMatch() && (next.startsWith("  ") || next.startsWith('\t')))
            flush();
    }
    flush();
    return out;
}

bool isBook(const QString &path) {
    const QString s = suffix(path);
    return s == "epub" || s == "pdf" || s == "txt";
}

Epub::Outline outline(const QString &path, QString *error) {
    error->clear();
    const QString s = suffix(path);
    if (s == "epub")
        return Epub::outline(path, error);
    Epub::Outline out{QFileInfo(path).completeBaseName(), {}, {}};
    // An audiobook's subtitles, read as its book.
    if (s == "srt") {
        for (const auto &c : Audiobooks::srtBook(path, error))
            out.chapters << c.first;
        return error->isEmpty() ? out : Epub::Outline{};
    }
    if (s == "pdf") {
        Pdf pdf;
        if (!pdf.open(path, error))
            return {};
        const QString title = pdf.doc.metaData(QPdfDocument::MetaDataField::Title).toString().simplified();
        if (!title.isEmpty())
            out.title = title;
        out.author = pdf.doc.metaData(QPdfDocument::MetaDataField::Author).toString().simplified();
        const QHash<int, QString> titles = pdf.titles();
        for (int page = 0; page < pdf.doc.pageCount(); ++page)
            out.chapters << (titles.contains(page) ? titles.value(page) : QObject::tr("Page %1").arg(page + 1));
        return out;
    }
    const QString text = readText(path, error);
    if (!error->isEmpty())
        return {};
    const auto chapters = textChapters(text);
    for (int i = 0; i < chapters.size(); ++i)
        out.chapters << (chapters.at(i).first.isEmpty() ? QObject::tr("Part %1").arg(i + 1) : chapters.at(i).first);
    if (out.chapters.isEmpty())
        *error = QObject::tr("That book has no text");
    return out;
}

Epub::Chapter chapter(const QString &path, int index, QString *error) {
    error->clear();
    const QString s = suffix(path);
    if (s == "epub")
        return Epub::chapter(path, index, error);
    Epub::Chapter out;
    out.index = index;
    if (s == "pdf") {
        Pdf pdf;
        if (!pdf.open(path, error))
            return {};
        if (index < 0 || index >= pdf.doc.pageCount()) {
            *error = QObject::tr("No such chapter");
            return {};
        }
        out.blocks = paragraphsOf(pdf.doc.getAllText(index).text());
    } else if (s == "srt") {
        const auto chapters = Audiobooks::srtBook(path, error);
        if (!error->isEmpty())
            return {};
        if (index < 0 || index >= chapters.size()) {
            *error = QObject::tr("No such chapter");
            return {};
        }
        out.blocks = chapters.at(index).second;
        out.title = chapters.at(index).first;
        return out;
    } else {
        const auto chapters = textChapters(readText(path, error));
        if (!error->isEmpty())
            return {};
        if (index < 0 || index >= chapters.size()) {
            *error = QObject::tr("No such chapter");
            return {};
        }
        out.blocks = chapters.at(index).second;
    }
    out.title = out.blocks.isEmpty() ? QObject::tr("Chapter %1").arg(index + 1) : out.blocks.first().left(80);
    return out;
}

} // namespace BookFormats
