#pragma once

#include <QByteArray>
#include <QString>
#include <QVariantList>
#include <QJsonArray>
#include <QJsonObject>
#include <QVariantMap>

// What a playlist file or pasted text holds, as plain lists: {title, songs:
// [{title, artist?, album?, duration? (seconds), id? (YouTube), link?}],
// left?}. The Python Songbook's readers (extensions/import/readers.py), for
// the everyday kinds: pasted lines and YouTube links, CSV exports (Exportify,
// TuneMyMusic, Takeout), M3U, PLS and XSPF. Its readers for Spotify, Apple
// Music and Deezer pages and data downloads aren't ported yet. Everything read
// is untrusted, and cut to the limits here.
namespace Readers {

constexpr int mostSongs = 5000;
constexpr int mostLists = 300;

QVariantMap readText(const QString &text);
// Every list the file holds; `error` says why there is none.
QVariantList readFile(const QByteArray &data, const QString &name, QString *error);

// A playlist's page on the web, read into a list (empty, with `error` why,
// when its page has changed). Spotify: its embed page (at most 100 songs;
// `kind` playlist, album or track). Apple Music: its page. Deezer: its
// public data's tracks. Bandcamp: an album's page. ListenBrainz: a playlist.
QVariantMap spotifyEmbed(const QString &page, const QString &kind, QString *error);
QVariantMap applePage(const QString &page, QString *error);
QVariantList deezerTracks(const QJsonArray &items);
QVariantMap bandcampPage(const QString &page, QString *error);
QVariantMap listenbrainzPlaylist(const QJsonObject &answer, QString *error);
// The list's title and songs: what a page reader gives, for an import.
QVariantMap makeList(const QString &title, const QVariantList &songs);

// Helpers, tested on their own.
QString plain(const QString &text, int most = 300);
double seconds(const QString &value, double unit = 1.0);    // 0: not a length
QString youtubeId(const QString &link);
QString stem(const QString &name);

} // namespace Readers
