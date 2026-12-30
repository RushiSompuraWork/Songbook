#include "mixes.h"

#include "genres.h"
#include "player.h"
#include "store.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>
#include <QProcess>
#include <QSaveFile>

Mixes::Mixes(Store *store, Player *player, const QString &ytdlp, const QString &keptFile, QObject *parent)
    : QObject(parent), m_store(store), m_player(player), m_ytdlp(ytdlp), m_keptFile(keptFile) {
    QFile file(keptFile);
    if (!keptFile.isEmpty() && file.open(QIODevice::ReadOnly))
        for (const QJsonValue &v : QJsonDocument::fromJson(file.readAll()).array())
            m_kept << v.toObject().toVariantMap();
    if (m_player) {
        connect(m_player, &Player::songChanged, this, &Mixes::onSong);
        // Something played: the mix's songs can be heard.
        connect(m_player, &Player::playingChanged, this, [this] {
            if (m_player->playing())
                m_unplayed = 0;
        });
    }
}

Mixes::~Mixes() {
    if (m_fetching) {
        m_fetching->disconnect(this);
        m_fetching->kill();
        m_fetching->waitForFinished(1000);
    }
}

QVariantList Mixes::mixes() const {
    QVariantList rows;
    for (const QVariantMap &m : m_kept)
        rows << QVariantMap{{"kind", "mix"}, {"id", m.value("id")}, {"name", m.value("name")}, {"path", "mix:" + m.value("id").toString()},
                            {"source", QLocale().toString(QDateTime::fromMSecsSinceEpoch(m.value("at").toLongLong()).date(), QLocale::ShortFormat)}};
    return rows;
}

void Mixes::start(const QString &path, const QString &name) {
    if (m_fetching)
        return;
    m_error.clear();
    if (!QFileInfo(m_ytdlp).isExecutable()) {
        m_error = tr("Online songs need yt-dlp, which isn't installed");
        emit changed();
        emit failed(m_error);
        return;
    }
    if (path.startsWith("yt:"))
        return fetchMix(path.mid(3), true, name);
    // The user's own song (or a station's): found on YouTube first, by its name.
    const auto [title, artist] = Genres::songOf(name, QString());
    const QString words = (title + ' ' + artist).simplified();
    if (words.isEmpty()) {
        m_error = tr("Nothing to start a mix from");
        emit changed();
        emit failed(m_error);
        return;
    }
    auto *search = new QProcess(this);
    m_fetching = search;
    emit changed();
    connect(search, &QProcess::finished, this, [this, search, name](int code, QProcess::ExitStatus) {
        search->deleteLater();
        m_fetching = nullptr;
        const QJsonObject first = QJsonDocument::fromJson(search->readAllStandardOutput().split('\n').value(0)).object();
        const QString id = first.value("id").toString();
        if (code != 0 || id.isEmpty()) {
            m_error = tr("Couldn't find “%1” on YouTube").arg(name);
            emit changed();
            emit failed(m_error);
            return;
        }
        fetchMix(id, true, name);
    });
    search->start(m_ytdlp, {"--flat-playlist", "-j", "--no-warnings", "ytsearch1:" + words});
}

void Mixes::fetchMix(const QString &id, bool first, const QString &name) {
    auto *process = new QProcess(this);
    m_fetching = process;
    emit changed();
    connect(process, &QProcess::finished, this, [this, process, id, first, name](int code, QProcess::ExitStatus) {
        process->deleteLater();
        m_fetching = nullptr;
        QStringList keys;
        QVariantMap titles;
        for (const QByteArray &line : process->readAllStandardOutput().split('\n')) {
            const QJsonObject o = QJsonDocument::fromJson(line).object();
            const QString songId = o.value("id").toString();
            const QString title = o.value("title").toString();
            if (songId.isEmpty() || title.isEmpty())
                continue;
            const QString key = "yt:" + songId;
            // Heard in this mix already (or the song it went on from): passed over.
            if (!first && m_heard.contains(key))
                continue;
            if (keys.contains(key))
                continue;
            keys << key;
            titles.insert(key, title);
            if (m_store)
                m_store->upsertOnline(key, title, o.value("channel").toString(o.value("uploader").toString()),
                                      qint64(o.value("duration").toDouble() * 1000));
        }
        if (code != 0 || keys.isEmpty()) {
            m_error = tr("YouTube gave no mix for it");
            emit changed();
            emit failed(m_error);
            return;
        }
        // Its own changes to the queue aren't a song changing (they would
        // fetch more at once).
        m_updating = true;
        if (m_player)
            m_player->setTitles(titles);
        // More for a mix no longer playing (stopped, or something else on):
        // left out, rather than put in place of the user's queue.
        if (!first && (!m_active || !m_player || !m_player->active() || !m_heard.contains(m_player->path()))) {
            emit changed();
            return;
        }
        if (first) {
            m_heard = QSet<QString>(keys.cbegin(), keys.cend());
            m_active = true;
            m_unplayed = 0;
            remember(id, name.isEmpty() ? titles.value(keys.first()).toString() : name);
            if (m_player)
                m_player->playQueue(keys);
            emit started(name.isEmpty() ? titles.value(keys.first()).toString() : name);
        } else {
            for (const QString &k : keys)
                m_heard.insert(k);
            if (m_player)
                m_player->addToEnd(keys);
        }
        m_updating = false;
        emit changed();
    });
    process->start(m_ytdlp, {"--flat-playlist", "-j", "--no-warnings", "--playlist-end", QString::number(perFetch),
                             QString("https://www.youtube.com/watch?v=%1&list=RD%1").arg(id)});
}

void Mixes::onSong() {
    if (!m_active || !m_player || m_updating)
        return;
    const QString path = m_player->path();
    // Something else is playing now: the mix is over.
    if (!m_heard.contains(path)) {
        m_active = false;
        return;
    }
    // A few songs from the end: more, from the mix of the song playing.
    if (!m_fetching && m_player->queueIndex() >= m_player->queueLength() - 5 && path.startsWith("yt:")) {
        // Its songs aren't playing (skipped one after another): not fetched
        // on and on.
        if (++m_unplayed > 2) {
            m_active = false;
            m_unplayed = 0;
            m_error = tr("This mix's songs won't play");
            emit failed(m_error);
            emit changed();
            return;
        }
        fetchMix(path.mid(3), false, QString());
    }
}

void Mixes::remember(const QString &id, const QString &name) {
    for (int i = 0; i < m_kept.size(); ++i)
        if (m_kept.at(i).value("id") == id)
            m_kept.removeAt(i--);
    m_kept.prepend({{"id", id}, {"name", name}, {"at", QDateTime::currentMSecsSinceEpoch()}});
    while (m_kept.size() > 20)
        m_kept.removeLast();
    save();
}

void Mixes::forget(const QString &id) {
    for (int i = 0; i < m_kept.size(); ++i)
        if (m_kept.at(i).value("id") == id)
            m_kept.removeAt(i--);
    save();
    emit changed();
}

void Mixes::save() {
    if (m_keptFile.isEmpty())
        return;
    QJsonArray all;
    for (const QVariantMap &m : m_kept)
        all << QJsonObject::fromVariantMap(m);
    QDir().mkpath(QFileInfo(m_keptFile).absolutePath());
    QSaveFile out(m_keptFile);
    if (out.open(QIODevice::WriteOnly)) {
        out.write(QJsonDocument(all).toJson(QJsonDocument::Indented));
        out.commit();
    }
}
