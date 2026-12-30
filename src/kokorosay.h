#pragma once
#include <QStringList>

// `songbook --kokoro-say`: one sentence made into a sound file. The sentence
// arrives on standard input, never as an argument, because every user of the
// computer can read a program's arguments and a book may be private. Kokoro's
// own command-line program takes it only as an argument, so its library is
// loaded here instead.
namespace KokoroSay {

inline constexpr auto flag = "--kokoro-say";
// args: library, pack folder, model file, speaker, length scale, threads, out.
int run(const QStringList &args);

}    // namespace KokoroSay
