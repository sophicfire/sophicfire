// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "SkpWorker.h"

#include <QCoreApplication>
#include <QProcess>

#include "core/Skp.h"

namespace dn::skp {

void install()
{
    dn::setSkpWorker([](const std::vector<std::string>& args, std::string& why) {
        constexpr int kMinutes = 15;  // a 450 MB file takes about one
        QStringList list{QStringLiteral("--skp-worker")};
        for (const auto& a : args) list << QString::fromStdString(a);
        QProcess p;
        p.setProgram(QCoreApplication::applicationFilePath());
        p.setArguments(list);
        p.setStandardOutputFile(QProcess::nullDevice());
        p.setStandardErrorFile(QProcess::nullDevice());
        p.start();
        if (!p.waitForStarted(10000)) {
            why = "its reader could not be started: " + p.errorString().toStdString() + ".";
            return false;
        }
        if (!p.waitForFinished(kMinutes * 60000)) {
            p.kill();
            p.waitForFinished(3000);
            why = "it took longer than " + std::to_string(kMinutes) + " minutes and was stopped.";
            return false;
        }
        if (p.exitStatus() == QProcess::CrashExit) {
            why = "the file could not be worked through: it may be damaged, or need more memory than there is. The open model is not affected.";
            return false;
        }
        if (p.exitCode() != 0) {
            why = "the reader stopped (code " + std::to_string(p.exitCode()) + ").";
            return false;
        }
        return true;
    });
}

}  // namespace dn::skp
