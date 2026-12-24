#pragma once

#include <QHostAddress>
#include <QNetworkReply>

#include <functional>

// What comes from the network isn't trusted: not how much of it there is,
// nor where it sends us.
namespace NetGuard {

// A reply is held in memory whole: cut off past `bytes`.
inline void cap(QNetworkReply *reply, qint64 bytes = 32 * 1024 * 1024) {
    reply->setReadBufferSize(0);
    QObject::connect(reply, &QNetworkReply::downloadProgress, reply, [reply, bytes](qint64 got, qint64) {
        if (got > bytes)
            reply->abort();
    });
}

// Says whether `url` leads to the public internet: every address its name
// has must be public (not this computer, not the home network).
void whenPublic(const QUrl &url, QObject *context, std::function<void(bool)> done);

}
