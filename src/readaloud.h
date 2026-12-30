#pragma once

#include "audiobooks.h"

#include <QCoreApplication>
#include <QObject>
#include <QPointer>
#include <QStringList>
#include <QTemporaryDir>
#include <QTimer>
#include <QVariantList>

#include <memory>

class QAudioOutput;
class QMediaPlayer;
class QProcess;
class QTextToSpeech;

// Reading a book aloud, a sentence at a time, the spoken sentence shown. The
// voice is Piper (a small program and a voice model on disk, as the Python
// Songbook used, its voices found where it kept them) or, without one, the
// system's own speech (Qt TextToSpeech: Windows, macOS, speech-dispatcher).
// Piper makes each sentence into sound a sentence ahead, so they follow
// without a gap.
class ReadAloud : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool reading READ reading NOTIFY stateChanged)
    Q_PROPERTY(bool paused READ paused NOTIFY stateChanged)
    Q_PROPERTY(int block READ block NOTIFY placeChanged)
    Q_PROPERTY(int sentence READ sentence NOTIFY placeChanged)
    Q_PROPERTY(QVariantList voices READ voices NOTIFY voicesChanged)
    Q_PROPERTY(QString voice READ voice NOTIFY voicesChanged)
    Q_PROPERTY(QString error READ error NOTIFY stateChanged)
    // How fast it reads: 1 is the voice's own pace, 0.5 to 2.
    Q_PROPERTY(double speed READ speed WRITE setSpeed NOTIFY speedChanged)
    // The user's audiobook of the open book (abogen's), heard instead of a voice
    // where a chapter has one; `audiobook` is the user's choice to hear it.
    Q_PROPERTY(bool audiobook READ audiobook WRITE setAudiobook NOTIFY voicesChanged)
    Q_PROPERTY(bool hasAudiobook READ hasAudiobook NOTIFY voicesChanged)
    Q_PROPERTY(bool chapterHasAudio READ chapterHasAudio NOTIFY voicesChanged)
    // Chapters with no audio: the voice reads them (else reading stops).
    Q_PROPERTY(bool fillIn READ fillIn WRITE setFillIn NOTIFY voicesChanged)
    // The audiobook is what is being heard now.
    Q_PROPERTY(bool listening READ listening NOTIFY stateChanged)

public:
    // `voiceDirs`: where Piper and its voice models are looked for (each
    // holding piper/ and models/). `voice`: the model, or "system:<name>".
    ReadAloud(const QStringList &voiceDirs, const QString &voice, QObject *parent = nullptr);
    ~ReadAloud() override;
    // A test's stand-in for this program, which speaks Kokoro (kokorosay.h).
    void useKokoroHelper(const QString &program) { m_kokoroHelper = program; }
    void useSystemPiper() { m_systemPiper = true; findVoices(); }

    // A paragraph's sentences, as the Python Songbook's reader split them
    // (tests/fixtures/sentence_cases.json): a saved place counts these.
    Q_INVOKABLE static QStringList sentencesOf(const QString &text);

    bool reading() const { return m_reading; }
    bool paused() const { return m_paused; }
    int block() const { return m_block; }
    int sentence() const { return m_sentence; }
    QVariantList voices() const { return m_voices; }
    // The chosen voice (while a sample plays, still the chosen one).
    QString voice() const { return m_previewing.isNull() ? m_voice : m_previewing; }
    QString error() const { return m_error; }
    double speed() const { return m_speed; }
    void setSpeed(double speed);
    // Faster or slower by a tenth.
    Q_INVOKABLE void faster(int tenths);
    // Look again for voices: one was downloaded or taken away.
    Q_INVOKABLE void refreshVoices();

    // Read `blocks` (a chapter's paragraphs) from a paragraph and sentence on.
    Q_INVOKABLE void start(const QStringList &blocks, int block, int sentence = 0);
    Q_INVOKABLE void pause();
    Q_INVOKABLE void resume();
    Q_INVOKABLE void stop();
    // A sentence on (+1) or back (-1), across paragraphs.
    Q_INVOKABLE void skip(int by);
    Q_INVOKABLE void useVoice(const QString &voice);
    // Say a sample in a voice, to hear it before choosing it.
    Q_INVOKABLE void preview(const QString &voice);
    void setMuted(bool muted);

    bool audiobook() const { return m_audiobook; }
    void setAudiobook(bool on);
    bool hasAudiobook() const { return m_hasAudiobook; }
    bool chapterHasAudio() const { return !m_slices.isEmpty(); }
    bool fillIn() const { return m_fillIn; }
    void setFillIn(bool on);
    bool listening() const { return m_listening; }
    // The open book has an audiobook (some chapters), and this chapter's part
    // of it, sentence by sentence (none: not in the audiobook).
    void setBookAudio(bool any);
    void setChapterAudio(const QVector<Audiobooks::Slice> &slices);

signals:
    void stateChanged();
    void placeChanged();
    void voicesChanged();
    void speedChanged();
    // The chapter's last sentence was read: the reader shows the next one
    // and starts again there.
    void chapterEnded();
    // A word for the user: what reads now, when that changes.
    void note(const QString &text);

private:
    void findVoices();
    QString piperBinary() const;
    void speakCurrent();
    void advance();
    void synthesize(int block, int sentence, const QString &text);
    void playFile(const QString &file);
    QString currentText() const;
    bool nextPlace(int *block, int *sentence) const;
    void setError(const QString &error);
    void stopSpeech();
    void stopBook();
    void startBook(int block, int sentence);
    void followBook();
    void seekSlice(int index);

    QStringList m_voiceDirs;
    bool m_systemPiper = false;
    QString m_kokoroHelper = QCoreApplication::applicationFilePath();
    QString m_voice, m_error;
    QVariantList m_voices;
    QStringList m_blocks;
    int m_block = 0, m_sentence = 0, m_generation = 0;
    bool m_reading = false, m_paused = false, m_muted = false;
    bool m_stale = false;    // paused, and the voice changed since: say it again
    double m_speed = 1.0;
    QTemporaryDir m_temp;
    QHash<QString, QString> m_ready;    // "block:sentence" -> its sound file
    QHash<QString, QPointer<QProcess>> m_making;
    std::unique_ptr<QAudioOutput> m_output;
    std::unique_ptr<QMediaPlayer> m_player;
    std::unique_ptr<QTextToSpeech> m_speech;

    bool m_audiobook = true, m_hasAudiobook = false, m_fillIn = true, m_listening = false;
    QVector<Audiobooks::Slice> m_slices, m_playing;    // the chapter shown's; the one heard
    int m_seekWait = 0;
    QString m_previewing;    // a sample is playing; the voice to go back to
    int m_slice = 0;
    qint64 m_seekTo = -1;
    QTimer m_follow;
    std::unique_ptr<QAudioOutput> m_bookOutput;
    std::unique_ptr<QMediaPlayer> m_book;
};
