#pragma once

#include <QObject>
#include <QSqlRecord>
#include <QUrl>

#include <functional>
#include <QVariantList>
#include <QVariantMap>

class QProcess;
class QNetworkAccessManager;
class Store;

// Playlists brought in from outside: a file (CSV, M3U, PLS, XSPF, text), pasted
// lines, or a YouTube or SoundCloud playlist link. Each song is matched to the user's
// own files first, then to YouTube one search at a time, and the found ones
// play in the list's order. Kept in the Python Songbook's imports tables, so
// its imports come along.
class Imports : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantList entries READ entries NOTIFY changed)
    Q_PROPERTY(QString open READ open NOTIFY changed)
    Q_PROPERTY(QString openName READ openName NOTIFY changed)
    Q_PROPERTY(QVariantList rows READ rows NOTIFY changed)
    Q_PROPERTY(bool matching READ matching NOTIFY changed)
    Q_PROPERTY(QString waiting READ waiting NOTIFY changed)
    Q_PROPERTY(bool reading READ reading NOTIFY changed)
    // Songs not on this computer are looked for on YouTube only once the user
    // asks: their artists and titles are sent there. findOnline is every list,
    // now and later; findOpen() is the open list only, until the app closes.
    Q_PROPERTY(bool findOnline READ findOnline WRITE setFindOnline NOTIFY changed)
    Q_PROPERTY(bool openSearched READ openSearched NOTIFY changed)
    Q_PROPERTY(int openPending READ openPending NOTIFY changed)
    // Songs waiting in the Downloads folder (sent from the phone).
    Q_PROPERTY(int inDownloads READ inDownloads NOTIFY changed)

public:
    Imports(Store *store, const QString &musicRoot, const QString &ytdlp = QString(), QObject *parent = nullptr);
    ~Imports() override;

    QVariantList entries() const { return m_entries; }
    QString open() const { return m_open; }
    QString openName() const;
    QVariantList rows() const { return m_rows; }
    bool matching() const { return m_search != nullptr; }
    bool findOnline() const { return m_findOnline; }
    void setFindOnline(bool on);
    bool openSearched() const { return m_findOnline || m_asked.contains(m_open); }
    int openPending() const;
    Q_INVOKABLE void findOpen();
    // Why matching online has stopped for now (offline, rate-limited); empty when it hasn't.
    QString waiting() const { return m_waiting; }
    // A playlist link being read.
    bool reading() const { return m_reading != nullptr || m_pageBusy; }

    // What was pasted or typed into the import box: a playlist link, a
    // file's path, or lines of songs. Answered by imported() or failed(); a
    // link takes a few seconds, read in the background.
    Q_INVOKABLE void importAny(const QString &text);
    void importFile(const QString &path);
    void importText(const QString &text);
    void importLink(const QString &url);

    Q_INVOKABLE void openImport(const QString &id);
    Q_INVOKABLE void closeImport();
    Q_INVOKABLE void remove(const QString &id);
    Q_INVOKABLE void undo();    // the last one removed
    // The open import's found songs from row `index` on: files and online keys.
    Q_INVOKABLE QStringList playableFrom(int index) const;
    // Go on matching online (after being offline).
    Q_INVOKABLE void resume();
    Q_INVOKABLE void reload();

    // The found songs of an import that have no file yet.
    Q_INVOKABLE QStringList toDownload(const QString &id) const;
    // Read the import's link again and add the songs that are new.
    Q_INVOKABLE void refresh(const QString &id);
    // Other matches for the row of the open import; answered by others().
    Q_INVOKABLE void findOthers(int row);
    Q_INVOKABLE void pick(int row, const QVariantMap &result);
    // Songs and playlist files in the Downloads folder, copied in; the
    // originals stay where they are.
    int inDownloads() const { return int(newInDownloads().size()); }
    Q_INVOKABLE int takeDownloads();
    void setDownloadsFolder(const QString &folder) { m_downloads = folder; }

signals:
    void changed();
    void others(int row, const QVariantList &results);
    void filesAdded();
    void imported(const QString &id, const QString &name, int songs);
    void failed(const QString &reason);
    // A word on an import that went in, but not whole (Spotify's 100).
    void noted(const QString &text);

private:
    void announce(const QString &id);
    // A playlist page (Spotify, Apple Music, Deezer, Bandcamp, ListenBrainz).
    void importPage(const QUrl &url);
    void fetch(const QUrl &url, std::function<void(const QByteArray &, const QUrl &, const QString &)> done, int hops = 0);
    void pageRead(const QUrl &link, const QVariantMap &list, const QString &error);
    QString create(const QString &name, const QString &kind, const QString &label, const QVariantList &songs);
    void localPass(const QString &importId);
    void insertRows(const QString &id, const QVariantList &songs, int from);
    // What a link gave: a new import, or the new songs of the one refreshed.
    void deliver(const QString &name, const QString &label, const QVariantList &songs);
    QStringList newInDownloads() const;
    QString m_refreshing, m_downloads;
    QProcess *m_other = nullptr;
    void matchNext();

    Store *m_store;
    QString m_root;
    QString m_ytdlp;
    QVariantList m_entries;
    QString m_open;
    QVariantList m_rows;
    QProcess *m_search = nullptr;
    QString m_waiting;
    bool m_findOnline = false;
    QStringList m_asked;    // lists asked for one by one
    QProcess *m_reading = nullptr;
    QNetworkAccessManager *m_net = nullptr;
    bool m_pageBusy = false;
    QString m_fetchBase;    // tests: every page fetched from here instead

public:
    // For the tests: fetch pages from this address (scheme and host), the
    // path and question kept.
    void setFetchBase(const QString &base) { m_fetchBase = base; }

private:
    QList<QSqlRecord> m_gone, m_goneRows;    // what remove() took, for undo()
};
