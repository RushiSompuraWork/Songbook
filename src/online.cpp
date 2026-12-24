#include "online.h"

#include <QSet>

#include <QRegularExpression>

#include <QDateTime>

#include "store.h"
#include "streamserver.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QStandardPaths>

namespace {

QString mimeOf(const QString &ext) {
    if (ext == "webm" || ext == "weba")
        return "audio/webm";
    if (ext == "m4a" || ext == "mp4")
        return "audio/mp4";
    if (ext == "opus" || ext == "ogg")
        return "audio/ogg";
    if (ext == "mp3")
        return "audio/mpeg";
    return "application/octet-stream";
}

// The last line yt-dlp wrote to stderr, which says what went wrong.
QString reasonOf(QProcess *process) {
    const QStringList lines = QString::fromUtf8(process->readAllStandardError()).trimmed().split('\n');
    const QString last = lines.isEmpty() ? QString() : lines.last().trimmed();
    return last.isEmpty() ? QObject::tr("yt-dlp stopped without saying why") : last.left(300);
}

} // namespace

Online::Online(const QString &cacheDir, StreamServer *server, Store *store, const QString &ytdlp, QObject *parent)
    : QObject(parent), m_cacheDir(cacheDir), m_server(server), m_store(store),
      m_ytdlp(ytdlp.isEmpty() ? QStandardPaths::findExecutable("yt-dlp") : ytdlp) {
    QDir().mkpath(m_cacheDir);
}

Online::~Online() {
    // A download or search still running is no use once the app is gone.
    for (QProcess *p : m_searches)
        p->kill();
    for (const Fetch &f : m_fetches)
        if (f.process)
            f.process->kill();
}

bool Online::available() const {
    return !m_ytdlp.isEmpty() && QFileInfo(m_ytdlp).isExecutable();
}

bool Online::isOnline(const QString &key) {
    return key.startsWith("yt:") || key.startsWith("sc:");
}

QString Online::pageOf(const QString &key) {
    const QString id = key.mid(3);
    if (key.startsWith("yt:"))
        return "https://www.youtube.com/watch?v=" + id;
    if (key.startsWith("sc:"))
        return "https://api.soundcloud.com/tracks/" + id;
    return QString();
}

QString Online::sourceName(const QString &source) {
    return source == "yt" ? QStringLiteral("YouTube") : source == "sc" ? QStringLiteral("SoundCloud") : QString();
}

QString Online::cacheName(const QString &key) const {
    return m_cacheDir + '/' + key.left(2) + '-' + key.mid(3);
}

void Online::setCacheLimitMb(int mb) {
    mb = std::max(0, mb);
    if (mb == m_cacheLimitMb)
        return;
    m_cacheLimitMb = mb;
    emit cacheChanged();
    trimCache();
}

qint64 Online::trimCache(qint64 limitBytes) {
    if (limitBytes < 0)
        limitBytes = qint64(m_cacheLimitMb) * 1000 * 1000;
    // Each song: its files (yt-<id>.webm, its .done marker), their size, and
    // when it was last heard (the marker's time; fetched, or played again).
    struct Song {
        QStringList files;
        qint64 bytes = 0;
        QDateTime heard;
    };
    QHash<QString, Song> songs;
    static const QRegularExpression name("^((?:yt|sc)-[^.]+)\\.");
    for (const QFileInfo &f : QDir(m_cacheDir).entryInfoList(QDir::Files)) {
        const auto m = name.match(f.fileName());
        if (!m.hasMatch())
            continue;    // Qt's own caches live here too: not ours
        Song &s = songs[m.captured(1)];
        s.files << f.absoluteFilePath();
        s.bytes += f.size();
        if (f.fileName().endsWith(".done") || !s.heard.isValid())
            s.heard = f.fileName().endsWith(".done") ? f.lastModified() : std::max(s.heard, f.lastModified());
    }
    qint64 total = 0;
    for (const Song &s : songs)
        total += s.bytes;
    // Never one being fetched, or kept (playing, next).
    QSet<QString> busy;
    for (auto it = m_fetches.cbegin(); it != m_fetches.cend(); ++it)
        busy << QFileInfo(cacheName(it.key())).fileName();
    for (const QString &k : m_keep)
        busy << QFileInfo(cacheName(k)).fileName();
    QList<QString> order = songs.keys();
    std::sort(order.begin(), order.end(), [&songs](const QString &a, const QString &b) { return songs[a].heard < songs[b].heard; });
    qint64 freed = 0;
    for (const QString &id : order) {
        if (total - freed <= limitBytes)
            break;
        if (busy.contains(id))
            continue;
        for (const QString &f : songs[id].files)
            QFile::remove(f);
        freed += songs[id].bytes;
    }
    m_cacheBytes = total - freed;
    emit cacheChanged();
    return freed;
}

QString Online::cached(const QString &key) const {
    QFile done(cacheName(key) + ".done");
    if (!done.open(QIODevice::ReadOnly))
        return QString();
    const QString file = QString::fromUtf8(done.readAll()).trimmed();
    return QFileInfo::exists(file) ? file : QString();
}

QVariantMap Online::infoOf(const QString &key) const {
    return m_info.value(key);
}

void Online::search(const QString &source, const QString &query) {
    if (source != "yt" && source != "sc")
        return;
    if (QProcess *old = m_searches.take(source)) {
        old->disconnect(this);
        old->kill();
        old->deleteLater();
    }
    m_errors.remove(source);
    if (query.trimmed().isEmpty() || !available()) {
        m_results.remove(source);
        m_searching.remove(source);
        if (!available())
            m_errors.insert(source, tr("Online songs need yt-dlp, which isn't installed"));
        emit resultsChanged();
        return;
    }
    auto *process = new QProcess(this);
    m_searches.insert(source, process);
    m_searching.insert(source, true);
    emit resultsChanged();
    connect(process, &QProcess::finished, this, [this, process, source](int code, QProcess::ExitStatus status) {
        if (m_searches.value(source) != process)
            return;
        m_searches.remove(source);
        process->deleteLater();
        m_searching.remove(source);
        QVariantList rows;
        const QSet<QString> liked = [this] {
            QSet<QString> ids;
            if (m_store)
                for (const Store::LikedSong &s : m_store->liked())
                    ids << s.contentId;
            return ids;
        }();
        for (const QByteArray &line : process->readAllStandardOutput().split('\n')) {
            const QJsonObject o = QJsonDocument::fromJson(line).object();
            const QString id = o.value("id").toVariant().toString();
            if (id.isEmpty())
                continue;
            const QString key = source + ':' + id;
            const QString creator = o.value("uploader").toString(o.value("channel").toString());
            const qint64 ms = qint64(o.value("duration").toDouble() * 1000);
            m_info.insert(key, {{"title", o.value("title").toString()}, {"creator", creator}, {"duration", ms}});
            rows.append(QVariantMap{{"kind", "song"}, {"name", o.value("title").toString()}, {"path", key},
                                    {"contentId", key}, {"liked", liked.contains(key)}, {"source", creator},
                                    {"playable", true}, {"duration", ms}});
        }
        m_results.insert(source, rows);
        if (status != QProcess::NormalExit || (code != 0 && rows.isEmpty()))
            m_errors.insert(source, reasonOf(process));
        emit resultsChanged();
    });
    process->start(m_ytdlp, {"--flat-playlist", "-j", "--no-warnings", (source == "yt" ? "ytsearch20:" : "scsearch20:") + query});
}

void Online::remember(const QString &key) {
    if (!m_store || !isOnline(key))
        return;
    const QVariantMap info = m_info.value(key);
    m_store->upsertOnline(key, info.value("title").toString(), info.value("creator").toString(),
                          info.value("duration").toLongLong());
}

void Online::prepare(const QString &key, std::function<void(const QUrl &, const QString &)> done) {
    if (!isOnline(key)) {
        done(QUrl::fromLocalFile(key), QString());
        return;
    }
    if (!available()) {
        done({}, tr("Online songs need yt-dlp, which isn't installed"));
        return;
    }
    if (const QString file = cached(key); !file.isEmpty()) {
        // Heard again: the last a trim lets go of.
        QFile marker(cacheName(key) + ".done");
        if (marker.open(QIODevice::ReadWrite))
            marker.setFileTime(QDateTime::currentDateTime(), QFileDevice::FileModificationTime);
        done(QUrl::fromLocalFile(file), QString());
        return;
    }
    if (key.startsWith("sc:")) {
        lookUp(key, std::move(done));
        return;
    }
    auto it = m_fetches.find(key);
    if (it != m_fetches.end() && !it->url.isEmpty()) {
        done(it->url, QString());
        return;
    }
    if (it == m_fetches.end())
        fetch(key);
    m_fetches[key].waiting << std::move(done);
}

void Online::prefetch(const QString &key) {
    if (key.startsWith("yt:") && available() && !m_fetches.contains(key) && cached(key).isEmpty())
        fetch(key);
}

void Online::lookUp(const QString &key, std::function<void(const QUrl &, const QString &)> done) {
    auto *process = new QProcess(this);
    connect(process, &QProcess::finished, this, [process, done](int code, QProcess::ExitStatus) {
        process->deleteLater();
        const QString url = QString::fromUtf8(process->readAllStandardOutput()).trimmed().section('\n', 0, 0);
        if (code == 0 && url.startsWith("http"))
            done(QUrl(url), QString());
        else
            done({}, reasonOf(process));
    });
    process->start(m_ytdlp, {"-g", "-f", "bestaudio/best", "--no-playlist", "--no-warnings", pageOf(key)});
}

void Online::live(const QUrl &page, std::function<void(const QUrl &, const QString &)> done) {
    if (!available())
        return done({}, tr("Online songs need yt-dlp, which isn't installed"));
    // The small picture-and-sound stream: YouTube's sound-only one plays
    // silent in Qt. It takes some seconds to give its first sound.
    auto *process = new QProcess(this);
    connect(process, &QProcess::finished, this, [this, process, done](int code, QProcess::ExitStatus) {
        process->deleteLater();
        const QString url = QString::fromUtf8(process->readAllStandardOutput()).trimmed().section('\n', 0, 0);
        if (code == 0 && url.startsWith("http"))
            done(QUrl(url), QString());
        else
            done({}, reasonOf(process));
    });
    process->start(m_ytdlp, {"-g", "-f", "91/92/93/worst[acodec!=none]/best", "--no-playlist", "--no-warnings", page.toString()});
}

void Online::fetch(const QString &key) {
    auto *process = new QProcess(this);
    Fetch &f = m_fetches[key];
    f.process = process;
    // Before downloading, yt-dlp says where the file goes and how big it will
    // be; an exact size lets the player start on it at once.
    connect(process, &QProcess::readyReadStandardOutput, this, [this, process, key] {
        auto it = m_fetches.find(key);
        if (it == m_fetches.end())
            return;
        while (process->canReadLine()) {
            const QStringList parts = QString::fromUtf8(process->readLine()).trimmed().split('|');
            static const QRegularExpression sleeping(R"(^\[download\] Sleeping ([0-9.]+) seconds)");
            if (const auto wait = sleeping.match(parts.value(0)); wait.hasMatch()) {
                m_waits.insert(key, QDateTime::currentMSecsSinceEpoch() + qint64(wait.captured(1).toDouble() * 1000));
                emit waitsChanged();
            }
            if (parts.value(0) != "SB" || parts.size() < 5)
                continue;
            it->file = parts.at(1);
            bool exact = false;
            it->size = parts.at(2).toLongLong(&exact);
            it->exact = exact && it->size > 0;
            if (it->exact) {
                it->url = m_server->serve(it->file, it->size, mimeOf(parts.at(4)));
                for (const auto &done : std::exchange(it->waiting, {}))
                    done(it->url, QString());
            }
        }
    });
    connect(process, &QProcess::finished, this, [this, process, key](int code, QProcess::ExitStatus status) {
        process->deleteLater();
        Fetch f = m_fetches.take(key);
        if (m_waits.remove(key) > 0)
            emit waitsChanged();
        const bool ok = status == QProcess::NormalExit && code == 0 && !f.file.isEmpty() && QFileInfo::exists(f.file);
        if (!f.file.isEmpty())
            m_server->finished(f.file, ok);
        if (ok) {
            QFile done(cacheName(key) + ".done");
            if (done.open(QIODevice::WriteOnly))
                done.write(f.file.toUtf8());
            done.close();
            emit fetched(key, f.file);
            trimCache();
        }
        const QString reason = ok ? QString() : reasonOf(process);
        for (const auto &done : f.waiting)
            done(ok ? QUrl::fromLocalFile(f.file) : QUrl(), reason);
    });
    process->start(m_ytdlp, {"-f", "bestaudio/best", "--no-part", "--no-playlist", "--no-warnings", "--no-simulate",
                             "--no-quiet", "--no-progress",    // so it says when it waits
                             "-o", cacheName(key) + ".%(ext)s",
                             "--print", "before_dl:SB|%(filename)s|%(filesize)s|%(filesize_approx)s|%(ext)s",
                             pageOf(key)});
}
