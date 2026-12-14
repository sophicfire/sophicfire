// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// 2026-11-24: the program was renamed from DNURBS to Sophicfire. Its settings (QSettings, named by the organization and
// application) and its data folder (~/Library/Application Support/<name>: plugins, autosaves, templates, the socket)
// follow the name, so the first start under the new name copies the old ones along. Copies only: the old settings and
// folder are left as they were (an old build may still be running on them).

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QSettings>
#include <QString>

namespace dn {

// The old settings into `now`, once, when `now` has none of its own yet. Returns how many were copied.
inline int takeOldSettings(const QSettings& old, QSettings& now)
{
    const QString done = QStringLiteral("renamed/fromDnurbs");
    if (now.value(done).toBool()) return 0;
    int n = 0;
    if (now.allKeys().isEmpty())
        for (const QString& k : old.allKeys()) {
            now.setValue(k, old.value(k));
            ++n;
        }
    now.setValue(done, true);
    return n;
}

// The old data folder copied to the new one when the new one is not there yet. The old folder's own DNURBS subfolder
// (the application's data, organization/application) becomes Sophicfire; sockets are not copied. Returns the files copied.
inline int takeOldFolder(const QString& oldDir, const QString& newDir)
{
    if (!QFileInfo(oldDir).isDir() || QFileInfo::exists(newDir)) return 0;
    int n = 0;
    QDir().mkpath(newDir);
    const QDir from(oldDir);
    QDirIterator it(oldDir, QDir::Files | QDir::Hidden | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QString file = it.next();
        if (file.endsWith(QLatin1String(".sock")) || QFileInfo(file).isSymLink()) continue;
        QString rel = from.relativeFilePath(file);
        if (rel.startsWith(QLatin1String("DNURBS/"))) rel = QStringLiteral("Sophicfire/") + rel.mid(7);
        const QString to = QDir(newDir).filePath(rel);
        QDir().mkpath(QFileInfo(to).path());
        if (QFile::copy(file, to)) ++n;
    }
    return n;
}

}  // namespace dn
