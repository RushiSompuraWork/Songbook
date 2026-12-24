#include "stationlist.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMap>
#include <QRegularExpression>
#include <QTextDocumentFragment>

namespace StationList {

namespace {

bool isWeb(const QString &url) {
    return url.startsWith("http://") || url.startsWith("https://");
}

constexpr int mostStations = 2000;

} // namespace

QList<Listed> parse(const QByteArray &data) {
    QList<Listed> out;
    const QString text = QString::fromUtf8(data);
    const QJsonDocument json = QJsonDocument::fromJson(data);
    if (json.isObject() || json.isArray()) {
        const QJsonArray stations = json.isObject() ? json.object().value("stations").toArray() : json.array();
        for (const QJsonValue &v : stations) {
            const QJsonObject o = v.toObject();
            const QString url = o.value("stream").toString(o.value("url").toString());
            if (!isWeb(url) || o.value("name").toString().trimmed().isEmpty())
                continue;
            out.append({o.value("name").toString().simplified().left(200), url, o.value("genre").toString(),
                        isWeb(o.value("tracks_url").toString()) ? o.value("tracks_url").toString() : QString(),
                        o.value("tracks").toInt()});
        }
    } else if (text.trimmed().toLower().startsWith("[playlist]")) {
        QMap<int, QPair<QString, QString>> entries;    // n -> file, title
        static const QRegularExpression line("^(File|Title)(\\d{1,5})=(.*)$", QRegularExpression::CaseInsensitiveOption);
        for (const QString &l : text.split('\n')) {
            const auto m = line.match(l.trimmed());
            if (!m.hasMatch())
                continue;
            auto &e = entries[m.captured(2).toInt()];
            (m.captured(1).toLower() == "file" ? e.first : e.second) = m.captured(3).trimmed();
        }
        for (const auto &e : entries)
            if (isWeb(e.first))
                out.append({e.second.isEmpty() ? e.first : e.second.left(200), e.first, {}, {}, 0});
    } else if (text.contains("<trackList") || text.contains("<playlist")) {
        static const QRegularExpression track("<track>(.*?)</track>", QRegularExpression::DotMatchesEverythingOption);
        static const QRegularExpression location("<location>(.*?)</location>", QRegularExpression::DotMatchesEverythingOption);
        static const QRegularExpression title("<title>(.*?)</title>", QRegularExpression::DotMatchesEverythingOption);
        for (auto it = track.globalMatch(text); it.hasNext();) {
            const QString t = it.next().captured(1);
            const QString url = QTextDocumentFragment::fromHtml(location.match(t).captured(1)).toPlainText().trimmed();
            const QString name = QTextDocumentFragment::fromHtml(title.match(t).captured(1)).toPlainText().simplified();
            if (isWeb(url))
                out.append({name.isEmpty() ? url : name.left(200), url, {}, {}, 0});
        }
    } else {
        // M3U: "#EXTINF:-1,Name" then the address; a bare address is a station too.
        QString name;
        for (const QString &raw : text.split('\n')) {
            const QString l = raw.trimmed();
            if (l.toUpper().startsWith("#EXTINF:")) {
                name = l.section(',', 1).simplified();
            } else if (isWeb(l)) {
                out.append({name.isEmpty() ? l : name.left(200), l, {}, {}, 0});
                name.clear();
            }
        }
    }
    return out.mid(0, mostStations);
}

QList<Track> tracks(const QByteArray &data) {
    QList<Track> out;
    for (const QJsonValue &v : QJsonDocument::fromJson(data).object().value("tracks").toArray()) {
        const QJsonObject o = v.toObject();
        const QString url = o.value("url").toString();
        if (isWeb(url))
            out.append({o.value("title").toString().simplified().left(200), o.value("artist").toString().simplified().left(200), url});
    }
    return out.mid(0, mostStations);
}

} // namespace StationList
