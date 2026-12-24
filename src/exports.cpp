#include "exports.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSaveFile>

namespace {

// Where a song is, for another player: a file's path, a YouTube song's
// page; nothing for what only Songbook can play (a station, a SoundCloud id).
QString whereOf(const QString &path) {
    if (path.startsWith('/'))
        return path;
    static const QRegularExpression yt("^yt:([-\\w]{6,20})$");
    if (const auto m = yt.match(path); m.hasMatch())
        return "https://www.youtube.com/watch?v=" + m.captured(1);
    return {};
}

QString csvCell(QString text) {
    // A cell starting = + - @ (or a tab) would run as a formula: kept as text.
    if (!text.isEmpty() && QString("=+-@\t\r").contains(text.at(0)))
        text.prepend('\'');
    return '"' + text.replace('"', "\"\"") + '"';
}

QString oneLine(QString text) {
    return text.replace(QRegularExpression("[\\r\\n]+"), " ").trimmed();
}

} // namespace

Exports::Exports(const QString &musicRoot, QObject *parent) : QObject(parent), m_folder(musicRoot + "/Exports") {}

QString Exports::write(const QString &name, const QVariantList &rows, const QString &format) {
    const bool csv = format == "csv";
    QStringList lines;
    if (csv)
        lines << "Title,Artist,Where";
    else
        lines << "#EXTM3U";
    int songs = 0;
    for (const QVariant &v : rows) {
        const QVariantMap row = v.toMap();
        if (row.value("kind").toString() != "song")
            continue;
        const QString where = whereOf(row.value("path").toString());
        if (where.isEmpty())
            continue;
        // "Artist - Title", as the lists name songs.
        const QString shown = oneLine(row.value("name").toString());
        const int dash = shown.indexOf(" - ");
        const QString title = dash > 0 ? shown.mid(dash + 3) : shown;
        const QString artist = dash > 0 ? shown.left(dash) : QString();
        if (csv)
            lines << csvCell(title) + ',' + csvCell(artist) + ',' + csvCell(where);
        else
            lines << "#EXTINF:-1," + shown << where;
        ++songs;
    }
    if (songs == 0)
        return {};

    // A name safe for a file, and never over one already there.
    QString base = oneLine(name).replace(QRegularExpression("[/\\\\:*?\"<>|\\x00-\\x1f]"), "-").left(80).trimmed();
    if (base.isEmpty() || base.startsWith('.'))
        base = "Songbook list";
    QDir().mkpath(m_folder);
    const QString suffix = csv ? ".csv" : ".m3u8";
    QString file = m_folder + '/' + base + suffix;
    for (int n = 2; QFileInfo::exists(file); ++n)
        file = m_folder + '/' + base + QString(" (%1)").arg(n) + suffix;
    QSaveFile out(file);
    if (!out.open(QIODevice::WriteOnly))
        return {};
    out.write((lines.join('\n') + '\n').toUtf8());
    return out.commit() ? file : QString();
}
