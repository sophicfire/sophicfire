// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 40E (docs/commands/batch40_plan.md): explaining a graph to an AI client, saving a client's script as a node kind,
// and the node examples. See McpNodesExplain.h.

#include "McpNodesExplain.h"

#include <QDialog>
#include <QDialogButtonBox>
#include <QFile>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLabel>
#include <QPushButton>
#include <QTextBrowser>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <map>
#include <set>

#include "Language.h"
#include "NodeExtras.h"
#include "NodeEditor.h"
#include "NodeLibrary.h"
#include "core/nodes/GraphBuild.h"
#include "core/nodes/Json.h"
#include "core/nodes/NodeKinds.h"
#include "core/nodes/NodeRefs.h"
#include "core/nodes/ScriptNode.h"
#include "core/nodes/Subnet.h"

using namespace dn::nodes;

namespace {

QJsonObject fail(const QString& why) { return {{"ok", false}, {"error", why}}; }

// "cols" (its own name) or the kind's name, then the id and kind: "#3 cols (Number Slider)".
QString label(const Node& n)
{
    const NodeKind* k = findKind(n.kind);
    QString kind = k ? QString::fromStdString(k->name) : QString::fromStdString(n.kind);
    if (const std::string t = subnetTitle(n); !t.empty()) kind = QString::fromStdString(t);
    if (const std::string t = n.prop("title"); !t.empty()) kind = QString::fromStdString(t) + QStringLiteral(", ") + kind;  // card 77H
    const std::string own = n.prop("name");
    if (own.empty()) return QStringLiteral("#%1 %2").arg(qint64(n.id)).arg(kind);
    return QStringLiteral("#%1 %2 (%3)").arg(qint64(n.id)).arg(QString::fromStdString(own), kind);
}

// What an output holds, short: "Point x5: 0,0,0; 2,0,0 ..."; empty before it was computed.
QString held(const Graph& g, const Node& n, size_t i)
{
    const NodeKind* k = findKind(n.kind);
    const NodeState* s = g.state(n.id);
    if (!k || i >= k->outputs.size()) return {};
    QString t = QString::fromStdString(k->outputs[i].name) + u':';
    if (!s || i >= s->outputs.size()) return t + QStringLiteral(" (not computed)");
    const Data& d = s->outputs[i];
    t += QString::fromLatin1(typeName(k->outputs[i].type));
    if (d.size() != 1) t += QStringLiteral(" x%1").arg(qulonglong(d.size()));
    if (d.empty()) return t;
    QStringList first;
    for (size_t j = 0; j < d.size() && j < 3; ++j) {
        QString v = QString::fromStdString(toText(d[j]));
        if (v.size() > 60) v = v.left(60) + QStringLiteral("...");
        first << v;
    }
    return t + QStringLiteral(": ") + first.join(QStringLiteral("; ")) + (d.size() > 3 ? QStringLiteral(" ...") : QString());
}

QJsonArray idArray(const std::vector<NodeId>& v)
{
    QJsonArray a;
    for (NodeId x : v) a.append(qint64(x));
    return a;
}

double round1(double x) { return std::round(x * 10) / 10; }

}  // namespace

QJsonObject nodesExplain(NodeEditorWindow* ed, const QJsonObject& req)
{
    // Which graph: the one shown, or a subnet's inside (subnet=<id or name>, from the graph shown).
    std::shared_ptr<const Graph> inner;
    const Graph* gp = &ed->graph();
    QString where;
    if (req.contains(QStringLiteral("subnet"))) {
        const QJsonValue v = req.value(QStringLiteral("subnet"));
        std::string why;
        const NodeId sid = v.isString() ? resolveNodeRef(*gp, v.toString().toStdString(), &why) : NodeId(v.toVariant().toULongLong());
        const Node* sn = gp->node(sid);
        if (!sn || !isSubnetNode(*sn)) return fail(QStringLiteral("explain subnet=: no subnet %1 in the graph shown%2.").arg(v.toVariant().toString(), why.empty() ? QString() : QStringLiteral(" (%1)").arg(QString::fromStdString(why))));
        if (ed->subnetPath().isEmpty()) inner = ed->graphAt({sid});
        if (!inner) {
            auto own = std::make_shared<Graph>();
            if (!innerGraphOf(*gp, sid, *own, &why)) return fail(QStringLiteral("explain subnet=: %1").arg(QString::fromStdString(why)));
            inner = own;
        }
        gp = inner.get();
        where = label(*sn);
    }
    const Graph& g = *gp;
    // Which nodes: ids= (names or ids), selected=true (the selection), else all.
    std::set<NodeId> scope;
    bool part = false;
    if (req.value(QStringLiteral("ids")).isArray()) {
        part = true;
        for (const auto& x : req.value(QStringLiteral("ids")).toArray()) {
            std::string why;
            const NodeId id = x.isString() ? resolveNodeRef(g, x.toString().toStdString(), &why) : NodeId(x.toVariant().toULongLong());
            if (!g.node(id)) return fail(QStringLiteral("explain ids: no node %1%2 (op=state lists them).").arg(x.toVariant().toString(), why.empty() ? QString() : QStringLiteral(": %1").arg(QString::fromStdString(why))));
            scope.insert(id);
        }
    } else if (req.value(QStringLiteral("selected")).toBool() && !inner) {
        part = true;
        for (NodeId id : ed->selectedNodes()) scope.insert(id);
        if (scope.empty()) return fail(QStringLiteral("explain selected=true: no node is selected in the editor."));
    } else {
        for (const Node& n : g.nodes()) scope.insert(n.id);
    }
    if (scope.empty()) return QJsonObject{{"ok", true}, {"summary", QStringLiteral("The graph is empty.")}, {"nodes", 0}};

    // Links inside the scope; from and to outside it.
    std::map<NodeId, std::vector<const Link*>> into, outof;
    QJsonArray fromOutside, toOutside;
    for (const Link& l : g.links()) {
        const bool a = scope.count(l.from), b = scope.count(l.to);
        if (a && b) {
            into[l.to].push_back(&l);
            outof[l.from].push_back(&l);
        } else if (b && !a) {
            if (const Node* f = g.node(l.from)) fromOutside.append(QStringLiteral("%1.%2 -> #%3.%4").arg(label(*f), QString::fromStdString(l.out)).arg(qint64(l.to)).arg(QString::fromStdString(l.in)));
        } else if (a && !b) {
            if (const Node* t = g.node(l.to)) toOutside.append(QStringLiteral("#%1.%2 -> %3.%4").arg(qint64(l.from)).arg(QString::fromStdString(l.out), label(*t), QString::fromStdString(l.in)));
        }
    }
    // Stage: the longest chain of links from a node with nothing feeding it (inside the scope).
    std::map<NodeId, int> stage;
    {
        std::map<NodeId, int> waiting;
        std::vector<NodeId> ready;
        for (NodeId id : scope) {
            waiting[id] = int(into[id].size());
            if (!waiting[id]) ready.push_back(id), stage[id] = 0;
        }
        for (size_t i = 0; i < ready.size(); ++i) {
            const NodeId id = ready[i];
            for (const Link* l : outof[id]) {
                stage[l->to] = std::max(stage[l->to], stage[id] + 1);
                if (--waiting[l->to] == 0) ready.push_back(l->to);
            }
        }
        for (NodeId id : scope)
            if (!stage.count(id)) stage[id] = 0;  // in a loop of links (not computed): put first
    }
    auto byPlace = [&](std::vector<NodeId>& v) {
        std::sort(v.begin(), v.end(), [&](NodeId a, NodeId b) {
            const Node* x = g.node(a);
            const Node* y = g.node(b);
            return x->y != y->y ? x->y < y->y : x->x < y->x;
        });
    };
    auto inText = [&](const Node& n) {
        QStringList parts;
        const NodeKind* k = findKind(n.kind);
        if (!k) return parts;
        for (const Port& p : k->inputs) {
            const auto wires = g.linksInto(n.id, p.name);
            if (wires.empty()) continue;
            QStringList w;
            for (const Link& l : wires)
                if (const Node* f = g.node(l.from)) {
                    const std::string own = f->prop("name");
                    w << QStringLiteral("#%1%2.%3").arg(qint64(l.from)).arg(own.empty() ? QString() : u' ' + QString::fromStdString(own), QString::fromStdString(l.out));
                }
            parts << QString::fromStdString(p.name) + QStringLiteral(" <- ") + w.join(QStringLiteral(" + "));
        }
        return parts;
    };
    auto ownValues = [&](const Node& n) {  // inputs with their own values (not linked), up to 4
        QStringList parts;
        const NodeKind* k = findKind(n.kind);
        if (!k) return parts;
        for (const Port& p : k->inputs) {
            if (!g.linksInto(n.id, p.name).empty() || parts.size() >= 4) continue;
            const Data d = g.inputData(n.id, p.name);
            if (d.empty()) continue;
            QString v = QString::fromStdString(toText(d[0]));
            if (v.isEmpty()) continue;
            if (v.size() > 40) v = v.left(40) + QStringLiteral("...");
            parts << QString::fromStdString(p.name) + u'=' + v + (d.size() > 1 ? QStringLiteral(" (x%1)").arg(qulonglong(d.size())) : QString());
        }
        return parts;
    };

    QJsonArray inputs, unused, outputs;
    std::map<int, std::vector<NodeId>> stages;
    std::map<std::string, QString> kinds;
    int lastStage = 0;
    for (NodeId id : scope) lastStage = std::max(lastStage, stage[id]);
    for (NodeId id : scope) {
        const Node& n = *g.node(id);
        if (const NodeKind* k = findKind(n.kind); k && !kinds.count(n.kind)) {
            const std::string what = kindDescription(n.kind);
            kinds[n.kind] = QString::fromStdString(k->name) + (what.empty() ? QString() : QStringLiteral(": ") + QString::fromStdString(what));
        }
        stages[stage[id]].push_back(id);
    }
    // Inputs: stage 0 nodes that feed others; a stage-0 node feeding nothing is unused (or a lone result).
    std::vector<NodeId> firsts = stages[0];
    byPlace(firsts);
    for (NodeId id : firsts) {
        const Node& n = *g.node(id);
        const NodeKind* k = findKind(n.kind);
        QString line = label(n);
        QStringList vals = ownValues(n);
        if (!vals.isEmpty()) line += QStringLiteral(": ") + vals.join(QStringLiteral(", "));
        if (k && !k->outputs.empty()) line += QStringLiteral(" -> ") + held(g, n, 0);
        if (outof[id].empty() && lastStage > 0) unused.append(line);
        else inputs.append(line);
    }
    // Stages after the first: what each node takes from where and gives.
    QJsonArray flow;
    for (int s = 1; s <= lastStage; ++s) {
        std::vector<NodeId> v = stages[s];
        byPlace(v);
        QJsonArray rows;
        for (NodeId id : v) {
            const Node& n = *g.node(id);
            QStringList parts = inText(n);
            parts << ownValues(n);
            QString line = label(n) + QStringLiteral(": ") + parts.join(QStringLiteral("; "));
            if (const NodeKind* k = findKind(n.kind); k && !k->outputs.empty()) line += QStringLiteral(" => ") + held(g, n, 0);
            if (n.bypass) line += QStringLiteral(" [bypassed]");
            if (n.frozen) line += QStringLiteral(" [frozen]");
            rows.append(line);
        }
        flow.append(QJsonObject{{"stage", s}, {"nodes", rows}});
    }
    // Outputs: the ends (nothing in the scope takes from them), with every output and whether it is previewed.
    for (int s = lastStage == 0 ? 0 : 1; s <= lastStage; ++s)
        for (NodeId id : stages[s]) {
            if (!outof[id].empty()) continue;
            const Node& n = *g.node(id);
            const NodeKind* k = findKind(n.kind);
            QStringList outs;
            for (size_t i = 0; k && i < k->outputs.size() && i < 6; ++i) outs << held(g, n, i);
            QString line = label(n) + (outs.isEmpty() ? QString() : QStringLiteral(": ") + outs.join(QStringLiteral(" | ")));
            line += n.preview ? QStringLiteral(" [previewed]") : QStringLiteral(" [not previewed]");
            if (n.prop("bake") == "yes") line += QStringLiteral(" [marked to bake]");
            outputs.append(line);
        }

    // Comment frames over the scope, and the nodes no frame explains.
    QJsonArray frames;
    std::set<NodeId> framed;
    for (const Group& gr : g.groups()) {
        std::vector<NodeId> in;
        for (NodeId m : gr.members)
            if (scope.count(m)) in.push_back(m);
        if (in.empty()) continue;
        framed.insert(in.begin(), in.end());
        QJsonObject f{{"group", gr.id}, {"title", QString::fromStdString(gr.name)}, {"members", idArray(gr.members)}};
        if (!gr.note.empty()) f["note"] = QString::fromStdString(gr.note);
        frames.append(f);
    }
    std::vector<NodeId> loose;
    for (NodeId id : scope)
        if (!framed.count(id)) loose.push_back(id);

    // Problems and slowest nodes (the editor's own lists), the ones in the scope.
    const bool top = ed->subnetPath().isEmpty() && !inner;
    QJsonArray problems;
    int errors = 0, warnings = 0;
    if (!inner)
        for (const auto& p : ed->problems(false)) {
            if (top ? !p.node.path.empty() : p.node.path.empty()) continue;
            if (!scope.count(p.node.id)) continue;
            (p.level == 2 ? errors : warnings)++;
            if (problems.size() < 12)
                problems.append(QStringLiteral("%1 %2: %3").arg(p.level == 2 ? QStringLiteral("error") : QStringLiteral("warning"), g.node(p.node.id) ? label(*g.node(p.node.id)) : QString::number(qint64(p.node.id)), p.reasons.join(QStringLiteral("; "))));
        }
    else
        for (NodeId id : scope)
            if (const NodeState* s = g.state(id); s && (!s->error.empty() || !s->warnings.empty())) {
                (s->error.empty() ? warnings : errors)++;
                if (problems.size() < 12)
                    problems.append(QStringLiteral("%1 %2: %3").arg(s->error.empty() ? QStringLiteral("warning") : QStringLiteral("error"), label(*g.node(id)),
                                                                     QString::fromStdString(s->error.empty() ? s->warnings.front() : s->error)));
            }
    QJsonArray slowest;
    double totalMs = 0;
    {
        std::vector<std::pair<double, NodeId>> ms;
        for (NodeId id : scope)
            if (const NodeState* s = g.state(id)) {
                totalMs += s->ms;
                ms.push_back({s->ms, id});
            }
        std::sort(ms.rbegin(), ms.rend());
        for (size_t i = 0; i < ms.size() && i < 3; ++i)
            if (ms[i].first > 0)
                slowest.append(QStringLiteral("%1: %2 ms (%3% of these nodes' time)").arg(label(*g.node(ms[i].second))).arg(round1(ms[i].first)).arg(totalMs > 0 ? round1(100 * ms[i].first / totalMs) : 0.0));
    }

    QJsonObject kindsJson;
    for (const auto& [k, what] : kinds) kindsJson[QString::fromStdString(k)] = what;
    QString summary = QStringLiteral("%1 nodes%2: %3 inputs, %4 stages after them, %5 outputs; %6 frames (%7 nodes in none)")
                          .arg(scope.size())
                          .arg(where.isEmpty() ? (part ? QStringLiteral(" (part of the graph)") : QString()) : QStringLiteral(" inside %1").arg(where))
                          .arg(inputs.size())
                          .arg(lastStage)
                          .arg(outputs.size())
                          .arg(frames.size())
                          .arg(loose.size());
    summary += errors || warnings ? QStringLiteral("; %1 errors, %2 warnings").arg(errors).arg(warnings) : QStringLiteral("; no problems");
    if (!slowest.isEmpty()) summary += QStringLiteral("; slowest %1").arg(slowest.first().toString().section(u':', 0, 0));
    summary += QStringLiteral("; computed in %1 ms in all.").arg(round1(totalMs));
    QJsonObject r{{"ok", true}, {"summary", summary}, {"inputs", inputs}, {"flow", flow}, {"outputs", outputs}, {"kinds", kindsJson}};
    if (!unused.isEmpty()) r["unused"] = unused;
    if (!fromOutside.isEmpty()) r["from_outside"] = fromOutside;
    if (!toOutside.isEmpty()) r["to_outside"] = toOutside;
    r["frames"] = frames;
    if (!loose.empty()) r["not_in_a_frame"] = idArray(loose);
    if (!problems.isEmpty()) r["problems"] = problems;
    if (!slowest.isEmpty()) r["slowest"] = slowest;
    r["how"] = QStringLiteral("Explain it in this order: what the inputs set, what each stage makes from the one before, what comes out. "
                              "Frames' notes are the author's own words. To annotate: nodes op=comment ids=[...] title= text= puts a comment "
                              "frame around nodes (group= changes one); one undo step each.");
    return r;
}

// ---------------------------------------------------------------- savekind

namespace {

struct KindRequest {
    ScriptSpec spec;
    QString why;
};

KindRequest kindRequest(NodeEditorWindow* ed, const QJsonObject& req)
{
    KindRequest k;
    ScriptSpec& s = k.spec;
    const QString lang = req.value(QStringLiteral("language")).toString().toLower();
    if (req.contains(QStringLiteral("id"))) {  // from a script node in the graph (as the side panel's button)
        const QJsonValue v = req.value(QStringLiteral("id"));
        std::string why;
        const NodeId id = v.isString() ? resolveNodeRef(ed->graph(), v.toString().toStdString(), &why) : NodeId(v.toVariant().toULongLong());
        const Node* n = ed->graph().node(id);
        if (!n || !isScriptNode(*n)) {
            k.why = QStringLiteral("savekind id=: %1 is not a script node (script or script.js) in the graph shown.").arg(v.toVariant().toString());
            return k;
        }
        s = scriptSpecOf(*n);
        if (s.name.empty()) s.name = n->prop("name");
    } else {
        if (lang != u"python" && lang != u"javascript" && lang != u"js") {
            k.why = QStringLiteral("savekind takes language=javascript (sandboxed; the default to write) or python, with code, inputs, outputs, name, description (or id= of a script node).");
            return k;
        }
        s.js = lang != u"python";
    }
    if (req.contains(QStringLiteral("code"))) s.code = req.value(QStringLiteral("code")).toString().toStdString();
    for (const char* side : {"inputs", "outputs"}) {
        if (!req.contains(QLatin1String(side))) continue;
        std::string why;
        const auto ports = readPortsChecked(req.value(QLatin1String(side)).toString().toStdString(), &why);
        if (!ports) {
            k.why = QStringLiteral("savekind %1: %2").arg(QLatin1String(side), QString::fromStdString(why));
            return k;
        }
        (std::string(side) == "inputs" ? s.inputs : s.outputs) = *ports;
    }
    if (req.contains(QStringLiteral("name"))) s.name = req.value(QStringLiteral("name")).toString().trimmed().toStdString();
    if (req.contains(QStringLiteral("description"))) s.description = req.value(QStringLiteral("description")).toString().trimmed().toStdString();
    if (s.name.empty()) k.why = QStringLiteral("savekind needs name= (the node's name in the library, e.g. \"Ring of Points\").");
    else if (s.code.empty() && !req.contains(QStringLiteral("id"))) k.why = QStringLiteral("savekind needs code= (the script).");
    else if (s.outputs.empty()) k.why = QStringLiteral("savekind needs outputs= (\"name:Type;...\"; Log is its own).");
    if (k.why.isEmpty()) {  // names that are Python names, none twice
        std::set<std::string> seen;
        for (const auto* list : {&s.inputs, &s.outputs})
            for (const ScriptPort& p : *list) {
                std::string why;
                if (!validPortName(p.name, &why)) k.why = QStringLiteral("savekind: port %1: %2").arg(QString::fromStdString(p.name), QString::fromStdString(why));
                else if (s.js && isJavaScriptWord(p.name)) k.why = QStringLiteral("savekind: port %1 is a JavaScript word: give it another name.").arg(QString::fromStdString(p.name));
                else if (!seen.insert(p.name).second) k.why = QStringLiteral("savekind: two ports are called %1.").arg(QString::fromStdString(p.name));
            }
    }
    return k;
}

}  // namespace

bool saveKindIsPython(NodeEditorWindow* ed, const QJsonObject& req, QString* code)
{
    const KindRequest k = kindRequest(ed, req);
    if (code) *code = QString::fromStdString(k.spec.code);
    return k.why.isEmpty() && !k.spec.js;
}

QJsonObject nodesSaveKind(NodeEditorWindow* ed, const QJsonObject& req)
{
    KindRequest k = kindRequest(ed, req);
    if (!k.why.isEmpty()) return fail(k.why + QStringLiteral(" Nothing was saved."));
    const ScriptSpec& s = k.spec;
    std::string key, why, path;
    // Card 41A: both languages are saved as a node kind file (a JavaScript one says so); kinds saved by 40E as a subnet
    // holding a script.js node are still read as saved subnets.
    if (s.js) {
        if (!ed->pauseComputing()) return fail(QStringLiteral("A node is computing: wait (nodes op=progress), then save again."));
        NodeEditorWindow::pauseAllComputing();
    }
    path = saveKindFile(userNodesFolder().toStdString(), s, &why);
    if (path.empty()) return fail(QString::fromStdString(why));
    reloadNodePacks();
    key = std::string("user:") + kMyNodesPack + "/" + std::filesystem::path(path).stem().string();
    if (ed->library()) ed->library()->refresh();
    const NodeKind* made = findKind(key);
    ed->say(qtr("[AI] saved the node kind %1 in My Nodes.", QString::fromStdString(s.name)));
    QJsonObject r{{"ok", true},
                  {"kind", QString::fromStdString(key)},
                  {"name", QString::fromStdString(s.name)},
                  {"language", s.js ? QStringLiteral("javascript") : QStringLiteral("python")},
                  {"file", QString::fromStdString(path)}};
    if (made) {
        r["in"] = QString::fromStdString(writePorts(s.inputs));
        r["out"] = QString::fromStdString(writePorts(s.outputs));
    } else r["warning"] = QStringLiteral("Saved, but the kind did not load (NodePluginList says why; is the My Nodes pack turned off?).");
    r["next"] = QStringLiteral("Use it like any kind: nodes op=add kind=\"%1\", or in build {\"kind\": \"%1\"}; nodes_kinds finds it. Saving "
                               "again under the same name changes every node of it.").arg(QString::fromStdString(key));
    return r;
}

// ---------------------------------------------------------------- examples

const std::vector<NodeExample>& nodeExamples()
{
    static const std::vector<NodeExample> list = [] {
        std::vector<NodeExample> out;
        QFile f(QStringLiteral(":/node_examples/index.json"));
        if (!f.open(QIODevice::ReadOnly)) return out;
        for (const auto& v : QJsonDocument::fromJson(f.readAll()).object().value(QStringLiteral("examples")).toArray()) {
            const QJsonObject o = v.toObject();
            NodeExample e;
            e.key = o.value(QStringLiteral("key")).toString();
            e.title = o.value(QStringLiteral("title")).toString();
            e.titleZh = o.value(QStringLiteral("title_zh")).toString();
            e.category = o.value(QStringLiteral("category")).toString();
            e.what = o.value(QStringLiteral("what")).toString();
            e.whatZh = o.value(QStringLiteral("what_zh")).toString();
            e.file = QStringLiteral(":/node_examples/") + e.key + QStringLiteral(".dnnodes");
            for (const auto& t : o.value(QStringLiteral("tutorials")).toArray()) e.tutorials << t.toString();
            out.push_back(e);
        }
        return out;
    }();
    return list;
}

const NodeExample* findNodeExample(const QString& key)
{
    for (const NodeExample& e : nodeExamples())
        if (e.key.compare(key, Qt::CaseInsensitive) == 0 || e.title.compare(key, Qt::CaseInsensitive) == 0) return &e;
    return nullptr;
}

QJsonObject nodeExamplesJson()
{
    QJsonArray rows;
    for (const NodeExample& e : nodeExamples())
        rows.append(QJsonObject{{"name", e.key}, {"title", e.title}, {"category", e.category}, {"what", e.what}});
    return {{"ok", true},
            {"examples", rows},
            {"how", QStringLiteral("nodes op=example name=<name> opens one in the editor in place of the graph there (one undo step); each has "
                                   "comment frames saying what it shows; then explain, change values, or build on it.")}};
}

void showNodeExamples(QWidget* parent, const std::function<void(const NodeExample&)>& open)
{
    auto* d = new QDialog(parent);
    d->setObjectName(QStringLiteral("nodeExamples"));
    d->setAttribute(Qt::WA_DeleteOnClose);
    d->setWindowTitle(qtr("Node Examples"));
    d->resize(720, 460);
    auto* v = new QVBoxLayout(d);
    v->addWidget(new QLabel(qtr("Small graphs that each show one group of nodes, with comment frames that explain them. Open one, change its sliders, take it apart."), d));
    auto* h = new QHBoxLayout;
    auto* list = new QTreeWidget(d);
    list->setObjectName(QStringLiteral("nodeExamplesList"));
    list->setHeaderHidden(true);
    auto* text = new QTextBrowser(d);
    text->setObjectName(QStringLiteral("nodeExamplesText"));
    h->addWidget(list, 2);
    h->addWidget(text, 3);
    v->addLayout(h, 1);
    const bool zh = dn::currentLanguage() == u"zh_CN";
    std::map<QString, QTreeWidgetItem*> cats;
    for (size_t i = 0; i < nodeExamples().size(); ++i) {
        const NodeExample& e = nodeExamples()[i];
        QTreeWidgetItem*& c = cats[e.category];
        if (!c) {
            c = new QTreeWidgetItem(list, {NodeEditorWindow::nodeWord(e.category.toStdString())});
            c->setFlags(Qt::ItemIsEnabled);
            c->setExpanded(true);
        }
        auto* it = new QTreeWidgetItem(c, {zh && !e.titleZh.isEmpty() ? e.titleZh : e.title});
        it->setData(0, Qt::UserRole, int(i));
    }
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, d);
    QPushButton* openButton = buttons->addButton(qtr("Open"), QDialogButtonBox::AcceptRole);
    openButton->setObjectName(QStringLiteral("nodeExamplesOpen"));
    openButton->setEnabled(false);
    v->addWidget(buttons);
    auto chosen = [list]() -> const NodeExample* {
        const QTreeWidgetItem* it = list->currentItem();
        if (!it || !it->data(0, Qt::UserRole).isValid()) return nullptr;
        return &nodeExamples()[size_t(it->data(0, Qt::UserRole).toInt())];
    };
    QObject::connect(list, &QTreeWidget::currentItemChanged, d, [chosen, text, openButton, zh] {
        const NodeExample* e = chosen();
        openButton->setEnabled(e);
        if (!e) return text->setHtml(QStringLiteral("<p style='color:gray'>%1</p>").arg(qtr("Pick an example on the left: what it shows is written here.").toHtmlEscaped()));
        QString h = QStringLiteral("<h3>%1</h3><p>%2</p>").arg((zh && !e->titleZh.isEmpty() ? e->titleZh : e->title).toHtmlEscaped(),
                                                              (zh && !e->whatZh.isEmpty() ? e->whatZh : e->what).toHtmlEscaped());
        if (!e->tutorials.isEmpty()) h += QStringLiteral("<p>%1 %2</p>").arg(qtr("Tutorial:").toHtmlEscaped(), e->tutorials.join(QStringLiteral(", ")).toHtmlEscaped());
        text->setHtml(h);
    });
    auto go = [d, chosen, open] {
        if (const NodeExample* e = chosen()) {
            open(*e);
            d->accept();
        }
    };
    QObject::connect(openButton, &QPushButton::clicked, d, go);
    QObject::connect(list, &QTreeWidget::itemDoubleClicked, d, [go](QTreeWidgetItem* it) {
        if (it && it->data(0, Qt::UserRole).isValid()) go();
    });
    QObject::connect(buttons, &QDialogButtonBox::rejected, d, &QDialog::reject);
    // Card 41A: seen in a real window, the right side stood empty until a row was picked: it says what to do.
    text->setHtml(QStringLiteral("<p style='color:gray'>%1</p>").arg(qtr("Pick an example on the left: what it shows is written here.").toHtmlEscaped()));
    d->show();
    d->raise();
}
