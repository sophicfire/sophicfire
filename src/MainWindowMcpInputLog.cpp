// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 36B (docs/commands/batch36_gaps.md): every input an AI client sends through the control channel, logged as it
// reaches the running command, so a problem nobody could make happen again (a second Rotate Copy=Yes turning by the
// sum of the angles; BooleanDifference needing a second Enter after send_input object) is caught the next time it
// happens. The file is mcp_input.log in the settings folder (DNURBS_SETTINGS_DIR, else the application's data folder),
// kept to about 2 MB (the older half moved to mcp_input.log.1).
//
// Each request:   > key {"key":"Enter"} | running BooleanDifference, prompt "Select objects to subtract ...", 2 selected
// what reaches the command while it is answered (CommandRunner's input observer):
//                 = BooleanDifference <- Enter        (or "dropped, X busy: Enter", "no command running: Enter")
// and its outcome: < ok | running (none), prompt "Command:", 1 selected (12 ms)
// Inputs reaching a command outside a request (played lines, the user's own) are logged with "~" while AI control is on.

#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QStandardPaths>

#include "MainWindow.h"

namespace {

QString inputLogPath()
{
    const QString own = qEnvironmentVariable("DNURBS_SETTINGS_DIR");
    const QString base = !own.isEmpty() ? own : QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    return QDir(base).filePath(QStringLiteral("mcp_input.log"));
}

int g_inRequest = 0;  // control requests being answered (one may run inside another's processEvents)

}  // namespace

void MainWindow::mcpInputLog(const QString& line)
{
    const QString path = inputLogPath();
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile f(path);
    if (f.size() > 2 * 1024 * 1024) {
        QFile::remove(path + QStringLiteral(".1"));
        QFile::rename(path, path + QStringLiteral(".1"));
    }
    if (!f.open(QIODevice::Append | QIODevice::Text)) return;
    f.write((QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd hh:mm:ss.zzz ")) + line + QLatin1Char('\n')).toUtf8());
}

void MainWindow::mcpInputObserved(const std::string& what)
{
    if (!m_control) return;  // AI control off: nothing logged
    mcpInputLog((g_inRequest ? QStringLiteral("  = ") : QStringLiteral("  ~ ")) + QString::fromStdString(what));
}

QJsonObject MainWindow::handleControlLogged(const QJsonObject& req)
{
    const QString cmd = req.value(QStringLiteral("cmd")).toString();
    // The requests that reach a command or the selection a command works on.
    static const QStringList logged = {QStringLiteral("type"),  QStringLiteral("key"),       QStringLiteral("give_object"), QStringLiteral("part"),
                                       QStringLiteral("parts"), QStringLiteral("push_face"), QStringLiteral("run"),         QStringLiteral("select"),
                                       QStringLiteral("menu"),  QStringLiteral("press"),     QStringLiteral("click"),       QStringLiteral("subd")};
    const bool log = logged.contains(cmd) || (cmd == u"view" && req.value(QStringLiteral("action")).toString(QStringLiteral("click")) == u"click");
    if (!log) return handleControl(req);
    auto state = [&] {
        return QStringLiteral("running %1, prompt \"%2\", %3 selected")
            .arg(m_runner.active() ? QString::fromStdString(m_runner.runningName()) : QStringLiteral("(none)"),
                 QString::fromStdString(m_runner.promptLine()))
            .arg(m_doc.selected().size());
    };
    QJsonObject args = req;
    args.remove(QStringLiteral("cmd"));
    args.remove(QStringLiteral("via"));
    mcpInputLog(QStringLiteral("> %1 %2 | %3%4")
                    .arg(cmd, QString::fromUtf8(QJsonDocument(args).toJson(QJsonDocument::Compact)), state(),
                         req.value(QStringLiteral("via")).toString() == u"mcp" ? QString() : QStringLiteral(" (not MCP)")));
    QElapsedTimer t;
    t.start();
    ++g_inRequest;
    const QJsonObject r = handleControl(req);
    --g_inRequest;
    QString outcome = r.value(QStringLiteral("ok")).toBool() ? QStringLiteral("ok") : QStringLiteral("error: ") + r.value(QStringLiteral("error")).toString();
    for (const char* k : {"nothing", "note", "waiting_for_user"})
        if (r.contains(QLatin1String(k))) outcome += QStringLiteral(" (%1: %2)").arg(QLatin1String(k), r.value(QLatin1String(k)).toString());
    mcpInputLog(QStringLiteral("< %1 | %2 (%3 ms)").arg(outcome, state()).arg(t.elapsed()));
    return r;
}
