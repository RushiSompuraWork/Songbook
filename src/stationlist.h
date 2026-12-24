#pragma once

#include <QByteArray>
#include <QList>
#include <QString>

// A list of stations from the web, in whichever form it comes: cliamp's
// channel list ({"stations": [{name, stream, tracks, tracks_url, genre}]}),
// or a plain playlist of streams (M3U, PLS or XSPF).
namespace StationList {

struct Listed {
    QString name, url, genre;
    QString tracksUrl;    // a channel that is also a list of songs (cliamp's)
    int tracks = 0;
};

QList<Listed> parse(const QByteArray &data);

// A cliamp channel's songs: {tracks: [{title, artist, url}]}.
struct Track {
    QString title, artist, url;
};
QList<Track> tracks(const QByteArray &data);

} // namespace StationList
