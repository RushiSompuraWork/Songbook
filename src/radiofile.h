#pragma once

#include <QPair>
#include <QString>
#include <QStringList>
#include <QVariantMap>

// The user's own radio file, radios.toml: the same shape as cliamp's, so a station
// copies from one to the other.
//
//   [[station]]
//   name = "Jazz FM"
//   url = "https://jazz.example.com/stream"    # a stream, or an .m3u/.pls link
//   tags = ["jazz"]
//   country = "FR"
//
//   [[source]]                                # a whole list of stations
//   name = "Some network"
//   url = "https://example.com/stations.m3u"  # cliamp JSON, M3U, PLS or XSPF
//
// Only what this needs of TOML is read: [[station]] and [[source]] blocks of
// key = "text" | number | true/false | ["text", …], and # comments. Adding or
// removing a station rewrites only its own block, so the user's comments and order
// stay as the user left them.
namespace RadioFile {

struct Entry {
    QString kind;          // station or source
    QVariantMap fields;    // name, url, tags, country…
    int firstLine = 0;     // where its block is, 0-based, for removing it
    int lastLine = 0;
};

// The entries in the text; a line it can't read is told in `problems`
// ("line 7: …"), and the entries around it still come through.
QList<Entry> parse(const QString &text, QStringList *problems);

// The text with a station added at the end; with one removed (by its url).
QString withStation(const QString &text, const QString &name, const QString &url);
QString withoutStation(const QString &text, const QString &url);

// The text with these stations (name, url) added, those it has already (by
// address) left out; how many were added.
QString withStations(const QString &text, const QList<QPair<QString, QString>> &stations, int *added);
// Stations (name, url) as an M3U playlist, for another player or to keep.
QString m3uOf(const QList<QPair<QString, QString>> &stations);

// What a new file starts with: a word on how to use it.
QString starter();

} // namespace RadioFile
