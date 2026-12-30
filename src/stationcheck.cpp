#include "stationcheck.h"

#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QHostInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPointer>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSslSocket>
#include <QTcpSocket>

namespace {

constexpr int kBytes = 32 * 1024;       // about two seconds of sound
constexpr int kAtOnce = 16;
constexpr int kPerList = 60;
constexpr int kKeepDays = 5;
constexpr int kDeadDays = 1;

} // namespace

// One station being tried: its own connection, to the address it checked.
class StationProbe : public QObject {
public:
    StationProbe(StationCheck *owner, const QUrl &url, std::function<void(const StationCheck::Result &)> done)
        : QObject(owner), m_owner(owner), m_done(std::move(done)) {
        m_clock.start();
        m_giveUp.setSingleShot(true);
        connect(&m_giveUp, &QTimer::timeout, this, [this] {
            // Some sound, but slowly: slow. None at all: not working.
            if (m_headersDone && m_body > 0)
                succeed(m_clock.elapsed());
            else
                fail(QObject::tr("it didn't start"));
        });
        m_giveUp.start(owner->m_giveUpMs);
        step(url, 0);
    }

private:
    void step(const QUrl &url, int hops) {
        m_url = url;
        m_hops = hops;
        m_buffer.clear();
        m_headersDone = false;
        m_body = 0;
        const QString scheme = url.scheme().toLower();
        if ((scheme != "http" && scheme != "https") || url.host().isEmpty())
            return fail(QObject::tr("not a web address"));
        QHostAddress literal;
        if (literal.setAddress(url.host()))
            return connectTo({literal});
        QPointer<StationProbe> self(this);
        QHostInfo::lookupHost(url.host(), this, [self](const QHostInfo &info) {
            if (!self)
                return;
            if (info.error() != QHostInfo::NoError || info.addresses().isEmpty())
                return self->fail(QObject::tr("its address can't be found"));
            self->connectTo(info.addresses());
        });
    }

    void connectTo(const QList<QHostAddress> &addresses) {
        // Every address the name has must be public: one that isn't could
        // be the one a later look-up gives.
        for (const QHostAddress &a : addresses)
            if (!m_owner->m_allowLocal && !StationCheck::isPublic(a))
                return fail(QObject::tr("not on the public internet"));
        if (m_socket) {
            m_socket->disconnect(this);
            m_socket->abort();
            m_socket->deleteLater();
        }
        const bool secure = m_url.scheme().toLower() == "https";
        const quint16 port = quint16(m_url.port(secure ? 443 : 80));
        if (secure) {
            auto *ssl = new QSslSocket(this);
            ssl->setPeerVerifyName(m_url.host());
            connect(ssl, &QTcpSocket::connected, ssl, [ssl] { ssl->startClientEncryption(); });
            connect(ssl, &QSslSocket::encrypted, this, [this] { send(); });
            m_socket = ssl;
        } else {
            m_socket = new QTcpSocket(this);
            connect(m_socket, &QTcpSocket::connected, this, [this] { send(); });
        }
        connect(m_socket, &QTcpSocket::readyRead, this, [this] { read(); });
        connect(m_socket, &QTcpSocket::disconnected, this, [this] {
            if (m_headersDone && m_body > 0)
                succeed(m_clock.elapsed());    // a short file, all of it come
            else
                fail(QObject::tr("it hung up"));
        });
        connect(m_socket, &QAbstractSocket::errorOccurred, this, [this](QAbstractSocket::SocketError error) {
            if (error == QAbstractSocket::RemoteHostClosedError)
                return;    // as disconnected, above
            fail(m_socket->errorString());
        });
        m_socket->connectToHost(addresses.first(), port);
    }

    void send() {
        const bool secure = m_url.scheme().toLower() == "https";
        QString host = m_url.host();
        if (m_url.port() > 0 && m_url.port() != (secure ? 443 : 80))
            host += ':' + QString::number(m_url.port());
        QByteArray path = m_url.path(QUrl::FullyEncoded).toUtf8();
        if (path.isEmpty())
            path = "/";
        if (m_url.hasQuery())
            path += '?' + m_url.query(QUrl::FullyEncoded).toUtf8();
        m_socket->write("GET " + path + " HTTP/1.1\r\nHost: " + host.toUtf8()
                        + "\r\nUser-Agent: Songbook/1.0\r\nAccept: */*\r\nIcy-MetaData: 0\r\nConnection: close\r\n\r\n");
    }

    void read() {
        const QByteArray got = m_socket->readAll();
        if (m_headersDone) {
            m_body += got.size();
        } else {
            m_buffer += got;
            int end = int(m_buffer.indexOf("\r\n\r\n")), skip = 4;
            if (end < 0) {
                end = int(m_buffer.indexOf("\n\n"));
                skip = 2;
            }
            if (end < 0) {
                if (m_buffer.size() > 16384)
                    fail(QObject::tr("it didn't answer as a station"));
                return;
            }
            if (!headers(QString::fromLatin1(m_buffer.left(end))))
                return;
            m_headersDone = true;
            m_body = m_buffer.size() - end - skip;
            m_buffer.clear();
        }
        if (m_body >= kBytes)
            succeed(m_clock.elapsed());
    }

    // The answer's first lines: on to a redirect, or a reason it won't do.
    bool headers(const QString &text) {
        static const QRegularExpression status("^(?:HTTP/\\d(?:\\.\\d)?|ICY)\\s+(\\d{3})");
        const QStringList lines = text.split('\n');
        const auto m = status.match(lines.value(0).trimmed());
        if (!m.hasMatch()) {
            fail(QObject::tr("it didn't answer as a station"));
            return false;
        }
        QHash<QString, QString> fields;
        for (int i = 1; i < lines.size(); ++i) {
            const int colon = int(lines.at(i).indexOf(':'));
            if (colon > 0)
                fields.insert(lines.at(i).left(colon).trimmed().toLower(), lines.at(i).mid(colon + 1).trimmed());
        }
        const int code = m.captured(1).toInt();
        if (code == 301 || code == 302 || code == 303 || code == 307 || code == 308) {
            const QUrl to = m_url.resolved(QUrl(fields.value("location")));
            if (fields.value("location").isEmpty() || m_hops >= 5) {
                fail(QObject::tr("it sends the player round in circles"));
                return false;
            }
            m_socket->disconnect(this);
            m_socket->abort();
            m_socket->deleteLater();
            m_socket = nullptr;
            step(to, m_hops + 1);    // checked again, as the first address was
            return false;
        }
        if (code != 200) {
            fail(QObject::tr("it answered %1").arg(code));
            return false;
        }
        const QString type = fields.value("content-type").toLower();
        const QString path = m_url.path().toLower();
        // A list of streams (HLS) the player follows itself: it works.
        if (type.contains("mpegurl") && (type.contains("vnd.apple") || path.endsWith(".m3u8"))) {
            succeed(m_clock.elapsed());
            return false;
        }
        if (type.startsWith("text/html")) {
            fail(QObject::tr("it's a web page"));
            return false;
        }
        if (type.contains("mpegurl") || type.contains("scpls") || type.contains("pls+xml")
            || path.endsWith(".m3u") || path.endsWith(".pls")) {
            fail(QObject::tr("it's a playlist file, not a stream"));
            return false;
        }
        return true;
    }

    void succeed(qint64 ms) {
        StationCheck::Result r;
        r.ms = ms;
        r.speed = ms <= m_owner->m_fastMs ? "fast" : ms <= m_owner->m_okMs ? "ok" : "slow";
        r.final = m_url;
        finish(r);
    }
    void fail(const QString &why) {
        StationCheck::Result r;
        r.speed = "dead";
        r.why = why;
        r.ms = m_clock.elapsed();
        finish(r);
    }
    void finish(StationCheck::Result r) {
        if (m_finished)
            return;
        m_finished = true;
        m_giveUp.stop();
        if (m_socket) {
            m_socket->disconnect(this);
            m_socket->abort();
        }
        r.at = QDateTime::currentDateTimeUtc();
        auto done = std::move(m_done);
        deleteLater();
        if (done)
            done(r);
    }

    StationCheck *m_owner;
    std::function<void(const StationCheck::Result &)> m_done;
    QUrl m_url;
    int m_hops = 0;
    QTcpSocket *m_socket = nullptr;
    QByteArray m_buffer;
    bool m_headersDone = false, m_finished = false;
    qint64 m_body = 0;
    QElapsedTimer m_clock;
    QTimer m_giveUp;
};

StationCheck::StationCheck(const QString &cacheFile, QObject *parent) : QObject(parent), m_cacheFile(cacheFile) {
    m_saveSoon.setSingleShot(true);
    m_saveSoon.setInterval(2000);
    connect(&m_saveSoon, &QTimer::timeout, this, &StationCheck::save);
    QFile file(cacheFile);
    if (!cacheFile.isEmpty() && file.open(QIODevice::ReadOnly)) {
        const QJsonObject kept = QJsonDocument::fromJson(file.readAll()).object();
        for (auto it = kept.begin(); it != kept.end(); ++it) {
            const QJsonObject o = it.value().toObject();
            m_results.insert(it.key(), Result{o.value("speed").toString(), qint64(o.value("ms").toDouble()),
                                              QUrl(o.value("final").toString()), o.value("why").toString(),
                                              QDateTime::fromString(o.value("at").toString(), Qt::ISODate)});
        }
    }
}

StationCheck::~StationCheck() {
    if (m_saveSoon.isActive())
        save();
}

bool StationCheck::isPublic(const QHostAddress &address) {
    if (address.isNull() || address.isLoopback() || address.isMulticast() || address.isBroadcast()
        || address.isLinkLocal() || address.isSiteLocal() || address.isUniqueLocalUnicast())
        return false;
    bool v4 = false;
    const quint32 ip = address.toIPv4Address(&v4);    // also a v4 address written as v6
    if (v4) {
        static const QList<QPair<quint32, int>> closed{
            {0x00000000, 8},  {0x0A000000, 8},  {0x64400000, 10}, {0x7F000000, 8},  {0xA9FE0000, 16},
            {0xAC100000, 12}, {0xC0000000, 24}, {0xC0000200, 24}, {0xC0A80000, 16}, {0xC6120000, 15},
            {0xC6336400, 24}, {0xCB007100, 24}, {0xE0000000, 4},  {0xF0000000, 4}};
        for (const auto &[net, bits] : closed)
            if ((ip >> (32 - bits)) == (net >> (32 - bits)))
                return false;
        return true;
    }
    // A v4 address carried inside (NAT64, how v6-only networks reach v4) is
    // as public as that address.
    if (address.isInSubnet(QHostAddress("64:ff9b::"), 96)) {
        const Q_IPV6ADDR raw = address.toIPv6Address();
        return isPublic(QHostAddress(quint32(raw[12]) << 24 | quint32(raw[13]) << 16 | quint32(raw[14]) << 8 | raw[15]));
    }
    // Otherwise only global addresses, less those that tunnel to another
    // (Teredo, 6to4) or are for documentation.
    if (!address.isInSubnet(QHostAddress("2000::"), 3))
        return false;
    static const QList<QPair<QHostAddress, int>> closed6{
        {QHostAddress("2001::"), 32}, {QHostAddress("2001:db8::"), 32},
        {QHostAddress("2002::"), 16}, {QHostAddress("3fff::"), 20}};
    for (const auto &[net, bits] : closed6)
        if (address.isInSubnet(net, bits))
            return false;
    return true;
}

QString StationCheck::speedOf(const QString &key) const {
    const auto it = m_results.constFind(key);
    if (it == m_results.cend() || !it->at.isValid())
        return QString();
    const int days = it->speed == "dead" ? kDeadDays : kKeepDays;
    return it->at.addDays(days) > QDateTime::currentDateTimeUtc() ? it->speed : QString();
}

int StationCheck::rank(const QString &key) const {
    const QString s = speedOf(key);
    return s == "fast" ? 0 : s == "ok" ? 1 : s.isEmpty() ? 2 : s == "slow" ? 3 : 4;
}

void StationCheck::check(const QList<QPair<QString, QUrl>> &stations) {
    // The list asked for last is tried first.
    QList<QPair<QString, QUrl>> fresh;
    for (const auto &s : stations) {
        if (fresh.size() >= kPerList)
            break;
        if (s.second.isEmpty() || known(s.first) || m_running.contains(s.first))
            continue;
        if (std::any_of(fresh.cbegin(), fresh.cend(), [&s](const auto &f) { return f.first == s.first; }))
            continue;
        fresh << s;
    }
    m_waiting.erase(std::remove_if(m_waiting.begin(), m_waiting.end(), [&fresh](const auto &w) {
        return std::any_of(fresh.cbegin(), fresh.cend(), [&w](const auto &f) { return f.first == w.first; });
    }), m_waiting.end());
    m_waiting = fresh + m_waiting;
    next();
}

void StationCheck::next() {
    while (m_running.size() < kAtOnce && !m_waiting.isEmpty()) {
        const auto [key, url] = m_waiting.takeFirst();
        if (known(key) || m_running.contains(key))
            continue;
        m_running.insert(key, true);
        new StationProbe(this, url, [this, key](const Result &r) {
            m_running.remove(key);
            keep(key, r);
            next();
            if (m_running.isEmpty() && m_waiting.isEmpty())
                emit settled();
        });
    }
}

void StationCheck::probe(const QString &key, const QUrl &url, std::function<void(const Result &)> done) {
    QPointer<StationCheck> self(this);
    new StationProbe(this, url, [self, key, done = std::move(done)](const Result &r) {
        if (self && !key.isEmpty())
            self->keep(key, r);
        done(r);
    });
}

void StationCheck::keep(const QString &key, const Result &result) {
    m_results.insert(key, result);
    ++m_revision;
    emit changed();
    if (!m_cacheFile.isEmpty())
        m_saveSoon.start();
}

void StationCheck::save() {
    QJsonObject kept;
    const QDateTime old = QDateTime::currentDateTimeUtc().addDays(-kKeepDays);
    for (auto it = m_results.cbegin(); it != m_results.cend(); ++it) {
        if (it->at < old)
            continue;
        kept.insert(it.key(), QJsonObject{{"speed", it->speed}, {"ms", double(it->ms)}, {"final", it->final.toString()},
                                          {"why", it->why}, {"at", it->at.toString(Qt::ISODate)}});
    }
    QDir().mkpath(QFileInfo(m_cacheFile).absolutePath());
    QSaveFile out(m_cacheFile);
    if (out.open(QIODevice::WriteOnly)) {
        out.write(QJsonDocument(kept).toJson(QJsonDocument::Compact));
        out.commit();
    }
}
