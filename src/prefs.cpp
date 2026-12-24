#include "prefs.h"

#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>

Prefs::Prefs(const QString &file, QObject *parent)
    : QObject(parent),
      m_settings(file.isEmpty() ? std::make_unique<QSettings>("songbook", "songbook")
                                : std::make_unique<QSettings>(file, QSettings::IniFormat)) {}

QVariant Prefs::value(const QString &key, const QVariant &fallback) const {
    return m_settings->value(key, fallback);
}

void Prefs::setValue(const QString &key, const QVariant &value) {
    m_settings->setValue(key, value);
    emit changed(key);
}

void Prefs::adoptPython(const QString &prefsJson) {
    if (m_settings->value("adoptedPython").toBool())
        return;
    m_settings->setValue("adoptedPython", true);
    QFile file(prefsJson);
    if (!file.open(QIODevice::ReadOnly))
        return;
    const QJsonObject p = QJsonDocument::fromJson(file.readAll()).object();
    if (p.value("readerFont").toInt() > 0)
        m_settings->setValue("reader/font", p.value("readerFont").toInt());
    if (p.value("readerLineHeight").toDouble() > 0)
        m_settings->setValue("reader/lineHeight", p.value("readerLineHeight").toDouble());
    if (p.value("readerWidth").toInt() > 0)
        m_settings->setValue("reader/width", p.value("readerWidth").toInt());
    if (p.contains("pageMode"))
        m_settings->setValue("reader/pageMode", p.value("pageMode").toInt() != 0);
    // The voice it read aloud with, for read-aloud to take up.
    const QJsonObject voice = p.value("voice").toObject();
    if (!voice.value("model").toString().isEmpty())
        m_settings->setValue("voice/pythonModel", voice.value("model").toString());
    // Its pace was a Piper length: 0.8 read faster, at 1.25 times.
    if (voice.value("length_scale").toDouble() > 0)
        m_settings->setValue("voice/speed", 1.0 / voice.value("length_scale").toDouble());
}
