#pragma once

#include <QHash>
#include <QObject>
#include <QVariantList>
#include <QVariantMap>

class QNetworkAccessManager;

// What a word means, for the reader: asked of an online dictionary (the free
// one Songbook v1 used, English), one word at a time. A word looked up is
// kept, so the same word isn't asked for twice; there is no dictionary of
// its own on the computer (that may come later).
class Dictionary : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString word READ word NOTIFY changed)
    Q_PROPERTY(bool loading READ loading NOTIFY changed)
    Q_PROPERTY(QString error READ error NOTIFY changed)
    Q_PROPERTY(QString phonetic READ phonetic NOTIFY changed)
    // Each part of speech: {part, definitions: [{text, example}]}.
    Q_PROPERTY(QVariantList meanings READ meanings NOTIFY changed)
    // The user may turn it off: the word is sent to a website.
    Q_PROPERTY(bool enabled READ enabled WRITE setEnabled NOTIFY enabledChanged)
    // The language of the words asked about ("en", "hi", "gu"…), and where to
    // ask: "auto" (online, else offline), "online", or "offline" (sdcv, so
    // the word never leaves the computer).
    Q_PROPERTY(QString language READ language WRITE setLanguage NOTIFY enabledChanged)
    Q_PROPERTY(QString source READ source WRITE setSource NOTIFY enabledChanged)

public:
    // `cacheFile`: where looked-up words are kept; `api`: the dictionary's
    // address, the word put at its end (a test gives its own).
    explicit Dictionary(const QString &cacheFile = QString(),
                        const QString &api = QStringLiteral("https://api.dictionaryapi.dev/api/v2/entries/en/"),
                        QObject *parent = nullptr);

    QString word() const { return m_word; }
    bool loading() const { return m_loading; }
    QString error() const { return m_error; }
    QString phonetic() const { return m_phonetic; }
    QVariantList meanings() const { return m_meanings; }
    bool enabled() const { return m_enabled; }
    QString language() const { return m_language; }
    void setLanguage(const QString &language);
    QString source() const { return m_source; }
    void setSource(const QString &source);
    // Another language's answer, from Wiktionary (freedictionaryapi.com).
    static QVariantMap parseWiktionary(const QByteArray &json);
    // Where other languages are asked, and the offline program (for tests).
    void setOthers(const QString &wiki, const QString &offline) { m_wiki = wiki; m_offline = offline; }
    void setEnabled(bool on);

    Q_INVOKABLE void lookUp(const QString &word);
    // A word as it is looked for: no quotes or stops around it, small letters.
    Q_INVOKABLE static QString clean(const QString &word);
    // The word at a point in a paragraph shown in a Text item of this width,
    // font size and line spacing (Text can't say it itself).
    Q_INVOKABLE static QString wordAt(const QString &text, qreal width, int pixelSize, qreal lineHeight, qreal x, qreal y);
    // The dictionary's answer, as meanings (empty: it doesn't know the word).
    static QVariantMap parse(const QByteArray &json);

signals:
    void changed();
    void enabledChanged();

private:
    void show(const QString &word, const QVariantMap &entry);
    void save();
    void offline(const QString &word, const QString &key, const QString &why);

    QString m_cacheFile, m_api;
    QString m_language = "en", m_source = "auto";
    QString m_wiki = "https://freedictionaryapi.com/api/v1/entries/", m_offline = "sdcv";
    QNetworkAccessManager *m_net;
    QHash<QString, QVariantMap> m_kept;
    QString m_word, m_error, m_phonetic;
    QVariantList m_meanings;
    bool m_loading = false, m_enabled = true;
    int m_generation = 0;
};
