// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 39E (docs/commands/batch39_plan.md): Script Editor > JavaScript. The editor's script runs in run_code's sandboxed
// engine (code/CodeEngine.h) on the window's own model, with `dn` and the p5-style creative library: the user's own run,
// so not through the MCP channel or its permission, and not marked [AI]. One undo step ("Script: ..."); a script that
// throws is taken back whole. Up to 50000 objects and 120 seconds (run_code's limits for AI clients are lower).
#include "MainWindow.h"

#include <QApplication>
#include <QGuiApplication>

#include "Language.h"
#include "code/CodeEngine.h"
#include "ViewportWidget.h"
#include "code/CodeHost.h"
#include "core/CommandRunner.h"

namespace {

// The core host on the window's runner and player, letting the window's events through after each command line.
class EditorCodeHost : public dn::code::CoreHost {
public:
    using CoreHost::CoreHost;
    void settle() override { QApplication::processEvents(QEventLoop::ExcludeUserInputEvents | QEventLoop::ExcludeSocketNotifiers); }
    dn::code::Outcome playLine(const std::string& line) override
    {
        dn::code::Outcome o = CoreHost::playLine(line);
        settle();
        return o;
    }
    std::string renderWhy() const override { return {}; }  // dn.render: the window does them after the run
};

}  // namespace

QString MainWindow::runEditorJavaScript(const QString& text, bool& failed, int& line)
{
    failed = true;
    line = 0;
    if (!m_player) return qtr("JavaScript cannot run here (no command player).");
    if (m_codeRunning) return qtr("A script is already running.");
    if (scriptLinesPlaying()) return qtr("A macro is still playing: wait for it, or stop it.");
    if (m_runner.active()) return qtr("%1 is waiting for input: finish or cancel it first.", QString::fromStdString(m_runner.runningName()));
    EditorCodeHost host(m_doc, m_runner, *m_player);
    host.undoPrefix = "Script: ";
    dn::code::RunOptions opt;
    opt.code = text;
    opt.seconds = 120;
    opt.maxObjects = 50000;
    opt.maxPoints = 20'000'000;
    QString first = text.trimmed().section(QLatin1Char('\n'), 0, 0).simplified();
    if (first.startsWith(QStringLiteral("//"))) first = first.mid(2).trimmed();
    opt.summary = first.left(60);
    // Card THREE-JS2: the user's own script reads files (dn.readText); one an MCP client runs here goes by its permission.
    opt.readFiles = !m_controlViaMcp || mcpTier() >= 2;
    if (headless() && m_headlessSetup.filesGiven)  // 2026-12-24: as Import: only in the folders it was started with
        opt.readRefused = [this](const QString& path) { return headlessAllows(QStringLiteral("dn.readText"), path, true) ? QString() : headlessReadRefusedText(); };
    m_codeRunning = true;
    QGuiApplication::setOverrideCursor(Qt::WaitCursor);
    dn::code::RunResult res = dn::code::runCode(host, opt);
    QGuiApplication::restoreOverrideCursor();
    m_codeRunning = false;
    if (!res.render.isEmpty()) res.notes << runScriptRenderRequests(res.render);  // dn.render
    for (auto* v : m_viewports) v->update();
    failed = !res.ok;
    line = res.line;
    // Card 77G: the Script Editor's output in the interface's language (MCP's run_code reads the English one).
    return qtrShownLines(dn::code::runResultText(res));
}
