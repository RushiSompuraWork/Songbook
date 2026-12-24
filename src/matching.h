#pragma once

#include <QSet>
#include <QStringList>
#include <QVariantList>
#include <QVariantMap>

// Matching an imported song to one of the user's files or to a YouTube result: the
// Python Songbook's rules (engine/store/matching.py, tuned on real
// libraries), ported answer for answer (tests/fixtures/import_cases.json),
// with one fix: an Indic script's vowel signs are part of its words.
//
// A song is a map: title, and maybe artist, album, duration (seconds).
namespace Matching {

// A text's words, as matched: letters of any script, without case, Latin
// accents, what stands in brackets, "feat. …" and filler words.
QStringList words(const QString &text);
// An upload of another kind (live, a cover, a remix…) when the song isn't.
bool passedOver(const QString &title, const QString &wanted);

struct Local {
    QString contentId;
    QSet<QString> words;
    double duration = 0;    // seconds; 0 when not known
};
// The user's file for this song, or an empty string: every word of the title, and
// the length within 3 s when both are known, else the artist's words too.
QString matchLocal(const QVariantMap &song, const QList<Local> &local);

// How well a search result (id, title, artist, duration) is this song, 0 to 1.
double score(const QVariantMap &song, const QVariantMap &result);

struct Verdict {
    QString status;    // found, unsure or none
    QString id;
    QStringList others;
};
Verdict judge(const QVariantMap &song, const QVariantList &results);

// The search text for a song: "artist title", brackets out, at most 200.
QString query(const QVariantMap &song);

} // namespace Matching
