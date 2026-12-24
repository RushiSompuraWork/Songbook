#include "radiofile.h"

#include <QUrl>

#include <QSet>

#include <QRegularExpression>

namespace RadioFile {

namespace {

// A TOML basic string's escapes: \" \\ \n \t \uXXXX.
QString unescape(const QString &s) {
    QString out;
    for (qsizetype i = 0; i < s.size(); ++i) {
        if (s[i] != '\\' || i + 1 >= s.size()) {
            out += s[i];
            continue;
        }
        const QChar c = s[++i];
        if (c == 'n')
            out += '\n';
        else if (c == 't')
            out += '\t';
        else if (c == 'u' && i + 4 < s.size()) {
            out += QChar(s.mid(i + 1, 4).toUShort(nullptr, 16));
            i += 4;
        } else
            out += c;
    }
    return out;
}

QString escape(const QString &s) {
    QString out = s;
    return out.replace('\\', "\\\\").replace('"', "\\\"").replace('\n', ' ');
}

// One value: "text", 'text', a number, true/false, or a list of those.
bool value(const QString &raw, QVariant *out) {
    const QString v = raw.trimmed();
    // Ordinary literals, not raw ones: the catalog test reads the sources and
    // would lose its way at a quote inside a raw string.
    static const QRegularExpression basic("^\"((?:[^\"\\\\]|\\\\.)*)\"$");
    static const QRegularExpression literal("^'([^']*)'$");
    if (const auto m = basic.match(v); m.hasMatch()) {
        *out = unescape(m.captured(1));
        return true;
    }
    if (const auto m = literal.match(v); m.hasMatch()) {
        *out = m.captured(1);
        return true;
    }
    if (v == "true" || v == "false") {
        *out = v == "true";
        return true;
    }
    bool number = false;
    const double d = v.toDouble(&number);
    if (number) {
        *out = d;
        return true;
    }
    if (v.startsWith('[') && v.endsWith(']')) {
        QVariantList items;
        static const QRegularExpression item("\"((?:[^\"\\\\]|\\\\.)*)\"|'([^']*)'|([^,\\s]+)");
        const QString inside = v.mid(1, v.size() - 2);
        for (auto it = item.globalMatch(inside); it.hasNext();) {
            const auto m = it.next();
            if (m.capturedStart(1) >= 0)
                items << unescape(m.captured(1));
            else if (m.capturedStart(2) >= 0)
                items << m.captured(2);
            else
                items << m.captured(3);
        }
        *out = items;
        return true;
    }
    return false;
}

// A line without its comment: a # outside quotes starts one.
QString uncommented(const QString &line) {
    QChar quote;
    for (qsizetype i = 0; i < line.size(); ++i) {
        const QChar c = line[i];
        if (!quote.isNull()) {
            if (c == '\\' && quote == '"')
                ++i;
            else if (c == quote)
                quote = QChar();
        } else if (c == '"' || c == '\'') {
            quote = c;
        } else if (c == '#') {
            return line.left(i);
        }
    }
    return line;
}

} // namespace

QList<Entry> parse(const QString &text, QStringList *problems) {
    QList<Entry> out;
    const QStringList lines = text.split('\n');
    static const QRegularExpression table(R"(^\[\[\s*([A-Za-z_]+)\s*\]\]$)");
    static const QRegularExpression pair(R"(^([A-Za-z0-9_-]+)\s*=\s*(.*)$)");
    bool inUnknown = false;
    for (int n = 0; n < lines.size(); ++n) {
        const QString line = uncommented(lines.at(n)).trimmed();
        if (line.isEmpty())
            continue;
        if (const auto m = table.match(line); m.hasMatch()) {
            const QString kind = m.captured(1);
            if (kind == "station" || kind == "source") {
                out.append({kind, {}, n, n});
                inUnknown = false;
            } else {
                problems->append(QObject::tr("line %1: [[%2]] isn't something Songbook knows; use [[station]] or [[source]]")
                                     .arg(n + 1).arg(kind));
                inUnknown = true;
            }
            continue;
        }
        if (line.startsWith('[')) {
            problems->append(QObject::tr("line %1: %2 isn't something Songbook knows; use [[station]] or [[source]]")
                                 .arg(n + 1).arg(line));
            inUnknown = true;
            continue;
        }
        if (inUnknown)
            continue;
        const auto m = pair.match(line);
        QVariant v;
        if (!m.hasMatch() || !value(m.captured(2), &v)) {
            problems->append(QObject::tr("line %1: can't read “%2”").arg(n + 1).arg(line.left(80)));
            continue;
        }
        if (out.isEmpty()) {
            problems->append(QObject::tr("line %1: put it under a [[station]] or [[source]] line").arg(n + 1));
            continue;
        }
        out.last().fields.insert(m.captured(1), v);
        out.last().lastLine = n;
    }
    // A station or source needs its address.
    QList<Entry> kept;
    for (const Entry &e : out) {
        const QString url = e.fields.value("url").toString();
        if (!url.startsWith("http://") && !url.startsWith("https://")) {
            problems->append(QObject::tr("line %1: this %2 needs a url starting with http:// or https://")
                                 .arg(e.firstLine + 1).arg(e.kind));
            continue;
        }
        kept << e;
    }
    return kept;
}

QString starter() {
    return QStringLiteral(
        "# Your radio stations for Songbook. Add one like this:\n"
        "#\n"
        "# [[station]]\n"
        "# name = \"Jazz FM\"\n"
        "# url = \"https://jazz.example.com/stream\"   # a stream, or an .m3u or .pls link\n"
        "# tags = [\"jazz\"]                           # optional\n"
        "# country = \"IN\"                            # optional\n"
        "#\n"
        "# Or a whole list of stations, from cliamp's JSON or an M3U, PLS or XSPF link:\n"
        "#\n"
        "# [[source]]\n"
        "# name = \"Some network\"\n"
        "# url = \"https://example.com/stations.m3u\"\n");
}

QString withStation(const QString &text, const QString &name, const QString &url) {
    QString out = text.isEmpty() ? starter() : text;
    if (!out.endsWith('\n'))
        out += '\n';
    out += QString("\n[[station]]\nname = \"%1\"\nurl = \"%2\"\n").arg(escape(name), escape(url));
    return out;
}

QString withoutStation(const QString &text, const QString &url) {
    QStringList problems;
    QStringList lines = text.split('\n');
    const QList<Entry> entries = parse(text, &problems);
    // From the last, so earlier line numbers stay right.
    for (auto it = entries.crbegin(); it != entries.crend(); ++it) {
        if (it->kind != "station" || it->fields.value("url").toString() != url)
            continue;
        int last = it->lastLine;
        // The blank line after it goes too, so no gap is left.
        if (last + 1 < lines.size() && lines.at(last + 1).trimmed().isEmpty())
            ++last;
        lines.erase(lines.begin() + it->firstLine, lines.begin() + last + 1);
    }
    return lines.join('\n');
}

QString withStations(const QString &text, const QList<QPair<QString, QString>> &stations, int *added) {
    QStringList problems;
    QSet<QString> have;
    for (const Entry &e : parse(text, &problems))
        if (e.kind == "station")
            have << e.fields.value("url").toString();
    QString out = text;
    int count = 0;
    for (const auto &[name, url] : stations) {
        if (!(url.startsWith("http://") || url.startsWith("https://")) || have.contains(url))
            continue;
        have << url;
        out = withStation(out, name.trimmed().isEmpty() ? QUrl(url).host() : name.trimmed(), url);
        ++count;
    }
    if (added)
        *added = count;
    return out;
}

QString m3uOf(const QList<QPair<QString, QString>> &stations) {
    QString out = "#EXTM3U\n";
    for (const auto &[name, url] : stations)
        out += "#EXTINF:-1," + QString(name).replace('\n', ' ') + '\n' + url + '\n';
    return out;
}

} // namespace RadioFile
