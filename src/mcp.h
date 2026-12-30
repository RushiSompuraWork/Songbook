#pragma once

#include <QJsonObject>
#include <QString>

#include <functional>

// `songbook mcp`: Songbook as an MCP server on standard input and output, for
// an assistant. It looks things up in the user's own library and passes the
// rest to the running Songbook. Nothing works unless "AI control" is on.
namespace Mcp {

struct Context {
    QString storePath, musicRoot;
    std::function<bool()> allowed;
    // Sends a request to the running Songbook; its answer ({"ok", "said"}).
    std::function<QJsonObject(const QJsonObject &)> ask;
};

// The reply to one message; empty for a notification, which gets none.
QJsonObject answer(const QJsonObject &message, const Context &context);
// Asks the Songbook listening on this socket.
QJsonObject askSongbook(const QString &instance, const QJsonObject &request);
int run(const Context &context);

} // namespace Mcp
