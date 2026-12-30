#pragma once

#include <QObject>
#include <QPointer>
#include <QTimer>
#include <QUrl>

#include <functional>

class QNetworkAccessManager;
class QNetworkReply;

// What a station says it is playing. Stations put it between stretches of the
// sound ("Icy" metadata), which Qt's player doesn't hand on; so every while, a
// second short connection reads up to the next title and closes.
class StationTitles : public QObject {
    Q_OBJECT
public:
    // Whether an address may be asked (public ones; a test says its own).
    using Allow = std::function<void(const QUrl &, QObject *, std::function<void(bool)>)>;
    explicit StationTitles(QObject *parent = nullptr, Allow allow = {});
    // Asks now, and again every `everyMs` while `wanted` says so.
    void start(const QUrl &stream, int everyMs = 30000);
    void stop();
    void setWanted(std::function<bool()> wanted) { m_wanted = std::move(wanted); }

signals:
    void title(const QString &title);
    void silent();    // this station sends no names

private:
    void ask(const QUrl &url, int hop);

    Allow m_allow;
    std::function<bool()> m_wanted;
    QNetworkAccessManager *m_network = nullptr;
    QPointer<QNetworkReply> m_reply;
    QTimer m_again;
    QUrl m_stream;
    int m_round = 0;    // an older station's answer is dropped
};
