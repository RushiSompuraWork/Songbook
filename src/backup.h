#pragma once

#include <QObject>
#include <QVariantMap>

class Store;

// The user's marks in one file, to keep or to carry to another computer: likes,
// "not for me", play counts and when last played, tags, and the stations the user
// played or kept. Restoring merges into what is there (liked if liked in
// either, the larger count, the later play, every tag), after a backup of
// the present, so it can be undone exactly. A backup is read as hostile:
// size-capped, only known kinds of ids, everything else dropped.
class Backup : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString folder READ folder CONSTANT)

public:
    Backup(Store *store, const QString &folder, QObject *parent = nullptr);

    QString folder() const { return m_folder; }
    // Writes a backup; the file, or "" if it couldn't be.
    Q_INVOKABLE QString write(const QString &name = QString());
    // Merges a backup in (or, with replace, puts the user's marks back to exactly
    // it). {songs, tags, before (the backup made first), error}.
    Q_INVOKABLE QVariantMap restore(const QString &file, bool replace = false);
    // The backups in the folder, newest first: {path, name}.
    Q_INVOKABLE QVariantList backups() const;
    // Show the backups folder in the file manager.
    Q_INVOKABLE bool openFolder() const;

signals:
    // Marks changed by a restore: the lists should read them again.
    void restored();

private:
    Store *m_store;
    QString m_folder;
};
