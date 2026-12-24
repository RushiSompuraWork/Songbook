#pragma once

#include "epub.h"

#include <QString>

// The kinds of book the reader opens, behind one door: EPUB (reflowed, as
// the Python Songbook read it), PDF (its text, page by page, a page being a
// chapter, named from the PDF's outline where it has one) and plain text
// (chapters at its "Chapter …" headings, else in even parts).
namespace BookFormats {

bool isBook(const QString &path);
Epub::Outline outline(const QString &path, QString *error);
Epub::Chapter chapter(const QString &path, int index, QString *error);

// Plain text as paragraphs: blank lines end them; a line that ends a
// sentence and a line that starts like a new one do too.
QStringList paragraphsOf(const QString &text);

} // namespace BookFormats
