#include "epub.h"

#include <QDir>
#include <QDomDocument>
#include <QFileInfo>
#include <QHash>
#include <QRegularExpression>
#include <QSet>
#include <QUrl>

#include <zip.h>

#include <memory>

namespace Epub {

namespace {

constexpr qint64 mostEntries = 5000;
constexpr qint64 mostTotal = 80 * 1024 * 1024;    // all its parts, unpacked
constexpr qint64 mostDocument = 6 * 1024 * 1024;  // one part
constexpr int mostBlock = 20000;                  // one paragraph

struct Closer {
    void operator()(zip_t *z) const { zip_discard(z); }
};
using Zip = std::unique_ptr<zip_t, Closer>;

Zip openZip(const QString &path, QString *error) {
    int code = 0;
    Zip zip(zip_open(QFile::encodeName(path).constData(), ZIP_RDONLY, &code));
    if (!zip) {
        *error = QObject::tr("That file is not a readable EPUB");
        return {};
    }
    const zip_int64_t n = zip_get_num_entries(zip.get(), 0);
    qint64 total = 0;
    for (zip_int64_t i = 0; i < n && i <= mostEntries; ++i) {
        zip_stat_t st;
        if (zip_stat_index(zip.get(), zip_uint64_t(i), 0, &st) == 0 && (st.valid & ZIP_STAT_SIZE))
            total += qint64(std::min(st.size, zip_uint64_t(mostTotal) + 1));
    }
    if (n > mostEntries || total > mostTotal) {
        *error = QObject::tr("That EPUB is too large to open safely");
        return {};
    }
    return zip;
}

// posixpath.normpath for a path inside the book.
QString normalized(const QString &path) {
    const QString clean = QDir::cleanPath(path);
    return clean == "." ? QString() : clean;
}

QByteArray readPart(zip_t *zip, const QString &name, QString *error) {
    if (name.startsWith('/') || normalized(name).startsWith("..")) {
        *error = QObject::tr("The EPUB points outside itself");
        return {};
    }
    QString wanted = normalized(name);
    while (wanted.startsWith('/'))
        wanted.remove(0, 1);
    // As named, then without regard to case (some books differ only in that),
    // then with %20 and the like decoded.
    zip_int64_t index = zip_name_locate(zip, wanted.toUtf8().constData(), 0);
    if (index < 0)
        index = zip_name_locate(zip, wanted.toUtf8().constData(), ZIP_FL_NOCASE);
    if (index < 0) {
        const QString decoded = QUrl::fromPercentEncoding(wanted.toUtf8());
        index = zip_name_locate(zip, decoded.toUtf8().constData(), ZIP_FL_NOCASE);
    }
    if (index < 0) {
        *error = QObject::tr("The EPUB is missing a part it names");
        return {};
    }
    zip_stat_t st;
    if (zip_stat_index(zip, zip_uint64_t(index), 0, &st) != 0 || !(st.valid & ZIP_STAT_SIZE) || st.size > zip_uint64_t(mostDocument)) {
        *error = QObject::tr("A part of that EPUB is too large");
        return {};
    }
    zip_file_t *file = zip_fopen_index(zip, zip_uint64_t(index), 0);
    if (!file) {
        *error = QObject::tr("The EPUB is missing a part it names");
        return {};
    }
    QByteArray data(qsizetype(st.size), Qt::Uninitialized);
    const zip_int64_t got = zip_fread(file, data.data(), st.size);
    zip_fclose(file);
    if (got < 0) {
        *error = QObject::tr("That file is not a readable EPUB");
        return {};
    }
    data.resize(qsizetype(got));
    return data;
}

// The elements of a document, in document order, by local name.
void walk(const QDomNode &node, const std::function<void(const QDomElement &)> &visit, int depth = 0) {
    // No real book nests this deep; a made one could run out of stack.
    if (depth > 500)
        return;
    for (QDomNode n = node.firstChild(); !n.isNull(); n = n.nextSibling()) {
        if (n.isElement()) {
            visit(n.toElement());
            walk(n, visit, depth + 1);
        }
    }
}

QString localName(const QDomElement &e) {
    return e.localName().isEmpty() ? e.tagName().section(':', -1) : e.localName();
}

// ElementTree's el.text: the text before the element's first child.
QString leadingText(const QDomElement &e) {
    QString out;
    for (QDomNode n = e.firstChild(); !n.isNull() && !n.isElement(); n = n.nextSibling())
        if (n.isText() || n.isCDATASection())
            out += n.nodeValue();
    return out;
}

bool parse(const QByteArray &data, QDomDocument *doc) {
    return bool(doc->setContent(data, QDomDocument::ParseOption::UseNamespaceProcessing));
}

QString unescapeHtml(const QString &s) {
    QString t = s;
    t.replace("&lt;", "<").replace("&gt;", ">").replace("&quot;", "\"").replace("&#39;", "'").replace("&amp;", "&");
    return t;
}

struct Package {
    QString opfDir, title, author, navHref, ncxHref, coverHref;
    QStringList spine;
};

bool readPackage(zip_t *zip, Package *p, QString *error) {
    QDomDocument container;
    if (!parse(readPart(zip, "META-INF/container.xml", error), &container)) {
        if (error->isEmpty())
            *error = QObject::tr("That EPUB has no package document");
        return false;
    }
    QString opf;
    walk(container, [&](const QDomElement &e) {
        if (opf.isEmpty() && localName(e) == "rootfile" && !e.attribute("full-path").isEmpty())
            opf = e.attribute("full-path");
    });
    if (opf.isEmpty()) {
        *error = QObject::tr("That EPUB has no package document");
        return false;
    }
    QDomDocument package;
    if (!parse(readPart(zip, opf, error), &package)) {
        if (error->isEmpty())
            *error = QObject::tr("That EPUB has no package document");
        return false;
    }
    p->opfDir = QFileInfo(opf).path() == "." ? QString() : QFileInfo(opf).path();
    struct Item { QString href, type, properties; };
    QHash<QString, Item> manifest;
    QStringList order, ids;
    QString spineToc, coverId;
    walk(package, [&](const QDomElement &e) {
        const QString tag = localName(e);
        if (tag == "title" && p->title.isEmpty() && !leadingText(e).trimmed().isEmpty())
            p->title = leadingText(e).trimmed();
        else if (tag == "creator" && p->author.isEmpty() && !leadingText(e).trimmed().isEmpty())
            p->author = leadingText(e).trimmed();
        else if (tag == "item" && !e.attribute("id").isEmpty()) {
            if (!manifest.contains(e.attribute("id")))
                ids << e.attribute("id");
            manifest.insert(e.attribute("id"), {e.attribute("href"), e.attribute("media-type"), e.attribute("properties")});
        } else if (tag == "itemref" && !e.attribute("idref").isEmpty())
            order << e.attribute("idref");
        else if (tag == "spine" && !e.attribute("toc").isEmpty())
            spineToc = e.attribute("toc");
        else if (tag == "meta" && e.attribute("name") == "cover" && !e.attribute("content").isEmpty())
            coverId = e.attribute("content");
    });
    auto resolve = [&](const QString &href) {
        return normalized(p->opfDir.isEmpty() ? unescapeHtml(href) : p->opfDir + '/' + unescapeHtml(href));
    };
    for (const QString &id : order)
        if (manifest.contains(id) && !manifest.value(id).href.isEmpty())
            p->spine << resolve(manifest.value(id).href);
    if (p->spine.isEmpty()) {
        *error = QObject::tr("That EPUB has no readable chapters");
        return false;
    }
    for (const QString &id : ids) {
        if (p->navHref.isEmpty() && manifest.value(id).properties.split(' ', Qt::SkipEmptyParts).contains("nav"))
            p->navHref = resolve(manifest.value(id).href);
    }
    // The cover: marked as such (EPUB 3), named in a meta (EPUB 2), or an
    // image called cover.
    for (const QString &id : ids)
        if (p->coverHref.isEmpty() && manifest.value(id).properties.split(' ', Qt::SkipEmptyParts).contains("cover-image"))
            p->coverHref = resolve(manifest.value(id).href);
    if (p->coverHref.isEmpty() && manifest.contains(coverId) && manifest.value(coverId).type.startsWith("image/"))
        p->coverHref = resolve(manifest.value(coverId).href);
    for (const QString &id : ids)
        if (p->coverHref.isEmpty() && manifest.value(id).type.startsWith("image/")
            && (id.contains("cover", Qt::CaseInsensitive) || manifest.value(id).href.contains("cover", Qt::CaseInsensitive)))
            p->coverHref = resolve(manifest.value(id).href);
    if (!spineToc.isEmpty() && manifest.contains(spineToc)) {
        p->ncxHref = resolve(manifest.value(spineToc).href);
    } else {
        for (const QString &id : ids)
            if (p->ncxHref.isEmpty() && manifest.value(id).type == "application/x-dtbncx+xml")
                p->ncxHref = resolve(manifest.value(id).href);
    }
    return true;
}

QList<QPair<QString, QString>> tocEntries(zip_t *zip, const Package &p) {
    QList<QPair<QString, QString>> entries;
    QString base = p.opfDir;
    for (const auto &[href, isNcx] : {qMakePair(p.navHref, false), qMakePair(p.ncxHref, true)}) {
        if (!entries.isEmpty() || href.isEmpty())
            continue;
        QString error;
        QDomDocument doc;
        if (!parse(readPart(zip, href, &error), &doc))
            continue;
        base = QFileInfo(href).path() == "." ? QString() : QFileInfo(href).path();
        walk(doc, [&](const QDomElement &e) {
            if (isNcx && localName(e) == "navPoint") {
                QDomElement label, content;
                walk(e, [&](const QDomElement &x) {
                    if (label.isNull() && localName(x) == "text")
                        label = x;
                    if (content.isNull() && localName(x) == "content")
                        content = x;
                });
                if (!label.isNull() && !content.isNull() && !content.attribute("src").isEmpty() && !leadingText(label).trimmed().isEmpty())
                    entries.append({leadingText(label).trimmed(), content.attribute("src")});
            } else if (!isNcx && localName(e) == "a" && !e.attribute("href").isEmpty()) {
                const QString text = e.text().simplified();
                if (!text.isEmpty())
                    entries.append({text, e.attribute("href")});
            }
        });
    }
    QList<QPair<QString, QString>> out;
    for (const auto &[text, href] : entries) {
        const QString path = unescapeHtml(href).section('#', 0, 0);
        if (!path.isEmpty())
            out.append({text.left(120), normalized(base.isEmpty() ? path : base + '/' + path)});
    }
    return out;
}

QString decodeEntities(const QString &s) {
    static const QHash<QString, QString> named{
        {"amp", "&"}, {"lt", "<"}, {"gt", ">"}, {"quot", "\""}, {"apos", "'"}, {"nbsp", QString(QChar(0xA0))},
        {"mdash", QString(QChar(0x2014))}, {"ndash", QString(QChar(0x2013))}, {"hellip", QString(QChar(0x2026))},
        {"lsquo", QString(QChar(0x2018))}, {"rsquo", QString(QChar(0x2019))}, {"ldquo", QString(QChar(0x201C))},
        {"rdquo", QString(QChar(0x201D))}, {"copy", QString(QChar(0xA9))}, {"reg", QString(QChar(0xAE))},
        {"trade", QString(QChar(0x2122))}, {"shy", QString(QChar(0xAD))}, {"times", QString(QChar(0xD7))},
        {"eacute", QString(QChar(0xE9))}, {"egrave", QString(QChar(0xE8))}, {"agrave", QString(QChar(0xE0))},
        {"ouml", QString(QChar(0xF6))}, {"uuml", QString(QChar(0xFC))}, {"auml", QString(QChar(0xE4))},
        {"szlig", QString(QChar(0xDF))}, {"laquo", QString(QChar(0xAB))}, {"raquo", QString(QChar(0xBB))},
        {"bull", QString(QChar(0x2022))}, {"middot", QString(QChar(0xB7))}, {"deg", QString(QChar(0xB0))}};
    static const QRegularExpression ref(R"(&(#[0-9]{1,7}|#[xX][0-9a-fA-F]{1,6}|[A-Za-z][A-Za-z0-9]{1,31});?)");
    QString out;
    qsizetype last = 0;
    for (auto it = ref.globalMatch(s); it.hasNext();) {
        const auto m = it.next();
        out += s.mid(last, m.capturedStart() - last);
        last = m.capturedEnd();
        const QString body = m.captured(1);
        if (body.startsWith('#')) {
            bool ok = false;
            const uint code = body.startsWith("#x") || body.startsWith("#X") ? body.mid(2).toUInt(&ok, 16) : body.mid(1).toUInt(&ok);
            if (ok && code > 0 && code <= 0x10FFFF)
                out += QString::fromUcs4(reinterpret_cast<const char32_t *>(&code), 1);
            else
                out += m.captured(0);
        } else if (named.contains(body)) {
            out += named.value(body);
        } else {
            out += m.captured(0);
        }
    }
    out += s.mid(last);
    return out;
}

} // namespace

QStringList blocksOf(const QString &html) {
    static const QSet<QString> blockTags{"p", "div", "h1", "h2", "h3", "h4", "h5", "h6", "li", "blockquote", "br",
                                         "tr", "figcaption", "section", "article", "pre", "hr"};
    static const QRegularExpression control(R"([\x{00}-\x{08}\x{0b}-\x{1f}\x{7f}\x{200b}-\x{200f}\x{2028}\x{2029}\x{feff}])");
    static const QRegularExpression space("[ \\t\\r\\n]+");
    QStringList blocks;
    QString buffer;
    auto flush = [&] {
        QString text = decodeEntities(buffer);
        text.replace(control, " ").replace(space, " ");
        text = text.trimmed();
        buffer.clear();
        if (!text.isEmpty())
            blocks << text.left(mostBlock);
    };
    qsizetype i = 0;
    const qsizetype n = html.size();
    while (i < n) {
        if (html[i] != '<') {
            const qsizetype next = html.indexOf('<', i);
            buffer += html.mid(i, next < 0 ? n - i : next - i);
            i = next < 0 ? n : next;
            continue;
        }
        if (html.mid(i, 4) == "<!--") {
            const qsizetype end = html.indexOf("-->", i + 4);
            i = end < 0 ? n : end + 3;
            continue;
        }
        if (html.mid(i, 2) == "<?" || html.mid(i, 2) == "<!") {
            const qsizetype end = html.indexOf('>', i);
            i = end < 0 ? n : end + 1;
            continue;
        }
        const qsizetype end = html.indexOf('>', i);
        if (end < 0) {
            buffer += html.mid(i);
            break;
        }
        const QString inside = html.mid(i + 1, end - i - 1);
        i = end + 1;
        const bool closing = inside.startsWith('/');
        const QString name = (closing ? inside.mid(1) : inside).section(QRegularExpression(R"([\s/])"), 0, 0).toLower();
        if (name.isEmpty() || !(name[0].isLetter())) {
            buffer += '<' + inside + '>';    // not a tag: text, as an HTML parser keeps it
            continue;
        }
        if (!closing && (name == "script" || name == "style")) {
            // Their insides are never text; skipped to their own end tag.
            const QRegularExpression close("</" + name + R"(\s*>)", QRegularExpression::CaseInsensitiveOption);
            const auto m = close.match(html, i);
            i = m.hasMatch() ? m.capturedEnd() : n;
            continue;
        }
        if (blockTags.contains(name))
            flush();
    }
    flush();
    return blocks;
}

QByteArray cover(const QString &path) {
    QString error;
    Zip zip = openZip(path, &error);
    if (!zip)
        return {};
    Package p;
    if (!readPackage(zip.get(), &p, &error) || p.coverHref.isEmpty())
        return {};
    return readPart(zip.get(), p.coverHref, &error);
}

Outline outline(const QString &path, QString *error) {
    error->clear();
    Zip zip = openZip(path, error);
    Package p;
    if (!zip || !readPackage(zip.get(), &p, error))
        return {};
    const QList<QPair<QString, QString>> toc = tocEntries(zip.get(), p);
    QHash<QString, QString> byHref;
    for (const auto &[text, href] : toc)
        if (!byHref.contains(href))
            byHref.insert(href, text);
    Outline out{p.title.isEmpty() ? QFileInfo(path).completeBaseName() : p.title, p.author, {}};
    for (int i = 0; i < p.spine.size(); ++i)
        out.chapters << (byHref.value(p.spine.at(i)).isEmpty() ? QObject::tr("Chapter %1").arg(i + 1) : byHref.value(p.spine.at(i)));
    return out;
}

Chapter chapter(const QString &path, int index, QString *error) {
    error->clear();
    Zip zip = openZip(path, error);
    Package p;
    if (!zip || !readPackage(zip.get(), &p, error))
        return {};
    if (index < 0 || index >= p.spine.size()) {
        *error = QObject::tr("No such chapter");
        return {};
    }
    const QByteArray data = readPart(zip.get(), p.spine.at(index), error);
    if (!error->isEmpty())
        return {};
    Chapter out{index, {}, blocksOf(QString::fromUtf8(data))};
    out.title = out.blocks.isEmpty() || out.blocks.first().left(80).isEmpty() ? QObject::tr("Chapter %1").arg(index + 1)
                                                                              : out.blocks.first().left(80);
    return out;
}

} // namespace Epub
