#include "readaloud.h"

#include <QAudioOutput>
#include <QDir>
#include <QFileInfo>
#include <QMediaPlayer>
#include <QProcess>
#include <QProcessEnvironment>
#include <QRegularExpression>
#include <QSet>
#include <QTextToSpeech>
#include <QUrl>

#include <algorithm>
#include <cmath>

namespace {

QString keyOf(int block, int sentence) {
    return QString("%1:%2").arg(block).arg(sentence);
}

} // namespace

QStringList ReadAloud::sentencesOf(const QString &text) {
    static const QSet<QString> abbreviations{"mr", "mrs", "ms", "dr", "prof", "sr", "jr", "st", "vs", "etc", "mt", "no", "vol", "fig"};
    static const QRegularExpression spaces("\\s+", QRegularExpression::UseUnicodePropertiesOption);
    // Ordinary literals, not raw ones: the catalog test reads the sources and
    // would lose its way at a quote inside a raw string.
    static const QRegularExpression part("[^.!?]+[.!?]+['\")\\]]*|\\S[^.!?]*$", QRegularExpression::UseUnicodePropertiesOption);
    static const QRegularExpression trailing("[.'\")\\]]+$");
    QString t = text;
    t = t.replace(spaces, " ").trimmed();
    if (t.isEmpty())
        return {};
    QStringList parts;
    for (auto it = part.globalMatch(t); it.hasNext();)
        parts << it.next().captured();
    if (parts.isEmpty())
        parts << t;
    QStringList out;
    for (const QString &raw : parts) {
        const QString p = raw.trimmed();
        if (p.isEmpty())
            continue;
        // "Mr." or an initial doesn't end a sentence: what follows joins it.
        QString last = out.isEmpty() ? QString() : out.last().section(' ', -1);
        last = last.remove(trailing).toLower();
        if (!out.isEmpty() && (abbreviations.contains(last) || last.size() == 1))
            out.last() += ' ' + p;
        else
            out << p;
    }
    return out;
}

ReadAloud::ReadAloud(const QStringList &voiceDirs, const QString &voice, QObject *parent)
    : QObject(parent), m_voiceDirs(voiceDirs) {
    m_follow.setInterval(50);
    connect(&m_follow, &QTimer::timeout, this, &ReadAloud::followBook);
    findVoices();
    useVoice(voice);
}

ReadAloud::~ReadAloud() {
    for (const auto &p : m_making)
        if (p)
            p->kill();
}

QString ReadAloud::piperBinary() const {
#ifdef Q_OS_WIN
    const QString name = "piper/piper.exe";
#else
    const QString name = "piper/piper";
#endif
    for (const QString &dir : m_voiceDirs)
        if (QFileInfo(dir + '/' + name).isExecutable())
            return dir + '/' + name;
    return QString();
}

void ReadAloud::findVoices() {
    m_voices.clear();
    QSet<QString> seen;
    if (!piperBinary().isEmpty()) {
        for (const QString &dir : m_voiceDirs) {
            for (const QFileInfo &model : QDir(dir + "/models").entryInfoList({"*.onnx"}, QDir::Files, QDir::Name)) {
                // A model is only usable with its settings beside it.
                if (seen.contains(model.fileName()) || !QFileInfo::exists(model.absoluteFilePath() + ".json"))
                    continue;
                seen << model.fileName();
                m_voices.append(QVariantMap{{"id", model.absoluteFilePath()}, {"name", model.completeBaseName()}, {"engine", "Piper"}});
            }
        }
    }
    // The system's own voices, where it has a speech engine.
    if (!QTextToSpeech::availableEngines().isEmpty()) {
        if (!m_speech)
            m_speech = std::make_unique<QTextToSpeech>();
        for (const QVoice &v : m_speech->availableVoices())
            m_voices.append(QVariantMap{{"id", "system:" + v.name()}, {"name", v.name()}, {"engine", tr("System")}});
    }
    emit voicesChanged();
}

void ReadAloud::useVoice(const QString &voice) {
    QString chosen;
    for (const QVariant &v : m_voices)
        if (v.toMap().value("id") == voice)
            chosen = voice;
    if (chosen.isEmpty() && !m_voices.isEmpty())
        chosen = m_voices.first().toMap().value("id").toString();
    const bool same = chosen == m_voice;
    m_voice = chosen;
    if (m_voice.startsWith("system:") && m_speech) {
        for (const QVoice &v : m_speech->availableVoices())
            if ("system:" + v.name() == m_voice)
                m_speech->setVoice(v);
    }
    m_ready.clear();    // what was made was in the other voice
    emit voicesChanged();
    if (!same && m_reading && !m_listening)
        speakCurrent();
}

void ReadAloud::setSpeed(double speed) {
    const double s = std::clamp(std::round(speed * 10) / 10, 0.5, 2.0);
    if (qFuzzyCompare(s, m_speed))
        return;
    m_speed = s;
    if (m_speech)
        m_speech->setRate(std::clamp(s - 1.0, -1.0, 1.0));
    if (m_book)
        m_book->setPlaybackRate(s);
    emit speedChanged();
    // What was made ahead was made at the old pace.
    for (const QString &f : m_ready)
        QFile::remove(f);
    m_ready.clear();
    if (m_reading && !m_paused && !m_listening)
        speakCurrent();
}

void ReadAloud::faster(int tenths) {
    setSpeed(m_speed + tenths / 10.0);
}

void ReadAloud::refreshVoices() {
    const QString was = m_voice;
    findVoices();
    useVoice(was);
}

void ReadAloud::setMuted(bool muted) {
    m_muted = muted;
    if (m_output)
        m_output->setMuted(muted);
    if (m_speech)
        m_speech->setVolume(muted ? 0 : 1);
    if (m_bookOutput)
        m_bookOutput->setMuted(muted);
}

void ReadAloud::setError(const QString &error) {
    m_error = error;
    emit stateChanged();
}

QString ReadAloud::currentText() const {
    const QStringList s = sentencesOf(m_blocks.value(m_block));
    return s.value(m_sentence);
}

bool ReadAloud::nextPlace(int *block, int *sentence) const {
    int b = *block, s = *sentence + 1;
    while (b < m_blocks.size()) {
        if (s < sentencesOf(m_blocks.at(b)).size()) {
            *block = b;
            *sentence = s;
            return true;
        }
        ++b;
        s = 0;
    }
    return false;
}

void ReadAloud::start(const QStringList &blocks, int block, int sentence) {
    const bool fresh = !m_reading, wasListening = m_listening;
    const bool book = m_audiobook && !m_slices.isEmpty();
    stopSpeech();
    if (!book)
        stopBook();
    m_blocks = blocks;
    if (book) {
        if (fresh || !wasListening)
            emit note(tr("Playing the audiobook"));
        startBook(block, sentence);
        return;
    }
    // The user's audiobook doesn't have this chapter: the voice reads it, or not.
    if (m_audiobook && m_hasAudiobook) {
        if (!m_fillIn) {
            stop();
            emit note(tr("This chapter isn't in the audiobook"));
            return;
        }
        if (fresh || wasListening)
            emit note(tr("This chapter isn't in the audiobook: the voice reads it"));
    }
    if (m_reading) {
        m_reading = false;
        emit stateChanged();
    }
    if (m_voice.isEmpty()) {
        setError(tr("No voice to read with: set up Piper and a voice, or the system's speech"));
        return;
    }
    m_block = std::max(0, block);
    m_sentence = std::max(0, sentence);
    // A place past a paragraph's sentences (or an empty one) moves on.
    if (m_sentence >= sentencesOf(m_blocks.value(m_block)).size()) {
        int b = m_block, s = -1;
        if (!nextPlace(&b, &s)) {
            emit chapterEnded();
            return;
        }
        m_block = b;
        m_sentence = s;
    }
    m_reading = true;
    m_paused = false;
    m_error.clear();
    emit stateChanged();
    emit placeChanged();
    speakCurrent();
}

void ReadAloud::speakCurrent() {
    const int generation = ++m_generation;
    if (m_player)
        m_player->stop();
    if (m_voice.startsWith("system:")) {
        if (!m_speech)
            return setError(tr("The system's speech isn't available"));
        disconnect(m_speech.get(), &QTextToSpeech::stateChanged, this, nullptr);
        connect(m_speech.get(), &QTextToSpeech::stateChanged, this, [this, generation](QTextToSpeech::State state) {
            if (generation == m_generation && state == QTextToSpeech::Ready && m_reading && !m_paused)
                advance();
        });
        m_speech->say(currentText());
        return;
    }
    const QString key = keyOf(m_block, m_sentence);
    if (m_ready.contains(key))
        playFile(m_ready.value(key));
    else
        synthesize(m_block, m_sentence, currentText());
    // The next sentence is made while this one is heard.
    int b = m_block, s = m_sentence;
    if (nextPlace(&b, &s))
        synthesize(b, s, sentencesOf(m_blocks.at(b)).value(s));
}

void ReadAloud::synthesize(int block, int sentence, const QString &text) {
    const QString key = keyOf(block, sentence);
    if (m_ready.contains(key) || (m_making.contains(key) && m_making.value(key)))
        return;
    const QString binary = piperBinary();
    if (binary.isEmpty())
        return setError(tr("Piper isn't set up"));
    auto *process = new QProcess(this);
    m_making.insert(key, process);
    // Piper's own libraries sit beside it.
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    const QString libs = QFileInfo(binary).absolutePath();
    env.insert("LD_LIBRARY_PATH", libs + (env.contains("LD_LIBRARY_PATH") ? ':' + env.value("LD_LIBRARY_PATH") : QString()));
    process->setProcessEnvironment(env);
    const QString out = m_temp.filePath(QString("%1-%2-%3.wav").arg(block).arg(sentence).arg(m_generation));
    const QString voice = m_voice;
    connect(process, &QProcess::finished, this, [this, process, key, out, voice, block, sentence](int code, QProcess::ExitStatus) {
        process->deleteLater();
        m_making.remove(key);
        if (voice != m_voice)
            return;    // made in a voice since put down
        if (code != 0 || !QFileInfo::exists(out)) {
            const QStringList err = QString::fromUtf8(process->readAllStandardError()).trimmed().split('\n');
            setError(tr("Piper couldn't read that: %1").arg(err.last().left(200)));
            stop();
            return;
        }
        m_ready.insert(key, out);
        // The sentence it was made for is the one waiting to be heard.
        if (m_reading && block == m_block && sentence == m_sentence
            && (!m_player || m_player->playbackState() != QMediaPlayer::PlayingState))
            playFile(out);
    });
    // Piper's pace is a length: 0.5 reads twice as fast.
    process->start(binary, {"--model", m_voice, "--output_file", out,
                            "--length_scale", QString::number(1.0 / m_speed, 'f', 3)});
    process->write(text.toUtf8());
    process->closeWriteChannel();
}

void ReadAloud::playFile(const QString &file) {
    if (!m_player) {
        m_output = std::make_unique<QAudioOutput>();
        m_output->setMuted(m_muted);
        m_player = std::make_unique<QMediaPlayer>();
        m_player->setAudioOutput(m_output.get());
        connect(m_player.get(), &QMediaPlayer::mediaStatusChanged, this, [this](QMediaPlayer::MediaStatus status) {
            if (status == QMediaPlayer::EndOfMedia && m_reading && !m_paused)
                advance();
        });
    }
    if (m_paused)
        return;
    m_player->setSource(QUrl::fromLocalFile(file));
    m_player->play();
}

void ReadAloud::advance() {
    QFile::remove(m_ready.take(keyOf(m_block, m_sentence)));
    int b = m_block, s = m_sentence;
    if (!nextPlace(&b, &s)) {
        m_reading = false;
        // A sample heard to its end: the chosen voice again, and no chapter
        // ended (the reader would turn to the next one).
        if (!m_previewing.isNull()) {
            m_voice = m_previewing;
            m_previewing = QString();
            emit stateChanged();
            emit voicesChanged();
            return;
        }
        emit stateChanged();
        emit chapterEnded();
        return;
    }
    m_block = b;
    m_sentence = s;
    emit placeChanged();
    speakCurrent();
}

void ReadAloud::pause() {
    if (!m_reading || m_paused)
        return;
    m_paused = true;
    if (m_listening && m_book) {
        m_book->pause();
        m_follow.stop();
    }
    if (m_player)
        m_player->pause();
    if (m_speech && m_voice.startsWith("system:"))
        m_speech->pause();
    emit stateChanged();
}

void ReadAloud::resume() {
    if (!m_reading || !m_paused)
        return;
    m_paused = false;
    emit stateChanged();
    if (m_listening && m_book) {
        m_book->play();
        m_follow.start();
        return;
    }
    if (m_speech && m_voice.startsWith("system:"))
        m_speech->resume();
    else if (m_player && m_player->mediaStatus() != QMediaPlayer::NoMedia && m_player->mediaStatus() != QMediaPlayer::EndOfMedia)
        m_player->play();
    else
        speakCurrent();
}

void ReadAloud::stop() {
    if (!m_previewing.isNull()) {
        m_voice = m_previewing;
        m_previewing = QString();
        emit voicesChanged();
    }
    stopSpeech();
    stopBook();
    const bool was = m_reading;
    m_reading = false;
    m_paused = false;
    if (was)
        emit stateChanged();
}

void ReadAloud::stopSpeech() {
    ++m_generation;
    for (const auto &p : m_making)
        if (p) {
            p->disconnect(this);
            p->kill();
            p->deleteLater();
        }
    m_making.clear();
    for (const QString &f : m_ready)
        QFile::remove(f);
    m_ready.clear();
    if (m_player)
        m_player->stop();
    if (m_speech)
        m_speech->stop();
}

void ReadAloud::skip(int by) {
    if (m_listening && !m_playing.isEmpty()) {
        const auto samePlace = [this](int i, int j) {
            return m_playing.at(i).block == m_playing.at(j).block && m_playing.at(i).sentence == m_playing.at(j).sentence;
        };
        int j = m_slice;
        if (by > 0) {
            while (j < m_playing.size() && samePlace(j, m_slice))
                ++j;
            if (j >= m_playing.size())
                return;
        } else {
            while (j >= 0 && samePlace(j, m_slice))
                --j;
            if (j < 0)
                return;
            while (j > 0 && samePlace(j - 1, j))
                --j;
        }
        m_slice = j;
        m_block = m_playing.at(j).block;
        m_sentence = m_playing.at(j).sentence;
        emit placeChanged();
        seekSlice(j);
        return;
    }
    int b = m_block, s = m_sentence;
    if (by > 0) {
        if (!nextPlace(&b, &s))
            return;
    } else {
        // Back: the sentence before, in this paragraph or an earlier one.
        if (s > 0) {
            --s;
        } else {
            do {
                --b;
            } while (b >= 0 && sentencesOf(m_blocks.value(b)).isEmpty());
            if (b < 0)
                return;
            s = int(sentencesOf(m_blocks.at(b)).size()) - 1;
        }
    }
    m_block = b;
    m_sentence = s;
    emit placeChanged();
    if (m_reading && !m_paused)
        speakCurrent();
}

void ReadAloud::preview(const QString &voice) {
    stop();
    m_previewing = m_voice.isNull() ? QString("") : m_voice;
    m_voice = voice;
    m_blocks = {tr("This is how this voice sounds, reading your book.")};
    m_block = 0;
    m_sentence = 0;
    m_reading = true;
    emit stateChanged();
    speakCurrent();
}

// ── the audiobook ──

void ReadAloud::setAudiobook(bool on) {
    if (on == m_audiobook)
        return;
    m_audiobook = on;
    emit voicesChanged();
    if (m_reading)
        start(m_blocks, m_block, m_sentence);    // heard on from the same sentence
}

void ReadAloud::setFillIn(bool on) {
    if (on == m_fillIn)
        return;
    m_fillIn = on;
    emit voicesChanged();
}

void ReadAloud::setBookAudio(bool any) {
    if (any == m_hasAudiobook)
        return;
    m_hasAudiobook = any;
    emit voicesChanged();
}

void ReadAloud::setChapterAudio(const QVector<Audiobooks::Slice> &slices) {
    m_slices = slices;
    emit voicesChanged();
}

void ReadAloud::stopBook() {
    m_follow.stop();
    if (m_book)
        m_book->stop();
    m_seekTo = -1;
    m_listening = false;
}

void ReadAloud::seekSlice(int index) {
    m_seekTo = m_playing.at(index).start;
    m_seekWait = 0;
    m_book->setPosition(m_seekTo);
}

void ReadAloud::startBook(int block, int sentence) {
    m_playing = m_slices;
    // The first stretch at the place or after it.
    int index = -1;
    for (int i = 0; i < m_playing.size() && index < 0; ++i) {
        const Audiobooks::Slice &s = m_playing.at(i);
        if (s.block > block || (s.block == block && s.sentence >= sentence))
            index = i;
    }
    if (index < 0) {
        stopBook();
        m_reading = false;
        emit stateChanged();
        emit chapterEnded();
        return;
    }
    if (!m_book) {
        m_bookOutput = std::make_unique<QAudioOutput>();
        m_bookOutput->setMuted(m_muted);
        m_book = std::make_unique<QMediaPlayer>();
        m_book->setAudioOutput(m_bookOutput.get());
        m_book->setPitchCompensation(true);    // faster, not higher
        connect(m_book.get(), &QMediaPlayer::mediaStatusChanged, this, [this](QMediaPlayer::MediaStatus status) {
            if ((status == QMediaPlayer::LoadedMedia || status == QMediaPlayer::BufferedMedia) && m_seekTo >= 0)
                m_book->setPosition(m_seekTo);
            if (status == QMediaPlayer::EndOfMedia)
                followBook();
        });
        connect(m_book.get(), &QMediaPlayer::errorOccurred, this, [this](QMediaPlayer::Error, const QString &why) {
            if (!m_listening)
                return;
            stopBook();
            m_reading = false;
            setError(tr("The audiobook couldn't be played: %1").arg(why));
        });
    }
    const QUrl url = QUrl::fromLocalFile(m_playing.at(index).file);
    // Going on into the next chapter: the sound plays straight on, its
    // title and all, without a jump.
    const bool goingOn = m_book->source() == url && m_book->playbackState() != QMediaPlayer::StoppedState
                         && std::abs(m_book->position() - m_playing.at(index).start) <= 1500;
    if (m_book->source() != url)
        m_book->setSource(url);
    m_listening = true;
    m_reading = true;
    m_paused = false;
    m_error.clear();
    m_slice = index;
    m_block = m_playing.at(index).block;
    m_sentence = m_playing.at(index).sentence;
    if (goingOn)
        m_seekTo = -1;
    else
        seekSlice(index);
    m_book->setPlaybackRate(m_speed);
    m_book->play();
    m_follow.start();
    emit stateChanged();
    emit placeChanged();
}

void ReadAloud::followBook() {
    if (!m_book || !m_listening || !m_reading || m_paused || m_playing.isEmpty())
        return;
    const qint64 at = m_book->position();
    // Still on its way to where it was sent.
    if (m_seekTo >= 0) {
        if (std::abs(at - m_seekTo) > 1000 && m_book->mediaStatus() != QMediaPlayer::EndOfMedia) {
            if (++m_seekWait % 20 == 0)
                m_book->setPosition(m_seekTo);
            return;
        }
        m_seekTo = -1;
    }
    // The chapter's last words heard: the reader turns to the next one.
    if (at >= m_playing.last().end || m_book->mediaStatus() == QMediaPlayer::EndOfMedia) {
        m_book->pause();
        m_follow.stop();
        m_reading = false;
        emit stateChanged();
        emit chapterEnded();
        return;
    }
    // The sentence lit a little ahead of the position: sound reaches the
    // ear a moment after it is played, and the eye should not trail it.
    const qint64 heard = at + 120;
    int i = std::min<int>(m_slice, m_playing.size() - 1);
    if (heard < m_playing.at(i).start - 500)
        i = 0;
    while (i + 1 < m_playing.size() && m_playing.at(i + 1).start <= heard)
        ++i;
    m_slice = i;
    if (m_playing.at(i).block != m_block || m_playing.at(i).sentence != m_sentence) {
        m_block = m_playing.at(i).block;
        m_sentence = m_playing.at(i).sentence;
        emit placeChanged();
    }
}
