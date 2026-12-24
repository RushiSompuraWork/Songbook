#pragma once

#include <QObject>
#include <QVariantList>

// A list of songs written out for other players and sites: an M3U8
// playlist (files by path, YouTube songs by their page) or a CSV (title,
// artist, where), into the Exports folder of the user's music folder. Never over
// a file already there; a name made safe for a file; a CSV cell that a
// spreadsheet would run as a formula is kept as text.
class Exports : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString folder READ folder CONSTANT)

public:
    explicit Exports(const QString &musicRoot, QObject *parent = nullptr);

    QString folder() const { return m_folder; }
    // rows: maps with name and path (as the lists give them); format "m3u8"
    // or "csv". The file written, or "" when nothing could be (no songs).
    Q_INVOKABLE QString write(const QString &name, const QVariantList &rows, const QString &format);

private:
    QString m_folder;
};
