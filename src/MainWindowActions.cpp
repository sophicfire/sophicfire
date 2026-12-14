// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 71D (docs/commands/batch71_blender_unreal.md, "71D 操作即命令"): every action the user takes as a command line.
// The recording is core/ActionLog (tested there); this file wires it to the window: the runner's tap, the gumball, the
// changes the panels make (looked at after each change of the document), the node editor's values (NodeSet), the
// window's own commands (views, panels, files), the CommandHistory window's "All actions" page and its Save as Macro /
// Save as Python, and the control channel's history kind=actions (MCP get_history kind=actions).

#include "MainWindow.h"
#include "Language.h"

#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <set>
#include <sstream>
#include <QInputDialog>
#include <QJsonArray>
#include <QTimer>

#include "CommandHistoryWindow.h"
#include "NodeEditor.h"
#include "ViewsWindowsPanels.h"
#include "core/ActionLog.h"
#include "core/Command.h"
#include "core/ToolsFiles.h"
#include "core/nodes/NodeValue.h"

namespace {

CommandHistoryWindow::ActionRow rowOf(const dn::ActionLine& l) { return {QString::fromStdString(l.macroLine()), l.byAi}; }

// The window commands not recorded as lines: they would ask for files when run again (the file opened is recorded by
// itself), or are the recorder's own.
bool notRecorded(const QString& name)
{
    static const QStringList names = {QStringLiteral("ReadCommandFile"), QStringLiteral("NodeSet"),  QStringLiteral("Open"),
                                      QStringLiteral("New"),             QStringLiteral("Save"),     QStringLiteral("SaveAs"),
                                      QStringLiteral("SaveSmall"),       QStringLiteral("Exit"),     QStringLiteral("Close"),
                                      QStringLiteral("Incrementalsave"), QStringLiteral("SaveAsTemplate"), QStringLiteral("CommandHistory")};
    for (const QString& n : names)
        if (name.compare(n, Qt::CaseInsensitive) == 0) return true;
    return false;
}

// A node's own value as NodeSet types it: each item as the node editor writes it, ';' between items.
std::string valueText(const dn::nodes::Data& d)
{
    std::string s;
    for (size_t i = 0; i < d.size(); ++i) s += (i ? ";" : "") + dn::nodes::toText(d[i]);
    return s;
}

}  // namespace

void MainWindow::installActionLog()
{
    m_actions = std::make_unique<dn::ActionRecorder>(m_doc);
    // An AI client's: while its MCP request (or plan) is answered. A command keeps what it was when it started.
    m_actions->setByAi([this] { return m_controlViaMcp || mcpPlanActive(); });
    m_actions->setOnLine([this](const dn::ActionLine& l) {
        if (m_historyWindow) m_historyWindow->appendAction(rowOf(l));
    });
    dn::CommandRunner::ActionTap tap;
    tap.started = [this](const std::string& name, const std::string& args, const std::vector<std::pair<std::string, std::string>>& held) {
        m_runByAi = aiOrigin();  // card 77K: the command's changes are its starter's
        if (m_actions) m_actions->commandStarted(name, args, held);
    };
    tap.input = [this](const dn::Input& in, const dn::Prompt& p) {
        if (m_actions) m_actions->commandInput(in, p);
    };
    tap.ended = [this](const std::string& name, bool finished) {
        if (m_actions) m_actions->commandEnded(name, finished);
        m_doc.noteOutsideChanges();  // card 77K: guides, BalloonLab, named items ... changed by it count as a revision
    };
    m_runner.setActionTap(std::move(tap));
}

void MainWindow::actionsDocChanged()
{
    // Looked at once the change is complete (a panel's edit closes its undo step after the first notice).
    if (!m_actions || m_actionsFlushQueued || m_loading) return;
    m_actionsFlushQueued = true;
    QTimer::singleShot(0, this, [this] {
        m_actionsFlushQueued = false;
        if (m_actions && !m_loading) m_actions->flush();
    });
}

void MainWindow::actionsFileOpened(const QString& path)
{
    if (!m_actions) return;
    m_actions->resync();
    m_actions->windowCommand("-Open " + dn::actionTextWord(path.toStdString()));
    m_actions->resync();
    m_nodeValuesSeen.clear();
    m_nodeLinksSeen.clear();
    if (m_nodeEditor) actionsNodeLook(false, QString());
}

void MainWindow::actionsWindowMade()
{
    if (!m_historyWindow || !m_actions) return;
    std::vector<CommandHistoryWindow::ActionRow> rows;
    for (const dn::ActionLine& l : m_actions->lines()) rows.push_back(rowOf(l));
    m_historyWindow->setActions(rows);
    m_historyWindow->setActionsSaveHandler([this](const QStringList& lines, bool python) { actionsSave(lines, python, QString()); });
}

// A button, a menu item or a typed line the window carries out itself (a view, a panel ...): recorded as its line when
// no runner command was started by it (the runner records those, with their inputs). Only the outermost counts (a typed
// line that runs a menu's action is one action).
MainWindow::ActionsWindowLine::ActionsWindowLine(MainWindow* w, QString line, bool asNote) : m_w(w), m_line(std::move(line)), m_asNote(asNote)
{
    m_outer = m_w->m_actionsWindowDepth++ == 0 && m_w->m_actions && !m_w->m_runner.active() && !m_line.isEmpty();
    m_runs = m_w->m_runner.runCount();
}

MainWindow::ActionsWindowLine::~ActionsWindowLine()
{
    --m_w->m_actionsWindowDepth;
    if (!m_outer || !m_w->m_actions || m_w->m_runner.runCount() != m_runs) return;
    const QString name = m_line.section(u' ', 0, 0);
    if (notRecorded(name) || !m_w->m_reg.commandByName(name)) return;
    // A button's or menu item's own option (Zoom's "Zoom Extents All") is not a line the command line takes: a note.
    if (m_asNote) m_w->m_actions->note(m_line.simplified().toStdString() + " (a button or menu item of the window; no command line form)", "menu");
    else m_w->m_actions->windowCommand(m_line.simplified().toStdString());
}

bool MainWindow::actionsGumball(const ON_Plane& frame, const ON_Xform& xf, bool copy, bool extrude)
{
    if (!m_actions) return false;
    m_actions->beginExplicit();
    if (extrude) {
        ON_3dPoint to = frame.origin;
        to.Transform(xf);
        m_actions->note("a gumball extrusion by " + dn::actionPointWord(ON_3dPoint(to - frame.origin)) +
                            " (no command form yet: ExtrudeCrv or ExtrudeSrf with Direction= is the nearest)",
                        "gumball");
    } else if (!m_doc.selectedPoints().empty()) {
        m_actions->note("control points moved with the gumball (picked points have no command form yet)", "gumball");
    } else {
        m_actions->gumball(frame, xf, copy);
    }
    return true;
}

void MainWindow::actionsGumballDone()
{
    if (m_actions) m_actions->endExplicit();
}

// ---- the node editor

void MainWindow::actionsNodeLook(bool record, const QString& step)
{
    if (!m_nodeEditor) return;
    const dn::nodes::Graph& g = m_nodeEditor->rootGraph();
    std::map<std::uint64_t, std::pair<std::string, std::map<std::string, std::string>>> now;
    for (const dn::nodes::Node& n : g.nodes()) {
        auto& e = now[n.id];
        e.first = n.kind;
        for (const auto& [port, data] : n.values) e.second[port] = valueText(data);
    }
    if (record && m_actions) {
        std::vector<std::string> lines;
        bool other = false;
        if (&m_nodeEditor->graph() != &m_nodeEditor->rootGraph()) other = true;  // inside a subnet: no NodeSet there yet
        // Card 77J (71D): links taken away, nodes removed, nodes added (kind, place, id), their values, links made, in that
        // order, so the lines run again on a fresh graph.
        std::set<std::uint64_t> gone, added;
        for (const auto& [id, e] : m_nodeValuesSeen)
            if (!now.count(id) || now.at(id).first != e.first) gone.insert(id);
        for (const auto& [id, e] : now)
            if (!m_nodeValuesSeen.count(id) || m_nodeValuesSeen.at(id).first != e.first) added.insert(id);
        auto linkWords = [](const dn::nodes::Link& l) {
            return std::to_string(l.from) + " " + dn::actionTextWord(l.out) + " " + std::to_string(l.to) + " " + dn::actionTextWord(l.in);
        };
        std::set<std::string> nowLinks;
        for (const dn::nodes::Link& l : g.links()) nowLinks.insert(linkWords(l));
        for (const std::string& l : m_nodeLinksSeen) {
            if (nowLinks.count(l)) continue;
            // "from out to in": the ids are the first and third words.
            std::istringstream words(l);
            std::uint64_t from = 0, to = 0;
            std::string out;
            words >> from >> out >> to;
            if (!gone.count(from) && !gone.count(to)) lines.push_back("NodeSet Unlink " + l);
        }
        for (std::uint64_t id : gone) lines.push_back("NodeSet Remove " + std::to_string(id));
        for (std::uint64_t id : added)
            if (const dn::nodes::Node* n = g.node(id)) {
                char at[64];
                std::snprintf(at, sizeof at, "%.6g,%.6g", n->x, n->y);
                lines.push_back("NodeSet Add " + dn::actionTextWord(n->kind) + " " + at + " Id=" + std::to_string(id));
                if (!n->props.empty()) other = true;  // its own settings (a name, a list's items) have no line yet
            }
        for (const auto& [id, e] : now) {
            const auto was = m_nodeValuesSeen.find(id);
            const bool isNew = added.count(id) != 0;
            for (const auto& [port, text] : e.second) {
                if (!isNew) {
                    const auto it = was->second.second.find(port);
                    if (it != was->second.second.end() && it->second == text) continue;
                }
                lines.push_back("NodeSet " + std::to_string(id) + " " + dn::actionTextWord(port) + " " + dn::actionTextWord(text));
            }
            if (!isNew)
                for (const auto& [port, text] : was->second.second)
                    if (!e.second.count(port)) other = true;  // reset to its default
        }
        for (const dn::nodes::Link& l : g.links())
            if (std::find(m_nodeLinksSeen.begin(), m_nodeLinksSeen.end(), linkWords(l)) == m_nodeLinksSeen.end()) lines.push_back("NodeSet Link " + linkWords(l));
        for (const std::string& l : lines) m_actions->add(l, "nodes");
        if (lines.empty()) m_actions->note("node editor: " + step.toStdString() + " (no command form yet)", "nodes");
        else if (other) m_actions->note("node editor: " + step.toStdString() + " also changed more than values (no command form for that yet)", "nodes");
    }
    m_nodeValuesSeen = std::move(now);
    m_nodeLinksSeen.clear();
    for (const dn::nodes::Link& l : g.links())
        m_nodeLinksSeen.push_back(std::to_string(l.from) + " " + dn::actionTextWord(l.out) + " " + std::to_string(l.to) + " " + dn::actionTextWord(l.in));
}

void MainWindow::actionsNodeEdit(const QString& step)
{
    if (step.isEmpty()) return;  // a slider still being dragged
    actionsNodeLook(true, step);
}

// NodeSet <node> <input> <value>: a node's own value, as the node editor's inspector (and MCP's nodes op=set) sets it.
bool MainWindow::runActionsCommand(const QString& name, const QString& rest)
{
    if (name.compare(QStringLiteral("NodeSet"), Qt::CaseInsensitive) != 0) return false;
    const std::vector<std::string> words = dn::macroWords(rest.toStdString());
    {  // card 77J: NodeSet Add / Link / Unlink / Remove
        QString why;
        const int r = runNodeSetEdit(words, &why);
        if (r == 0) {
            say(QStringLiteral("NodeSet: ") + why);
            if (m_player && m_player->playing()) m_player->refuseLine(("NodeSet: " + why).toStdString());
        }
        if (r >= 0) return true;
    }
    if (words.size() < 3) {
        say(qtr("NodeSet takes a node's id, an input's name and its value: NodeSet 3 Radius 5"));
        if (m_player && m_player->playing()) m_player->refuseLine("NodeSet takes a node's id, an input's name and its value (NodeSet 3 Radius 5)");
        return true;
    }
    std::string value;
    for (size_t i = 2; i < words.size(); ++i) value += (i > 2 ? " " : "") + words[i];
    QString why;
    if (!runNodeSet(QString::fromStdString(words[0]), QString::fromStdString(words[1]), QString::fromStdString(value), &why)) {
        say(QStringLiteral("NodeSet: ") + why);
        if (m_player && m_player->playing()) m_player->refuseLine(("NodeSet: " + why).toStdString());
    }
    return true;
}

// ---- saving lines

bool MainWindow::actionsSave(const QStringList& macroLines, bool python, QString path)
{
    std::vector<dn::ActionLine> lines;
    for (const QString& l : macroLines) {
        dn::ActionLine a;
        if (l.startsWith(QStringLiteral("# note: "))) {
            a.note = true;
            a.text = l.mid(8).toStdString();
        } else a.text = l.toStdString();
        lines.push_back(std::move(a));
    }
    const QString text = QString::fromStdString(python ? dn::actionsPythonText(lines) : dn::actionsMacroText(lines));
    if (path.isEmpty()) {
        const QString folder = python ? scriptsFolder() : QFileInfo(m_path).path();
        QDir().mkpath(folder);
        path = QFileDialog::getSaveFileName(this, python ? qtr("Save as Python") : qtr("Save as Macro"),
                                            QDir(folder).filePath(python ? QStringLiteral("actions.py") : QStringLiteral("actions.txt")),  // i18n: not shown
                                            python ? qtr("Python (*.py)") : qtr("Command files (*.txt)"));
        if (path.isEmpty()) return false;
    }
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text)) {
        say(qtr("Could not write %1", path));
        return false;
    }
    f.write(text.toUtf8());
    f.close();
    if (!python && m_macrosPanel) m_macrosPanel->save(QFileInfo(path).completeBaseName(), text);  // also in the Macros panel
    say(python ? qtr("Saved %1 lines as a Python script: %2 (Script Editor opens and runs it)").arg(macroLines.size()).arg(path)
               : qtr("Saved %1 lines as a macro: %2 (ReadCommandFile runs it; it is in the Macros panel too)").arg(macroLines.size()).arg(path));
    return true;
}

// ---- the control channel: history kind=actions

QJsonObject MainWindow::actionsHistory(const QJsonObject& req)
{
    if (!m_actions) return {{"ok", false}, {"error", QStringLiteral("No action log.")}};
    m_actions->flush();
    const int n = std::max(1, req.value(QStringLiteral("lines")).toInt(30));
    const std::vector<dn::ActionLine> last = m_actions->lastLines(size_t(n));
    QJsonArray lines;
    for (const dn::ActionLine& l : last) lines.append(QString::fromStdString(l.shown()));
    QJsonObject out{{"ok", true}, {"lines", lines}, {"total", qint64(m_actions->total())}, {"prompt", QString::fromStdString(m_runner.promptLine())}};
    const QString format = req.value(QStringLiteral("format")).toString();
    if (format == u"macro") out["text"] = QString::fromStdString(dn::actionsMacroText(last));
    else if (format == u"python") out["text"] = QString::fromStdString(dn::actionsPythonText(last));
    if (m_runner.active()) out["running"] = QString::fromStdString(m_runner.runningName());
    return out;
}
