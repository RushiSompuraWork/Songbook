#pragma once

#include <QJsonObject>
#include <QString>

#include <functional>

class Player;
class Sleep;

// What an assistant may ask of the running Songbook when the user has switched
// "AI control" on: play, pause, skip, the sleep timer, what's playing. Songs
// can be added to Up next, a list or a tag. Nothing here deletes or downloads.
class Remote {
public:
    struct Parts {
        Player *player = nullptr;
        Sleep *sleep = nullptr;
        QString musicRoot;
        std::function<bool()> allowed;                       // the switch
        std::function<bool(const QString &)> playBook;       // by its id
        std::function<void()> stopReading;
        // What the window itself does (radio, settings, a book read aloud…);
        // an empty answer leaves the request to what is here.
        std::function<QJsonObject(const QJsonObject &)> window;
    };
    explicit Remote(Parts parts) : m(std::move(parts)) {}

    // {"do": "play", "ids": [...]} and the like, answered {"ok": …, "said": …}.
    QJsonObject handle(const QJsonObject &request) const;

    // The socket one Songbook listens on, for this user and data folder.
    static QString instanceName(const QString &dataDir);

private:
    QString playing() const;
    QStringList songsOf(const QJsonObject &request) const;
    Parts m;
};
