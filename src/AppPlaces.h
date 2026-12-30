// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Where Sophicfire keeps its own things and how its control channel is named, on the Mac, on Windows and on Linux.
#include <QDir>
#include <QStandardPaths>
#include <QString>

namespace dn {

// The folder of per-user data other programs' folders are in too: ~/Library/Application Support, %APPDATA% on Windows,
// $XDG_DATA_HOME or ~/.local/share on Linux.
inline QString supportRoot()
{
#ifdef Q_OS_WIN
    const QString roaming = qEnvironmentVariable("APPDATA");
    return QDir::fromNativeSeparators(roaming.isEmpty() ? QDir::homePath() + QStringLiteral("/AppData/Roaming") : roaming);
#elif defined(Q_OS_LINUX)
    const QString data = qEnvironmentVariable("XDG_DATA_HOME");
    return data.startsWith(u'/') ? data : QDir::homePath() + QStringLiteral("/.local/share");
#else
    return QDir::homePath() + QStringLiteral("/Library/Application Support");
#endif
}

// The control channel: a socket file on the Mac; on Windows a named pipe, so what is given as a path becomes a name
// (the same one for the same path; src/scripting/dnurbs.py and tools/eval/evallib.py do the same).
inline QString controlChannelName(const QString& path)
{
#ifdef Q_OS_WIN
    if (path.startsWith(QStringLiteral("\\\\.\\pipe\\"))) return path;
    QString name = path;
    for (QChar& c : name)
        if (c == u'\\' || c == u'/' || c == u':') c = u'-';
    return name;
#else
    return path;
#endif
}

inline QString defaultControlChannel()
{
#ifdef Q_OS_WIN
    return controlChannelName(QStringLiteral("Sophicfire-control-") + qEnvironmentVariable("USERNAME"));
#else
    return supportRoot() + QStringLiteral("/Sophicfire/control.sock");
#endif
}

// A socket for a Sophicfire of one's own: short (a socket file's path holds 103 bytes).
inline QString ownControlChannel(const QString& name)
{
#ifdef Q_OS_WIN
    return name;
#else
    return QStringLiteral("/tmp/") + name + QStringLiteral(".sock");
#endif
}

}  // namespace dn
