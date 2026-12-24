#pragma once

#include <QObject>
#include <QVariantList>

#include "store.h"

// Liking songs, and the Liked list: every liked song, newest first, wherever
// it is from. A song liked online and not on disk is listed too; it plays once
// online songs do.
class Likes : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool available READ available CONSTANT)
    Q_PROPERTY(QVariantList entries READ entries NOTIFY changed)
    // The liked songs alone: stations have their own Favourites on Radio.
    Q_PROPERTY(QVariantList songs READ songs NOTIFY changed)
    // Every song marked "not for me", by id and by file path: {key: true}.
    Q_PROPERTY(QVariantMap notForMe READ notForMe NOTIFY changed)

public:
    explicit Likes(Store *store, QObject *parent = nullptr);

    bool available() const { return m_store != nullptr; }
    QVariantList entries() const { return m_entries; }
    QVariantList songs() const;

    // Like the song, or unlike it if it was. A file not indexed yet is read
    // for its name first. The new state; false when there's no store.
    Q_INVOKABLE bool toggle(const QString &path, const QString &contentId);
    // "Not for me" on or off; true when it is on now.
    Q_INVOKABLE bool toggleNotForMe(const QString &path, const QString &contentId);
    QVariantMap notForMe() const { return m_notForMe; }
    // The songs at index and after it that have a file to play, for the queue.
    Q_INVOKABLE QStringList playableFrom(int index) const;
    Q_INVOKABLE void reload();
    // Made for you: "most" (played most) or "lately" (liked, not played in a
    // month), as rows like Liked's.
    Q_INVOKABLE QVariantList madeForYou(const QString &which) const;

    // A stored song as a row the lists show; Tags uses it too.
    static QVariantMap entryOf(const Store::LikedSong &song, bool liked);

signals:
    void changed();

private:
    Store *m_store;
    QVariantList m_entries;
    QVariantMap m_notForMe;
};
