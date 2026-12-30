#pragma once

#include "kokoro.h"

#include <QHash>
#include <QObject>
#include <QVariantList>

#include <memory>

class QAudioOutput;
class QMediaPlayer;
class QNetworkAccessManager;
class QNetworkReply;

// Getting Piper voices, as the Python Songbook did (engine/voices.py): the
// catalogue of the rhasspy/piper-voices collection (190 voices, many
// languages), each heard first from its own short sample, downloaded into
// the voices folder, checked against its MD5, and removed again. The
// Piper program here is an older one that can't speak the newer voices (they
// spell some sounds with two letters), so a voice's small settings file is
// read first and such a voice is refused before its big download.
class Voices : public QObject {
    Q_OBJECT
    // key, name, language, quality, sizeMb, installed, compatible (true, false or null)
    Q_PROPERTY(QVariantList catalogue READ catalogue NOTIFY changed)
    Q_PROPERTY(bool loading READ loading NOTIFY changed)
    Q_PROPERTY(QString error READ error NOTIFY changed)
    // key -> percent, while it downloads
    Q_PROPERTY(QVariantMap downloading READ downloading NOTIFY changed)
    // The Kokoro packs on offer: key ("kokoro-full"), sizeMb, installed
    Q_PROPERTY(QVariantList packs READ packs NOTIFY changed)

public:
    Voices(const QString &voicesDir, const QString &repo = QStringLiteral("https://huggingface.co/rhasspy/piper-voices/resolve/main/"),
           QObject *parent = nullptr);
    ~Voices() override;

    QVariantList catalogue() const;
    bool loading() const { return m_loading; }
    QString error() const { return m_error; }
    QVariantMap downloading() const { return m_downloading; }

    // Read the catalogue (kept a week); `filter` narrows it by language or name.
    Q_INVOKABLE void load(bool fresh = false);
    Q_INVOKABLE void setFilter(const QString &filter);
    Q_INVOKABLE void download(const QString &key);
    // Only a voice downloaded here; the Python Songbook's stay where they are.
    Q_INVOKABLE bool remove(const QString &key);
    // Hear the voice's own sample, before downloading it.
    Q_INVOKABLE void sample(const QString &key);
    void setMuted(bool muted);

    // Whether this Piper can speak a voice, from its settings file.
    static bool speakable(const QByteArray &settings);

    // download() and remove() take a pack's key as they take a voice's.
    QVariantList packs() const;
    void setKokoro(const Kokoro::Source &source) { m_kokoro = source; }

signals:
    void changed();
    // A voice arrived (its model path), or couldn't (why).
    void downloaded(const QString &key, const QString &model);
    void failed(const QString &key, const QString &why);

private:
    void readCatalogue(const QByteArray &data);
    QString modelsDir() const { return m_dir + "/models"; }
    void finishFailed(const QString &key, const QString &why);
    // Kokoro: fetch a checked archive, unpack it, put its folder at `to`.
    void getPieces(const QString &key, QList<std::pair<Kokoro::Piece, QString>> pieces, qint64 done, qint64 whole);

    QString m_dir, m_repo, m_filter, m_error;
    QNetworkAccessManager *m_net;
    bool m_loading = false;
    struct Voice {
        QString key, name, language, quality, onnx, settings;
        qint64 bytes = 0;
        QByteArray md5;
    };
    QList<Voice> m_voices;
    QHash<QString, bool> m_compatible;
    QVariantMap m_downloading;
    std::unique_ptr<QAudioOutput> m_output;
    std::unique_ptr<QMediaPlayer> m_player;
    bool m_muted = false;
    Kokoro::Source m_kokoro = Kokoro::official();
};
