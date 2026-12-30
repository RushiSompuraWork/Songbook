#include "kokorosay.h"

#include <QFile>

#include <cstdio>

#ifdef Q_OS_LINUX
#include <dlfcn.h>
// The header of the engine version kokoro.h downloads: change them together.
#include "sherpa-onnx/c-api.h"
#endif

namespace KokoroSay {

int run(const QStringList &args) {
#ifdef Q_OS_LINUX
    const auto fail = [](const char *why) {
        std::fprintf(stderr, "%s\n", why);
        return 1;
    };
    if (args.size() != 7)
        return fail("wrong arguments");
    QFile in;
    if (!in.open(stdin, QIODevice::ReadOnly))
        return fail("no text");
    const QByteArray text = in.readAll();
    void *library = dlopen(QFile::encodeName(args[0]).constData(), RTLD_NOW);
    if (!library)
        return fail(dlerror());
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"
    const auto create = reinterpret_cast<decltype(&SherpaOnnxCreateOfflineTts)>(dlsym(library, "SherpaOnnxCreateOfflineTts"));
    const auto generate = reinterpret_cast<decltype(&SherpaOnnxOfflineTtsGenerate)>(dlsym(library, "SherpaOnnxOfflineTtsGenerate"));
#pragma GCC diagnostic pop
    const auto write = reinterpret_cast<decltype(&SherpaOnnxWriteWave)>(dlsym(library, "SherpaOnnxWriteWave"));
    if (!create || !generate || !write)
        return fail("this voice engine is not the expected one");

    const auto path = [&](const QString &name) { return QFile::encodeName(args[1] + '/' + name); };
    const QByteArray model = path(args[2]), voices = path("voices.bin"), tokens = path("tokens.txt"),
                     data = path("espeak-ng-data");
    SherpaOnnxOfflineTtsConfig config{};
    config.model.kokoro.model = model.constData();
    config.model.kokoro.voices = voices.constData();
    config.model.kokoro.tokens = tokens.constData();
    config.model.kokoro.data_dir = data.constData();
    config.model.kokoro.length_scale = args[4].toFloat();
    config.model.num_threads = args[5].toInt();
    config.model.provider = "cpu";
    config.max_num_sentences = 1;
    const auto *voice = create(&config);
    if (!voice)
        return fail("the voice could not be loaded");
    const auto *audio = generate(voice, text.constData(), args[3].toInt(), 1.0f);
    if (!audio || !write(audio->samples, audio->n, audio->sample_rate, QFile::encodeName(args[6]).constData()))
        return fail("no sound was made");
    return 0;    // the process ends here and takes its memory with it
#else
    Q_UNUSED(args)
    return 1;
#endif
}

}    // namespace KokoroSay
