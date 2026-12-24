#pragma once

#include <QByteArray>
#include <QString>
#include <QStringList>

// A small, careful EPUB reader: plain text only, nothing fetched, every book
// assumed hostile (sizes capped, paths kept inside the book). The Python
// Songbook's (engine/epub.py), answer for answer
// (tests/fixtures/epub_cases.json), so a reading place saved as chapter and
// paragraph lands on the same paragraph; and it opens what that one couldn't:
// a part named with %20 for a space.
namespace Epub {

struct Outline {
    QString title, author;
    QStringList chapters;    // a title for each chapter in reading order
};
struct Chapter {
    int index = 0;
    QString title;
    QStringList blocks;      // its paragraphs, as plain text
};

// An empty title and the reason in `error` when it can't be read.
Outline outline(const QString &path, QString *error);
Chapter chapter(const QString &path, int index, QString *error);

// The cover picture's bytes, or none; size-capped as every part is.
QByteArray cover(const QString &path);

// A chapter document's paragraphs: what the Python reader's _Plain gives.
QStringList blocksOf(const QString &html);

} // namespace Epub
