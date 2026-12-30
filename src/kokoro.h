#pragma once

#include <QByteArray>
#include <QList>
#include <QString>
#include <QUrl>

#include <utility>

// Kokoro, the second read-aloud engine: the sherpa-onnx program and a voice
// pack, both fetched only when the user picks one, and checked against the
// SHA-256 written here. Kept under <voices>/kokoro: engine/ and <pack>/.
// The engine is the last 1.x release: 2.x can't pronounce a word its list
// doesn't have, and books are full of names.
namespace Kokoro {

struct Piece {
    QUrl url;
    QByteArray sha256;
    qint64 bytes = 0;
};

struct Pack {
    QString key;    // "full" or "small"
    QString model;    // its model file
    Piece piece;
};

struct Source {
    Piece engine;    // none: not offered on this system
    QList<Pack> packs;
};

inline Source official() {
    Source s;
#if defined(Q_OS_LINUX) && defined(Q_PROCESSOR_X86_64)
    const QString base = "https://github.com/k2-fsa/sherpa-onnx/releases/download/";
    s.engine = {QUrl(base + "v1.13.8/sherpa-onnx-v1.13.8-linux-x64-shared.tar.bz2"),
                "c0bdb7907d3a74bba1d55d22bf4d9fa75586cf1530614ebe88a27b9118e015c4", 28156791};
    s.packs = {{"full", "model.onnx",
                {QUrl(base + "tts-models/kokoro-en-v0_19.tar.bz2"),
                 "912804855a04745fa77a30be545b3f9a5d15c4d66db00b88cbcd4921df605ac7", 319625534}},
               {"small", "model.int8.onnx",
                {QUrl(base + "tts-models/kokoro-int8-en-v0_19.tar.bz2"),
                 "c9f0dd393615805b0bab050c340834d5e684e732aec91c0e860cd30e982c08bd", 103248205}}};
#endif
    return s;
}

// The packs' speakers, in the order the engine numbers them.
inline QList<std::pair<QString, QString>> speakers() {
    return {{"af", "American woman"},       {"af_bella", "American woman"},  {"af_nicole", "American woman"},
            {"af_sarah", "American woman"}, {"af_sky", "American woman"},    {"am_adam", "American man"},
            {"am_michael", "American man"}, {"bf_emma", "British woman"},    {"bf_isabella", "British woman"},
            {"bm_george", "British man"},   {"bm_lewis", "British man"}};
}

// "bm_lewis" is Lewis; "af" alone is Kokoro's even blend of two of them.
inline QString nameOf(const QString &speaker) {
    const QString name = speaker.section('_', 1);
    return name.isEmpty() ? QStringLiteral("Bella + Sarah mix") : name.left(1).toUpper() + name.mid(1);
}

inline QString engineProgram(const QString &voicesDir) { return voicesDir + "/kokoro/engine/bin/sherpa-onnx-offline-tts"; }

}    // namespace Kokoro
