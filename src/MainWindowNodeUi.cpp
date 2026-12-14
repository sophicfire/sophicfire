// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 72A (docs/commands/batch72_node_ecosystem.md, "72A 用节点图做界面"): a node graph's own window in the main window.
//   - NodeUI [path]: the window of a .dnnodes file, or (no path) of the node editor's graph (the document's).
//   - ToolPanel <tool>: a node tool's panel (card 71F); a tool whose graph has a window opens it from its menu item and
//     toolbar button too, and its "Add to model" runs the tool's command with the panel's values.
//   - The node editor's toolbar: Window... (the editor's graph).
//   - MCP: nodes op=ui reads and edits the layout of the node editor's graph (or a tool's, tool=), opens the window and
//     works its controls; the control channel's node_ui does the same and grabs the window (tests and pictures).
#include <QCoreApplication>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTimer>

#include "Language.h"
#include "MainWindow.h"
#include "NodeEditor.h"
#include "NodeUiWindow.h"
#include "core/NodeTools.h"
#include "core/NodeUi.h"
#include "core/nodes/Bake.h"
#include "core/nodes/ModelRefs.h"
#include "core/nodes/NodeFile.h"

namespace ui = dn::nodeui;
namespace nt = dn::nodetools;

namespace {

QJsonObject fail(const QString& why) { return {{"ok", false}, {"error", why}}; }  // i18n: as is (for the AI client)
QString q(const std::string& s) { return QString::fromStdString(s); }

QJsonValue fromJson(const dn::json::Value& v)
{
    const QJsonDocument d = QJsonDocument::fromJson(QByteArray::fromStdString(dn::json::write(v)));
    if (d.isObject()) return d.object();
    if (d.isArray()) return d.array();
    return {};
}

std::optional<dn::json::Value> toJson(const QJsonValue& v)
{
    if (v.isString()) return dn::json::parse(v.toString().toStdString());
    if (v.isObject()) return dn::json::parse(QJsonDocument(v.toObject()).toJson(QJsonDocument::Compact).toStdString());
    if (v.isArray()) return dn::json::parse(QJsonDocument(v.toArray()).toJson(QJsonDocument::Compact).toStdString());
    return std::nullopt;
}

// `text`'s graph with only its window taken from `withUi` (the values and everything else as they were).
std::string withLayoutOf(const std::string& text, const dn::nodes::Graph& withUi)
{
    dn::nodes::Graph g;
    if (!dn::nodes::readGraph(text, g)) return text;
    g.setUi(withUi.ui());
    return dn::nodes::writeGraph(g);
}

}  // namespace

bool MainWindow::runNodeUiCommand(const QString& text)
{
    const QString name = text.section(u' ', 0, 0).trimmed();
    const QString rest = text.section(u' ', 1).trimmed();
    if (name.compare(QStringLiteral("NodeUI"), Qt::CaseInsensitive) == 0) {
        QString path = rest;
        if (path.startsWith(u'"') && path.endsWith(u'"') && path.size() > 1) path = path.mid(1, path.size() - 2);
        if (path.isEmpty()) {
            openNodeUi(nodeEditor(true)->rootGraph(), {}, {});
            say(qtr("NodeUI: the node graph's window is open (Edit Layout changes it)."));
            return true;
        }
        QFile f(path);
        dn::nodes::Graph g;
        std::string why;
        if (!f.open(QIODevice::ReadOnly) || !dn::nodes::readGraph(f.readAll().toStdString(), g, &why)) {
            say(qtr("NodeUI: %1 could not be read. %2").arg(path, q(why)));
            return true;
        }
        openNodeUi(g, path, {});
        say(qtr("NodeUI: the window of %1 is open.").arg(QFileInfo(path).fileName()));
        return true;
    }
    if (name.compare(QStringLiteral("ToolPanel"), Qt::CaseInsensitive) == 0) {
        const nt::NodeTool* t = nt::findTool(rest.toStdString());
        if (!t) {
            QStringList names;
            for (const nt::NodeTool& x : nt::tools()) names << q(x.command);
            say(names.isEmpty() ? qtr("ToolPanel: there are no node tools (save a node graph as a tool first).")
                                : qtr("ToolPanel: type a node tool's name: %1").arg(names.join(QStringLiteral(", "))));
            return true;
        }
        dn::nodes::Graph g;
        dn::nodes::readGraph(t->graph, g);
        openNodeUi(g, {}, q(t->command));
        return true;
    }
    return false;
}

bool MainWindow::startNodeTool(const QString& command)
{
    const nt::NodeTool* t = nt::findTool(command.toStdString());
    if (!t || !ui::graphTextHasUi(t->graph)) return false;
    dn::nodes::Graph g;
    dn::nodes::readGraph(t->graph, g);
    openNodeUi(g, {}, command);
    return true;
}

NodeUiWindow* MainWindow::openNodeUi(const dn::nodes::Graph& graph, const QString& file, const QString& tool, bool show)
{
    // Card 75B (L67): the window computes the tool's graph as it opens: Python in it not allowed yet is asked about first.
    if (!tool.isEmpty())
        if (const nt::NodeTool* t = nt::findTool(tool.toStdString())) {
            std::string why;
            if (!nt::allowScripts(*t, "run", &why)) {
                say(q(why));
                return nullptr;
            }
        }
    if (m_nodeUi) {
        m_nodeUi->close();
        m_nodeUi->deleteLater();
    }
    NodeUiWindow::Hooks h;
    h.model = [this]() -> const dn::Document* { return &m_doc; };
    h.selectedObjects = [this] { return dn::nodes::uuidsOf(m_doc, m_doc.selected()); };
    h.say = [this](const QString& s) { say(s); };
    h.bake = [this](const dn::nodes::Graph& g, const std::vector<dn::nodes::NodeId>& nodes) {
        if (m_runner.active()) {
            say(qtr("Bake waits until %1 is finished.", q(m_runner.runningName())));
            return 0;
        }
        return int(dn::nodes::bake(g, nodes, m_doc).size());
    };
    if (!tool.isEmpty())
        h.runTool = [this](const QString& line, const std::vector<std::string>& objects) {
            if (m_runner.active()) m_runner.input(dn::Input::escape());
            if (!objects.empty()) {
                m_doc.clearSelection();
                for (const dn::Object& o : m_doc.objects())
                    if (std::find(objects.begin(), objects.end(), dn::nodes::objectUuidText(o)) != objects.end()) m_doc.select(o.id);
            }
            say(line);
            m_runner.start(line.section(u' ', 0, 0).toStdString(), line.section(u' ', 1).toStdString());
        };
    // Where an edited layout is kept: the tool, the file, else the node editor's graph (one undo step there).
    const QString cmd = tool, path = file;
    h.layoutEdited = [this, cmd, path](const std::string& text) {
        dn::nodes::Graph edited;
        if (!dn::nodes::readGraph(text, edited)) return;
        if (!cmd.isEmpty()) {
            const nt::NodeTool* t = nt::findTool(cmd.toStdString());
            if (!t) return;
            nt::NodeTool copy = *t;
            copy.graph = withLayoutOf(copy.graph, edited);
            std::string why;
            if (!nt::saveTool(copy, &why)) say(qtr("The tool's window was not kept: %1").arg(q(why)));
        } else if (!path.isEmpty()) {
            QFile f(path);
            if (!f.open(QIODevice::ReadOnly)) return;
            const std::string old = f.readAll().toStdString();
            f.close();
            QFile w(path);
            if (w.open(QIODevice::WriteOnly | QIODevice::Truncate)) w.write(QByteArray::fromStdString(withLayoutOf(old, edited)));
        } else if (NodeEditorWindow* e = nodeEditor(true)) {
            if (e->rootGraph().ui() != edited.ui()) e->edit(qtr("Edit Window"), [&] { e->rootGraph().setUi(edited.ui()); });
        }
    };
    // Card 77J: a window opened from the editor writes its controls' changes back into the editor's graph (one undo step
    // each), so the editor and the model show what the window shows.
    if (tool.isEmpty() && file.isEmpty())
        h.valueEdited = [this](const dn::nodes::Node& changed) {
            NodeEditorWindow* e = nodeEditor(false);
            if (!e) return;
            dn::nodes::Graph& eg = e->rootGraph();
            const dn::nodes::Node* now = eg.node(changed.id);
            if (!now || now->kind != changed.kind) return;
            auto sameData = [](const dn::nodes::Data& a, const dn::nodes::Data& b) {
                if (a.size() != b.size()) return false;
                for (size_t i = 0; i < a.size(); ++i)
                    if (a[i].v.index() != b[i].v.index() || dn::nodes::toText(a[i]) != dn::nodes::toText(b[i])) return false;
                return true;
            };
            std::vector<std::string> ports;
            for (const auto& [port, data] : changed.values)
                if (const auto it = now->values.find(port); it == now->values.end() || !sameData(it->second, data)) ports.push_back(port);
            if (ports.empty() && now->props == changed.props && now->refs == changed.refs) return;
            e->edit(qtr("Set Value"), [&] {
                for (const std::string& port : ports) eg.setValue(changed.id, port, changed.values.at(port));
                for (const auto& [key, value] : changed.props)
                    if (now->prop(key) != value) eg.setProp(changed.id, key, value);
                if (now->refs != changed.refs) eg.setRefs(changed.id, changed.refs);
            });
        };
    auto* w = new NodeUiWindow(graph, std::move(h), this);
    w->setAttribute(Qt::WA_DeleteOnClose, true);
    if (!tool.isEmpty())
        if (const nt::NodeTool* t = nt::findTool(tool.toStdString())) w->setTool(*t);
    m_nodeUi = w;
    m_nodeUiSource = !tool.isEmpty() ? QStringLiteral("tool:") + tool : !file.isEmpty() ? QStringLiteral("file:") + file : QStringLiteral("editor");
    if (show) {
        w->show();
        w->raise();
    }
    return w;
}

QJsonObject MainWindow::nodeUiRequest(const QJsonObject& req, bool ai)
{
    const QString action = req.value(QStringLiteral("action")).toString(QStringLiteral("get"));
    const QString toolName = req.value(QStringLiteral("tool")).toString();
    const nt::NodeTool* tool = nullptr;
    if (!toolName.isEmpty()) {
        tool = nt::findTool(toolName.toStdString());
        if (!tool) return fail(QStringLiteral("ui: no node tool %1 (NodeTools lists them).").arg(toolName));
    }
    // The graph the layout belongs to: the tool's, else the node editor's.
    dn::nodes::Graph toolGraph;
    if (tool) dn::nodes::readGraph(tool->graph, toolGraph);
    NodeEditorWindow* ed = tool ? nullptr : nodeEditor(true);
    const dn::nodes::Graph& g = tool ? toolGraph : ed->rootGraph();
    const QString source = tool ? QStringLiteral("tool:") + q(tool->command) : QStringLiteral("editor");
    std::string why;
    std::optional<ui::Layout> stored = ui::layoutOf(g, &why);
    if (!why.empty()) return fail(QStringLiteral("ui: the graph's layout cannot be read: %1").arg(q(why)));

    // Keeps a changed layout where it belongs (one undo step in the editor; the tool saved again) and shows it in an
    // open window of the same graph.
    auto keep = [&](const ui::Layout& l) -> bool {
        ui::Layout c = l;
        ui::normalise(c);
        if (tool) {
            nt::NodeTool copy = *tool;
            dn::nodes::Graph tg = toolGraph;
            ui::setLayout(tg, &c);
            copy.graph = dn::nodes::writeGraph(tg);
            if (!nt::saveTool(copy, &why)) return false;
        } else {
            ed->edit(qtr("Edit Window"), [&] { ui::setLayout(ed->rootGraph(), &c); });
        }
        if (m_nodeUi && m_nodeUiSource == source) m_nodeUi->setLayout(c);
        return true;
    };
    auto answer = [&](const ui::Layout& l, const dn::nodes::Graph& graph, const QString& note) {
        QJsonObject o{{"ok", true}, {"source", source}, {"layout", fromJson(ui::toJson(l))}, {"text", q(ui::describe(l, graph))}};
        QJsonArray probs;
        for (const std::string& p : ui::problems(l, graph)) probs.append(q(p));
        o["problems"] = probs;
        if (!note.isEmpty()) o["note"] = note;
        if (!stored && action == u"get") o["stored"] = false;
        return o;
    };

    if (action == u"get") {
        if (stored) return answer(*stored, g, {});
        // None yet: what auto would make, and the inputs and results there are.
        const ui::Layout a = ui::autoLayout(g);
        QJsonObject o = answer(a, g, QStringLiteral("The graph has no window yet; this is what action=auto would make. action=set layout={...} or add entry={...} makes one."));
        QJsonArray ins, outs;
        for (const ui::Item& it : ui::bindableInputs(g)) ins.append(fromJson(ui::toJson(it)));
        for (const ui::Item& it : ui::bindableOutputs(g)) outs.append(fromJson(ui::toJson(it)));
        o["inputs"] = ins;
        o["results"] = outs;
        return o;
    }
    if (action == u"inputs") {
        QJsonArray ins, outs;
        for (const ui::Item& it : ui::bindableInputs(g)) ins.append(fromJson(ui::toJson(it)));
        for (const ui::Item& it : ui::bindableOutputs(g)) outs.append(fromJson(ui::toJson(it)));
        return {{"ok", true}, {"inputs", ins}, {"results", outs}};
    }
    if (action == u"auto" || action == u"set" || action == u"add" || action == u"remove" || action == u"move" || action == u"edit" ||
        action == u"clear") {
        ui::Layout l = stored ? *stored : ui::autoLayout(g);
        if (!stored && action != u"auto" && action != u"set" && action != u"clear") l.root.items.clear();  // edits start from an empty window
        QString note;
        if (action == u"clear") {
            if (tool) {
                nt::NodeTool copy = *tool;
                dn::nodes::Graph tg = toolGraph;
                ui::setLayout(tg, nullptr);
                copy.graph = dn::nodes::writeGraph(tg);
                if (!nt::saveTool(copy, &why)) return fail(q(why));
            } else
                ed->edit(qtr("Edit Window"), [&] { ui::setLayout(ed->rootGraph(), nullptr); });
            return {{"ok", true}, {"source", source}, {"note", QStringLiteral("The graph's window is gone (the automatic one is shown when opened).")}};
        }
        if (action == u"auto") {
            l = ui::autoLayout(g, req.value(QStringLiteral("title")).toString().toStdString());
        } else if (action == u"set") {
            const auto v = toJson(req.value(QStringLiteral("layout")));
            if (!v) return fail(QStringLiteral("ui set: layout={\"title\": ..., \"root\": {\"type\": \"column\", \"items\": [...]}} (a JSON object)."));
            auto read = ui::layoutFromJson(*v, &why);
            if (!read) return fail(QStringLiteral("ui set: %1").arg(q(why)));
            l = *read;
        } else if (action == u"add") {
            const auto v = toJson(req.value(QStringLiteral("entry")).isUndefined() ? req.value(QStringLiteral("item")) : req.value(QStringLiteral("entry")));
            if (!v) return fail(QStringLiteral("ui add: entry={\"type\": \"slider\", \"node\": 3, ...} (a JSON object)."));
            auto it = ui::itemFromJson(*v, &why);
            if (!it) return fail(QStringLiteral("ui add: %1").arg(q(why)));
            const std::string id = ui::addItem(l, req.value(QStringLiteral("parent")).toString().toStdString(),
                                               req.value(QStringLiteral("index")).toInt(-1), *it, &why);
            if (id.empty()) return fail(QStringLiteral("ui add: %1").arg(q(why)));
            note = QStringLiteral("added %1").arg(q(id));
        } else if (action == u"remove") {
            if (!ui::removeItem(l, req.value(QStringLiteral("target")).toString().toStdString(), &why)) return fail(QStringLiteral("ui remove: %1").arg(q(why)));
        } else if (action == u"move") {
            if (!ui::moveItem(l, req.value(QStringLiteral("target")).toString().toStdString(), req.value(QStringLiteral("parent")).toString().toStdString(),
                              req.value(QStringLiteral("index")).toInt(-1), &why))
                return fail(QStringLiteral("ui move: %1").arg(q(why)));
        } else if (action == u"edit") {
            const QString target = req.value(QStringLiteral("target")).toString();
            if (target.isEmpty()) {  // the layout's own fields
                if (req.contains(QStringLiteral("title"))) l.title = req.value(QStringLiteral("title")).toString().toStdString();
                const auto f = toJson(req.value(QStringLiteral("fields")));
                if (f && f->isObject()) {
                    if (f->get("title")) l.title = f->str("title");
                    if (f->get("width")) l.width = std::max(0, int(f->num("width")));
                    if (f->get("height")) l.height = std::max(0, int(f->num("height")));
                }
            } else {
                const auto f = toJson(req.value(QStringLiteral("fields")));
                if (!f || !f->isObject()) return fail(QStringLiteral("ui edit: target=<item id> fields={\"label\": ..., \"min\": ...}."));
                if (!ui::editItem(l, target.toStdString(), *f, &why)) return fail(QStringLiteral("ui edit: %1").arg(q(why)));
            }
        }
        if (!keep(l)) return fail(QStringLiteral("ui: not kept: %1").arg(q(why)));
        const dn::nodes::Graph& now = tool ? toolGraph : ed->rootGraph();
        return answer(l, now, note);
    }
    // ---- the window itself
    if (action == u"open") {
        NodeUiWindow* w = openNodeUi(g, {}, tool ? q(tool->command) : QString(), false);
        if (!w) return fail(QStringLiteral("ui: %1 has Python script nodes the user has not allowed.").arg(tool ? q(tool->command) : QString()));
        if (ai) QTimer::singleShot(0, w, [w] { w->show(); });  // shown after this answer (a window shown now answers it)
        else w->show();
        return {{"ok", true}, {"source", source}, {"text", q(ui::describe(w->layout(), w->graph()))}};
    }
    if (action == u"close") {
        if (m_nodeUi) m_nodeUi->close();
        return {{"ok", true}};
    }
    if (action == u"value" || action == u"click" || action == u"pick" || action == u"state" || action == u"shot") {
        if (!m_nodeUi || m_nodeUiSource != source) {
            NodeUiWindow* w = openNodeUi(g, {}, tool ? q(tool->command) : QString(), false);
            if (!w) return fail(QStringLiteral("ui: %1 has Python script nodes the user has not allowed.").arg(tool ? q(tool->command) : QString()));
            if (ai) QTimer::singleShot(0, w, [w] { w->show(); });
        }
        NodeUiWindow* w = m_nodeUi;
        const QString target = req.value(QStringLiteral("target")).toString();
        QString err;
        if (action == u"value") {
            QJsonValue v = req.value(QStringLiteral("value"));
            const QString text = v.isDouble() ? QString::number(v.toDouble(), 'g', 12) : v.isBool() ? (v.toBool() ? QStringLiteral("Yes") : QStringLiteral("No")) : v.toString();
            if (!w->setValue(target, text, &err)) return fail(QStringLiteral("ui value: %1").arg(err));
        } else if (action == u"click") {
            if (!w->click(target, &err)) return fail(QStringLiteral("ui click: %1").arg(err));
        } else if (action == u"pick") {
            if (!w->useSelected(target, &err)) return fail(QStringLiteral("ui pick: %1").arg(err));
        } else if (action == u"shot") {
            // Control channel only (tests and pictures): the window grabbed off screen, a tab shown and groups folded first.
            if (ai) return fail(QStringLiteral("ui: action shot is not offered through MCP (use screenshot)."));
            for (const auto& t : req.value(QStringLiteral("tabs")).toArray()) w->showTab(t.toString());
            const QJsonObject size = req.value(QStringLiteral("size")).toObject();
            if (!size.isEmpty()) w->resize(size.value(QStringLiteral("w")).toInt(w->width()), size.value(QStringLiteral("h")).toInt(w->height()));
            w->setEditing(req.value(QStringLiteral("editing")).toBool(false));
            w->ensurePolished();
            for (int i = 0; i < 3; ++i) QCoreApplication::processEvents();
            const QString path = req.value(QStringLiteral("path")).toString();
            if (path.isEmpty() || !w->grab().save(path)) return fail(QStringLiteral("ui shot: could not save %1").arg(path));
        }
        QJsonObject o{{"ok", true}, {"source", source}, {"text", q(ui::describe(w->layout(), w->graph()))}, {"computed", w->computeCount()}};
        if (!target.isEmpty()) {
            o["shown"] = w->shownValue(target);
            if (o["shown"].toString().isEmpty()) o["shown"] = w->shownOutput(target);
        }
        return o;
    }
    return fail(QStringLiteral("ui: action is get, inputs, auto, set, add, remove, move, edit, clear, open, value, click, pick, state or close."));
}
