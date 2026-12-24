#pragma once

#include <QHash>
#include <QObject>
#include <QStringList>
#include <QVariantList>

class Store;

// Tags on songs, and the Tags list: every tag with how many songs carry it,
// and one tag opened to its songs, in the order they were tagged.
class Tags : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool available READ available CONSTANT)
    Q_PROPERTY(QVariantList entries READ entries NOTIFY changed)
    Q_PROPERTY(QString open READ open NOTIFY changed)
    Q_PROPERTY(QVariantList songs READ songs NOTIFY changed)
    Q_PROPERTY(int revision READ revision NOTIFY changed)    // bindings look again

public:
    explicit Tags(Store *store, QObject *parent = nullptr);

    bool available() const { return m_store != nullptr; }
    QVariantList entries() const { return m_entries; }
    QString open() const { return m_open; }
    QVariantList songs() const { return m_songs; }
    int revision() const { return m_revision; }
    // A song's tags, by its file or its online name; for the row's icons.
    Q_INVOKABLE QStringList tagsAt(const QString &path) const { return m_byPath.value(path); }

    // Each tag with whether all of these songs carry it (`all`) or some do
    // (`some`); for the tag box. Songs not indexed yet are read first.
    Q_INVOKABLE QVariantList tagsFor(const QStringList &paths);
    // Give all these songs the tag, or, when they all carry it already, take
    // it off them all. Whether they carry it now.
    Q_INVOKABLE bool toggle(const QStringList &paths, const QString &name);
    // Another name for a tag; onto one already there, the two become one.
    Q_INVOKABLE bool rename(const QString &name, const QString &to);
    // A tag off every song, and the last one so removed back again.
    Q_INVOKABLE void remove(const QString &name);
    Q_INVOKABLE void undo();
    Q_INVOKABLE void openTag(const QString &name);
    Q_INVOKABLE void closeTag();
    // The open tag's songs at index and after it that have a file to play.
    Q_INVOKABLE QStringList playableFrom(int index) const;
    Q_INVOKABLE void reload();

signals:
    void changed();

private:
    QStringList contentIds(const QStringList &paths);

    Store *m_store;
    QVariantList m_entries;
    QString m_open;
    QVariantList m_songs;
    QString m_goneName;
    QHash<QString, QStringList> m_byPath;
    int m_revision = 0;
    QList<QPair<QString, qint64>> m_goneSongs;    // content id, when tagged
};
