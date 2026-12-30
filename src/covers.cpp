#include "covers.h"
#include "netguard.h"

#include "epub.h"
#include "library.h"

#include <QCryptographicHash>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QImageReader>
#include <QBuffer>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QPdfDocument>
#include <QProcess>
#include <QRegularExpression>
#include <QUrl>

namespace {

const int side = 320;    // pixels: plenty for the strip, small on disk

// No picture to be had: noted beside where it would be, so it is asked once.
void noteNone(const QString &out) {
    QFile none(out + ".none");
    if (none.open(QIODevice::WriteOnly))
        none.close();
}

// The online song a downloaded file came from, by the id yt-dlp put at the
// end of its name ("" when it has none): its picture stands in for one the
// file doesn't carry.
QString onlineOf(const QString &path) {
    if (!path.startsWith('/'))
        return QString();
    static const QRegularExpression sc("\\[(\\d{6,12})\\]$"), yt("\\[([A-Za-z0-9_-]{11})\\]$");
    const QString name = QFileInfo(path).completeBaseName();
    if (const auto m = sc.match(name); m.hasMatch())
        return "sc:" + m.captured(1);
    const auto m = yt.match(name);
    return m.hasMatch() ? "yt:" + m.captured(1) : QString();
}

QString fileUrl(const QString &path) {
    return path.isEmpty() ? QString() : QUrl::fromLocalFile(path).toString();
}

} // namespace

Covers::Covers(const QString &cacheDir, const QString &ffmpeg, const QString &thumbBase, QObject *parent)
    : QObject(parent), m_dir(cacheDir), m_ffmpeg(ffmpeg), m_thumbBase(thumbBase) {
    QDir().mkpath(m_dir);
}

QString Covers::cacheFile(const QString &key) const {
    // A file is named by its path, size and date: a changed file is read again.
    QString what = key + m_addresses.value(key);
    if (!key.startsWith("yt:") && !key.startsWith("sc:") && !m_addresses.contains(key)) {
        const QFileInfo info(key);
        what += '|' + QString::number(info.size()) + '|' + QString::number(info.lastModified().toMSecsSinceEpoch());
    }
    return m_dir + '/' + QCryptographicHash::hash(what.toUtf8(), QCryptographicHash::Sha1).toHex() + ".jpg";
}

// What a picture really is, whatever its name says. Only plain picture types
// are decoded: Qt would otherwise hand an SVG or a PDF, fetched or found in a
// book, to its own readers.
static bool plainPicture(QImageReader &reader) {
    reader.setDecideFormatFromContent(true);
    static const QList<QByteArray> plain{"png", "jpeg", "gif", "webp", "bmp", "ico"};
    return plain.contains(reader.format()) && reader.canRead();
}

static QImage decoded(QByteArray data) {
    QBuffer buffer(&data);
    QImageReader reader(&buffer);
    return buffer.open(QIODevice::ReadOnly) && plainPicture(reader) ? reader.read() : QImage();
}

QString Covers::folderPicture(const QString &folder) const {
    // The names people and taggers give a folder's picture.
    const QStringList names{"cover", "folder", "front", "album", "albumart"};
    for (const QFileInfo &info : QDir(folder).entryInfoList({"*.jpg", "*.jpeg", "*.png", "*.webp"}, QDir::Files | QDir::Readable))
    {
        QImageReader reader(info.filePath());
        if (names.contains(info.completeBaseName().toLower()) && plainPicture(reader))            return info.filePath();    // only one that opens: a broken file shows the drawn picture
    }
    return {};
}

QString Covers::url(const QString &key) {
    if (key.isEmpty())
        return {};
    if (key.startsWith("yt:")) {
        static const QRegularExpression id("^yt:[-\\w]{6,20}$");
        if (!id.match(key).hasMatch())
            return {};
    } else if (key.startsWith("sc:")) {
        static const QRegularExpression id("^sc:\\d{4,14}$");
        if (!id.match(key).hasMatch())
            return {};
    } else if (key.contains(':') && !key.startsWith('/')) {
        return {};    // a station, a mix: none yet
    }
    if (m_known.contains(key)) {
        const QString file = m_known.value(key);
        return !file.isEmpty() || onlineOf(key).isEmpty() ? fileUrl(file) : url(onlineOf(key));
    }

    if (!key.startsWith("yt:") && !key.startsWith("sc:")) {
        const QFileInfo info(key);
        if (info.isDir()) {
            // A folder: its own picture, else its first song's.
            if (const QString own = folderPicture(key); !own.isEmpty()) {
                m_known.insert(key, own);
                return fileUrl(own);
            }
            QStringList songs;
            for (QDirIterator it(key, QDir::Files | QDir::Readable, QDirIterator::Subdirectories); it.hasNext();)
                if (const QString path = it.next(); Library::isSong(path))
                    songs << path;
            songs.sort(Qt::CaseInsensitive);
            return songs.isEmpty() ? QString() : url(songs.first());
        }
        if (!info.isFile())
            return {};
    }
    const QString file = cacheFile(key);
    if (QFileInfo::exists(file)) {
        m_known.insert(key, file);
        return fileUrl(file);
    }
    if (QFileInfo::exists(file + ".none")) {
        m_known.insert(key, QString());
        return onlineOf(key).isEmpty() ? QString() : url(onlineOf(key));
    }
    if (!m_queue.contains(key)) {
        m_queue << key;
        pump();
    }
    return {};
}

QStringList Covers::mosaicOf(const QString &folder) {
    if (m_mosaics.contains(folder))
        return m_mosaics.value(folder);
    QStringList songs;
    if (QFileInfo(folder).isDir() && folderPicture(folder).isEmpty()) {
        for (QDirIterator it(folder, QDir::Files | QDir::Readable, QDirIterator::Subdirectories); it.hasNext();)
            if (const QString path = it.next(); Library::isSong(path))
                songs << path;
        songs.sort(Qt::CaseInsensitive);
        songs = songs.mid(0, 4);
        if (songs.size() < 2)
            songs.clear();
    }
    m_mosaics.insert(folder, songs);
    return songs;
}

QString Covers::logo(const QString &key, const QString &address) {
    const QUrl url(address);
    if (key.isEmpty() || !url.isValid() || (url.scheme() != "https" && url.scheme() != "http") || url.host().isEmpty())
        return {};
    if (m_addresses.value(key) != address) {
        m_addresses.insert(key, address);
        m_known.remove(key);
    }
    if (m_known.contains(key))
        return fileUrl(m_known.value(key));
    const QString file = cacheFile(key);
    if (QFileInfo::exists(file)) {
        m_known.insert(key, file);
        return fileUrl(file);
    }
    if (QFileInfo::exists(file + ".none")) {
        m_known.insert(key, QString());
        return {};
    }
    if (!m_queue.contains(key)) {
        m_queue << key;
        pump();
    }
    return {};
}

// A station's logo is wherever its directory entry says: only the public
// internet is asked, at the first address and at every redirect.
void Covers::fetchPicture(const QString &key, const QUrl &url, bool logo, int hops) {
    const auto go = [this, key, url, logo, hops](bool allowed) {
        const QString out = cacheFile(key);
        if (!allowed) {
            found(key, QString());
            return;
        }
        if (!m_net)
            m_net = new QNetworkAccessManager(this);
        QNetworkRequest request(url);
        request.setTransferTimeout(15000);
        request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
        QNetworkReply *reply = m_net->get(request);
        // A picture, not a download: cut off past 1 MB.
        NetGuard::cap(reply, 1024 * 1024);
        connect(reply, &QNetworkReply::finished, this, [this, reply, key, url, out, logo, hops] {
            reply->deleteLater();
            const QString to = QString::fromUtf8(reply->rawHeader("Location"));
            if (!to.isEmpty() && hops < 5) {
                const QUrl next = url.resolved(QUrl(to));
                if (next.scheme() == "https" || next.scheme() == "http")
                    return fetchPicture(key, next, logo, hops + 1);
            }
            const bool fetched = reply->error() == QNetworkReply::NoError;
            const QImage image = fetched ? decoded(reply->read(1024 * 1024)) : QImage();
            if (!image.isNull() && image.scaled(side, side, Qt::KeepAspectRatio, Qt::SmoothTransformation).save(out, "JPG", 85)) {
                found(key, out);
                return;
            }
            // A logo that isn't a picture is noted; a network fault is
            // tried again next time Songbook starts.
            if (logo && fetched)
                noteNone(out);
            found(key, QString());
        });
    };
    if (!logo || m_allowLocal)
        return go(true);
    NetGuard::whenPublic(url, this, go);
}

void Covers::pump() {
    while (m_running < 2 && !m_queue.isEmpty()) {
        const QString key = m_queue.takeFirst();
        if (m_known.contains(key))
            continue;
        m_known.insert(key, QString());    // in hand: not asked again meanwhile
        ++m_running;
        const QString out = cacheFile(key);

        // SoundCloud says where a song's picture is; then it is fetched.
        if (key.startsWith("sc:") && !m_addresses.contains(key)) {
            auto *ask = new QProcess(this);
            const auto done = [this, ask, key](int code, QProcess::ExitStatus) {
                ask->deleteLater();
                const QString address = QString::fromUtf8(ask->readAllStandardOutput()).section('\n', 0, 0).trimmed();
                --m_running;
                if (code == 0 && address.startsWith("http")) {
                    m_addresses.insert(key, address);
                    m_known.remove(key);
                    m_queue << key;
                }
                pump();
            };
            connect(ask, &QProcess::finished, this, done);
            connect(ask, &QProcess::errorOccurred, this, [done](QProcess::ProcessError error) {
                if (error == QProcess::FailedToStart)
                    done(1, QProcess::CrashExit);
            });
            ask->start("yt-dlp", {"--no-warnings", "--no-playlist", "--print", "thumbnail",
                                  "https://api.soundcloud.com/tracks/" + key.mid(3)});
            continue;
        }

        if (key.startsWith("yt:") || m_addresses.contains(key)) {
            const bool logo = m_addresses.contains(key);
            fetchPicture(key, logo ? QUrl(m_addresses.value(key)) : QUrl(m_thumbBase + "/vi/" + key.mid(3) + "/mqdefault.jpg"), logo, 0);
            continue;
        }

        // A book: an EPUB's cover, a PDF's first page, drawn small.
        const QString suffix = QFileInfo(key).suffix().toLower();
        if (suffix == "epub" || suffix == "pdf") {
            QImage image;
            if (suffix == "epub") {
                image = decoded(Epub::cover(key));
            } else {
                QPdfDocument pdf;
                if (pdf.load(key) == QPdfDocument::Error::None && pdf.pageCount() > 0) {
                    const QSizeF page = pdf.pagePointSize(0);
                    if (page.width() > 0)
                        image = pdf.render(0, QSize(side, int(side * page.height() / page.width())));
                }
            }
            if (!image.isNull() && image.scaled(side, side * 2, Qt::KeepAspectRatio, Qt::SmoothTransformation).save(out, "JPG", 85)) {
                found(key, out);
            } else {
                noteNone(out);
                found(key, QString());
            }
            continue;
        }

        // A song file: the picture inside it, made small, by ffmpeg.
        auto *process = new QProcess(this);
        const QString part = out + ".part.jpg";
        connect(process, &QProcess::finished, this, [this, process, key, out, part](int code, QProcess::ExitStatus status) {
            process->deleteLater();
            if (status == QProcess::NormalExit && code == 0 && QFileInfo(part).size() > 0 && QFile::rename(part, out)) {
                found(key, out);
                return;
            }
            QFile::remove(part);
            // None inside: the folder's own picture, else none, noted.
            if (const QString own = folderPicture(QFileInfo(key).absolutePath()); !own.isEmpty()) {
                found(key, own);
                return;
            }
            noteNone(out);
            found(key, QString());
        });
        connect(process, &QProcess::errorOccurred, this, [this, process, key](QProcess::ProcessError error) {
            if (error != QProcess::FailedToStart)
                return;
            process->deleteLater();
            found(key, QString());    // no ffmpeg: drawn pictures, nothing noted
        });
        process->start(m_ffmpeg, {"-v", "error", "-y", "-i", key, "-an", "-map", "0:v:0", "-frames:v", "1",
                                  "-vf", QString("scale='min(%1,iw)':-2").arg(side), "-f", "image2", part});
    }
}

void Covers::found(const QString &key, const QString &file) {
    --m_running;
    m_known.insert(key, file);
    if (!file.isEmpty() || !onlineOf(key).isEmpty()) {
        ++m_revision;
        emit changed();
    }
    pump();
}
