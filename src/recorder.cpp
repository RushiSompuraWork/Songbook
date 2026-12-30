#include "recorder.h"

#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QRegularExpression>

Recorder::Recorder(const QString &musicRoot, const QString &ffmpeg, QObject *parent)
    : QObject(parent), m_root(musicRoot), m_ffmpeg(ffmpeg) {
    m_tick.setInterval(15000);
    connect(&m_tick, &QTimer::timeout, this, &Recorder::changed);
    connect(&m_process, &QProcess::finished, this, &Recorder::end);
    connect(&m_process, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart)
            end();
    });
}

Recorder::~Recorder() {
    m_process.disconnect(this);
    if (m_process.state() != QProcess::NotRunning) {
        m_process.write("q");    // ffmpeg closes the file properly
        if (!m_process.waitForFinished(3000))
            m_process.kill();
    }
}

void Recorder::start(const QString &key, const QString &name) {
    if (recording() || !m_resolver || !key.startsWith("radio:"))
        return;
    m_station = name.isEmpty() ? tr("Station") : name;
    m_since.start();
    m_tick.start();
    emit changed();
    const int generation = ++m_generation;
    m_resolver(key, [this, generation](const QUrl &url, const QString &why) {
        if (generation != m_generation || !recording())
            return;    // stopped while the address was being found
        const QString folder = m_root + "/Recordings";
        if (url.isEmpty() || !(url.scheme() == "http" || url.scheme() == "https" || url.isLocalFile()) || !QDir().mkpath(folder)) {
            const QString reason = why.isEmpty() ? tr("its address can't be recorded") : why;
            m_station.clear();
            m_tick.stop();
            emit changed();
            emit failed(reason);
            return;
        }
        static const QRegularExpression unsafe(R"([/\\\x00-\x1f])");
        QString base = QString(m_station).replace(unsafe, " ").simplified().left(80);
        while (base.startsWith('.'))
            base.remove(0, 1);
        m_file = folder + '/' + base + QDateTime::currentDateTime().toString(" yyyy-MM-dd HH.mm.ss") + ".opus";
        QStringList args{"-hide_banner", "-loglevel", "error"};
        if (!url.isLocalFile())
            args << "-protocol_whitelist" << "http,https,httpproxy,tcp,tls,crypto,hls" << "-reconnect" << "1" << "-reconnect_streamed" << "1";
        args << "-i" << (url.isLocalFile() ? url.toLocalFile() : url.toString()) << "-vn" << "-c:a" << "libopus" << "-b:a" << "160k"
             << "-t" << "10800" << "-n" << m_file;
        m_process.start(m_ffmpeg, args);
    });
}

void Recorder::stop() {
    if (!recording())
        return;
    if (m_process.state() == QProcess::NotRunning) {
        ++m_generation;
        m_station.clear();
        m_tick.stop();
        emit changed();
        return;
    }
    m_process.write("q");
    QTimer::singleShot(5000, this, [this, generation = m_generation] {
        if (generation == m_generation && m_process.state() != QProcess::NotRunning)
            m_process.kill();
    });
}

void Recorder::end() {
    if (!recording())
        return;
    const QString why = QString::fromUtf8(m_process.readAllStandardError()).trimmed().section('\n', -1).left(200);
    m_station.clear();
    m_tick.stop();
    emit changed();
    if (QFileInfo(m_file).size() > 0)
        emit saved(m_file);
    else
        emit failed(why.isEmpty() ? tr("nothing came from the station") : why);
}
