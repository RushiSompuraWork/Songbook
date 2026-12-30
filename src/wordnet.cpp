#include "wordnet.h"

#include <QFile>
#include <QList>
#include <QStringList>

#include <algorithm>
#include <utility>

namespace WordNet {

namespace {

QByteArray read(const QString &path) {
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
}

// The line beginning with `start`.
QByteArray lineStarting(const QByteArray &all, const QByteArray &start) {
    qsizetype at = all.startsWith(start) ? 0 : all.indexOf('\n' + start);
    if (at < 0)
        return QByteArray();
    if (all.at(at) == '\n')
        ++at;
    const qsizetype end = all.indexOf('\n', at);
    return all.mid(at, end < 0 ? -1 : end - at).trimmed();
}

// "lemma pos count p_count pointers... senses tagged offset offset..."
QList<qint64> offsets(const QByteArray &index, const QByteArray &lemma) {
    const QList<QByteArray> f = lineStarting(index, lemma + ' ').split(' ');
    QList<qint64> out;
    if (f.size() < 4)
        return out;
    const int count = f.at(2).toInt();
    for (qsizetype i = f.size() - count; count > 0 && i >= 0 && i < f.size() && out.size() < 3; ++i)
        out << f.at(i).toLongLong();
    return out;
}

// How many meanings the word has as this part of speech.
int senseCount(const QByteArray &index, const QByteArray &lemma) {
    return lineStarting(index, lemma + ' ').split(' ').value(2).toInt();
}

// After the bar: the definition, then "examples" in quotes, with semicolons.
QVariantMap sense(QFile &data, qint64 offset) {
    if (!data.seek(offset))
        return {};
    const QString line = QString::fromUtf8(data.readLine(8192)).trimmed();
    const QString gloss = line.section('|', 1).trimmed();
    const qsizetype quote = gloss.indexOf('"');
    QString text = (quote < 0 ? gloss : gloss.left(quote)).trimmed();
    while (text.endsWith(';'))
        text.chop(1);
    const QString example = quote < 0 ? QString() : gloss.mid(quote + 1).section('"', 0, 0).trimmed();
    return text.isEmpty() ? QVariantMap() : QVariantMap{{"text", text.left(600)}, {"example", example.left(200)}};
}

}    // namespace

bool installed(const QString &dir) { return !dir.isEmpty() && QFile::exists(dir + "/data.noun") && QFile::exists(dir + "/index.noun"); }

QVariantMap lookUp(const QString &dir, const QString &word) {
    struct Part {
        const char *file, *name;
        QList<std::pair<const char *, const char *>> endings;    // as WordNet's morphy
    };
    static const QList<Part> parts{
        {"noun", "noun", {{"s", ""}, {"ses", "s"}, {"xes", "x"}, {"zes", "z"}, {"ches", "ch"}, {"shes", "sh"}, {"men", "man"}, {"ies", "y"}}},
        {"verb", "verb", {{"s", ""}, {"ies", "y"}, {"es", "e"}, {"es", ""}, {"ed", "e"}, {"ed", ""}, {"ing", "e"}, {"ing", ""}}},
        {"adj", "adjective", {{"er", ""}, {"est", ""}, {"er", "e"}, {"est", "e"}}},
        {"adv", "adverb", {}}};
    const QByteArray asked = QString(word).replace(' ', '_').toUtf8();
    if (asked.isEmpty() || !installed(dir))
        return {};
    // The part of speech with the most meanings first, as the likeliest one
    // ("good" the adjective, "run" the verb): no counts of use are kept here.
    QList<std::pair<int, QVariantMap>> found;
    for (const Part &part : parts) {
        const QByteArray index = read(dir + "/index." + part.file);
        // The word itself and its irregular form ("saw", "see"); only when
        // neither is known, the endings taken off.
        QList<QByteArray> forms{asked};
        const QList<QByteArray> irregular = lineStarting(read(dir + '/' + part.file + ".exc"), asked + ' ').split(' ');
        if (irregular.size() > 1)
            forms << irregular.at(1);
        bool known = false;
        for (const QByteArray &form : std::as_const(forms))
            known = known || !offsets(index, form).isEmpty();
        if (!known) {
            for (const auto &[from, to] : part.endings) {
                if (!asked.endsWith(from) || asked.size() <= qsizetype(qstrlen(from)) + 1)
                    continue;
                const QByteArray form = asked.chopped(qstrlen(from)) + to;
                if (!offsets(index, form).isEmpty()) {
                    forms = {form};
                    break;
                }
            }
        }
        QFile data(dir + "/data." + part.file);
        if (!data.open(QIODevice::ReadOnly))
            continue;
        for (const QByteArray &form : std::as_const(forms)) {
            QVariantList definitions;
            for (qint64 offset : offsets(index, form)) {
                const QVariantMap d = sense(data, offset);
                if (!d.isEmpty())
                    definitions << d;
            }
            if (definitions.isEmpty())
                continue;
            const QString base = form == asked ? QString() : " · " + QString::fromUtf8(form).replace('_', ' ');
            found.append({senseCount(index, form), {{"part", part.name + base}, {"definitions", definitions}}});
        }
    }
    std::stable_sort(found.begin(), found.end(), [](const auto &a, const auto &b) { return a.first > b.first; });
    QVariantList meanings;
    for (const auto &[count, meaning] : std::as_const(found))
        meanings << meaning;
    return meanings.isEmpty() ? QVariantMap() : QVariantMap{{"meanings", meanings}};
}

}    // namespace WordNet
