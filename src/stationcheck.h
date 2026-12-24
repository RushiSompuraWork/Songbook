#pragma once

#include <QDateTime>
#include <QHash>
#include <QHostAddress>
#include <QObject>
#include <QStringList>
#include <QTimer>
#include <QUrl>

#include <functional>

// Is a station any good? Songbook v1's test: open it, read the first 32 KB
// (about two seconds of sound), hang up. Up to 1.5 s is fast, up to 3 s ok,
// more is slow; an error, a web page or a playlist file is not working.
//
// And v1's safety rule: a station's address is only opened when it is on
// the public internet, checked again at each redirect, so an entry in the
// directory or a pasted link can't reach into the user's own network or this
// computer. The check connects to the very address it checked, and the
// player is given the address the redirects ended at.
class StationCheck : public QObject {
    Q_OBJECT
    // Goes up when a result comes in: bindings read it to look again.
    Q_PROPERTY(int revision READ revision NOTIFY changed)

public:
    struct Result {
        QString speed;      // fast, ok, slow, dead
        qint64 ms = 0;      // how long the first 32 KB took
        QUrl final;         // where the redirects ended
        QString why;        // what was wrong, when it is dead
        QDateTime at;
    };

    // `cacheFile`: where results are kept between runs (empty: not kept).
    explicit StationCheck(const QString &cacheFile = QString(), QObject *parent = nullptr);
    ~StationCheck() override;

    int revision() const { return m_revision; }

    // Test these stations in the background (16 at a time, 60 at most at
    // once), those without a fresh result: 5 days, 1 for a dead one.
    void check(const QList<QPair<QString, QUrl>> &stations);
    // Test one now, whatever is kept, and keep what is found (the player
    // asks this before a station plays).
    void probe(const QString &key, const QUrl &url, std::function<void(const Result &)> done);

    // What is known: "" when untested or no longer fresh.
    Q_INVOKABLE QString speedOf(const QString &key) const;
    bool known(const QString &key) const { return !speedOf(key).isEmpty(); }
    Result resultOf(const QString &key) const { return m_results.value(key); }
    // Order for a list: fast, ok, untested, slow, dead.
    int rank(const QString &key) const;

    // Only addresses on the public internet are opened.
    static bool isPublic(const QHostAddress &address);

    // For the tests: local addresses allowed, and shorter limits.
    void allowLocal(bool on) { m_allowLocal = on; }
    void setLimits(int fastMs, int okMs, int giveUpMs) { m_fastMs = fastMs; m_okMs = okMs; m_giveUpMs = giveUpMs; }

signals:
    void changed();
    // The stations asked for are all tried: lists can be sorted again.
    void settled();

private:
    friend class StationProbe;
    void next();
    void keep(const QString &key, const Result &result);
    void save();

    QString m_cacheFile;
    QHash<QString, Result> m_results;
    QList<QPair<QString, QUrl>> m_waiting;
    QHash<QString, bool> m_running;
    int m_revision = 0;
    bool m_allowLocal = false;
    int m_fastMs = 1500, m_okMs = 3000, m_giveUpMs = 8000;
    QTimer m_saveSoon;
};
