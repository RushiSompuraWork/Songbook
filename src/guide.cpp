#include "guide.h"

#include <QFile>
#include <QRegularExpression>

namespace {

QString read(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.readAll()) : QString();
}

// A link is its words: there is nowhere for it to go inside the app.
QString unlinked(QString text) {
    static const QRegularExpression link("\\[([^\\]]*)\\]\\([^)]*\\)");
    return text.replace(link, "\\1");
}

QString cell(QString text) {
    return text.trimmed().remove("**").remove('`');
}

QVariantList blocks(const QString &markdown) {
    QVariantList out;
    QStringList words;
    const auto flush = [&] {
        const QString text = words.join('\n').trimmed();
        words.clear();
        if (!text.isEmpty())
            out << QVariantMap{{"t", unlinked(text)}};
    };
    const QStringList lines = markdown.split('\n');
    for (qsizetype i = 0; i < lines.size(); ++i) {
        if (!lines[i].startsWith('|')) {
            if (lines[i].trimmed().isEmpty())
                flush();
            else
                words << lines[i];
            continue;
        }
        flush();
        // "To | Do this" and "What | Key" are shown the key first, as All keys is.
        const QStringList head = lines[i].split('|', Qt::SkipEmptyParts);
        const QString second = head.value(1).trimmed();
        const bool turned = second == "Do this" || second == "Key";
        for (i += 2; i < lines.size() && lines[i].startsWith('|'); ++i) {
            const QStringList row = lines[i].split('|', Qt::SkipEmptyParts);
            out << QVariantMap{{"k", cell(row.value(turned ? 1 : 0))}, {"a", cell(row.value(turned ? 0 : 1))}};
        }
        --i;
    }
    flush();
    return out;
}

QVariantMap topic(const QString &name, const QString &addon, const QString &body) {
    QString text = name;
    const QVariantList parts = blocks(body);
    for (const QVariant &part : parts) {
        const QVariantMap block = part.toMap();
        text += '\n' + (block.contains("t") ? cell(block.value("t").toString())
                                            : block.value("a").toString() + " · " + block.value("k").toString());
    }
    return {{"name", name}, {"addon", addon}, {"text", text}, {"blocks", parts}};
}

}

QVariantList guide::topics() {
    QVariantList out;
    const QStringList sections = read(":/guide/guide.md").split("\n## ");
    for (qsizetype i = 1; i < sections.size(); ++i) {
        const QString name = sections[i].section('\n', 0, 0).trimmed();
        if (name.startsWith("I want to"))    // the list of topics does this
            continue;
        out << topic(name, {}, sections[i].section('\n', 1));
    }
    // An add-on's file is there only when the add-on is published.
    const std::pair<const char *, const char *> addons[] = {
        {"ai", "ai-control"}};
    for (const auto &[id, file] : addons) {
        const QString all = read(QString(":/guide/%1.md").arg(file));
        if (!all.isEmpty())
            out << topic(all.section('\n', 0, 0).remove("# ").section(" (", 0, 0).trimmed(), id, all.section('\n', 1));
    }
    return out;
}
