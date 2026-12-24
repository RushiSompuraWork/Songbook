#pragma once

#include <QElapsedTimer>
#include <QObject>
#include <QProcess>
#include <QTimer>
#include <QUrl>

#include <functional>

// A station saved to a file as it plays: ffmpeg reads the stream on its own,
// beside the player, into Music/Recordings. It stops when asked, when the
// stream ends, or after three hours.
class Recorder : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool recording READ recording NOTIFY changed)
    Q_PROPERTY(QString station READ station NOTIFY changed)
    Q_PROPERTY(int minutes READ minutes NOTIFY changed)

public:
    using Resolver = std::function<void(const QString &key, std::function<void(const QUrl &, const QString &)>)>;

    Recorder(const QString &musicRoot, const QString &ffmpeg = QStringLiteral("ffmpeg"), QObject *parent = nullptr);
    ~Recorder() override;
    void setResolver(Resolver resolver) { m_resolver = std::move(resolver); }

    bool recording() const { return !m_station.isEmpty(); }
    QString station() const { return m_station; }
    int minutes() const { return recording() ? int(m_since.elapsed() / 60000) : 0; }

    Q_INVOKABLE void start(const QString &key, const QString &name);
    Q_INVOKABLE void stop();

signals:
    void changed();
    void saved(const QString &path);
    void failed(const QString &why);

private:
    void end();

    QString m_root, m_ffmpeg, m_station, m_file;
    Resolver m_resolver;
    QProcess m_process;
    QElapsedTimer m_since;
    QTimer m_tick;
    int m_generation = 0;
};
