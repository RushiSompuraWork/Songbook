#pragma once

#include <QObject>
#include <QStringList>
#include <QVariantList>

class Store;

// The user's own song lists, in the user's order: the store's saved queues
// (queues.queue_kind = 'saved' and their queue_entries). One list is open at
// a time; taking songs or a whole list away can be undone.
class Lists : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool available READ available CONSTANT)
    Q_PROPERTY(QVariantList entries READ entries NOTIFY changed)    // id, name, songs
    Q_PROPERTY(QString open READ open NOTIFY changed)
    Q_PROPERTY(QString openName READ openName NOTIFY changed)
    Q_PROPERTY(QVariantList songs READ songs NOTIFY changed)

public:
    explicit Lists(Store *store, QObject *parent = nullptr);

    bool available() const { return m_store != nullptr; }
    QVariantList entries() const { return m_entries; }
    QString open() const { return m_open; }
    QString openName() const;
    QVariantList songs() const { return m_songs; }

    // A list of that name, made or already there; its id (empty: no name).
    Q_INVOKABLE QString create(const QString &name);
    Q_INVOKABLE bool rename(const QString &id, const QString &name);
    Q_INVOKABLE void remove(const QString &id);
    // Songs at the end, those in it already left as they are; how many went in.
    Q_INVOKABLE int add(const QString &id, const QStringList &paths);
    // In the open list, by their place in it.
    Q_INVOKABLE void removeAt(int index);
    Q_INVOKABLE bool move(int from, int to);
    // The last removal back.
    Q_INVOKABLE void undo();
    Q_INVOKABLE void openList(const QString &id);
    Q_INVOKABLE void closeList();
    Q_INVOKABLE QStringList playableFrom(int index) const;
    Q_INVOKABLE void reload();

signals:
    void changed();

private:
    QStringList idsOf(const QString &list) const;
    void write(const QString &list, const QStringList &ids);
    void keepForUndo(const QString &list);
    void touch(const QString &list);

    Store *m_store;
    QVariantList m_entries;
    QString m_open;
    QVariantList m_songs;
    QString m_undoId, m_undoName;
    QStringList m_undoSongs;
};
