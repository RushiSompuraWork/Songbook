#pragma once

#include <QFutureWatcher>
#include <QObject>
#include <QString>

// Tags given by themselves: each song's genre (the one found online, and the
// one its file carries from where it was downloaded) and the service it came
// from. They are ordinary tags. What a song has been given once is kept in
// its metadata (autoTags), so a tag taken off stays off.
class AutoTags : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool byGenre READ byGenre WRITE setByGenre NOTIFY settingsChanged)
    Q_PROPERTY(bool bySource READ bySource WRITE setBySource NOTIFY settingsChanged)

public:
    AutoTags(const QString &storePath, const QString &root, QObject *parent = nullptr);
    ~AutoTags() override;

    bool byGenre() const { return m_byGenre; }
    void setByGenre(bool on);
    bool bySource() const { return m_bySource; }
    void setBySource(bool on);

    // Look at the songs again, off the window's thread.
    Q_INVOKABLE void run();
    bool running() const { return m_watcher.isRunning(); }

    // The service of a link or label ("" for none), and of a downloaded
    // file by the id in its name.
    static QString serviceOf(const QString &link);
    static QString serviceOfFile(const QString &path);

signals:
    void changed();    // songs were given tags
    void settingsChanged();

private:
    QString m_storePath, m_root;
    bool m_byGenre = true, m_bySource = true, m_again = false;
    QFutureWatcher<int> m_watcher;
};
