#include "dictionary.h"
#include "netguard.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QPointer>
#include <QProcess>
#include <QSaveFile>
#include <QTextLayout>
#include <QUrl>

Dictionary::Dictionary(const QString &cacheFile, const QString &api, QObject *parent)
    : QObject(parent), m_cacheFile(cacheFile), m_api(api), m_net(new QNetworkAccessManager(this)) {
    QFile kept(cacheFile);
    if (!cacheFile.isEmpty() && kept.open(QIODevice::ReadOnly)) {
        const QJsonObject o = QJsonDocument::fromJson(kept.readAll()).object();
        for (auto it = o.begin(); it != o.end(); ++it)
            m_kept.insert(it.key(), it.value().toObject().toVariantMap());
    }
}

void Dictionary::setEnabled(bool on) {
    if (on == m_enabled)
        return;
    m_enabled = on;
    emit enabledChanged();
}

void Dictionary::setLanguage(const QString &language) {
    if (language == m_language || language.size() < 2 || language.size() > 3)
        return;
    m_language = language;
    emit enabledChanged();
}

void Dictionary::setSource(const QString &source) {
    const QString to = source == "online" || source == "offline" ? source : QStringLiteral("auto");
    if (to == m_source)
        return;
    m_source = to;
    emit enabledChanged();
}

QVariantMap Dictionary::parseWiktionary(const QByteArray &json) {
    // {entries: [{partOfSpeech, senses: [{definition, examples: []}]}]}
    QVariantList meanings;
    for (const QJsonValue &e : QJsonDocument::fromJson(json).object().value("entries").toArray()) {
        QVariantList definitions;
        for (const QJsonValue &s : e.toObject().value("senses").toArray()) {
            const QString text = s.toObject().value("definition").toString().simplified();
            if (text.isEmpty() || definitions.size() >= 3)
                continue;
            definitions << QVariantMap{{"text", text.left(600)},
                                       {"example", s.toObject().value("examples").toArray().at(0).toString().simplified().left(200)}};
        }
        if (!definitions.isEmpty() && meanings.size() < 6)
            meanings << QVariantMap{{"part", e.toObject().value("partOfSpeech").toString().left(24)}, {"definitions", definitions}};
    }
    return meanings.isEmpty() ? QVariantMap() : QVariantMap{{"meanings", meanings}};
}

// The dictionaries on this computer, read by sdcv; `why` is said when they
// have nothing either.
void Dictionary::offline(const QString &word, const QString &key, const QString &why) {
    auto *process = new QProcess(this);
    const int generation = m_generation;
    const auto done = [this, process, word, key, why, generation] {
        process->deleteLater();
        if (generation != m_generation)
            return;
        QVariantList meanings;
        for (const QJsonValue &v : QJsonDocument::fromJson(process->readAllStandardOutput()).array()) {
            const QString text = v.toObject().value("definition").toString().simplified();
            if (!text.isEmpty() && meanings.size() < 6)
                meanings << QVariantMap{{"part", v.toObject().value("dict").toString().left(40)},
                                        {"definitions", QVariantList{QVariantMap{{"text", text.left(600)}, {"example", QString()}}}}};
        }
        if (meanings.isEmpty()) {
            m_loading = false;
            m_error = why;
            emit changed();
            return;
        }
        const QVariantMap entry{{"meanings", meanings}};
        m_kept.insert(key, entry);
        save();
        show(word, entry);
    };
    connect(process, &QProcess::finished, this, done);
    connect(process, &QProcess::errorOccurred, this, [done](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart)
            done();
    });
    process->start(m_offline, {"--non-interactive", "--json-output", "--utf8-output", "--", word});
}

QString Dictionary::clean(const QString &word) {
    // Letters (and marks, for words written with them) at both ends; an
    // apostrophe or hyphen inside stays ("wasn't", "well-known").
    QString w = word.trimmed();
    while (!w.isEmpty() && !(w.front().isLetterOrNumber()))
        w.remove(0, 1);
    while (!w.isEmpty() && !(w.back().isLetterOrNumber() || w.back().isMark()))
        w.chop(1);
    w.replace(QChar(0x2019), '\'');
    return w.toLower();
}

QString Dictionary::wordAt(const QString &text, qreal width, int pixelSize, qreal lineHeight, qreal x, qreal y) {
    if (text.isEmpty() || width <= 0)
        return QString();
    QFont font = QGuiApplication::font();
    font.setPixelSize(std::max(1, pixelSize));
    QTextLayout layout(text, font);
    QTextOption option;
    option.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
    layout.setTextOption(option);
    // Laid out as a Text item lays it out: lines the width, spaced by the
    // line height (a share of each line's own height).
    layout.beginLayout();
    qreal top = 0;
    int at = -1;
    for (QTextLine line = layout.createLine(); line.isValid(); line = layout.createLine()) {
        line.setLineWidth(width);
        line.setPosition(QPointF(0, top));
        const qreal step = line.height() * (lineHeight > 0 ? lineHeight : 1.0);
        if (at < 0 && y >= top && y < top + step)
            at = line.xToCursor(x, QTextLine::CursorOnCharacter);
        top += step;
    }
    layout.endLayout();
    if (at < 0 || at >= text.size())
        return QString();
    const auto inWord = [&text](int i) {
        const QChar c = text.at(i);
        return c.isLetterOrNumber() || c.isMark() || ((c == '\'' || c == QChar(0x2019) || c == '-')
                                                       && i > 0 && i + 1 < text.size() && text.at(i - 1).isLetter() && text.at(i + 1).isLetter());
    };
    if (!inWord(at))
        return QString();
    int from = at, to = at;
    while (from > 0 && inWord(from - 1))
        --from;
    while (to + 1 < text.size() && inWord(to + 1))
        ++to;
    return text.mid(from, to - from + 1);
}

QVariantMap Dictionary::parse(const QByteArray &json) {
    // [{word, phonetic, phonetics: [{text}], meanings: [{partOfSpeech,
    // definitions: [{definition, example}]}]}]; or {title: "No Definitions Found"}.
    const QJsonArray entries = QJsonDocument::fromJson(json).array();
    QString phonetic;
    QVariantList meanings;
    QHash<QString, int> parts;    // a part of speech once, its definitions together
    for (const QJsonValue &e : entries) {
        const QJsonObject entry = e.toObject();
        if (phonetic.isEmpty())
            phonetic = entry.value("phonetic").toString();
        for (const QJsonValue &p : entry.value("phonetics").toArray())
            if (phonetic.isEmpty())
                phonetic = p.toObject().value("text").toString();
        for (const QJsonValue &m : entry.value("meanings").toArray()) {
            const QJsonObject meaning = m.toObject();
            const QString part = meaning.value("partOfSpeech").toString();
            QVariantList definitions;
            for (const QJsonValue &d : meaning.value("definitions").toArray()) {
                const QString text = d.toObject().value("definition").toString().trimmed();
                if (!text.isEmpty())
                    definitions << QVariantMap{{"text", text}, {"example", d.toObject().value("example").toString().trimmed()}};
            }
            if (definitions.isEmpty())
                continue;
            if (parts.contains(part)) {
                QVariantMap kept = meanings.at(parts.value(part)).toMap();
                kept.insert("definitions", kept.value("definitions").toList() + definitions);
                meanings[parts.value(part)] = kept;
            } else {
                parts.insert(part, int(meanings.size()));
                meanings << QVariantMap{{"part", part}, {"definitions", definitions}};
            }
        }
    }
    return {{"phonetic", phonetic}, {"meanings", meanings}};
}

void Dictionary::show(const QString &word, const QVariantMap &entry) {
    m_word = word;
    m_loading = false;
    m_phonetic = entry.value("phonetic").toString();
    m_meanings = entry.value("meanings").toList();
    m_error = m_meanings.isEmpty() ? tr("Not in the dictionary") : QString();
    emit changed();
}

void Dictionary::lookUp(const QString &asked) {
    const QString word = clean(asked);
    ++m_generation;
    if (word.isEmpty())
        return;
    // English keeps the plain word as its key, as before.
    const QString key = m_language == "en" ? word : m_language + ':' + word;
    if (m_kept.contains(key))
        return show(word, m_kept.value(key));
    m_word = word;
    m_phonetic.clear();
    m_meanings.clear();
    if (!m_enabled) {
        m_loading = false;
        m_error = tr("Word meanings are off (Settings)");
        emit changed();
        return;
    }
    m_loading = true;
    m_error.clear();
    emit changed();
    const QString none = tr("No offline dictionary has it (they need sdcv and dictionaries)");
    if (m_source == "offline")
        return offline(word, key, none);
    const QString base = m_language == "en" ? m_api : m_wiki + m_language + '/';
    QNetworkRequest request(QUrl(base + QString::fromUtf8(QUrl::toPercentEncoding(word))));
    request.setHeader(QNetworkRequest::UserAgentHeader, "Songbook/1.0");
    request.setTransferTimeout(10000);
    QNetworkReply *reply = m_net->get(request);
    NetGuard::cap(reply);
    const int generation = m_generation;
    connect(reply, &QNetworkReply::finished, this, [this, reply, word, key, generation] {
        reply->deleteLater();
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const QByteArray body = reply->readAll();
        // Not known (the dictionary answers 404) is an answer: kept too.
        const bool answered = reply->error() == QNetworkReply::NoError || status == 404;
        if (!answered) {
            if (generation != m_generation)
                return;
            const QString why = tr("Couldn't reach the dictionary: %1").arg(reply->errorString());
            if (m_source == "auto")
                return offline(word, key, why);
            m_loading = false;
            m_error = why;
            emit changed();
            return;
        }
        const QVariantMap entry = m_language == "en" ? parse(body) : parseWiktionary(body);
        m_kept.insert(key, entry);
        save();
        if (generation == m_generation)
            show(word, entry);
    });
}

void Dictionary::save() {
    if (m_cacheFile.isEmpty())
        return;
    QJsonObject kept;
    for (auto it = m_kept.cbegin(); it != m_kept.cend(); ++it)
        kept.insert(it.key(), QJsonObject::fromVariantMap(it.value()));
    QDir().mkpath(QFileInfo(m_cacheFile).absolutePath());
    QSaveFile out(m_cacheFile);
    if (out.open(QIODevice::WriteOnly)) {
        out.write(QJsonDocument(kept).toJson(QJsonDocument::Compact));
        out.commit();
    }
}
