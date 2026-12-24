#include "matching.h"

#include <QRegularExpression>

#include <algorithm>
#include <cmath>

namespace Matching {

namespace {

const QSet<QString> stop{"the", "a", "an", "official", "video", "audio", "lyrics", "lyric", "hd", "hq", "4k", "mv",
                         "full", "song", "version", "remastered", "remaster", "visualizer", "topic", "feat", "ft",
                         "featuring", "with", "and", "x", "prod", "by", "music", "from", "of", "in", "on", "to",
                         "o", "e", "y"};
const QStringList passedOverWords{"live", "cover", "karaoke", "remix", "instrumental", "slowed", "reverb", "sped",
                                  "nightcore", "8d", "acoustic", "mashup", "reaction", "tutorial", "piano"};

// Python's \w: a letter or digit of any script, or _. Marks join them here,
// so an Indic word keeps its vowel signs.
const QString wordChar = QStringLiteral("[\\p{L}\\p{N}\\p{M}_]");

QStringList allWords(const QString &text) {
    static const QRegularExpression word(wordChar + "+", QRegularExpression::UseUnicodePropertiesOption);
    QStringList out;
    for (auto it = word.globalMatch(text); it.hasNext();)
        out << it.next().captured();
    return out;
}

// Accents go from Latin, Greek and Cyrillic letters (Café is Cafe); other
// scripts keep their marks, which are part of how their words are spelled.
QString withoutAccents(const QString &decomposed) {
    QString out;
    out.reserve(decomposed.size());
    QChar::Script base = QChar::Script_Unknown;
    for (const QChar c : decomposed) {
        const bool mark = c.category() == QChar::Mark_NonSpacing || c.category() == QChar::Mark_SpacingCombining
            || c.category() == QChar::Mark_Enclosing;
        if (!mark)
            base = c.script();
        else if (base == QChar::Script_Latin || base == QChar::Script_Greek || base == QChar::Script_Cyrillic
                 || base == QChar::Script_Common || base == QChar::Script_Unknown)
            continue;
        out += c;
    }
    return out;
}

QSet<QString> setOf(const QStringList &list) {
    return QSet<QString>(list.begin(), list.end());
}

double seconds(const QVariant &v) {
    const double d = v.toDouble();
    return std::isfinite(d) && d > 0 ? d : 0;
}

} // namespace

QStringList words(const QString &text) {
    QString t = withoutAccents(text.normalized(QString::NormalizationForm_KD).toCaseFolded());
    t.replace(QChar(0x00DF), "ss");    // Python's casefold makes ß "ss"; Qt's keeps it
    static const QRegularExpression brackets(R"([\(\[\{][^\)\]\}]*[\)\]\}])");
    static const QRegularExpression feat("(?<!" + wordChar + ")(feat|ft|featuring)(?!" + wordChar + ")\\.?.*$",
                                         QRegularExpression::UseUnicodePropertiesOption);
    t.replace(brackets, " ");
    // Python's . stops at a line's end; so does this, line by line.
    QStringList lines = t.split('\n');
    for (QString &line : lines)
        line.replace(feat, " ");
    QStringList out;
    for (const QString &w : allWords(lines.join('\n')))
        if (!stop.contains(w))
            out << w.normalized(QString::NormalizationForm_C);
    return out;
}

bool passedOver(const QString &title, const QString &wanted) {
    const QSet<QString> have = setOf(allWords(title.normalized(QString::NormalizationForm_KC).toCaseFolded()));
    const QSet<QString> want = setOf(allWords(wanted.normalized(QString::NormalizationForm_KC).toCaseFolded()));
    return std::any_of(passedOverWords.begin(), passedOverWords.end(),
                       [&](const QString &w) { return have.contains(w) && !want.contains(w); });
}

QString matchLocal(const QVariantMap &song, const QList<Local> &local) {
    const QSet<QString> title = setOf(words(song.value("title").toString()));
    if (title.isEmpty())
        return QString();
    const QSet<QString> artist = setOf(words(song.value("artist").toString()));
    const double duration = seconds(song.value("duration"));
    double bestGap = -1;
    QString best;
    for (const Local &row : local) {
        if (!row.words.contains(title))
            continue;
        double gap;
        if (duration > 0 && row.duration > 0) {
            gap = std::abs(duration - row.duration);
            if (gap > 3)
                continue;
        } else if (artist.isEmpty() || !artist.intersects(row.words)) {
            continue;
        } else {
            gap = 99;
        }
        if (bestGap < 0 || gap < bestGap) {
            bestGap = gap;
            best = row.contentId;
        }
    }
    return best;
}

double score(const QVariantMap &song, const QVariantMap &result) {
    const QSet<QString> title = setOf(words(song.value("title").toString()));
    const QSet<QString> artist = setOf(words(song.value("artist").toString()));
    const QSet<QString> got = setOf(words(result.value("title").toString())) | setOf(words(result.value("artist").toString()));
    if (title.isEmpty())
        return 0.0;
    double s = 0.6 * double((title & got).size()) / double(title.size())
        + (artist.isEmpty() ? 0.25 * 0.5 : 0.25 * double((artist & got).size()) / double(artist.size()));
    const double dur = seconds(song.value("duration")), rd = seconds(result.value("duration"));
    if (dur > 0 && rd > 0) {
        const double gap = std::abs(dur - rd);
        s += gap <= 3 ? 0.15 : gap <= 10 ? 0.09 : gap <= 15 ? 0.045 : gap > 30 ? -0.3 : 0;
    } else {
        s += 0.05;
    }
    if (passedOver(result.value("title").toString(),
                   song.value("title").toString() + ' ' + song.value("album").toString()))
        s -= 0.4;
    return s;
}

Verdict judge(const QVariantMap &song, const QVariantList &results) {
    if (results.isEmpty())
        return {"none", QString(), {}};
    QVariantList ranked = results;
    // Highest score first; equal scores keep their search order, as Python's sort does.
    std::stable_sort(ranked.begin(), ranked.end(), [&](const QVariant &a, const QVariant &b) {
        return score(song, a.toMap()) > score(song, b.toMap());
    });
    auto ids = [](const QVariantList &list, int from) {
        QStringList out;
        for (int i = from; i < std::min<int>(int(list.size()), from + 4); ++i)
            out << list.at(i).toMap().value("id").toString();
        return out;
    };
    const QVariantMap best = ranked.first().toMap();
    const double s = score(song, best);
    const QStringList others = ids(ranked, 1);
    if (s >= 0.7)
        return {"found", best.value("id").toString(), others};
    const QVariantMap first = results.first().toMap();
    const double dur = seconds(song.value("duration")), fd = seconds(first.value("duration"));
    if (dur > 0 && fd > 0 && std::abs(dur - fd) <= 3
        && !passedOver(first.value("title").toString(), song.value("title").toString()))
        return {"unsure", first.value("id").toString(), ids(results, 1)};
    if (s >= 0.5)
        return {"unsure", best.value("id").toString(), others};
    return {"none", QString(), others};
}

QString query(const QVariantMap &song) {
    static const QRegularExpression brackets(R"([\(\[\{][^\)\]\}]*[\)\]\}])");
    QString t = (song.value("artist").toString() + ' ' + song.value("title").toString()).replace(brackets, " ");
    return t.simplified().left(200);
}

} // namespace Matching
