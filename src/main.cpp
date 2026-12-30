// songbook: your music folders as a library, played folder by folder.

#include <QDirIterator>
#include <QFileInfo>
#include <QGuiApplication>
#include <QCryptographicHash>
#include <QLocalSocket>
#include <QLocalServer>
#include <QIcon>
#include <QKeySequence>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickImageProvider>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QProcess>
#include <QSettings>
#include <QStandardPaths>
#include <QtConcurrent/QtConcurrentRun>
#include <QKeyEvent>
#include <QTimer>
#include <QUrl>
#include <QScreen>
#ifdef SONGBOOK_LAYER_SHELL
#include <LayerShellQt/Window>
#endif

#include "addons.h"
#include "dictionary.h"
#include "downloads.h"
#include "genres.h"
#include "guide.h"
#include "guardproxy.h"
#include "audiobooks.h"
#include "autotags.h"
#include "books.h"
#include "cli.h"
#include "comfort.h"
#include "handoff.h"
#include "recorder.h"
#include "loudness.h"
#include "imports.h"
#include "indexer.h"
#include "kokorosay.h"
#include "library.h"
#include "lyrics.h"
#include "backup.h"
#include "covers.h"
#include "exports.h"
#include "shortcut.h"
#include "sound.h"
#include "mixes.h"
#include "mpris.h"
#include "remote.h"
#include "online.h"
#include "likes.h"
#include "lists.h"
#include "player.h"
#include "radio.h"
#include "stationcheck.h"
#include "readaloud.h"
#include "prefs.h"
#include "search.h"
#include "sleep.h"
#include "store.h"
#include "streamserver.h"
#include "tags.h"
#include "voices.h"
#include "windowmemory.h"
#include "theme.h"
#include "translator.h"

int main(int argc, char *argv[]) {
    // One sentence for the read-aloud, in a process of its own.
    if (argc > 1 && qstrcmp(argv[1], KokoroSay::flag) == 0) {
        QStringList rest;
        for (int i = 2; i < argc; ++i)
            rest << QString::fromLocal8Bit(argv[i]);
        return KokoroSay::run(rest);
    }
    // A command needs no window (and no display): answered without one.
    QStringList args;
    for (int i = 1; i < argc; ++i)
        args << QString::fromLocal8Bit(argv[i]);
    if (Cli::isCommand(args)) {
        QCoreApplication core(argc, argv);
        core.setApplicationName("songbook");
        const QString dataDir = qEnvironmentVariable("SONGBOOK_DATA");
        QTextStream out(stdout), err(stderr);
        return Cli::run(args, dataDir.isEmpty() ? Store::defaultPath() : dataDir + "/songbook.sqlite3",
                        QStandardPaths::writableLocation(QStandardPaths::MusicLocation), out, err,
                        Radio::defaultStationsFile(dataDir));
    }

    QGuiApplication app(argc, argv);
    app.setApplicationName("songbook");
    app.setApplicationVersion("0.1.0");

    // Matches the window to songbook.desktop, so the compositor (Wayland app_id)
    // and the launcher pick up the installed icon. The compiled-in copy covers
    // a run from build/, and needs qt6-svg's icon engine.
    app.setDesktopFileName("songbook");
    app.setWindowIcon(QIcon::fromTheme("songbook", QIcon(":/songbook.svg")));

    QQuickStyle::setStyle("Material");

    // Installed before anything is translated, and every qsTr() binding is
    // re-evaluated when the Omarchy language changes.
    Translator translator;
    app.installTranslator(&translator);

    Theme theme;

    // The likes, plays and places; on the first start, copied from the Python
    // Songbook's database when there is one. Without it the app still plays.
    // SONGBOOK_DATA puts the database and settings in another folder, so a
    // trial run never touches the real ones.
    const QString dataDir = qEnvironmentVariable("SONGBOOK_DATA");

    // `songbook toggle` (Super+M): hides the card that is in front, else shows it.
    const bool toggle = app.arguments().value(1) == "toggle";

    // One Songbook at a time (per data folder): opened again, it shows the
    // card already running, which may be hidden (Esc) while it plays on.
    const QString instance = Remote::instanceName(dataDir);
    {
        QLocalSocket running;
        running.connectToServer(instance);
        if (running.waitForConnected(500)) {
            running.write(toggle ? "toggle\n" : "show\n");
            running.waitForBytesWritten(500);
            return 0;
        }
    }
    QLocalServer::removeServer(instance);    // one left by a Songbook that crashed
    QLocalServer instances;
    instances.setSocketOptions(QLocalServer::UserAccessOption);
    instances.listen(instance);
    // Hidden by Esc, it plays on; only closing the window (or Q) ends it.
    app.setQuitOnLastWindowClosed(false);
    Store store(dataDir.isEmpty() ? Store::defaultPath() : dataDir + "/songbook.sqlite3");
    QString storeError;
    const bool stored = store.open(dataDir.isEmpty() ? Store::legacyPath() : QString(), &storeError);
    if (!stored)
        qWarning("songbook: can't open %s: %s", qPrintable(store.path()), qPrintable(storeError));

    // A folder given on the command line stands in for the Music folder.
    const QString given = toggle ? QString() : app.arguments().value(1);
    // ~/.config/songbook/songbook.conf; no organization name, which would
    // also move the database a folder deeper.
    Prefs prefs(dataDir.isEmpty() ? QString() : dataDir + "/songbook.conf");
    // A computer that has never had Songbook: it shows its first steps.
    const bool firstRun = prefs.settings().allKeys().isEmpty();
    if (dataDir.isEmpty())
        prefs.adoptPython(QFileInfo(Store::legacyPath()).absolutePath() + "/prefs.json");
    QSettings &settings = prefs.settings();
    // The user's own choice of music folder; one not there (a drive away) is passed over.
    const QString chosen = settings.value("library/root").toString();
    Library library(!given.isEmpty() ? given : QFileInfo(chosen).isDir() ? chosen : QString(), stored ? &store : nullptr);
    // What the player fetches goes through a check of every address it is sent to.
    GuardProxy guard;
    // With a proxy of the user's own it stands aside, and Settings says so.
    const bool guarded = guard.install();
    if (!guarded)
        qWarning("Songbook: a proxy is set, so addresses a station or link leads to are not checked");
    const QString program = QCoreApplication::applicationFilePath();
    QObject::connect(&library, &Library::rootChosen, &app, [&](const QString &folder) {
        settings.setValue("library/root", folder);
        settings.remove("library/open");
        settings.remove("library/place");
        settings.sync();
        // The new Songbook must not find this one still listening.
        instances.close();
        QObject::connect(&app, &QCoreApplication::aboutToQuit, &app, [&program, &guard] { guard.outside([&program] { QProcess::startDetached(program, {}); }); });
        QCoreApplication::quit();
    });
    Player player;
    Indexer indexer(store.path());
    Likes likes(stored ? &store : nullptr);
    QObject::connect(&likes, &Likes::changed, &library, &Library::refreshMarks);
    Search search(stored ? &store : nullptr, library.root());
    QObject::connect(&likes, &Likes::changed, &search, &Search::reload);
    Tags tags(stored ? &store : nullptr);
    Lists lists(stored ? &store : nullptr);
    // Genre and service tags, given by themselves.
    AutoTags autoTags(stored ? store.path() : QString(), library.root());
    QObject::connect(&autoTags, &AutoTags::changed, &tags, &Tags::reload);
    QObject::connect(&indexer, &Indexer::finished, &tags, &Tags::reload);
    QObject::connect(&indexer, &Indexer::finished, &autoTags, &AutoTags::run);
    QObject::connect(&likes, &Likes::changed, &autoTags, &AutoTags::run);
    QObject::connect(&likes, &Likes::changed, &lists, &Lists::reload);
    QObject::connect(&indexer, &Indexer::finished, &lists, &Lists::reload);

    // YouTube and SoundCloud through yt-dlp; downloads go to the cache
    // (~/.cache/songbook), which a trial run keeps in its own folder too.
    StreamServer streams;
    guard.letThrough(streams.port());
    Online online(dataDir.isEmpty() ? QStandardPaths::writableLocation(QStandardPaths::CacheLocation) : dataDir + "/cache",
                  &streams, stored ? &store : nullptr);
    // Radio stations from RadioBrowser and the user's own stream addresses.
    Radio radio(stored ? &store : nullptr);
    // Stations tried for speed, and for being on the public internet; the
    // results kept a few days beside the database.
    StationCheck stationCheck(QFileInfo(stored ? store.path() : dataDir + "/songbook.sqlite3").absolutePath() + "/stations.json");
    radio.setChecker(&stationCheck);
    // The user's stations file, and the user's cliamp stations read beside it.
    radio.sleep();    // nothing is asked before the radio is used
    radio.configure(Radio::defaultStationsFile(dataDir),
                    QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) + "/cliamp");
    const Player::Resolver resolve = [&online, &radio](const QString &key, std::function<void(const QUrl &, const QString &)> done) {
        // A station (or a song on the web) is tried first: only a public
        // address that answers as a station plays.
        if (Radio::isStation(key) && Radio::isYouTube(radio.streamOf(key)))
            return online.live(radio.streamOf(key), std::move(done));
        if (Radio::isStation(key) || Radio::isWebSong(key))
            return radio.resolve(key, std::move(done));
        if (key.startsWith("ext:"))    // an add-on's sound: its address as it is
            return done(QUrl(key.mid(4)), QString());
        online.prepare(key, std::move(done));
    };
    player.setResolver(resolve);
    // A station saved to Music/Recordings, and a browser's song taken over.
    Recorder recorder(library.root());
    recorder.setResolver(resolve);
    Handoff handoff(&player, stored ? &store : nullptr);
    // Saving online songs into the music folder; what changes shows at once.
    Downloads downloads(library.root(), stored ? &store : nullptr);
    QObject::connect(&downloads, &Downloads::finished, &app, [&library, &likes, &search, &tags, &autoTags] {
        autoTags.run();
        library.reload();
        likes.reload();
        search.reload();
        tags.reload();
    });

    // The books in <music>/Books, and the one open in the reader.
    Books books(stored ? &store : nullptr, library.root());
    books.scan();


    // Playlists from outside, matched to the user's files, then YouTube.
    Imports imports(stored ? &store : nullptr, library.root());
    imports.setFindOnline(prefs.value("imports/findOnline", false).toBool());
    QObject::connect(&imports, &Imports::changed, &prefs, [&prefs, &imports] { prefs.setValue("imports/findOnline", imports.findOnline()); });
    // A trial run never reads the real Downloads folder.
    imports.setDownloadsFolder(dataDir.isEmpty() ? QStandardPaths::writableLocation(QStandardPaths::DownloadLocation)
                                                 : dataDir + "/Downloads");
    QObject::connect(&imports, &Imports::filesAdded, &indexer, [&indexer, &library] { indexer.start(library.root()); });
    QObject::connect(&imports, &Imports::changed, &autoTags, &AutoTags::run);
    QObject::connect(&indexer, &Indexer::finished, &imports, &Imports::reload);

    // While a song plays, the next one, if it's from YouTube, downloads.
    QObject::connect(&player, &Player::songChanged, &online, [&player, &online] {
        const int next = player.queueIndex() + 1;
        if (player.active() && next < player.queueLength())
            online.prefetch(player.queue().at(next));
    });
    QObject::connect(&likes, &Likes::changed, &tags, &Tags::reload);
    QObject::connect(&tags, &Tags::changed, &search, &Search::reload);

    library.setFolderSort(settings.value("library/folderSort", "name").toString());
    QObject::connect(&library, &Library::folderSortChanged, &app,
                     [&] { settings.setValue("library/folderSort", library.folderSort()); });
    // Downloads follow their folder when it is renamed.
    downloads.setFolder(settings.value("library/downloadFolder", "Song").toString());
    QObject::connect(&library, &Library::folderRenamed, &app, [&](const QString &from, const QString &to) {
        const QString was = library.root() + '/' + downloads.folder();
        if (was == from || was.startsWith(from + '/')) {
            downloads.setFolder((to + was.mid(from.size())).mid(library.root().size() + 1));
            settings.setValue("library/downloadFolder", downloads.folder());
        }
        player.moveFolder(from, to);
        likes.reload();
        lists.reload();
        tags.reload();
        search.reload();
    });
    QObject::connect(&library, &Library::fileRenamed, &player, &Player::moveFile);
    QObject::connect(&library, &Library::fileTrashed, &player, &Player::dropFile);
    QObject::connect(&library, &Library::filesChanged, &app, [&] {
        likes.reload();
        lists.reload();
        tags.reload();
        search.reload();
    });
    // How loud the user left it.
    player.setVolume(prefs.value("player/volume", 100).toInt());
    QObject::connect(&player, &Player::volumeChanged, &prefs, [&prefs, &player] { prefs.setValue("player/volume", player.volume()); });
    // The user's radio settings, kept.
    radio.setHideBroken(prefs.value("radio/hideBroken", true).toBool());
    radio.setHideSlow(prefs.value("radio/hideSlow", false).toBool());
    radio.setMinBitrate(prefs.value("radio/minBitrate", 0).toInt());
    radio.setNeverGenres(prefs.value("radio/neverGenres").toStringList());
    radio.setReportPlays(prefs.value("radio/reportPlaysAllowed", false).toBool());
    QObject::connect(&radio, &Radio::settingsChanged, &prefs, [&prefs, &radio] {
        prefs.setValue("radio/hideBroken", radio.hideBroken());
        prefs.setValue("radio/hideSlow", radio.hideSlow());
        prefs.setValue("radio/minBitrate", radio.minBitrate());
        prefs.setValue("radio/neverGenres", radio.neverGenres());
        prefs.setValue("radio/reportPlaysAllowed", radio.reportPlays());
    });
    // Songbook v1's starred stations come along as favourites, once.
    if (stored && !prefs.value("radio/v1StarsTaken", false).toBool()) {
        const QString stars = QStandardPaths::writableLocation(QStandardPaths::GenericStateLocation) + "/rushi.songbook/stars.json";
        if (QFileInfo::exists(stars)) {
            radio.adoptStars(stars);
            prefs.setValue("radio/v1StarsTaken", true);
        }
    }
    if (given.isEmpty()) {
        // The folders left open open again; before folders opened in place,
        // one place was kept, and its folders open down to it.
        if (settings.contains("library/open"))
            library.setOpenFolders(settings.value("library/open").toStringList());
        else
            library.openPlace(settings.value("library/place").toString());
        QObject::connect(&library, &Library::placeChanged, &app,
                         [&] { settings.setValue("library/open", library.openFolders()); });
    }

    if (stored) {
        // What was playing opens again, paused where it was. Saved a few
        // seconds after a change and when the app quits.
        // A long file's own place, among the settings (never the files).
        const auto placeKey = [](const QString &path) {
            return "places/" + QString::fromLatin1(QCryptographicHash::hash(path.toUtf8(), QCryptographicHash::Sha1).toHex());
        };
        player.setPlaces([&prefs, placeKey](const QString &path) {
                             return prefs.value(placeKey(path), 0).toLongLong();
                         },
                         [&prefs, placeKey](const QString &path, qint64 ms) {
                             if (ms > 0)
                                 prefs.setValue(placeKey(path), ms);
                             else
                                 prefs.settings().remove(placeKey(path));
                         });
        player.setBookRoot(library.root() + "/Books");
        player.restore(store.loadSession());
        QObject::connect(&player, &Player::positionChanged, &books,
                         [&player, &books] { books.noteFolder(player.path(), player.position(), player.duration()); });
        auto *saveTimer = new QTimer(&app);
        saveTimer->setSingleShot(true);
        saveTimer->setInterval(3000);
        const auto save = [&store, &player] { store.saveSession(player.state(), player.playing()); };
        QObject::connect(saveTimer, &QTimer::timeout, &app, save);
        const auto soon = [saveTimer] { if (!saveTimer->isActive()) saveTimer->start(); };
        for (auto signal : {&Player::songChanged, &Player::queueChanged, &Player::repeatChanged,
                            &Player::playingChanged, &Player::positionChanged})
            QObject::connect(&player, signal, &app, soon);
        QObject::connect(&app, &QCoreApplication::aboutToQuit, &app, save);

        QObject::connect(&indexer, &Indexer::finished, &library, &Library::refreshMarks);
        QObject::connect(&indexer, &Indexer::finished, &search, &Search::reload);
        // Songs added or taken while the app runs show without a restart.
        QObject::connect(&indexer, &Indexer::changedOnDisk, &library, &Library::reload);
        indexer.watch(library.root());
        // Counted off the window's thread: a song not indexed yet is read for
        // its name first.
        const QString storePath = store.path();
        QObject::connect(&player, &Player::started, &app, [storePath, &online, &radio](const QString &path) {
            if (path.startsWith("pod:") || path.startsWith("ext:"))
                return;    // episodes keep their own places; add-ons aren't counted
            // An online song is its own name; its title is kept first.
            if (Online::isRemote(path)) {
                online.remember(path);
                radio.remember(path);
                radio.reportPlay(path);
                StoreSession session(storePath);
                if (session.isOpen())
                    Store::notePlayed(session.db(), path);
                return;
            }
            (void)QtConcurrent::run([storePath, path] {
                StoreSession session(storePath);
                const QString id = session.isOpen() ? Indexer::indexFile(session.db(), path) : QString();
                if (!id.isEmpty())
                    Store::notePlayed(session.db(), id);
            });
        });
    }

    // Reading aloud: Piper and its voices in the app's folder, or where the
    // Python Songbook put them; the voice it read with is the first choice.
    const QString dataHome = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation);
    ReadAloud readAloud({dataDir.isEmpty() ? dataHome + "/songbook/voices" : dataDir + "/voices",
                         dataHome + "/rushi.songbook-v2/voices"},
                        prefs.value("voice/model", prefs.value("voice/pythonModel")).toString());
    readAloud.useSystemPiper();
    readAloud.setSpeed(prefs.value("voice/speed", 1.0).toDouble());
    player.setBookRate(readAloud.speed());
    QObject::connect(&readAloud, &ReadAloud::speedChanged, &player, [&readAloud, &player] { player.setBookRate(readAloud.speed()); });
    QObject::connect(&readAloud, &ReadAloud::speedChanged, &prefs, [&prefs, &readAloud] {
        prefs.setValue("voice/speed", readAloud.speed());
    });
    readAloud.setAudiobook(prefs.value("voice/audiobook", true).toBool());
    readAloud.setFillIn(prefs.value("voice/fillIn", true).toBool());
    QObject::connect(&readAloud, &ReadAloud::voicesChanged, &prefs, [&prefs, &readAloud] {
        if (!readAloud.voice().isEmpty())
            prefs.setValue("voice/model", readAloud.voice());
        prefs.setValue("voice/audiobook", readAloud.audiobook());
        prefs.setValue("voice/fillIn", readAloud.fillIn());
    });

    // Audiobooks of the user's books (abogen's: an audio file and its .srt in the
    // Books folder), matched to them once and kept beside the database.
    Audiobooks audiobooks(stored ? store.path() : QString(), books.folder(),
                          QFileInfo(stored ? store.path() : dataDir + "/songbook.sqlite3").absolutePath() + "/audiobooks.json");
    auto *audiobookScan = new QTimer(&app);
    audiobookScan->setSingleShot(true);
    audiobookScan->setInterval(400);
    QObject::connect(audiobookScan, &QTimer::timeout, &audiobooks, &Audiobooks::scan);
    if (stored) {
        // When the Books folder has been looked through (not at every
        // change to the list: a sort, a filter, a word count).
        QObject::connect(&books, &Books::scanned, audiobookScan, qOverload<>(&QTimer::start));
        audiobookScan->start();
    }
    // What the reader shows: the open book's audiobook, this chapter's part.
    const auto feedAudio = [&readAloud, &audiobooks, &books] {
        const QString id = books.openId();
        readAloud.setBookAudio(!id.isEmpty() && audiobooks.coverage(id).value("chapters").toInt() > 0);
        readAloud.setChapterAudio(id.isEmpty() ? QVector<Audiobooks::Slice>() : audiobooks.slices(id, books.chapter()));
    };
    QObject::connect(&books, &Books::bookChanged, &readAloud, feedAudio);
    QObject::connect(&books, &Books::chapterChanged, &readAloud, feedAudio);
    QObject::connect(&audiobooks, &Audiobooks::changed, &readAloud, feedAudio);
    // An audiobook with no book became one (or found its book): the list again.
    QObject::connect(&audiobooks, &Audiobooks::booksChanged, &books, &Books::reload);
    // A book read aloud and a song at once is noise: the song waits.
    QObject::connect(&readAloud, &ReadAloud::stateChanged, &player, [&readAloud, &player] {
        if (readAloud.reading() && !readAloud.paused())
            player.pause();
    });
    // And the other way: a song or a station started, the reading waits.
    QObject::connect(&player, &Player::playingChanged, &readAloud, [&readAloud, &player] {
        if (player.playing() && readAloud.reading() && !readAloud.paused())
            readAloud.pause();
    });

    // More voices for reading aloud, into the app's own voices folder.
    Voices voices(dataDir.isEmpty() ? dataHome + "/songbook/voices" : dataDir + "/voices");
    QObject::connect(&voices, &Voices::downloaded, &readAloud, [&readAloud](const QString &, const QString &model) {
        readAloud.refreshVoices();
        readAloud.useVoice(model);
    });

    // Genres for the user's own songs, looked up on iTunes once the user's library is read
    // (their files almost never carry one). It sends their names to Apple, so only
    // once the user has switched it on.
    Genres genres(stored ? &store : nullptr);
    genres.setEnabled(prefs.value("music/genresAllowed", false).toBool());
    genres.setLastfmKey(prefs.value("music/lastfmKey").toString());
    QObject::connect(&genres, &Genres::changed, &prefs, [&prefs, &genres] {
        prefs.setValue("music/genresAllowed", genres.enabled());
        prefs.setValue("music/lastfmKey", genres.lastfmKey());
    });
    QObject::connect(&genres, &Genres::found, &search, &Search::reload);
    QObject::connect(&genres, &Genres::found, &autoTags, &AutoTags::run);
    autoTags.setByGenre(prefs.value("music/tagGenre", true).toBool());
    autoTags.setBySource(prefs.value("music/tagSource", true).toBool());
    QObject::connect(&autoTags, &AutoTags::settingsChanged, &prefs, [&prefs, &autoTags] {
        prefs.setValue("music/tagGenre", autoTags.byGenre());
        prefs.setValue("music/tagSource", autoTags.bySource());
    });
    autoTags.run();
    QObject::connect(&indexer, &Indexer::finished, &genres, &Genres::start);

    // The online songs kept for streaming: no more than the user's limit, the ones
    // heard longest ago let go first; never the one playing or the next.
    online.setCacheLimitMb(prefs.value("online/cacheLimitMb", 1000).toInt());
    QObject::connect(&online, &Online::cacheChanged, &prefs, [&prefs, &online] {
        prefs.setValue("online/cacheLimitMb", online.cacheLimitMb());
    });
    QObject::connect(&player, &Player::songChanged, &online, [&player, &online] {
        QStringList keep{player.path()};
        if (player.queueIndex() + 1 < player.queueLength())
            keep << player.queue().at(player.queueIndex() + 1);
        online.setKeep(keep);
    });
    online.trimCache();

    // YouTube mixes as stations: endless songs like a song the user picks.
    Mixes mixes(stored ? &store : nullptr, &player, online.ytdlp(),
                QFileInfo(stored ? store.path() : dataDir + "/songbook.sqlite3").absolutePath() + "/mixes.json");

    // The words of the song playing, from lrclib (kept once found). The user may
    // turn it off.
    Lyrics lyrics(stored ? &store : nullptr,
                  QFileInfo(stored ? store.path() : dataDir + "/songbook.sqlite3").absolutePath() + "/lyrics.json");
    lyrics.setEnabled(prefs.value("music/lyrics", true).toBool());
    QObject::connect(&lyrics, &Lyrics::enabledChanged, &prefs, [&prefs, &lyrics] { prefs.setValue("music/lyrics", lyrics.enabled()); });

    // Word meanings in the reader, from an online dictionary; the words
    // looked up kept beside the database. The user may turn it off.
    Dictionary dictionary(QFileInfo(stored ? store.path() : dataDir + "/songbook.sqlite3").absolutePath() + "/meanings.json");
    dictionary.setEnabled(prefs.value("reader/meanings", true).toBool());
    dictionary.setLanguage(prefs.value("reader/meaningLanguage", "en").toString());
    dictionary.setSource(prefs.value("reader/meaningSource", "auto").toString());
    QObject::connect(&dictionary, &Dictionary::enabledChanged, &prefs, [&] {
        prefs.setValue("reader/meaningLanguage", dictionary.language());
        prefs.setValue("reader/meaningSource", dictionary.source());
    });
    QObject::connect(&dictionary, &Dictionary::enabledChanged, &prefs, [&prefs, &dictionary] {
        prefs.setValue("reader/meanings", dictionary.enabled());
    });

    // The sleep timer, for the music and the reading alike.
    Sleep sleep(&player, &readAloud);

    QQmlApplicationEngine engine;
    QObject::connect(&translator, &Translator::changed, &engine, &QQmlEngine::retranslate);
    engine.rootContext()->setContextProperty("translator", &translator);
    engine.rootContext()->setContextProperty("theme", &theme);
    engine.rootContext()->setContextProperty("library", &library);
    engine.rootContext()->setContextProperty("player", &player);
    engine.rootContext()->setContextProperty("indexer", &indexer);
    engine.rootContext()->setContextProperty("likes", &likes);
    engine.rootContext()->setContextProperty("search", &search);
    engine.rootContext()->setContextProperty("tags", &tags);
    engine.rootContext()->setContextProperty("autoTags", &autoTags);
    engine.rootContext()->setContextProperty("lists", &lists);
    engine.rootContext()->setContextProperty("online", &online);
    // Pausing for others and for headphones leaving; the download format.
    Sound sound(&player);
    sound.setPauseForOthers(prefs.value("sound/pauseForOthers", true).toBool());
    sound.setPauseOnUnplug(prefs.value("sound/pauseOnUnplug", true).toBool());
    QObject::connect(&sound, &Sound::changed, &prefs, [&] {
        prefs.setValue("sound/pauseForOthers", sound.pauseForOthers());
        prefs.setValue("sound/pauseOnUnplug", sound.pauseOnUnplug());
    });
    sound.watch();
    downloads.setFormat(prefs.value("downloads/format", "opus").toString());
    downloads.setCutAds(prefs.value("downloads/cutAds", false).toString() == "true");
    QObject::connect(&downloads, &Downloads::formatChanged, &prefs, [&] {
        prefs.setValue("downloads/format", downloads.format());
        prefs.setValue("downloads/cutAds", downloads.cutAds());
    });
    Shortcut shortcut;
    engine.rootContext()->setContextProperty("sound", &sound);
    engine.rootContext()->setContextProperty("shortcut", &shortcut);
    engine.rootContext()->setContextProperty("downloads", &downloads);
    engine.rootContext()->setContextProperty("imports", &imports);
    engine.rootContext()->setContextProperty("books", &books);
    engine.rootContext()->setContextProperty("prefs", &prefs);
    engine.rootContext()->setContextProperty("readAloud", &readAloud);
    engine.rootContext()->setContextProperty("audiobooks", &audiobooks);
    engine.rootContext()->setContextProperty("stationCheck", &stationCheck);
    engine.rootContext()->setContextProperty("dictionary", &dictionary);
    engine.rootContext()->setContextProperty("genres", &genres);
    engine.rootContext()->setContextProperty("lyrics", &lyrics);
    engine.rootContext()->setContextProperty("mixes", &mixes);
    // Pictures: the art in song files, folders' own, YouTube thumbnails.
    Covers covers((dataDir.isEmpty() ? QStandardPaths::writableLocation(QStandardPaths::CacheLocation) : dataDir + "/cache") + "/covers");
    engine.rootContext()->setContextProperty("covers", &covers);
    // Lists written out for other players, into Music/Exports.
    Exports exports(library.root());
    engine.rootContext()->setContextProperty("exports", &exports);
    // The user's marks backed up into Exports; a restore makes the lists read them again.
    Backup backup(stored ? &store : nullptr, exports.folder());
    engine.rootContext()->setContextProperty("backup", &backup);
    QObject::connect(&backup, &Backup::restored, &app, [&] {
        likes.reload();
        library.refreshMarks();
        tags.reload();
        search.reload();
        radio.reload();
    });
    engine.rootContext()->setContextProperty("sleep", &sleep);
    // Fades, the rewind after a pause, even loudness and the notice.
    Loudness loudness(QFileInfo(stored ? store.path() : dataDir + "/songbook.sqlite3").absolutePath() + "/loudness.json");
    Comfort comfort(&prefs, &player, &sleep, &loudness, firstRun);
    comfort.setLibrary([&library] {
        QStringList songs;
        QDirIterator it(library.root(), {"*.mp3", "*.opus", "*.m4a", "*.flac", "*.ogg", "*.wav", "*.aac", "*.webm"},
                        QDir::Files, QDirIterator::Subdirectories);
        while (it.hasNext())
            if (const QString path = it.next(); !path.startsWith(library.root() + "/Books/"))
                songs << path;
        return songs;
    });
    if (!qEnvironmentVariableIsSet("OMARCHY_LOOK_SCREENSHOT"))
        QTimer::singleShot(20000, &comfort, &Comfort::measureLibrary);
    engine.rootContext()->setContextProperty("comfort", &comfort);
    engine.rootContext()->setContextProperty("guideTopics", guide::topics());
    engine.rootContext()->setContextProperty("recorder", &recorder);
    engine.rootContext()->setContextProperty("handoff", &handoff);
    engine.rootContext()->setContextProperty("voices", &voices);
    engine.rootContext()->setContextProperty("radio", &radio);
    Addons addons(QFileInfo(stored ? store.path() : dataDir + "/songbook.sqlite3").absolutePath() + "/addons", &prefs);
    QObject::connect(&addons, &Addons::wanted, &player, [&player](const QStringList &paths, int index, const QVariantMap &titles) {
        player.setTitles(titles);
        player.playQueueAt(paths, index);
    });
    engine.rootContext()->setContextProperty("addons", &addons);
    // The user's pinned countries are kept with the user's other choices.
    radio.setPins(prefs.value("radio/pins").toStringList());
    QObject::connect(&radio, &Radio::pinsChanged, &prefs, [&prefs, &radio] { prefs.setValue("radio/pins", radio.pins()); });
    QObject::connect(&likes, &Likes::changed, &radio, &Radio::reload);
    QObject::connect(&player, &Player::songChanged, &radio, [&radio, &player] {
        if (player.live())
            QTimer::singleShot(500, &radio, &Radio::reload);    // after the play is counted
    });
    // The card is an ordinary window, on either side, so it moves and tiles
    // like one; only the side panel is placed by the layer shell.
    bool canDock = false;
#ifdef SONGBOOK_LAYER_SHELL
    canDock = app.platformName().startsWith("wayland");
#endif
    const auto docked = [&prefs, canDock] { return canDock && prefs.value("window/openAs", "card").toString() == "panel"; };
    engine.rootContext()->setContextProperty("placedByShell", docked());
    engine.rootContext()->setContextProperty("unguarded", !guarded);
    engine.rootContext()->setContextProperty("storeError", storeError);
    engine.load(QUrl("qrc:/Main.qml"));
    if (engine.rootObjects().isEmpty())
        return 1;
    // The side panel's width: 360 at the narrowest, and room left beside it.
    const auto panelWidth = [&prefs](const QWindow *window) {
        const int room = window->screen() ? window->screen()->geometry().width() - 200 : 900;
        return qBound(360, prefs.value("panel/width", 360).toInt(), qMax(360, qMin(900, room)));
    };
    // The window now: a new one is made when card and side panel are swapped.
    const auto current = [&engine] {
        return engine.rootObjects().isEmpty() ? nullptr : qobject_cast<QQuickWindow *>(engine.rootObjects().constLast());
    };
    WindowMemory memory(&prefs);
    const auto place = [&] {
        QQuickWindow *window = current();
        if (!window)
            return;
#ifdef SONGBOOK_LAYER_SHELL
        if (docked()) {
            using Shell = LayerShellQt::Window;
            Shell *shell = Shell::get(window);
            shell->setScope("songbook");
            shell->setLayer(Shell::LayerTop);
            shell->setKeyboardInteractivity(Shell::KeyboardInteractivityOnDemand);
            // Full height down one side, and the other windows make room.
            Shell::Anchors anchors(Shell::AnchorTop);
            anchors |= Shell::AnchorBottom;
            anchors |= prefs.value("window/side", "right").toString() == "left" ? Shell::AnchorLeft : Shell::AnchorRight;
            shell->setAnchors(anchors);
            const int wide = panelWidth(window);
            window->resize(wide, window->height());
            shell->setDesiredSize(QSize(wide, 0));
            shell->setExclusiveZone(wide);
            window->show();
            return;
        }
#endif
        memory.follow(window);
    };
    // Screenshots and trial runs off Hyprland leave the window where it lands.
    if (app.platformName().startsWith("wayland"))
        place();
    QObject::connect(&app, &QCoreApplication::aboutToQuit, &app, [&memory, &current, &docked] {
        if (!docked() && current() && current()->isVisible())
            memory.save();
    });
    // Card or side panel, left or right: done at once, the music playing on.
    QObject::connect(&prefs, &Prefs::changed, &app, [&](const QString &key) {
#ifdef SONGBOOK_LAYER_SHELL
        // A new width is taken at once, the panel staying where it is.
        if (key == "panel/width" && docked() && current()) {
            QQuickWindow *window = current();
            const int wide = panelWidth(window);
            auto *shell = LayerShellQt::Window::get(window);
            shell->setDesiredSize(QSize(wide, 0));
            shell->setExclusiveZone(wide);
            window->resize(wide, window->height());
            window->requestUpdate();
        }
#endif
        if (!key.startsWith("window/"))
            return;
        if (key == "window/side")    // the card goes to the side asked for
            prefs.settings().remove("card/x");
        QQuickWindow *old = current();
        if (!old)
            return;
        old->removeEventFilter(&memory);
        old->hide();
        delete old;
        engine.rootContext()->setContextProperty("placedByShell", docked());
        engine.load(QUrl("qrc:/Main.qml"));
        place();
        if (current())
            if (QObject *settingsBox = current()->findChild<QObject *>("settings"))
                QMetaObject::invokeMethod(settingsBox, "open");
    }, Qt::QueuedConnection);
    // A second start: the card comes back, in front; a toggle closes the one
    // on show. Hidden, it keeps everything as it was.
    // What an assistant asks (songbook mcp), when the user has switched it on.
    const Remote remote({&player, &sleep, library.root(),
                         [&prefs] { return prefs.value("addons/ai", false).toString() == "true"; },
                         [current](const QString &id) {
                             QVariant done;
                             if (QQuickWindow *window = current())
                                 QMetaObject::invokeMethod(window, "playBookById", Q_RETURN_ARG(QVariant, done), Q_ARG(QVariant, id));
                             return done.toBool();
                         },
                         [&readAloud] { readAloud.stop(); },
                         [current](const QJsonObject &request) {
                             QVariant done;
                             if (QQuickWindow *window = current())
                                 QMetaObject::invokeMethod(window, "aiDo", Q_RETURN_ARG(QVariant, done),
                                     Q_ARG(QVariant, QString::fromUtf8(QJsonDocument(request).toJson(QJsonDocument::Compact))));
                             return QJsonDocument::fromJson(done.toString().toUtf8()).object();
                         }});
    QObject::connect(&instances, &QLocalServer::newConnection, &app, [&] {
        while (QLocalSocket *other = instances.nextPendingConnection()) {
            QObject::connect(other, &QLocalSocket::disconnected, other, &QObject::deleteLater);
            if (other->bytesAvailable() == 0)
                other->waitForReadyRead(300);
            if (other->peek(3) == "do ") {
                while (!other->canReadLine() && other->bytesAvailable() < 65536 && other->waitForReadyRead(300)) {}
                const QJsonObject request = QJsonDocument::fromJson(other->readLine(65536).mid(3)).object();
                other->write(QJsonDocument(remote.handle(request)).toJson(QJsonDocument::Compact) + '\n');
                other->flush();
                continue;
            }
            const bool toggling = other->readAll().startsWith("toggle");
            QQuickWindow *window = current();
            if (!window)
                continue;
            if (toggling && window->isVisible()) {
                const bool here = docked() || window->isActive() || memory.inView();
                if (!docked())
                    memory.save();
                window->hide();
                if (here)
                    continue;    // on another workspace: it comes to this one
            }
            window->show();
            window->raise();
            window->requestActivate();
        }
    });

#ifdef Q_OS_LINUX
    // The bar, the media keys and the lock screen find Songbook on the bus.
    Mpris mpris(&player, [current] {
        if (QQuickWindow *window = current()) {
            window->show();
            window->raise();
            window->requestActivate();
        }
    });
    mpris.setBarTitle(comfort.barTitle());
    QObject::connect(&comfort, &Comfort::changed, &mpris, [&] { mpris.setBarTitle(comfort.barTitle()); });
#endif

    // `omarchy agent look app` runs the app offscreen with these set, to see
    // the window without a display: size it to OMARCHY_LOOK_SIZE when given,
    // press the keys in OMARCHY_LOOK_KEYS through the window's Shortcuts,
    // save it once it has settled, and quit.
    if (const QString shot = qEnvironmentVariable("OMARCHY_LOOK_SCREENSHOT"); !shot.isEmpty()) {
        // A picture is taken in silence: a key that starts a song or a
        // station must not play it out loud.
        player.setMuted(true);
        readAloud.setMuted(true);
        const QStringList size = qEnvironmentVariable("OMARCHY_LOOK_SIZE").split('x');
        if (auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().constFirst()); window && size.size() == 2)
            window->resize(size[0].toInt(), size[1].toInt());
        const QStringList keys = qEnvironmentVariable("OMARCHY_LOOK_KEYS").split(' ', Qt::SkipEmptyParts);
        for (int i = 0; i < keys.size(); ++i) {
            QTimer::singleShot(800 + i * 300, &app, [&engine, key = QKeySequence(keys[i])] {
                for (QObject *shortcut : engine.rootObjects().constFirst()->findChildren<QObject *>()) {
                    if (qstrcmp(shortcut->metaObject()->className(), "QQuickShortcut") == 0
                        && shortcut->property("enabled").toBool()
                        && QKeySequence(shortcut->property("sequence").toString()) == key) {
                        QMetaObject::invokeMethod(shortcut, "activated");
                        return;
                    }
                }
                // No shortcut has it: press it on whatever has the keys (the
                // reader and the panels listen to plain key presses).
                auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().constFirst());
                if (!window || key.isEmpty())
                    return;
                const QKeyCombination combo = key[0];
                const QString text = combo.key() < 0x80 && combo.keyboardModifiers() == Qt::NoModifier
                    ? QString(QChar(char16_t(combo.key()))).toLower() : QString();
                QKeyEvent press(QEvent::KeyPress, combo.key(), combo.keyboardModifiers(), text);
                QKeyEvent release(QEvent::KeyRelease, combo.key(), combo.keyboardModifiers(), text);
                QCoreApplication::sendEvent(window, &press);
                QCoreApplication::sendEvent(window, &release);
            });
        }
        const int delay = qEnvironmentVariableIsSet("OMARCHY_LOOK_DELAY_MS") ? qEnvironmentVariableIntValue("OMARCHY_LOOK_DELAY_MS") : 1500;
        QTimer::singleShot(800 + keys.size() * 300 + delay, &app, [&engine, shot] {
            if (auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().constFirst()))
                window->grabWindow().save(shot);
            QCoreApplication::quit();
        });
    }

    return app.exec();
}
