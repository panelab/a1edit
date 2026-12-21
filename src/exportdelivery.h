#pragma once

#include <QCoreApplication>
#include <QDirIterator>
#include <QLockFile>
#include <QTemporaryDir>

namespace delivery {

// Reject an old card or sequence containing anything outside this job's
// output set, including links and unexpected files nested under CONTENTS.
inline bool compatible(const QFileInfo &old, const QFileInfo &fresh)
{
    if (old.isSymLink() || fresh.isSymLink())
        return false;
    if (!old.exists())
        return fresh.isFile() || fresh.isDir();
    if (old.isFile())
        return fresh.isFile();
    if (!old.isDir() || !fresh.isDir() || !old.isReadable())
        return false;
    const QDir next(fresh.absoluteFilePath());
    for (const auto &entry : QDir(old.absoluteFilePath()).entryInfoList(QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot))
        if (!compatible(entry, QFileInfo(next.filePath(entry.fileName()))))
            return false;
    return true;
}

// Stage and rollback directories are siblings on the destination volume.
// If rollback itself is blocked, retain the original files for recovery.
inline bool publish(const QDir &stage, const QDir &dest, const QStringList &names, QString *error,
                    bool (*install)(const QString &, const QString &) = [](const QString &src, const QString &dst) {
                        return QDir().rename(src, dst);
                    })
{
    auto fail = [error](const QString &path) {
        if (error)
            *error = QCoreApplication::translate("Exporter", "Couldn't replace %1. Check permissions and existing files, then retry.").arg(path);
        return false;
    };
    if (names.isEmpty())
        return fail(dest.path());
    for (const auto &name : names)
        if (!compatible(QFileInfo(dest.filePath(name)), QFileInfo(stage.filePath(name))))
            return fail(dest.filePath(name));
    QTemporaryDir backup(dest.filePath(".a1edit-previous-XXXXXX"));
    if (!backup.isValid())
        return fail(dest.path());
    QStringList moved, installed;
    for (const auto &name : names) {
        const QString target = dest.filePath(name);
        if (QFileInfo::exists(target) && QDir().rename(target, backup.filePath(name)))
            moved.prepend(name);
        if (!QFileInfo::exists(target) && install(stage.filePath(name), target)) {
            installed.prepend(name);
            continue;
        }
        fail(target);
        for (const auto &item : installed)
            QDir().rename(dest.filePath(item), stage.filePath(item));
        for (const auto &item : moved) {
            if (!QDir().rename(backup.filePath(item), dest.filePath(item))) {
                backup.setAutoRemove(false);
                if (error)
                    *error += QCoreApplication::translate("Exporter", " Previous output kept in %1.").arg(backup.path());
            }
        }
        return false;
    }
    return true;
}
} // namespace delivery
