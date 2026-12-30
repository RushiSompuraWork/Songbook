#include "stationtitles.h"
#include "netguard.h"

#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QRegularExpression>

#include <memory>

namespace {

constexpr int largestGap = 256 * 1024;    // sound between two titles
constexpr int blocksToTry = 3;            // a block may be empty

QString titleIn(const QByteArray &block) {
    const int from = block.indexOf("StreamTitle='");
    const int to = from < 0 ? -1 : block.indexOf("';", from + 13);
    if (to < 0)
        return {};
    const QByteArray bytes = block.mid(from + 13, to - from - 13);
    QString text = QString::fromUtf8(bytes);
    if (text.contains(QChar::ReplacementCharacter))    // older stations
        text = QString::fromLatin1(bytes);
    static const QRegularExpression control(QStringLiteral("[\\p{Cc}\\p{Cf}]"));
    return text.left(300).remove(control).simplified();
}

} // namespace

StationTitles::StationTitles(QObject *parent, Allow allow) : QObject(parent), m_allow(allow ? std::move(allow) : Allow(NetGuard::whenPublic)) {
    connect(&m_again, &QTimer::timeout, this, [this] {
        if (!m_reply && (!m_wanted || m_wanted()))
            ask(m_stream, 0);
    });
}

void StationTitles::start(const QUrl &stream, int everyMs) {
    stop();
    if (stream.scheme() != "http" && stream.scheme() != "https")
        return;
    m_stream = stream;
    m_again.start(everyMs);
    ask(stream, 0);
}

void StationTitles::stop() {
    ++m_round;
    m_again.stop();
    if (m_reply)
        m_reply->abort();
    m_reply = nullptr;
}

void StationTitles::ask(const QUrl &url, int hop) {
    const int round = m_round;
    if (hop >= 5 || (url.scheme() != "http" && url.scheme() != "https"))
        return;
    m_allow(url, this, [this, url, hop, round](bool allowed) {
        if (!allowed || round != m_round || m_reply)
            return;
        if (!m_network)
            m_network = new QNetworkAccessManager(this);
        QNetworkRequest request(url);
        request.setRawHeader("Icy-MetaData", "1");
        request.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("Songbook/1.0"));
        request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
        request.setTransferTimeout(10000);
        QNetworkReply *reply = m_network->get(request);
        m_reply = reply;
        NetGuard::cap(reply, qint64(largestGap) * (blocksToTry + 1));
        QTimer::singleShot(20000, reply, &QNetworkReply::abort);    // the whole of it
        auto got = std::make_shared<QByteArray>();
        auto blocks = std::make_shared<int>(0);
        connect(reply, &QNetworkReply::readyRead, this, [this, reply, got, blocks, round] {
            if (round != m_round || reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() != 200)
                return;
            const int gap = reply->rawHeader("icy-metaint").toInt();
            if (gap <= 0 || gap > largestGap) {
                m_again.stop();    // nothing to come back for
                emit silent();
                reply->abort();
                return;
            }
            got->append(reply->readAll());
            while (got->size() > gap) {
                const int length = uchar(got->at(gap)) * 16;
                if (got->size() < gap + 1 + length)
                    return;
                const QString name = titleIn(got->mid(gap + 1, length));
                got->remove(0, gap + 1 + length);
                if (!name.isEmpty())
                    emit title(name);
                if (!name.isEmpty() || ++*blocks >= blocksToTry) {
                    reply->abort();
                    return;
                }
            }
        });
        connect(reply, &QNetworkReply::finished, this, [this, reply, url, hop, round] {
            reply->deleteLater();
            if (round != m_round)
                return;
            m_reply = nullptr;
            const QUrl next = reply->attribute(QNetworkRequest::RedirectionTargetAttribute).toUrl();
            if (!next.isEmpty())
                ask(url.resolved(next), hop + 1);
        });
    });
}
