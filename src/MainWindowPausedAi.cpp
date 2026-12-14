// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card PAUSEAI: the domains paused for AI clients (core/PausedDomains.h,
// data/mcp/paused_domains.json) refused on the window's paths: a paused command started by an AI client (run_command,
// batch, send_input's typing, a command file it read, run_code, the Python of run_script, a plan), set_history_value and
// adjust_last on what such a command made, and node requests that add, change or compute a node of a paused kind. The
// user's own typing, buttons, menus, command files and node editor are not touched.

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalSocket>
#include <QProcess>

#include "ControlServer.h"
#include "MainWindow.h"
#include "NodeEditor.h"
#include "core/AdjustLast.h"
#include "core/History.h"
#include "core/PausedDomains.h"
#include "core/nodes/NodeFile.h"
#include "core/nodes/NodeGraph.h"
#include "core/nodes/NodeKinds.h"
#include "core/nodes/NodeRefs.h"

namespace {

QJsonObject refused(const std::string& why) { return {{"ok", false}, {"error", QString::fromStdString(why) + QStringLiteral(". Nothing was done.")}, {"paused", true}}; }

// A node kind as a request names it: its key, or its name ("Vehicle Package").
const dn::paused::Domain* pausedKind(const std::string& given, std::string* key)
{
    const dn::nodes::NodeKind* k = dn::nodes::findKind(given);
    if (!k)
        for (const dn::nodes::NodeKind& x : dn::nodes::nodeKinds())
            if (QString::fromStdString(x.name).compare(QString::fromStdString(given), Qt::CaseInsensitive) == 0) {
                k = &x;
                break;
            }
    const std::string kk = k ? k->key : given;
    if (key) *key = kk;
    return dn::paused::nodeKindDomain(kk);
}

// Every "kind" named anywhere in a request (op=build's nodes, a template's, a subnet's ...): the first paused one.
const dn::paused::Domain* pausedKindIn(const QJsonValue& v, std::string* key)
{
    if (v.isObject()) {
        const QJsonObject o = v.toObject();
        for (auto it = o.begin(); it != o.end(); ++it) {
            if (it.key() == u"kind" && it.value().isString())
                if (const dn::paused::Domain* d = pausedKind(it.value().toString().trimmed().toStdString(), key)) return d;
            if (const dn::paused::Domain* d = pausedKindIn(it.value(), key)) return d;
        }
    } else if (v.isArray()) {
        for (const auto& x : v.toArray())
            if (const dn::paused::Domain* d = pausedKindIn(x, key)) return d;
    }
    return nullptr;
}

// The first node of a paused kind in a graph.
const dn::nodes::Node* pausedNodeIn(const dn::nodes::Graph& g, const dn::paused::Domain** d)
{
    for (const dn::nodes::Node& n : g.nodes())
        if (const dn::paused::Domain* x = dn::paused::nodeKindDomain(n.kind)) {
            if (d) *d = x;
            return &n;
        }
    return nullptr;
}

}  // namespace

bool MainWindow::aiOrigin() const
{
    if (m_controlViaMcp || mcpPlanActive()) return true;
    if (m_aiLines && scriptLinesPlaying()) return true;
    // run_script's Python works the window through the control channel (not through MCP): while it runs, a request on the
    // channel is taken as the AI client's.
    const bool aiScript = m_mcpScript && m_mcpScript->state() != QProcess::NotRunning;
    return aiScript && m_control && m_control->current();
}

QString MainWindow::pausedForAi(const QString& command) const
{
    if (!aiOrigin()) return {};
    QString name = command;
    if (!dn::paused::commandPaused(name.toStdString()))  // a registry command by another name (an alias typed) is its own
        if (const Command* c = m_reg.commandByName(command); c) name = c->name;
    return QString::fromStdString(dn::paused::commandMessage(name.toStdString()));
}

void MainWindow::installPausedForAi()
{
    // Every command the runner starts while an AI client is working (lines it played, a command file among them, typing
    // through send_input, a node tool's run): a paused one is not started.
    m_runner.setStartGuard([this](const std::string& name) { return pausedForAi(QString::fromStdString(name)).toStdString(); });
}

std::optional<QJsonObject> MainWindow::pausedRequestRefusal(const QJsonObject& req, const QString& cmd)
{
    namespace pz = dn::paused;
    // Card FORMUSE: a paused form language named anywhere in the request (FormStyle Style=, intent style= or mix= ...).
    {
        std::string named;
        if (const pz::Domain* d = pz::formStyleNamedIn(QJsonDocument(req).toJson(QJsonDocument::Compact).toStdString(), &named))
            return refused(pz::message("The form language " + named, *d));
    }
    if (cmd == u"cloth")
        if (const pz::Domain* d = pz::toolDomain("cloth")) return refused(pz::message("The cloth tool", *d));
    if (cmd == u"vehicle_image")
        if (const pz::Domain* d = pz::referenceImageOpDomain("vehicle")) return refused(pz::message("reference_image op=vehicle", *d));
    if (auto r = pausedHistoryRefusal(req, cmd)) return r;
    if (auto r = pausedNodesRefusal(req, cmd)) return r;
    // Lines to play (run_command, a batch's and a plan's lines), or typed with no command running (send_input text=):
    // refused whole, before any line runs. Each line's first word, as typed (an alias is resolved by pausedForAi).
    if (cmd == u"run" || (cmd == u"type" && !m_runner.active()))
        for (const QString& line : req.value(QStringLiteral("text")).toString().split(QLatin1Char('\n'))) {
            QString w = line.trimmed().section(QLatin1Char(' '), 0, 0);
            while (!w.isEmpty() && (w.front() == u'-' || w.front() == u'_' || w.front() == u'!' || w.front() == u'\'')) w.remove(0, 1);
            if (w.isEmpty()) continue;
            if (const QString why = pausedForAi(w); !why.isEmpty()) return refused(why.toStdString());
        }
    return std::nullopt;
}

std::optional<QJsonObject> MainWindow::pausedHistoryRefusal(const QJsonObject& req, const QString& cmd)
{
    if (cmd == u"history_value") {
        const dn::Object* o = m_doc.find(dn::ObjectId(req.value(QStringLiteral("id")).toDouble()));
        const dn::HistoryRecord* r = o ? dn::historyOf(*o) : nullptr;
        if (r && dn::paused::commandPaused(r->command))
            return refused("set_history_value: object " + std::to_string(o->id) + " was made by " + dn::paused::commandMessage(r->command));
        return std::nullopt;
    }
    if (cmd == u"adjust_last") {
        if (!m_adjustLast) return std::nullopt;
        const dn::RunRecord* r = m_adjustLast->current();
        if (r && dn::paused::commandPaused(r->name)) return refused("adjust_last: the last step is " + dn::paused::commandMessage(r->name));
    }
    return std::nullopt;
}

std::optional<QJsonObject> MainWindow::pausedNodesRefusal(const QJsonObject& req, const QString& cmd)
{
    namespace pz = dn::paused;
    std::string key;
    if (cmd == u"describe_node") {
        if (const pz::Domain* d = pausedKind(req.value(QStringLiteral("kind")).toString().trimmed().toStdString(), &key))
            return refused(pz::message("The node kind " + key, *d));
        return std::nullopt;
    }
    if (cmd != u"nodes") return std::nullopt;
    const QString op = req.value(QStringLiteral("op")).toString(QStringLiteral("open"));
    // Adding one, or a graph that holds one (op=build, template, subnet ...; pasted text; a file).
    if (const pz::Domain* d = pausedKindIn(req, &key)) return refused(pz::message("The node kind " + key, *d));
    if (op == u"paste" || op == u"load") {
        std::string text;
        if (op == u"paste") {
            text = req.value(QStringLiteral("text")).toString().toStdString();
        } else {
            QFile f(req.value(QStringLiteral("path")).toString().trimmed());
            if (f.open(QIODevice::ReadOnly)) text = f.readAll().toStdString();
        }
        dn::nodes::Graph probe;
        const pz::Domain* d = nullptr;
        if (!text.empty() && dn::nodes::readGraph(text, probe, nullptr))
            if (const dn::nodes::Node* n = pausedNodeIn(probe, &d)) return refused(pz::message("The node graph's " + n->kind + " node", *d));
        return std::nullopt;
    }
    // The graph there already: a node of a paused kind in it is neither changed nor computed for the AI client. Reading
    // the graph, taking nodes away, selecting, moving and closing still work.
    static const QStringList harmless = {QStringLiteral("state"),   QStringLiteral("kinds"),   QStringLiteral("templates"), QStringLiteral("find"),
                                         QStringLiteral("explain"), QStringLiteral("tip"),     QStringLiteral("examples"),  QStringLiteral("problems"),
                                         QStringLiteral("remove"),  QStringLiteral("select"),  QStringLiteral("move"),      QStringLiteral("close"),
                                         QStringLiteral("stop"),    QStringLiteral("cancel"),  QStringLiteral("undo"),      QStringLiteral("redo"),
                                         QStringLiteral("group"),   QStringLiteral("rename"),  QStringLiteral("open"),      QStringLiteral("save"),
                                         QStringLiteral("progress"), QStringLiteral("profile")};
    if (harmless.contains(op)) return std::nullopt;
    NodeEditorWindow* ed = nodeEditor(false);
    if (!ed) return std::nullopt;
    const dn::nodes::Graph& g = ed->graph();
    // A node named by the request (id, from, to, node).
    for (const char* f : {"id", "from", "to", "node"}) {
        const QJsonValue v = req.value(QLatin1String(f));
        if (v.isUndefined() || v.isNull() || v.isObject() || v.isArray()) continue;
        const std::string ref = v.isString() ? v.toString().toStdString() : std::to_string(v.toVariant().toULongLong());
        if (const dn::nodes::Node* n = g.node(dn::nodes::resolveNodeRef(g, ref, nullptr)))
            if (const pz::Domain* d = pz::nodeKindDomain(n->kind))
                return refused(pz::message("Node " + std::to_string(n->id) + " (" + n->kind + ")", *d));
    }
    // Anything else computes the graph (a value set, a wire, a bake, the outputs read): not with such a node in it.
    const pz::Domain* d = nullptr;
    if (const dn::nodes::Node* n = pausedNodeIn(g, &d))
        return refused("nodes op=" + op.toStdString() + ": the graph is not computed for AI clients while it has " +
                       pz::message("node " + std::to_string(n->id) + " (" + n->kind + "), which", *d));
    return std::nullopt;
}
