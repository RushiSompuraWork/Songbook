#pragma once

#include <QFileSystemWatcher>
#include <QHash>
#include <QSet>
#include <QObject>
#include <QStringList>
#include <QTimer>
#include <QUrl>
#include <QUrlQuery>
#include <QVariantList>

#include <functional>

class QNetworkAccessManager;
class StationCheck;
class QSqlDatabase;
class QNetworkReply;
class Store;

// Radio, from sources: the user's own stations file
// (radios.toml, cliamp's shape), lists on the web (cliamp's channels by
// default, and any [[source]] the user adds), the user's cliamp stations (read only), and
// RadioBrowser, the free world directory, searched by name or genre.
//
// A station is radio:<uuid> (from the directory) or radio:url-<hash> (any
// other), a radio.station item whose stream address is kept with it, so
// favourites (a like) and recent ones play without their source. A song in a
// cliamp channel is web:<hash>, a plain file on the web: it seeks and ends
// like a song, unlike a station.
class Radio : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantList home READ home NOTIFY changed)
    Q_PROPERTY(QVariantList kept READ heard NOTIFY changed)    // songs kept from stations
    Q_PROPERTY(QVariantList results READ results NOTIFY changed)
    Q_PROPERTY(QVariantList saved READ saved NOTIFY changed)
    Q_PROPERTY(bool searching READ searching NOTIFY changed)
    Q_PROPERTY(bool searched READ searched NOTIFY changed)
    Q_PROPERTY(QString error READ error NOTIFY changed)
    Q_PROPERTY(QString open READ open NOTIFY changed)
    Q_PROPERTY(QString openName READ openName NOTIFY changed)
    Q_PROPERTY(QVariantList channel READ channel NOTIFY changed)
    Q_PROPERTY(QStringList problems READ problems NOTIFY changed)
    Q_PROPERTY(QString stationsFile READ stationsFile CONSTANT)
    // Browsing the world: "" (home), countries, tags, or stations of one.
    Q_PROPERTY(QString browse READ browse NOTIFY changed)
    Q_PROPERTY(QString browseTitle READ browseTitle NOTIFY changed)
    Q_PROPERTY(QVariantList browseRows READ browseRows NOTIFY changed)
    Q_PROPERTY(QString order READ order NOTIFY changed)
    Q_PROPERTY(QStringList pins READ pins NOTIFY pinsChanged)
    // The user's radio settings. They shape the directory's lists only: the user's own
    // stations and favourites are always shown.
    Q_PROPERTY(bool hideBroken READ hideBroken WRITE setHideBroken NOTIFY settingsChanged)
    Q_PROPERTY(bool hideSlow READ hideSlow WRITE setHideSlow NOTIFY settingsChanged)
    Q_PROPERTY(int minBitrate READ minBitrate WRITE setMinBitrate NOTIFY settingsChanged)
    Q_PROPERTY(QStringList neverGenres READ neverGenres WRITE setNeverGenres NOTIFY settingsChanged)
    // Tell RadioBrowser a station was played, as its rules ask (it counts).
    Q_PROPERTY(bool reportPlays READ reportPlays WRITE setReportPlays NOTIFY settingsChanged)

public:
    // `api`: the directory's address (a test gives its own).
    Radio(Store *store, const QString &api = QStringLiteral("https://de1.api.radio-browser.info"), QObject *parent = nullptr);

    // Where the user's stations file is, the user's cliamp folder, and the list every
    // Songbook starts with (cliamp's channels); then everything is read.
    void configure(const QString &stationsFile, const QString &cliampDir,
                   const QString &builtIn = QStringLiteral("https://radio.cliamp.stream/stations"));
    static QString defaultStationsFile(const QString &dataDir = QString());

    static bool isStation(const QString &key) { return key.startsWith("radio:"); }
    static bool isWebSong(const QString &key) { return key.startsWith("web:"); }
    static QString keyOf(const QString &url, const QString &scheme = QStringLiteral("radio:url-"));
    // The key a station of the user's own is kept by (for the window to find it).
    Q_INVOKABLE QString stationKey(const QString &url) const { return keyOf(url.trimmed()); }

    // Sections, each a header row then its stations: the user's own, favourites,
    // each source's list, the user's cliamp ones, recent.
    QVariantList home() const { return m_home; }
    QVariantList results() const { return ranked(m_results); }
    // The user's favourite stations, then the ones the user played lately.
    QVariantList saved() const { return m_saved; }
    bool searching() const { return m_pending > 0; }
    bool searched() const { return m_searched; }
    QString error() const { return m_error; }
    // A channel opened as its list of songs.
    QString open() const { return m_open; }
    QString openName() const { return m_openName; }
    QVariantList channel() const { return m_channel; }
    // What's wrong in the user's stations file, line by line.
    QStringList problems() const { return m_problems; }
    QString stationsFile() const { return m_file; }
    QString browse() const { return m_browse; }
    QString browseTitle() const { return m_browseTitle; }
    QVariantList browseRows() const;
    // votes, clickcount, clicktrend, name or random: as cliamp offers them.
    QString order() const { return m_order; }
    // Pinned countries, "CODE|Name", on top of the list and in Discover.
    QStringList pins() const { return m_pins; }
    void setPins(const QStringList &pins);
    bool hideBroken() const { return m_hideBroken; }
    void setHideBroken(bool on);
    bool hideSlow() const { return m_hideSlow; }
    void setHideSlow(bool on);
    int minBitrate() const { return m_minBitrate; }
    void setMinBitrate(int kbps);
    QStringList neverGenres() const { return m_neverGenres; }
    void setNeverGenres(const QStringList &genres);
    // The same, from what the user typed: "news, talk".
    Q_INVOKABLE void setNeverGenresText(const QString &text);
    bool reportPlays() const { return m_reportPlays; }
    void setReportPlays(bool on);
    // A station started: told to the directory, when the user lets it be.
    void reportPlay(const QString &key);

    // v1's genre row: the directory's own most-used tags are mostly noise.
    static const QStringList genres;

    // A name or genre to look up; a stream address (http…) is a station of the user's own.
    Q_INVOKABLE void search(const QString &query);
    // Stations that are live on YouTube now, through yt-dlp.
    Q_INVOKABLE void searchYouTube(const QString &query);
    void setYtdlp(const QString &path) { m_ytdlp = path; }
    static bool isYouTube(const QUrl &url);    // a video page, not a stream
    Q_INVOKABLE void clear();
    // Keep a station (or a channel's song) in the store, so it can be liked and come back.
    Q_INVOKABLE void remember(const QString &key);
    Q_INVOKABLE void reload();
    // Read the web sources again.
    Q_INVOKABLE void refresh();
    // The user's stations file: add one at its end, or take one of the user's out.
    Q_INVOKABLE bool addStation(const QString &url, const QString &name);
    Q_INVOKABLE bool removeStation(const QString &key);
    // The stations file, made with its how-to if it isn't there; its address.
    Q_INVOKABLE QUrl fileToEdit();
    Q_INVOKABLE void openChannel(const QString &key);
    Q_INVOKABLE void showCountries();
    Q_INVOKABLE void showTags();
    Q_INVOKABLE void openCountry(const QString &code, const QString &name);
    Q_INVOKABLE void openTag(const QString &tag);
    // Three stations from different countries, two of them the user's pinned ones when the user has some.
    Q_INVOKABLE void discover();
    Q_INVOKABLE void cycleOrder();
    // Pin a country, or unpin it; whether it is pinned now.
    Q_INVOKABLE bool togglePin(const QString &code, const QString &name);
    // Narrow the countries or tags shown to those holding these letters.
    Q_INVOKABLE void filterBrowse(const QString &text);
    // Back one step: stations to their list, a list to home.
    Q_INVOKABLE void browseBack();
    Q_INVOKABLE void closeChannel();
    // The song a station is playing, kept to find later (M), and let go.
    Q_INVOKABLE bool keepHeard(const QString &title, const QString &stationKey);
    Q_INVOKABLE void forgetHeard(const QString &id);
    // A station's song title made into words to look for (no stray marks).
    Q_INVOKABLE static QString songQuery(const QString &title);
    QVariantList heard() const;

    // Stations from a playlist (M3U, PLS, XSPF) or another radios.toml,
    // into the user's stations file: how many were new (-1: it couldn't be read).
    Q_INVOKABLE int importStations(const QString &pathOrUrl);
    // The user's own stations and favourites, as an M3U at this place: where it
    // was written, or empty.
    Q_INVOKABLE QString exportStations(const QString &pathOrUrl);
    // The user's favourite stations (name, url), from the store.
    static QList<QPair<QString, QString>> favouritesIn(const QSqlDatabase &db);
    // Stations (name, url) read from a playlist or a radios.toml.
    static QList<QPair<QString, QString>> stationsIn(const QString &path, bool *readable);

    // Songbook v1's starred stations (its stars.json), kept as favourites:
    // how many were new.
    int adoptStars(const QString &starsFile);
    // Where the station or song streams from; empty when it isn't known.
    QUrl streamOf(const QString &key) const;
    // Stations are tried before they play (and lists are tested) by this.
    void setChecker(StationCheck *check);
    // Until called again, nothing is fetched or tried: the app says so before
    // configure(), and wakes it when the radio is first looked at or used.
    void sleep() { m_awake = false; }
    Q_INVOKABLE void wake();
    StationCheck *checker() const { return m_check; }
    // For the tests: lists served from this computer.
    void setAllowLocal(bool on) { m_allowLocal = on; }
    // The address to play, once tried: only a public one that answers as a
    // station, where its redirects end; else empty and why.
    void resolve(const QString &key, std::function<void(const QUrl &, const QString &)> done);

signals:
    void changed();
    void pinsChanged();
    void settingsChanged();

private:
    void ask(const QString &path, const QString &field);
    void fetchPublic(const QUrl &url, std::function<void(const QByteArray &, const QString &)> done, int hops = 0);
    void fetchSource(const QString &name, const QString &url);
    void readFiles();
    void build();
    QVariantMap rowOf(const QString &key, const QVariantMap &station, bool liked) const;
    QVariantMap header(const QString &title) const;
    // A list of stations as tried: fast, ok, untested, slow; those from the
    // directory that don't work left out (the user's own are never hidden).
    QVariantList ranked(const QVariantList &rows) const;
    // Have these tried, in the background.
    void checkRows(const QVariantList &rows);
    // A station from the directory that stopped working: its new address
    // asked for once (as cliamp does), and tried.
    void repair(const QString &key, const QUrl &old, const QString &why, std::function<void(const QUrl &, const QString &)> done);
    // Discover's candidates tried until three start well.
    void pickWorking(const QVariantList &ours, const QVariantList &others);
    QVariantMap hint(const QString &text, bool problem = false) const;
    void watch();
    void askStations(const QUrlQuery &query);
    void askList(const QString &path, const QString &kind);

    Store *m_store;
    StationCheck *m_check = nullptr;
    bool m_allowLocal = false;
    bool m_awake = true;
    bool m_hideBroken = true, m_hideSlow = false, m_reportPlays = false;
    int m_minBitrate = 0;
    QStringList m_neverGenres;
    QList<QVariantMap> m_heard;    // songs kept from the radio: id, title, station, at
    QString heardFile() const;
    void readHeard();
    void writeHeard();
    QSet<QString> m_repaired;    // asked the directory for once this run
    QString m_api;
    QNetworkAccessManager *m_net;
    QString m_file, m_cliampDir, m_builtIn;
    QFileSystemWatcher m_watcher;
    QTimer m_reread;
    // Everything known by key: name, url, country, tags, codec, bitrate, creator.
    QHash<QString, QVariantMap> m_stations;
    QList<QVariantMap> m_mine, m_fromCliamp;
    struct Source {
        QString name, url, error;
        bool loading = false;
        QList<QVariantMap> stations;
    };
    QList<Source> m_sources;
    QVariantList m_home, m_results, m_saved, m_channel;
    QStringList m_problems;
    QString m_open, m_openName, m_error, m_query;
    QString m_browse, m_browseTitle, m_order = QStringLiteral("votes"), m_filter, m_parent;
    QUrlQuery m_browseQuery;
    QVariantList m_browseAll;
    QStringList m_pins;
    int m_pending = 0;
    bool m_searched = false;
    int m_generation = 0;
    QString m_ytdlp;
};
