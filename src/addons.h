#pragma once

#include <QObject>
#include <QStringList>
#include <QUrl>
#include <QVariant>

#include <functional>

class Prefs;

// Add-ons: a folder each in <data>/addons, with addon.json and main.js. The
// script only hands over rows; it has one door out, fetch(), to the websites
// its addon.json names and nowhere else. No files, programs or library.
namespace AddonRun {

struct Info {
    QString id, folder, name, version, about, author;
    QStringList hosts;
};
// What fetch() gets: the text, or why not.
using Fetch = std::function<QString(const QUrl &url, const QStringList &hosts, QString *why)>;
struct Result {
    QVariantList rows;    // id, title, detail, folder, url
    QString error;
};

// Whether `host` is one addon.json names; "*.site.org" names every host under site.org.
bool named(const QStringList &hosts, const QString &host);
// Reads a folder's addon.json and checks it.
bool read(const QString &folder, Info *info, QString *why);
// The real fetch: https, a named host, a public address, every redirect too.
QString guardedFetch(const QUrl &url, const QStringList &hosts, QString *why);
// Runs `function(arg)` of the script, from nothing each time; blocks, and
// stops a script that runs past `limitMs`.
Result run(const Info &addon, const QString &function, const QString &arg, const Fetch &fetch = guardedFetch, int limitMs = 20000);
// The same, for bytes (a picture); no more than `most` of them.
QByteArray guardedBytes(const QUrl &url, const QStringList &hosts, qint64 most, QString *why);
// An add-on as someone handed it over: a folder, or an https link to one. Read
// and checked as it will be once added; `why` says what is wrong with it.
struct Package {
    QByteArray manifest, script;
    Info info;          // info.id is made from the add-on's own name
    QString from;       // the folder or link it was read from, tidied
    QString why;
};
Package gather(const QString &where, const Fetch &fetch = guardedFetch);
// Writes its two files into `folder`, which may be there already.
bool put(const Package &package, const QString &folder);
// The add-on that comes with Songbook, written as a folder to copy from.
bool writeExample(const QString &folder, QString *why);

}

// One add-on's page, as the window takes it: rows, a crumb, a message.
class AddonPage : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantList rows READ rows NOTIFY changed)
    Q_PROPERTY(QString crumb READ crumb NOTIFY changed)
    Q_PROPERTY(QString message READ message NOTIFY changed)
public:
    AddonPage(const AddonRun::Info &info, AddonRun::Fetch fetch, QObject *parent);
    QVariantList rows() const { return m_rows; }
    QString crumb() const { return m_crumb; }
    QString message() const { return m_message; }

    Q_INVOKABLE void home();
    Q_INVOKABLE void search(const QString &text);
    Q_INVOKABLE void open(const QString &id);
    Q_INVOKABLE void play(const QString &id);
    Q_INVOKABLE bool back();

signals:
    void changed();
    // The list's sound, from the one chosen: what to play and what each is.
    void wanted(const QStringList &paths, int index, const QVariantMap &titles);

private:
    struct Shown { QVariantList rows; QString crumb; };
    void ask(const QString &function, const QString &arg);

    AddonRun::Info m_info;
    AddonRun::Fetch m_fetch;
    QVariantList m_rows;
    QString m_crumb, m_message;
    QList<Shown> m_before;
    int m_asked = 0;    // an older answer is dropped
};

// The folder of add-ons, and which are switched on.
class Addons : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantList all READ all NOTIFY changed)      // id, name, about, hosts, on, error
    Q_PROPERTY(QVariantList pages READ pages NOTIFY changed)  // id, name, glyph, source
    Q_PROPERTY(QString folder READ folder CONSTANT)
    Q_PROPERTY(QVariantMap offer READ offer NOTIFY offerChanged)    // the one looked at: name…, or error
public:
    Addons(const QString &folder, Prefs *prefs, QObject *parent = nullptr);
    QVariantList all() const;
    QVariantList pages() const;
    QString folder() const { return m_folder; }

    Q_INVOKABLE void reload();
    Q_INVOKABLE void setOn(const QString &id, bool on);

    // One from a folder or a link: looked at first, then added, switched off.
    // Looked at again from the same place, it is an update.
    Q_INVOKABLE void look(const QString &where);
    Q_INVOKABLE bool add();
    Q_INVOKABLE bool remove(const QString &id);    // its folder goes to the Trash
    QVariantMap offer() const { return m_offer; }
    void setFetch(const AddonRun::Fetch &fetch) { m_fetch = fetch; }

signals:
    void changed();
    void offerChanged();
    void wanted(const QStringList &paths, int index, const QVariantMap &titles);

private:
    QString from(const QString &id) const;
    bool isOn(const QString &id) const;

    QString m_folder;
    Prefs *m_prefs;
    QList<AddonRun::Info> m_found;
    QHash<QString, QString> m_broken;    // id -> why it can't be read
    QHash<QString, AddonPage *> m_pages;
    AddonRun::Fetch m_fetch = AddonRun::guardedFetch;
    AddonRun::Package m_offered;
    QVariantMap m_offer;
    int m_looked = 0;
};
