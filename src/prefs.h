#pragma once

#include <QObject>
#include <QSettings>
#include <QVariant>

// The app's own choices (reader size, page mode, voice…), in its settings
// file. The first time, the Python Songbook's choices come along.
class Prefs : public QObject {
    Q_OBJECT

public:
    // `file` empty: ~/.config/songbook/songbook.conf.
    explicit Prefs(const QString &file = QString(), QObject *parent = nullptr);

    Q_INVOKABLE QVariant value(const QString &key, const QVariant &fallback = QVariant()) const;
    Q_INVOKABLE void setValue(const QString &key, const QVariant &value);
    QSettings &settings() { return *m_settings; }

    // Take the Python Songbook's reader choices (its prefs.json), once.
    void adoptPython(const QString &prefsJson);

signals:
    void changed(const QString &key);

private:
    std::unique_ptr<QSettings> m_settings;
};
