#pragma once

#include <QHash>
#include <QJsonObject>
#include <QObject>
#include <QProcess>
#include <QStringList>

// How loud each song file is, measured by ffmpeg (EBU R128) a file at a time
// in the background and kept, so the loud ones can be turned down to sit
// with the rest. Sound can only be turned down here, never up.
class Loudness : public QObject {
    Q_OBJECT

public:
    static constexpr double target = -16.0;    // LUFS

    explicit Loudness(const QString &cacheFile, const QString &ffmpeg = QStringLiteral("ffmpeg"), QObject *parent = nullptr);
    ~Loudness() override;

    // What to multiply the volume by: 1 until the file has been measured.
    double gainOf(const QString &path) const;
    // Measure these (those not yet known), the first of them next.
    void measure(const QStringList &paths);
    void stop();
    // The integrated loudness in ffmpeg's summary; 0 when there is none.
    static double parse(const QByteArray &output);

signals:
    void measured(const QString &path);

private:
    static QString stampOf(const QString &path);
    void next();
    void save();

    QString m_cacheFile, m_ffmpeg, m_doing;
    QJsonObject m_known;    // path -> {stamp, lufs}
    QStringList m_queue;
    QProcess m_process;
    int m_unsaved = 0;
};
