#include "loudness.h"

#include <QDateTime>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QSaveFile>
#include <cmath>

Loudness::Loudness(const QString &cacheFile, const QString &ffmpeg, QObject *parent)
    : QObject(parent), m_cacheFile(cacheFile), m_ffmpeg(ffmpeg) {
    QFile file(cacheFile);
    if (file.open(QIODevice::ReadOnly))
        m_known = QJsonDocument::fromJson(file.readAll()).object();
    m_process.setProcessChannelMode(QProcess::MergedChannels);
    connect(&m_process, &QProcess::finished, this, [this](int code, QProcess::ExitStatus status) {
        const QString path = m_doing;
        m_doing.clear();
        const double lufs = status == QProcess::NormalExit && code == 0 ? parse(m_process.readAll()) : 0;
        // One that can't be measured is noted too, so it isn't tried forever.
        m_known.insert(path, QJsonObject{{"stamp", stampOf(path)}, {"lufs", lufs}});
        if (++m_unsaved >= 10 || m_queue.isEmpty())
            save();
        emit measured(path);
        next();
    });
}

Loudness::~Loudness() {
    stop();
    save();
}

QString Loudness::stampOf(const QString &path) {
    const QFileInfo info(path);
    return QString::number(info.size()) + '|' + QString::number(info.lastModified().toMSecsSinceEpoch());
}

double Loudness::gainOf(const QString &path) const {
    const QJsonObject one = m_known.value(path).toObject();
    const double lufs = one.value("lufs").toDouble();
    if (lufs >= 0 || lufs < -70 || one.value("stamp").toString() != stampOf(path))
        return 1;
    return std::min(1.0, std::pow(10.0, (target - lufs) / 20.0));
}

void Loudness::measure(const QStringList &paths) {
    for (int i = int(paths.size()) - 1; i >= 0; --i) {
        const QString &path = paths.at(i);
        if (!path.startsWith('/') || path == m_doing || m_known.value(path).toObject().value("stamp").toString() == stampOf(path))
            continue;
        m_queue.removeOne(path);
        m_queue.prepend(path);
    }
    next();
}

void Loudness::stop() {
    m_queue.clear();
    if (m_process.state() != QProcess::NotRunning) {
        m_process.blockSignals(true);
        m_process.kill();
        m_process.waitForFinished(1000);
        m_process.blockSignals(false);
        m_doing.clear();
    }
}

void Loudness::next() {
    if (!m_doing.isEmpty() || m_queue.isEmpty())
        return;
    m_doing = m_queue.takeFirst();
    // Gently: it must not be felt while the user works or plays.
    m_process.start("nice", {"-n", "19", m_ffmpeg, "-nostdin", "-hide_banner", "-nostats", "-threads", "1", "-i", m_doing,
                             "-vn", "-af", "ebur128=framelog=quiet", "-f", "null", "-"});
}

double Loudness::parse(const QByteArray &output) {
    static const QRegularExpression integrated(R"(Integrated loudness:\s*I:\s*(-?\d+(?:\.\d+)?) LUFS)");
    const auto match = integrated.match(QString::fromUtf8(output));
    return match.hasMatch() ? match.captured(1).toDouble() : 0;
}

void Loudness::save() {
    if (!m_unsaved || m_cacheFile.isEmpty())
        return;
    QSaveFile out(m_cacheFile);
    if (out.open(QIODevice::WriteOnly)) {
        out.write(QJsonDocument(m_known).toJson(QJsonDocument::Compact));
        if (out.commit())
            m_unsaved = 0;
    }
}
