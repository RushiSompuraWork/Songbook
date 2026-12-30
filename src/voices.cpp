#include "voices.h"
#include <QRegularExpression>
#include "netguard.h"

#include <QAudioOutput>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMediaPlayer>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QProcess>
#include <QSaveFile>

namespace {

QNetworkRequest requestFor(const QUrl &url) {
    QNetworkRequest request(url);
    request.setHeader(QNetworkRequest::UserAgentHeader, "Songbook/0.1");
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    return request;
}

} // namespace

static constexpr qint64 kLargestVoice = 400 * 1024 * 1024;

Voices::Voices(const QString &voicesDir, const QString &repo, QObject *parent)
    : QObject(parent), m_dir(voicesDir), m_repo(repo), m_net(new QNetworkAccessManager(this)) {}

Voices::~Voices() = default;

bool Voices::speakable(const QByteArray &settings) {
    const QJsonObject cfg = QJsonDocument::fromJson(settings).object();
    if (cfg.contains("vowel_clusters"))
        return false;
    const QJsonObject map = cfg.value("phoneme_id_map").toObject();
    for (auto it = map.begin(); it != map.end(); ++it)
        if (it.key().toUcs4().size() > 1)
            return false;
    return true;
}

void Voices::load(bool fresh) {
    const QString kept = m_dir + "/voices.json";
    // The catalogue changes rarely: kept a week.
    if (!fresh && QFileInfo(kept).exists() && QFileInfo(kept).lastModified().daysTo(QDateTime::currentDateTime()) < 7) {
        QFile f(kept);
        if (f.open(QIODevice::ReadOnly)) {
            readCatalogue(f.readAll());
            return;
        }
    }
    m_loading = true;
    emit changed();
    QNetworkReply *reply = m_net->get(requestFor(QUrl(m_repo + "voices.json")));
    NetGuard::cap(reply);
    connect(reply, &QNetworkReply::finished, this, [this, reply, kept] {
        reply->deleteLater();
        m_loading = false;
        if (reply->error() != QNetworkReply::NoError) {
            m_error = reply->errorString();
            emit changed();
            return;
        }
        const QByteArray data = reply->readAll();
        QDir().mkpath(m_dir);
        QSaveFile f(kept);
        if (f.open(QIODevice::WriteOnly)) {
            f.write(data);
            f.commit();
        }
        readCatalogue(data);
    });
}

void Voices::readCatalogue(const QByteArray &data) {
    m_voices.clear();
    const QJsonObject all = QJsonDocument::fromJson(data).object();
    for (auto it = all.begin(); it != all.end(); ++it) {
        const QJsonObject v = it.value().toObject();
        const QJsonObject files = v.value("files").toObject();
        Voice voice;
        voice.key = it.key();
        // It becomes a file's name: nothing that could leave the folder.
        static const QRegularExpression plain("^[\\p{L}\\p{N}_][\\p{L}\\p{M}\\p{N}_.+-]{0,99}$");
        if (!plain.match(voice.key).hasMatch())
            continue;
        voice.name = v.value("name").toString();
        voice.quality = v.value("quality").toString();
        const QJsonObject lang = v.value("language").toObject();
        voice.language = lang.value("name_english").toString() + " (" + lang.value("country_english").toString() + ")";
        for (auto f = files.begin(); f != files.end(); ++f) {
            if (f.key().endsWith(".onnx")) {
                voice.onnx = f.key();
                voice.bytes = f.value().toObject().value("size_bytes").toInteger();
                voice.md5 = f.value().toObject().value("md5_digest").toString().toLatin1();
            } else if (f.key().endsWith(".onnx.json")) {
                voice.settings = f.key();
            }
        }
        // Only what names a model and its settings, on this site's own paths.
        if (!voice.onnx.isEmpty() && !voice.settings.isEmpty() && !voice.onnx.contains("..") && !voice.settings.contains(".."))
            m_voices << voice;
    }
    std::sort(m_voices.begin(), m_voices.end(), [](const Voice &a, const Voice &b) {
        return a.language == b.language ? a.key < b.key : QString::localeAwareCompare(a.language, b.language) < 0;
    });
    m_error.clear();
    emit changed();
}

QVariantList Voices::catalogue() const {
    QVariantList out, others;
    for (const Voice &v : m_voices) {
        if (!m_filter.isEmpty() && !v.language.contains(m_filter, Qt::CaseInsensitive)
            && !v.name.contains(m_filter, Qt::CaseInsensitive) && !v.key.contains(m_filter, Qt::CaseInsensitive))
            continue;
        const bool installed = QFileInfo::exists(modelsDir() + '/' + v.key + ".onnx");
        const QVariantMap row{{"key", v.key}, {"name", v.name}, {"language", v.language}, {"quality", v.quality},
                              {"sizeMb", qRound(v.bytes / 1e6)}, {"installed", installed},
                              {"compatible", m_compatible.contains(v.key) ? QVariant(m_compatible.value(v.key)) : QVariant()}};
        // Those the user has come first.
        (installed ? out : others) << row;
    }
    return out + others;
}

void Voices::setFilter(const QString &filter) {
    m_filter = filter.trimmed();
    emit changed();
}

void Voices::finishFailed(const QString &key, const QString &why) {
    m_downloading.remove(key);
    emit changed();
    emit failed(key, why);
}

QVariantList Voices::packs() const {
    QVariantList out;
    if (m_kokoro.engine.url.isEmpty())
        return out;
    const bool engine = QFileInfo(Kokoro::engineProgram(m_dir)).isExecutable();
    QVariantList speakers;    // to be heard before a pack is downloaded
    for (const auto &[speaker, accent] : Kokoro::speakers())
        speakers << QVariantMap{{"speaker", speaker}, {"name", Kokoro::nameOf(speaker)}, {"info", accent}};
    for (const Kokoro::Pack &p : m_kokoro.packs)
        out << QVariantMap{{"key", "kokoro-" + p.key},
                           {"speakers", speakers},
                           {"small", p.key == "small"},
                           {"sizeMb", qRound((p.piece.bytes + (engine ? 0 : m_kokoro.engine.bytes)) / 1e6)},
                           {"installed", engine && QFileInfo::exists(m_dir + "/kokoro/" + p.key + '/' + p.model)}};
    return out;
}

void Voices::getPieces(const QString &key, QList<std::pair<Kokoro::Piece, QString>> pieces, qint64 done, qint64 whole) {
    if (pieces.isEmpty()) {
        m_downloading.remove(key);
        emit changed();
        emit downloaded(key, "kokoro:" + key.section('-', 1) + ":af_bella");
        return;
    }
    const auto [piece, to] = pieces.takeFirst();
    const QString stage = m_dir + "/kokoro/.coming-" + key;
    QDir(stage).removeRecursively();
    QDir().mkpath(stage + "/out");
    auto *archive = new QFile(stage + "/archive.tar.bz2", this);
    const auto fail = [this, key, stage](const QString &why) {
        QDir(stage).removeRecursively();
        finishFailed(key, why);
    };
    if (!archive->open(QIODevice::WriteOnly)) {
        archive->deleteLater();
        return fail(tr("Can't write %1").arg(stage));
    }
    auto hash = std::make_shared<QCryptographicHash>(QCryptographicHash::Sha256);
    auto got = std::make_shared<qint64>(0);
    QNetworkReply *reply = m_net->get(requestFor(piece.url));
    reply->setReadBufferSize(1024 * 1024);
    const auto take = [reply, archive, hash, got, most = piece.bytes + 1024 * 1024] {
        const QByteArray chunk = reply->readAll();
        if ((*got += chunk.size()) > most)
            return reply->abort();
        hash->addData(chunk);
        archive->write(chunk);
    };
    connect(reply, &QNetworkReply::readyRead, this, take);
    connect(reply, &QNetworkReply::downloadProgress, this, [this, key, done, whole](qint64 now, qint64) {
        const int percent = int(qMin<qint64>(99, (done + now) * 100 / qMax<qint64>(1, whole)));
        if (m_downloading.contains(key) && m_downloading.value(key).toInt() != percent) {
            m_downloading.insert(key, percent);
            emit changed();
        }
    });
    connect(reply, &QNetworkReply::finished, this,
            [this, reply, archive, hash, take, fail, piece = piece, to = to, pieces, key, stage, done, whole] {
        reply->deleteLater();
        archive->deleteLater();
        if (reply->error() != QNetworkReply::NoError)
            return fail(reply->errorString());
        take();
        archive->close();
        if (hash->result().toHex() != piece.sha256)
            return fail(tr("The download came damaged; nothing was kept"));
        // Checked: unpack beside the voices, then move its one folder into place.
        auto *tar = new QProcess(this);
        const auto unpacked = [this, tar, fail, piece, to, pieces, key, stage, done, whole](bool ok) {
            tar->deleteLater();
            const QStringList inside = QDir(stage + "/out").entryList(QDir::Dirs | QDir::NoDotAndDotDot);
            QDir(to).removeRecursively();
            if (!ok || inside.size() != 1 || !QDir().rename(stage + "/out/" + inside.first(), to))
                return fail(tr("Couldn't unpack the download"));
            QDir(stage).removeRecursively();
            getPieces(key, pieces, done + piece.bytes, whole);
        };
        connect(tar, &QProcess::finished, this, [unpacked](int code, QProcess::ExitStatus status) {
            unpacked(status == QProcess::NormalExit && code == 0);
        });
        connect(tar, &QProcess::errorOccurred, this, [unpacked](QProcess::ProcessError error) {
            if (error == QProcess::FailedToStart)
                unpacked(false);
        });
        tar->start("tar", {"-xjf", stage + "/archive.tar.bz2", "-C", stage + "/out", "--no-same-owner"});
    });
}

void Voices::download(const QString &key) {
    for (const Kokoro::Pack &p : m_kokoro.packs) {
        if (key != "kokoro-" + p.key)
            continue;
        if (m_downloading.contains(key) || m_kokoro.engine.url.isEmpty())
            return;
        // The engine comes with the first pack. One download at a time uses it.
        QList<std::pair<Kokoro::Piece, QString>> pieces;
        qint64 whole = p.piece.bytes;
        if (!QFileInfo(Kokoro::engineProgram(m_dir)).isExecutable()) {
            pieces.append({m_kokoro.engine, m_dir + "/kokoro/engine"});
            whole += m_kokoro.engine.bytes;
        }
        pieces.append({p.piece, m_dir + "/kokoro/" + p.key});
        m_downloading.insert(key, 0);
        emit changed();
        getPieces(key, pieces, 0, whole);
        return;
    }
    const auto it = std::find_if(m_voices.begin(), m_voices.end(), [&](const Voice &v) { return v.key == key; });
    if (it == m_voices.end() || m_downloading.contains(key))
        return;
    const Voice voice = *it;
    m_downloading.insert(key, 0);
    emit changed();
    // The small settings file first: a voice this Piper can't speak stops here.
    QNetworkReply *reply = m_net->get(requestFor(QUrl(m_repo + voice.settings)));
    NetGuard::cap(reply);
    connect(reply, &QNetworkReply::finished, this, [this, reply, voice] {
        reply->deleteLater();
        if (reply->error() != QNetworkReply::NoError)
            return finishFailed(voice.key, reply->errorString());
        const QByteArray settings = reply->readAll();
        m_compatible.insert(voice.key, speakable(settings));
        if (!m_compatible.value(voice.key))
            return finishFailed(voice.key, tr("This voice needs a newer Piper than the one here"));
        // Then the model, into a file that only becomes the voice once whole
        // and checked.
        QDir().mkpath(modelsDir());
        auto *model = new QSaveFile(modelsDir() + '/' + voice.key + ".onnx", this);
        model->setDirectWriteFallback(false);
        if (!model->open(QIODevice::WriteOnly)) {
            model->deleteLater();
            return finishFailed(voice.key, tr("Can't write %1").arg(modelsDir()));
        }
        auto hash = std::make_shared<QCryptographicHash>(QCryptographicHash::Md5);
        // The largest voices are well under this; past what the list says, stop.
        const qint64 most = voice.bytes > 0 ? qMin(voice.bytes + 1024 * 1024, kLargestVoice) : kLargestVoice;
        QNetworkReply *big = m_net->get(requestFor(QUrl(m_repo + voice.onnx)));
        big->setReadBufferSize(1024 * 1024);
        auto got = std::make_shared<qint64>(0);
        connect(big, &QNetworkReply::readyRead, this, [big, model, hash, got, most] {
            const QByteArray chunk = big->readAll();
            if ((*got += chunk.size()) > most)
                return big->abort();
            hash->addData(chunk);
            model->write(chunk);
        });
        connect(big, &QNetworkReply::downloadProgress, this, [this, voice](qint64 got, qint64 total) {
            const qint64 whole = total > 0 ? total : voice.bytes;
            if (whole > 0 && m_downloading.contains(voice.key)) {
                m_downloading.insert(voice.key, int(got * 100 / whole));
                emit changed();
            }
        });
        connect(big, &QNetworkReply::finished, this, [this, big, model, hash, voice, settings] {
            big->deleteLater();
            model->deleteLater();
            const QByteArray rest = big->readAll();
            hash->addData(rest);
            model->write(rest);
            if (big->error() != QNetworkReply::NoError) {
                model->cancelWriting();
                return finishFailed(voice.key, big->errorString());
            }
            if (!voice.md5.isEmpty() && hash->result().toHex() != voice.md5) {
                model->cancelWriting();
                return finishFailed(voice.key, tr("The download came damaged; nothing was kept"));
            }
            QSaveFile json(modelsDir() + '/' + voice.key + ".onnx.json");
            if (!json.open(QIODevice::WriteOnly) || json.write(settings) < 0 || !json.commit() || !model->commit()) {
                QFile::remove(modelsDir() + '/' + voice.key + ".onnx.json");
                return finishFailed(voice.key, tr("Can't write %1").arg(modelsDir()));
            }
            m_downloading.remove(voice.key);
            emit changed();
            emit downloaded(voice.key, modelsDir() + '/' + voice.key + ".onnx");
        });
    });
}

bool Voices::remove(const QString &key) {
    for (const Kokoro::Pack &p : m_kokoro.packs) {
        if (key != "kokoro-" + p.key)
            continue;
        const QString dir = m_dir + "/kokoro/" + p.key;
        if (!QDir(dir).exists() || !QDir(dir).removeRecursively())
            return false;
        // With the last pack, the engine goes too.
        bool left = false;
        for (const Kokoro::Pack &other : m_kokoro.packs)
            left = left || QDir(m_dir + "/kokoro/" + other.key).exists();
        if (!left)
            QDir(m_dir + "/kokoro").removeRecursively();
        emit changed();
        return true;
    }
    const QString model = modelsDir() + '/' + key + ".onnx";
    if (key.contains('/') || !QFileInfo::exists(model))
        return false;
    QFile::remove(model + ".json");
    const bool gone = QFile::remove(model);
    emit changed();
    return gone;
}

void Voices::setMuted(bool muted) {
    m_muted = muted;
    if (m_output)
        m_output->setMuted(muted);
}

void Voices::sample(const QString &key) {
    QUrl clip;
    if (key.startsWith("kokoro:")) {    // Kokoro's come with Songbook
        const QString file = ":/voice-samples/" + key.mid(7) + ".ogg";
        if (!QFile::exists(file))
            return;
        clip = QUrl("qrc" + file);
    } else {
        const auto it = std::find_if(m_voices.begin(), m_voices.end(), [&](const Voice &v) { return v.key == key; });
        if (it == m_voices.end())
            return;
        // Each voice keeps a short clip beside its model.
        clip = QUrl(m_repo + it->onnx.section('/', 0, -2) + "/samples/speaker_0.mp3");
    }
    if (!m_player) {
        m_output = std::make_unique<QAudioOutput>();
        m_output->setMuted(m_muted);
        m_player = std::make_unique<QMediaPlayer>();
        m_player->setAudioOutput(m_output.get());
    }
    m_player->setSource(clip);
    m_player->play();
}
