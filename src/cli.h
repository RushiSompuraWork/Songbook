#pragma once

#include <QStringList>
#include <QTextStream>

// Songbook from a terminal, for the user or an agent, with no window:
//   songbook liked | books | imports | now   what the store holds
//   songbook search <words>                   the user's music, by the search rules
//   songbook play-pause | next | previous     the running Songbook, over the media bus
//   songbook radio list | add <url> [name]    the user's own stations file
// Each takes --json; exits 0, or 1 with the reason on stderr.
namespace Cli {

// Whether these arguments are a command (and not a folder to open).
bool isCommand(const QStringList &args);
// Runs one; `storePath` is the database, `musicRoot` the music folder.
int run(const QStringList &args, const QString &storePath, const QString &musicRoot, QTextStream &out, QTextStream &err,
        const QString &stationsFile = QString());

} // namespace Cli
