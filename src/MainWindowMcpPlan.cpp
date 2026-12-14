// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Batch 31A (docs/commands/ai_native_plan_check.md): MCP's plan tool, the window's side. The MCP bridge runs the plan's
// calls one by one through the channel, as the single tools do; around them it asks here:
//   plan {action: "begin", mode: "dry_run" | "run", steps, summary}
//        a copy of the whole document is kept (objects, ids, layers, selection, undo and redo), with the command
//        history's text and the node graph. A preview (dry_run) also stops the window drawing until it ends.
//   plan {action: "end", keep, note}
//        run and keep: the undo steps the calls made become one, "[AI] plan: …" (one undo takes the whole plan back);
//        otherwise (a preview, or a run that failed) the copy is put back: the model, its undo history and the node graph
//        as they were. After a preview the history's lines are put back too, with one line "[AI] previewed N steps".
// The client going away in the middle ends the plan as not kept.
// Batch 33B (docs/commands/ai_native_intents.md): MCP's intent tool runs its steps inside a plan too, begun with a
// "label" ("intent drop"): the undo step and the history's lines say that instead of "plan", and `end` may give the
// number of steps and the summary (known only once the intent has run).
// Card 37D (docs/commands/batch37_plan.md): an intent called from a plan (its own begin with a label, while the plan
// runs) is nested in it: its begin keeps a copy for itself only, its end with keep leaves the undo steps to the plan's
// one, without keep puts that copy back (the plan then fails and takes everything back anyway).
// While a preview runs, a step that needs the user (a file command, a script, saving or loading a node graph: Full
// permission and asked each time) is not run and answered "needs the user: …" (mcpPlanNeedsUser); in a run it is asked
// as usual. The answers are English, for the AI client (as the channel's other answers).
#include "MainWindow.h"

#include <QJsonObject>
#include <QLocalSocket>
#include <QPlainTextEdit>
#include <QScrollBar>

#include "CommandHistoryWindow.h"
#include "ControlServer.h"
#include "NodeEditor.h"
#include "core/ActionLog.h"
#include "ViewportWidget.h"

struct MainWindow::McpPlan {
    struct Nested {  // card 37D: an intent run inside the plan
        QString label;
        dn::Document copy;
    };
    std::vector<Nested> nested;
    bool dry = false;
    int steps = 0;
    QString summary;
    QString label;  // batch 33B: "intent drop" ...; empty: "plan"
    size_t undoMark = 0;
    dn::Document copy;
    QString historyText;
    qsizetype historyLines = 0;
    QPointer<QLocalSocket> client;
    dn::ActionRecorder::Mark actions;  // card CAGE2 (4): the actions' lines when the plan began
};

namespace {
QJsonObject planFail(const QString& why) { return {{"ok", false}, {"error", why}}; }
}  // namespace

MainWindow::McpPlanHolder::McpPlanHolder() = default;
MainWindow::McpPlanHolder::~McpPlanHolder() = default;

bool MainWindow::mcpPlanActive() const { return bool(m_mcpPlan.p); }

std::optional<QJsonObject> MainWindow::mcpPlanNeedsUser(const QJsonObject& req, const QString& cmd) const
{
    if (!m_mcpPlan.p || !m_mcpPlan.p->dry) return std::nullopt;
    QString what;
    if (cmd == u"run" || (cmd == u"type" && !m_runner.active())) {
        const QStringList lines = cmd == u"run" ? req.value(QStringLiteral("text")).toString().split(QLatin1Char('\n'))
                                                : QStringList{req.value(QStringLiteral("text")).toString()};
        for (const QString& line : lines)
            if (isFileCommand(line)) {
                what = QStringLiteral("%1 works with files (Full permission; Sophicfire asks the user before ones that write files)").arg(line.trimmed().section(u' ', 0, 0));
                break;
            }
    } else if (cmd == u"script" && req.value(QStringLiteral("action")).toString() == u"run") {
        what = QStringLiteral("run_script runs Python (Full permission, and Sophicfire asks the user each time)");
    } else if (cmd == u"nodes") {
        const QString op = req.value(QStringLiteral("op")).toString();
        if (op == u"save" || op == u"load" || op == u"script")
            what = QStringLiteral("nodes op=%1 needs Full permission, and Sophicfire asks the user each time").arg(op);
    }
    if (what.isEmpty()) return std::nullopt;
    return QJsonObject{{"ok", false}, {"needs_user", true},
                       {"error", QStringLiteral("needs the user: %1. Not previewed; with mode=run Sophicfire asks the user at this step.").arg(what)}};
}

void MainWindow::mcpPlanFinish(bool keep, const QString& note)
{
    if (!m_mcpPlan.p) return;
    std::unique_ptr<McpPlan> plan = std::move(m_mcpPlan.p);
    const QString what = plan->summary.isEmpty() ? QString() : QStringLiteral(" (%1)").arg(plan->summary);
    const QString kind = plan->label.isEmpty() ? QStringLiteral("plan") : plan->label;  // batch 33B
    if (keep && !plan->dry) {
        // One undo step for the whole plan; its name is what Undo says when it takes it back. Card CAGE2 (4): the steps'
        // last changes looked at first, then the merge is not a change of its own (no note of the plan's name).
        if (m_actions) m_actions->flush();
        m_doc.mergeUndoSince(plan->undoMark, QStringLiteral("[AI] %1: %2").arg(kind, plan->summary).toStdString());
        if (m_actions) m_actions->resync();
        say(QStringLiteral("[AI] %1: %2 steps done as one undo step%3").arg(kind).arg(plan->steps).arg(what));  // i18n: as is (the channel's own lines are English)
    } else {
        const std::string graphNow = m_doc.nodeGraph();
        m_doc.restoreFrom(plan->copy);
        // The node graph has its own editor and undo: shown again as it was when the calls changed it.
        if (m_nodeEditor && graphNow != m_doc.nodeGraph()) m_nodeEditor->loadDocumentGraph(m_doc.nodeGraph());
        // Card CAGE2 (4): what was previewed or taken back leaves the actions too (a dry run then the run: once).
        if (m_actions && m_actions->takeBack(plan->actions) > 0) actionsWindowMade();
        if (plan->dry) {
            // The preview's own lines go; one line says it was there.
            m_history->setPlainText(plan->historyText);
            m_history->verticalScrollBar()->setValue(m_history->verticalScrollBar()->maximum());
            if (m_historyLines.size() > plan->historyLines) m_historyLines.resize(plan->historyLines);
            if (m_historyWindow) m_historyWindow->setLines(m_historyLines);
            say(QStringLiteral("[AI] previewed %1 steps%2: the model is as it was").arg(plan->steps).arg(plan->label.isEmpty() ? what : QStringLiteral(" (%1)").arg(plan->label)));  // i18n: as is
        } else {
            say(QStringLiteral("[AI] %1: %2; all %3 steps taken back%4").arg(kind, note.isEmpty() ? QStringLiteral("stopped") : note).arg(plan->steps).arg(what));  // i18n: as is
        }
    }
    if (plan->dry) setUpdatesEnabled(true);
    for (auto* v : m_viewports) v->update();
}

QJsonObject MainWindow::mcpPlanRequest(const QJsonObject& req)
{
    const QString action = req.value(QStringLiteral("action")).toString();
    if (action == u"begin") {
        if (m_mcpPlan.p && !req.value(QStringLiteral("label")).toString().isEmpty() && m_mcpPlan.p->nested.size() < 8) {
            // Card 37D: an intent inside the plan; the plan's mode holds (a preview stays a preview).
            m_mcpPlan.p->nested.push_back({req.value(QStringLiteral("label")).toString().simplified().left(60), m_doc});
            if (!m_mcpPlan.p->dry) say(QStringLiteral("[AI] %1 (part of the plan)").arg(m_mcpPlan.p->nested.back().label));  // i18n: as is
            return {{"ok", true}, {"mode", m_mcpPlan.p->dry ? "dry_run" : "run"}, {"nested", true}};
        }
        if (m_mcpPlan.p) return planFail(QStringLiteral("A plan is already running (one at a time)."));
        if (m_runner.active())
            return planFail(QStringLiteral("%1 is still waiting for input: finish it or send_input key=Escape before a plan.")
                                .arg(QString::fromStdString(m_runner.runningName())));
        if (scriptLinesPlaying()) return planFail(QStringLiteral("Commands are still being played: wait for them before a plan."));
        auto plan = std::make_unique<McpPlan>();
        plan->dry = req.value(QStringLiteral("mode")).toString() != u"run";
        plan->steps = req.value(QStringLiteral("steps")).toInt();
        plan->summary = req.value(QStringLiteral("summary")).toString().simplified().left(160);
        plan->label = req.value(QStringLiteral("label")).toString().simplified().left(60);
        plan->undoMark = m_doc.undoCount();
        plan->copy = m_doc;
        plan->historyText = m_history->toPlainText();
        plan->historyLines = m_historyLines.size();
        plan->client = m_control ? m_control->current() : nullptr;
        if (m_actions) {
            m_actions->flush();  // what came before the plan is its own
            plan->actions = m_actions->mark();
        }
        if (plan->client)
            connect(plan->client, &QLocalSocket::disconnected, this, [this, client = plan->client.data()] {
                if (m_mcpPlan.p && m_mcpPlan.p->client == client) mcpPlanFinish(false, QStringLiteral("the AI client went away"));
            });
        const bool dry = plan->dry;
        m_mcpPlan.p = std::move(plan);
        if (dry) {
            // Nothing of the preview is drawn; the window shows the model as it was the whole time.
            setUpdatesEnabled(false);
        } else if (!m_mcpPlan.p->label.isEmpty()) {
            say(QStringLiteral("[AI] %1: its steps follow, as one undo step").arg(m_mcpPlan.p->label));  // i18n: as is (batch 33B)
        } else {
            say(QStringLiteral("[AI] plan: %1 steps, as one undo step (%2)").arg(m_mcpPlan.p->steps).arg(m_mcpPlan.p->summary));  // i18n: as is
        }
        return {{"ok", true}, {"mode", dry ? "dry_run" : "run"}};
    }
    if (action == u"end") {
        if (!m_mcpPlan.p) return planFail(QStringLiteral("No plan is running."));
        if (!m_mcpPlan.p->nested.empty()) {  // card 37D: an intent inside the plan ends
            McpPlan::Nested n = std::move(m_mcpPlan.p->nested.back());
            m_mcpPlan.p->nested.pop_back();
            const bool keep = req.value(QStringLiteral("keep")).toBool();
            if (!keep) {
                const std::string graphNow = m_doc.nodeGraph();
                m_doc.restoreFrom(n.copy);
                if (m_nodeEditor && graphNow != m_doc.nodeGraph()) m_nodeEditor->loadDocumentGraph(m_doc.nodeGraph());
                for (auto* v : m_viewports) v->update();
            }
            return {{"ok", true}, {"kept", keep && !m_mcpPlan.p->dry}, {"nested", true},
                    {"undo", QStringLiteral("part of the plan's one undo step")}};
        }
        const bool dry = m_mcpPlan.p->dry;
        const bool keep = req.value(QStringLiteral("keep")).toBool();
        QString note = req.value(QStringLiteral("note")).toString().simplified().left(200);
        while (note.endsWith(QLatin1Char('.'))) note.chop(1);
        // Batch 33B: an intent tells its steps and summary at the end.
        if (req.value(QStringLiteral("steps")).isDouble()) m_mcpPlan.p->steps = req.value(QStringLiteral("steps")).toInt();
        if (req.contains(QStringLiteral("summary"))) m_mcpPlan.p->summary = req.value(QStringLiteral("summary")).toString().simplified().left(160);
        mcpPlanFinish(keep, note);
        return {{"ok", true}, {"kept", keep && !dry}, {"undo", QString::fromStdString(m_doc.undoName())}};
    }
    return planFail(QStringLiteral("plan: action begin or end."));
}
