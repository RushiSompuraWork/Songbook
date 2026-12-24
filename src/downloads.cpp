#include "downloads.h"

#include "indexer.h"
#include "online.h"
#include "store.h"

#include <QDir>
#include <QFileInfo>
#include <QProcess>
#include <QRegularExpression>
#include <QStandardPaths>

Downloads::Downloads(const QString &musicRoot, Store *store, const QString &ytdlp, QObject *parent)
    : QObject(parent), m_root(musicRoot), m_store(store),
      m_ytdlp(ytdlp.isEmpty() ? QStandardPaths::findExecutable("yt-dlp") : ytdlp) {}

Downloads::~Downloads() {
    // A half-saved song isn't left as if it were whole: yt-dlp keeps its
    // .part name until it is done.
    for (QProcess *p : m_running)
        p->kill();
}

QString Downloads::folderFor(const QString &key) const {
    Q_UNUSED(key)
    return m_root + '/' + m_folder;    // one folder for them all; tags say which is which
}

int Downloads::downloadAll(const QStringList &keys, const QString &folderName) {
    if (!QFileInfo(m_ytdlp).isExecutable())
        return 0;
    int added = 0;
    for (const QString &key : keys) {
        const bool queued = std::any_of(m_queue.cbegin(), m_queue.cend(), [&](const auto &q) { return q.first == key; });
        if (!Online::isOnline(key) || m_running.contains(key) || queued)
            continue;
        m_queue.append({key, folderName});
        ++added;
    }
    emit changed();
    next();
    return added;
}

// One of the queued songs at a time, so YouTube isn't asked for many at once.
void Downloads::next() {
    while (m_running.isEmpty() && !m_queue.isEmpty()) {
        const auto [key, folderName] = m_queue.takeFirst();
        download(key, folderName);
    }
}

bool Downloads::download(const QString &key, const QString &folderName) {
    if (!Online::isOnline(key) || m_running.contains(key) || !QFileInfo(m_ytdlp).isExecutable())
        return false;
    // A name of one folder: no slashes, no leading dots; Books is the books'.
    static const QRegularExpression unsafe(R"([/\\\x00-\x1f])");
    QString name = QString(folderName).replace(unsafe, " ").simplified().left(100);
    while (name.startsWith('.'))
        name.remove(0, 1);
    name = name.trimmed();
    if (name.compare("Books", Qt::CaseInsensitive) == 0)
        name += " songs";
    const QString folder = name.isEmpty() ? folderFor(key) : m_root + '/' + name;
    if (!QDir().mkpath(folder))
        return false;
    auto *process = new QProcess(this);
    m_running.insert(key, process);
    m_active.insert(key, -1);
    emit changed();
    connect(process, &QProcess::readyReadStandardOutput, this, [this, process, key] {
        while (process->canReadLine()) {
            const QString line = QString::fromUtf8(process->readLine()).trimmed();
            // The last line says where the song landed.
            if (line.startsWith("SBF|"))
                process->setProperty("savedTo", line.mid(4));
            if (!line.startsWith("SBP|"))
                continue;
            const double got = line.section(QLatin1Char('|'), 1, 1).toDouble();
            const double total = line.section(QLatin1Char('|'), 2, 2).toDouble();
            if (total > 0) {
                m_active.insert(key, int(qMin(100.0, got * 100.0 / total)));
                emit changed();
            }
        }
    });
    connect(process, &QProcess::finished, this, [this, process, key, folder](int code, QProcess::ExitStatus status) {
        process->deleteLater();
        m_running.remove(key);
        m_active.remove(key);
        emit changed();
        for (const QString &line : QString::fromUtf8(process->readAllStandardOutput()).split('\n'))
            if (line.trimmed().startsWith("SBF|"))
                process->setProperty("savedTo", line.trimmed().mid(4));
        const QString path = process->property("savedTo").toString();
        QMetaObject::invokeMethod(this, [this] { next(); }, Qt::QueuedConnection);
        const bool ok = status == QProcess::NormalExit && code == 0 && QFileInfo::exists(path)
            && QFileInfo(path).absolutePath() == QFileInfo(folder).absoluteFilePath();
        if (!ok) {
            const QStringList err = QString::fromUtf8(process->readAllStandardError()).trimmed().split('\n');
            emit failed(key, err.isEmpty() || err.last().isEmpty() ? tr("yt-dlp stopped without saying why") : err.last().left(300));
            return;
        }
        if (m_store) {
            // Tie the file to the online song first, so indexing it finds
            // the song and not a new one.
            QSqlDatabase db = m_store->db();
            const QString title = QFileInfo(path).completeBaseName().section(" [", 0, -2);
            m_store->upsertOnline(key, title, QString(), 0);
            m_store->addAlias(Indexer::contentIdOf(path), key);
            Indexer::indexFile(db, path);
        }
        emit finished(key, path);
    });
    QStringList args{"--no-playlist", "--no-overwrites", "--extract-audio", "--audio-format", m_format,
                             "--audio-quality", "0", "--embed-metadata", "--newline", "--no-warnings",
                             "--paths", folder, "--output", "%(title).150B [%(id)s].%(ext)s",
                             "--progress", "--progress-template",
                             "download:SBP|%(progress.downloaded_bytes)s|%(progress.total_bytes,progress.total_bytes_estimate)s",
                             "--print", "after_move:SBF|%(filepath)s"};
    if (m_cutAds && key.startsWith("yt:"))
        args << "--sponsorblock-remove" << "sponsor,selfpromo,interaction,music_offtopic";
    process->start(m_ytdlp, args << Online::pageOf(key));
    return true;
}
