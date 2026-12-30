#include "addons.h"
#include "netguard.h"
#include "prefs.h"

#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QTemporaryDir>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QJSEngine>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QRegularExpression>
#include <QTimer>
#include <QtConcurrentRun>

#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>

namespace {

constexpr qint64 manifestBytes = 64 * 1024, scriptBytes = 512 * 1024, replyBytes = 5 * 1024 * 1024;
constexpr int fetchesPerRun = 20, rowsPerRun = 500;

QByteArray readSmall(const QString &path, qint64 most, QString *why) {
    QFile file(path);
    const QString name = QFileInfo(path).fileName();
    if (!file.open(QIODevice::ReadOnly)) {
        *why = QStringLiteral("%1: can't be read").arg(name);
        return {};
    }
    const QByteArray all = file.read(most + 1);
    if (all.size() > most) {
        *why = QStringLiteral("%1: too big").arg(name);
        return {};
    }
    return all;
}

// An add-on's words as shown: one line, no control characters, not endless.
QString plain(const QJSValue &value, int most) {
    if (value.isUndefined() || value.isNull())
        return {};
    static const QRegularExpression control(QStringLiteral("[\\p{Cc}\\p{Cf}]"));
    return value.toString().left(most).remove(control).simplified();
}

// The one thing a script can reach: fetch(), through here.
class Door : public QObject {
    Q_OBJECT
public:
    Door(QJSEngine *engine, const QStringList &hosts, const AddonRun::Fetch &fetch) : m_engine(engine), m_hosts(hosts), m_fetch(fetch) {}
    Q_INVOKABLE QString fetch(const QString &address) {
        QString why;
        QString text;
        if (++m_count > fetchesPerRun)
            why = QStringLiteral("too many fetches");
        else if (!m_engine->isInterrupted())
            text = m_fetch(QUrl(address), m_hosts, &why);
        if (!why.isEmpty())
            m_engine->throwError(QStringLiteral("fetch: ") + why);
        return text;
    }
private:
    QJSEngine *m_engine;
    QStringList m_hosts;
    AddonRun::Fetch m_fetch;
    int m_count = 0;
};

} // namespace

bool AddonRun::named(const QStringList &hosts, const QString &host) {
    for (const QString &h : hosts)
        if (h == host || (h.startsWith("*.") && host.endsWith(h.mid(1)) && host.size() > h.size() - 1))
            return true;
    return false;
}

bool AddonRun::read(const QString &folder, Info *info, QString *why) {
    *info = {};
    info->folder = folder;
    info->id = QFileInfo(folder).fileName();
    info->name = info->id;
    static const QRegularExpression good(QStringLiteral("^[a-z0-9][a-z0-9-]{0,39}$"));
    if (!good.match(info->id).hasMatch()) {
        *why = QStringLiteral("the folder's name must be small letters, digits and hyphens");
        return false;
    }
    why->clear();
    const QByteArray manifest = readSmall(folder + "/addon.json", manifestBytes, why);
    if (!why->isEmpty())
        return false;
    QJsonParseError parse;
    const QJsonObject o = QJsonDocument::fromJson(manifest, &parse).object();
    if (parse.error != QJsonParseError::NoError) {
        *why = QStringLiteral("addon.json: ") + parse.errorString();
        return false;
    }
    info->name = o.value("name").toString().simplified().left(24);
    info->version = o.value("version").toString().left(20);
    info->about = o.value("about").toString().simplified().left(200);
    info->author = o.value("author").toString().simplified().left(60);
    static const QRegularExpression host(QStringLiteral("^(\\*\\.(?=[a-z0-9-]+\\.))?([a-z0-9]([a-z0-9-]*[a-z0-9])?\\.)+[a-z]{2,}$"));
    const QJsonArray hosts = o.value("hosts").toArray();
    for (const QJsonValue &h : hosts) {
        if (!host.match(h.toString()).hasMatch()) {
            *why = QStringLiteral("addon.json: \"%1\" isn't a website's name").arg(h.toString().left(60));
            return false;
        }
        info->hosts << h.toString();
    }
    if (info->name.isEmpty() || info->hosts.size() > 8) {
        *why = QStringLiteral("addon.json: a name, and at most 8 hosts");
        return false;
    }
    if (!QFileInfo(folder + "/main.js").isFile()) {
        *why = QStringLiteral("main.js: missing");
        return false;
    }
    return true;
}

QString AddonRun::guardedFetch(const QUrl &from, const QStringList &hosts, QString *why) {
    return QString::fromUtf8(guardedBytes(from, hosts, replyBytes, why));
}

QByteArray AddonRun::guardedBytes(const QUrl &from, const QStringList &hosts, qint64 most, QString *why) {
    QNetworkAccessManager network;
    QUrl url = from;
    for (int hop = 0; hop < 5; ++hop) {
        if (url.scheme() != "https" || !named(hosts, url.host()) || !url.userInfo().isEmpty() || url.port(443) != 443) {
            *why = QStringLiteral("%1 isn't https on a website addon.json names").arg(url.toDisplayString().left(200));
            return {};
        }
        QEventLoop loop;
        bool open = false, answered = false;
        NetGuard::whenPublic(url, &loop, [&](bool ok) { open = ok; answered = true; loop.quit(); });
        QTimer::singleShot(10000, &loop, &QEventLoop::quit);
        if (!answered)
            loop.exec();
        if (!open) {
            *why = QStringLiteral("%1 has no public address").arg(url.host());
            return {};
        }
        QNetworkRequest request(url);
        request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
        request.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("Songbook/1.0 (add-on)"));
        request.setTransferTimeout(10000);
        QNetworkReply *reply = network.get(request);
        NetGuard::cap(reply, most);
        QObject::connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
        QTimer::singleShot(15000, reply, &QNetworkReply::abort);    // the whole of it
        if (!reply->isFinished())
            loop.exec();
        const QUrl next = reply->attribute(QNetworkRequest::RedirectionTargetAttribute).toUrl();
        if (reply->error() != QNetworkReply::NoError) {
            *why = reply->errorString();
            return {};
        }
        if (next.isEmpty())
            return reply->readAll();
        url = url.resolved(next);
    }
    *why = QStringLiteral("too many redirects");
    return {};
}

namespace {

// Loads the script, calls `function(arg)` and hands what it returned to `take`.
void evaluate(const AddonRun::Info &addon, const QString &function, const QString &arg, const AddonRun::Fetch &fetch, int limitMs,
              QString *error, const std::function<void(QJSEngine &, const QJSValue &)> &take) {
    const QString script = QString::fromUtf8(readSmall(addon.folder + "/main.js", scriptBytes, error));
    if (!error->isEmpty())
        return;

    QJSEngine engine;
    Door door(&engine, addon.hosts, fetch);
    QJSEngine::setObjectOwnership(&door, QJSEngine::CppOwnership);
    engine.globalObject().setProperty("fetch", engine.evaluate("(function(d) { return function(u) { return d.fetch(String(u)) } })")
                                                   .call({engine.newQObject(&door)}));

    std::mutex lock;
    std::condition_variable over;
    bool finished = false;
    std::thread watch([&] {
        std::unique_lock<std::mutex> held(lock);
        if (!over.wait_for(held, std::chrono::milliseconds(limitMs), [&] { return finished; }))
            engine.setInterrupted(true);
    });
    const auto failed = [&](const QJSValue &v) {
        if (engine.isInterrupted())
            *error = QStringLiteral("it took too long and was stopped");
        else if (v.isError())
            *error = QStringLiteral("main.js line %1: %2").arg(v.property("lineNumber").toInt()).arg(v.toString().left(300));
        return !error->isEmpty();
    };
    QJSValue out = engine.evaluate(script, addon.folder + "/main.js");
    if (!failed(out)) {
        const QJSValue function_ = engine.globalObject().property(function);
        if (!function_.isCallable()) {
            *error = QStringLiteral("main.js has no function %1()").arg(function);
        } else {
            out = function_.call({QJSValue(arg)});
            if (!failed(out))
                take(engine, out);
        }
    }
    if (engine.isInterrupted())
        *error = QStringLiteral("it took too long and was stopped");
    {
        std::lock_guard<std::mutex> held(lock);
        finished = true;
    }
    over.notify_one();
    watch.join();
}

}

AddonRun::Result AddonRun::run(const Info &addon, const QString &function, const QString &arg, const Fetch &fetch, int limitMs) {
    Result result;
    evaluate(addon, function, arg, fetch, limitMs, &result.error, [&](QJSEngine &engine, const QJSValue &out) {
        if (!out.isArray()) {
            result.error = QStringLiteral("%1() must return a list of rows").arg(function);
            return;
        }
        const int count = qMin(out.property("length").toInt(), rowsPerRun);
        static const QRegularExpression youtube(QStringLiteral("^yt:[A-Za-z0-9_-]{11}$"));
        for (int i = 0; i < count && !engine.isInterrupted(); ++i) {
            const QJSValue row = out.property(i);
            const QString id = row.property("id").toString().left(500), title = plain(row.property("title"), 300);
            const bool folder = row.property("kind").toString() == "folder";
            const QString url = folder ? QString() : row.property("url").toString().left(2000);
            const QUrl address(url);
            if (title.isEmpty() || (!folder && !youtube.match(url).hasMatch()
                                    && !(address.isValid() && address.scheme() == "https" && named(addon.hosts, address.host()))))
                continue;    // nothing to open and nothing to play
            result.rows << QVariantMap{{"id", id}, {"title", title}, {"detail", plain(row.property("detail"), 300)},
                                       {"folder", folder}, {"url", url}};
        }
    });
    if (!result.error.isEmpty())
        result.rows.clear();
    return result;
}


namespace {

// A GitHub page's address as the address of the files themselves.
QString filesAt(QString link) {
    static const QRegularExpression github(QStringLiteral("^https://github\\.com/([^/]+)/([^/?#]+?)(?:\\.git)?(?:/(?:tree|blob)/([^?#]+))?$"));
    const QRegularExpressionMatch m = github.match(link);
    if (!m.hasMatch())
        return link;
    const QString rest = m.captured(3).isEmpty() ? QStringLiteral("HEAD") : m.captured(3);
    return "https://raw.githubusercontent.com/" + m.captured(1) + "/" + m.captured(2) + "/" + rest;
}

} // namespace

AddonRun::Package AddonRun::gather(const QString &where, const Fetch &fetch) {
    Package out;
    QString text = where.trimmed();
    if (text.startsWith("~/"))
        text = QDir::homePath() + text.mid(1);
    for (const char *end : {"/", "/addon.json", "/main.js", "/"})
        if (text.endsWith(end))
            text.chop(int(qstrlen(end)));
    out.from = text;
    const bool link = text.startsWith("https://");
    const QString base = link ? filesAt(text) : text;
    const auto read = [&](const QString &name, qint64 most) -> QByteArray {
        if (!out.why.isEmpty())
            return {};
        if (!link)
            return readSmall(base + "/" + name, most, &out.why);
        const QByteArray got = fetch(QUrl(base + "/" + name), {QUrl(base).host()}, &out.why).toUtf8();
        if (out.why.isEmpty() && got.size() > most)
            out.why = QStringLiteral("%1: too big").arg(name);
        return got;
    };
    out.manifest = read("addon.json", manifestBytes);
    out.script = read("main.js", scriptBytes);
    if (!out.why.isEmpty())
        return out;
    const QString name = QJsonDocument::fromJson(out.manifest).object().value("name").toString();
    static const QRegularExpression other(QStringLiteral("[^a-z0-9]+"));
    QString id = name.toLower().replace(other, "-").left(40);
    while (id.startsWith('-'))
        id.remove(0, 1);
    QTemporaryDir stage;
    const QString folder = stage.filePath(id.isEmpty() ? QStringLiteral("add-on") : id);
    if (put(out, folder))
        AddonRun::read(folder, &out.info, &out.why);
    else
        out.why = QStringLiteral("can't be checked");
    return out;
}

bool AddonRun::put(const Package &package, const QString &folder) {
    if (!QDir().mkpath(folder))
        return false;
    QFile manifest(folder + "/addon.json"), script(folder + "/main.js");
    return manifest.open(QIODevice::WriteOnly) && script.open(QIODevice::WriteOnly)
        && manifest.write(package.manifest) == package.manifest.size() && script.write(package.script) == package.script.size();
}

bool AddonRun::writeExample(const QString &folder, QString *why) {
    if (QFileInfo::exists(folder)) {
        *why = QStringLiteral("%1 is there already").arg(folder);
        return false;
    }
    if (!QDir().mkpath(folder)) {
        *why = QStringLiteral("can't make %1").arg(folder);
        return false;
    }
    for (const char *name : {"addon.json", "main.js"}) {
        QFile from(QStringLiteral(":/addon-example/") + name);
        QFile to(folder + "/" + name);
        if (!from.open(QIODevice::ReadOnly) || !to.open(QIODevice::WriteOnly) || to.write(from.readAll()) < 0) {
            *why = QStringLiteral("can't write %1").arg(to.fileName());
            return false;
        }
    }
    return true;
}

AddonPage::AddonPage(const AddonRun::Info &info, AddonRun::Fetch fetch, QObject *parent)
    : QObject(parent), m_info(info), m_fetch(std::move(fetch)) {}

void AddonPage::ask(const QString &function, const QString &arg) {
    const int mine = ++m_asked;
    m_rows.clear();
    m_message = tr("Looking…");
    emit changed();
    auto *watcher = new QFutureWatcher<AddonRun::Result>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, mine] {
        watcher->deleteLater();
        if (mine != m_asked)
            return;
        const AddonRun::Result result = watcher->result();
        m_rows = result.rows;
        m_message = result.error;
        emit changed();
    });
    watcher->setFuture(QtConcurrent::run([info = m_info, fetch = m_fetch, function, arg] {
        return AddonRun::run(info, function, arg, fetch);
    }));
}

void AddonPage::home() {
    m_before.clear();
    m_crumb.clear();
    ask("home", {});
}

void AddonPage::search(const QString &text) {
    if (text.trimmed().isEmpty())
        return home();
    m_before = {{m_rows, m_crumb}};
    m_crumb = text.trimmed();
    ask("search", text.trimmed());
}

void AddonPage::open(const QString &id) {
    for (const QVariant &row : std::as_const(m_rows)) {
        if (row.toMap().value("id").toString() != id)
            continue;
        m_before.append({m_rows, m_crumb});
        m_crumb = row.toMap().value("title").toString();
        return ask("open", id);
    }
}

void AddonPage::play(const QString &id) {
    QStringList paths;
    QVariantMap titles;
    int index = -1;
    for (const QVariant &v : std::as_const(m_rows)) {
        const QVariantMap row = v.toMap();
        if (row.value("folder").toBool())
            continue;
        const QString url = row.value("url").toString();
        const QString path = url.startsWith("yt:") ? url : "ext:" + url;
        if (index < 0 && row.value("id").toString() == id)
            index = paths.size();
        paths << path;
        titles.insert(path, row.value("title"));
    }
    if (index >= 0)
        emit wanted(paths, index, titles);
}

bool AddonPage::back() {
    if (m_before.isEmpty())
        return false;
    ++m_asked;
    const Shown shown = m_before.takeLast();
    m_rows = shown.rows;
    m_crumb = shown.crumb;
    m_message.clear();
    emit changed();
    return true;
}

Addons::Addons(const QString &folder, Prefs *prefs, QObject *parent) : QObject(parent), m_folder(folder), m_prefs(prefs) {
    reload();
}

bool Addons::isOn(const QString &id) const { return m_prefs->value("addons/on/" + id, false).toString() == "true"; }

void Addons::reload() {
    m_found.clear();
    m_broken.clear();
    const QFileInfoList folders = QDir(m_folder).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);
    for (const QFileInfo &f : folders.mid(0, 40)) {
        AddonRun::Info info;
        QString why;
        if (!AddonRun::read(f.filePath(), &info, &why))
            m_broken.insert(info.id, why);
        m_found << info;
    }
    // A page is made once and kept; one whose folder changed is made anew.
    for (auto it = m_pages.begin(); it != m_pages.end(); ++it)
        it.value()->deleteLater();
    m_pages.clear();
    for (const AddonRun::Info &info : std::as_const(m_found)) {
        if (!isOn(info.id) || m_broken.contains(info.id))
            continue;
        auto *page = new AddonPage(info, AddonRun::guardedFetch, this);
        connect(page, &AddonPage::wanted, this, &Addons::wanted);
        m_pages.insert(info.id, page);
    }
    emit changed();
}

QVariantList Addons::all() const {
    QVariantList out;
    for (const AddonRun::Info &info : m_found)
        out << QVariantMap{{"id", info.id}, {"name", info.name}, {"about", info.about}, {"hosts", info.hosts.join(", ")},
                           {"on", isOn(info.id) && !m_broken.contains(info.id)}, {"error", m_broken.value(info.id)},
                           {"version", info.version}, {"from", from(info.id)}};
    return out;
}

QVariantList Addons::pages() const {
    QVariantList out;
    for (const AddonRun::Info &info : m_found)
        if (AddonPage *page = m_pages.value(info.id))
            out << QVariantMap{{"id", info.id}, {"name", info.name}, {"glyph", 0xf12e},
                               {"source", QVariant::fromValue<QObject *>(page)}};
    return out;
}

void Addons::setOn(const QString &id, bool on) {
    m_prefs->setValue("addons/on/" + id, on);
    reload();
}

QString Addons::from(const QString &id) const { return m_prefs->value("addons/from/" + id, QString()).toString(); }

void Addons::look(const QString &where) {
    const int mine = ++m_looked;
    m_offer.clear();
    m_offered = {};
    emit offerChanged();
    if (where.trimmed().isEmpty())
        return;
    auto *watcher = new QFutureWatcher<AddonRun::Package>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, mine] {
        watcher->deleteLater();
        if (mine != m_looked)
            return;
        m_offered = watcher->result();
        const AddonRun::Info &info = m_offered.info;
        QString why = m_offered.why;
        const QString folder = m_folder + "/" + info.id;
        const bool there = why.isEmpty() && QFileInfo::exists(folder);
        // Never over one made by hand, or one that came from somewhere else.
        if (there && from(info.id) != m_offered.from)
            why = tr("An add-on of that name is there already");
        if (why.isEmpty()) {
            AddonRun::Info old;
            QString none;
            QStringList fresh;
            if (there && AddonRun::read(folder, &old, &none))
                for (const QString &host : info.hosts)
                    if (!old.hosts.contains(host))
                        fresh << host;
            m_offer = {{"id", info.id}, {"name", info.name}, {"about", info.about}, {"version", info.version},
                       {"author", info.author}, {"hosts", info.hosts.join(", ")}, {"update", there}, {"fresh", fresh.join(", ")}};
        } else {
            m_offer = {{"error", why}};
        }
        emit offerChanged();
    });
    watcher->setFuture(QtConcurrent::run([where, fetch = m_fetch] { return AddonRun::gather(where, fetch); }));
}

bool Addons::add() {
    if (!m_offer.contains("id"))
        return false;
    const QString id = m_offered.info.id;
    // A new one starts off; so does an update that asks somewhere new.
    const bool off = !m_offer.value("update").toBool() || !m_offer.value("fresh").toString().isEmpty();
    if (!AddonRun::put(m_offered, m_folder + "/" + id)) {
        m_offer = {{"error", tr("Couldn't write it into the add-ons folder")}};
        emit offerChanged();
        return false;
    }
    m_prefs->setValue("addons/from/" + id, m_offered.from);
    if (off)
        m_prefs->setValue("addons/on/" + id, false);
    m_offer.clear();
    emit offerChanged();
    reload();
    return true;
}

bool Addons::remove(const QString &id) {
    const bool known = std::any_of(m_found.cbegin(), m_found.cend(), [&](const AddonRun::Info &i) { return i.id == id; });
    if (!known || !QFile::moveToTrash(m_folder + "/" + id))
        return false;
    m_prefs->setValue("addons/from/" + id, QString());
    m_prefs->setValue("addons/on/" + id, false);
    reload();
    return true;
}


#include "addons.moc"
