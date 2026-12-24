#pragma once

#include <QDir>
#include <QFile>
#include <QFileInfo>

// A file taken back out of the trash leaves its record (info/<name>.trashinfo)
// behind, pointing at nothing: take that away too. `went` is where the file
// was in the trash, <trash>/files/<name>.
inline void forgetTrashRecord(const QString &went) {
    const QFileInfo info(went);
    if (info.dir().dirName() == "files")
        QFile::remove(QFileInfo(info.absolutePath()).absolutePath() + "/info/" + info.fileName() + ".trashinfo");
}
