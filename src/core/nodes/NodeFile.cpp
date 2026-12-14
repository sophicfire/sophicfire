// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "core/nodes/NodeFile.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <functional>

#include "core/Tr.h"
#include "core/nodes/Json.h"
#include "core/nodes/Lengths.h"
#include "core/nodes/NodeKinds.h"
#include "core/nodes/Subnet.h"  // card 44F

namespace dn::nodes {

namespace {

json::Value triple(double a, double b, double c)
{
    return json::Value::array({json::Value::number(a), json::Value::number(b), json::Value::number(c)});
}

std::optional<json::Value> writeValue(const Value& v)
{
    json::Value o = json::Value::object();
    if (const double* d = v.asNumber()) o.set("n", json::Value::number(*d));
    else if (const long long* i = v.asInteger()) o.set("i", json::Value::number(double(*i)));
    else if (const bool* b = v.asBoolean()) o.set("b", json::Value::boolean(*b));
    else if (const std::string* s = v.asText()) o.set("t", json::Value::string(*s));
    else if (const ON_3dPoint* p = v.asPoint()) o.set("p", triple(p->x, p->y, p->z));
    else if (const ON_3dVector* d = v.asVector()) o.set("v", triple(d->x, d->y, d->z));
    else if (const ON_Plane* p = v.asPlane()) {
        json::Value a = json::Value::array();
        for (const ON_3dVector& w : {ON_3dVector(p->origin), p->xaxis, p->yaxis})
            for (int k = 0; k < 3; ++k) a.push(json::Value::number(w[k]));
        o.set("pl", a);
    } else if (const ON_Color* c = v.asColour()) o.set("c", json::Value::string(colourText(*c)));  // batch 24 card M
    else return std::nullopt;  // geometry and empty values are not written
    return o;
}

std::optional<ON_3dVector> readTriple(const json::Value* a, size_t at = 0)
{
    if (!a || !a->isArray() || a->items.size() < at + 3) return std::nullopt;
    for (size_t k = at; k < at + 3; ++k)
        if (!a->items[k].isNumber()) return std::nullopt;
    return ON_3dVector(a->items[at].n, a->items[at + 1].n, a->items[at + 2].n);
}

std::optional<Value> readValue(const json::Value& o)
{
    if (const auto* n = o.get("n"); n && n->isNumber()) return Value::number(n->n);
    if (const auto* i = o.get("i"); i && i->isNumber()) return Value::integer((long long)i->n);
    if (const auto* b = o.get("b"); b && b->isBool()) return Value::boolean(b->b);
    if (const auto* t = o.get("t"); t && t->isString()) return Value::text(t->s);
    if (const auto p = readTriple(o.get("p"))) return Value::point(ON_3dPoint(*p));
    if (const auto d = readTriple(o.get("v"))) return Value::vector(*d);
    if (const auto* c = o.get("c"); c && c->isString())
        if (const auto col = readColour(c->s)) return Value::colour(*col);
    if (const auto* pl = o.get("pl")) {
        const auto a = readTriple(pl, 0), x = readTriple(pl, 3), y = readTriple(pl, 6);
        if (a && x && y) return Value::plane(ON_Plane(ON_3dPoint(*a), *x, *y));
    }
    return std::nullopt;
}

}  // namespace

std::string writeGraph(const Graph& graph, int indent)
{
    json::Value root = json::Value::object();
    root.set("format", json::Value::string(kFileFormat));
    root.set("version", json::Value::number(kFileVersion));
    root.set(kLengthsMark, json::Value::string("model"));  // card 46A: the architecture nodes' lengths in model units
    json::Value nodes = json::Value::array();
    for (const Node& n : graph.nodes()) {
        json::Value o = json::Value::object();
        o.set("id", json::Value::number(double(n.id)));
        o.set("kind", json::Value::string(n.kind));
        o.set("x", json::Value::number(n.x));
        o.set("y", json::Value::number(n.y));
        if (!n.preview) o.set("preview", json::Value::boolean(false));
        if (n.bypass) o.set("bypass", json::Value::boolean(true));
        if (n.frozen) o.set("frozen", json::Value::boolean(true));  // card 40L: only when it is
        if (n.collapsed) o.set("collapsed", json::Value::boolean(true));
        if (!n.values.empty()) {
            json::Value vals = json::Value::object();
            for (const auto& [port, data] : n.values) {
                json::Value list = json::Value::array();
                for (const Value& v : data)
                    if (auto w = writeValue(v)) list.push(*w);
                vals.set(port, list);
            }
            o.set("values", vals);
        }
        if (!n.inputMods.empty() || !n.outputMods.empty()) {
            json::Value mods = json::Value::object();
            for (const auto* side : {&n.inputMods, &n.outputMods}) {
                if (side->empty()) continue;
                json::Value ports = json::Value::object();
                for (const auto& [port, m] : *side) {
                    json::Value words = json::Value::array();
                    for (const std::string& w : modifierWords(m)) words.push(json::Value::string(w));
                    ports.set(port, words);
                }
                mods.set(side == &n.inputMods ? "in" : "out", ports);
            }
            o.set("mods", mods);
        }
        if (n.w > 0 || n.h > 0) {
            o.set("w", json::Value::number(n.w));
            o.set("h", json::Value::number(n.h));
        }
        if (!n.refs.empty()) {
            json::Value refs = json::Value::array();
            for (const std::string& u : n.refs) refs.push(json::Value::string(u));
            o.set("refs", refs);
        }
        if (!n.props.empty()) {  // batch 22: a script node's code and ports, NodePlayer's flags
            json::Value props = json::Value::object();
            for (const auto& [key, text] : n.props) props.set(key, json::Value::string(text));
            o.set("props", props);
        }
        nodes.push(o);
    }
    root.set("nodes", nodes);
    json::Value links = json::Value::array();
    for (const Link& l : graph.links()) {
        json::Value o = json::Value::object();
        o.set("from", json::Value::number(double(l.from)));
        o.set("out", json::Value::string(l.out));
        o.set("to", json::Value::number(double(l.to)));
        o.set("in", json::Value::string(l.in));
        links.push(o);
    }
    root.set("links", links);
    json::Value groups = json::Value::array();
    for (const Group& g : graph.groups()) {
        json::Value o = json::Value::object();
        o.set("name", json::Value::string(g.name));
        json::Value m = json::Value::array();
        for (NodeId id : g.members) m.push(json::Value::number(double(id)));
        o.set("members", m);
        if (!g.note.empty()) o.set("note", json::Value::string(g.note));
        if (g.colour) {
            char hex[8];
            std::snprintf(hex, sizeof hex, "#%06x", g.colour & 0xffffffu);
            o.set("colour", json::Value::string(hex));
        }
        if (g.titleSize > 0) o.set("titleSize", json::Value::number(g.titleSize));
        groups.push(o);
    }
    root.set("groups", groups);
    if (!graph.ui().empty())  // card 72A: the graph's own window (core/NodeUi.h)
        if (auto ui = json::parse(graph.ui()); ui && ui->isObject()) root.set("ui", *ui);
    return json::write(root, indent);
}

namespace {
// N-B: before version 3 a node that ran several times in a branch joined every run's results into that branch's one
// list, and dropped what a run could not compute. Such a node keeps doing so ("runs" = "join"), so an old graph computes
// what it did; nodes that run once per branch (whole lists, whole trees) need nothing.
void migrateRuns(Node& n)
{
    const NodeKind* k = findKind(n.kind);
    if (k) {
        if (k->wholeTree || k->outputs.empty()) return;
        if (std::all_of(k->inputs.begin(), k->inputs.end(), [](const Port& p) { return p.wholeList; })) return;
    }
    n.props["runs"] = "join";
}
}  // namespace

bool readGraph(const std::string& text, Graph& graph, std::string* why)
{
    std::string err;
    const auto root = json::parse(text, &err);
    if (!root || !root->isObject()) {
        if (why) *why = tr("Not a node graph file: %1", err.empty() ? std::string("not a JSON object") : err);
        return false;
    }
    if (root->str("format") != kFileFormat) {
        if (why) *why = tr("Not a Sophicfire node graph (its format is \"%1\").", root->str("format"));
        return false;
    }
    const int version = int(root->num("version", 0));
    if (version < 1 || version > kFileVersion) {
        if (why) *why = tr("This node graph is of version %1; this Sophicfire reads up to version %2. A newer Sophicfire is needed.", version, kFileVersion);
        return false;
    }
    // Card 46A: a file written before the one unit rule; its architecture nodes keep computing as they did.
    const bool before46A = root->str(kLengthsMark).empty();
    Graph g;
    std::map<NodeId, NodeId> ids;  // as written -> as given
    if (const auto* nodes = root->get("nodes"); nodes && nodes->isArray())
        for (const json::Value& o : nodes->items) {
            Node n;
            n.id = NodeId(o.num("id", 0));
            n.kind = o.str("kind");
            n.x = o.num("x");
            n.y = o.num("y");
            n.preview = o.flag("preview", true);
            n.bypass = o.flag("bypass", false);
            n.frozen = o.flag("frozen", false);  // card 40L
            n.collapsed = o.flag("collapsed", false);
            if (const auto* vals = o.get("values"); vals && vals->isObject())
                for (const auto& [port, list] : vals->fields) {
                    Data d;
                    if (list.isArray())
                        for (const json::Value& v : list.items)
                            if (auto r = readValue(v)) d.push_back(*r);
                    n.values[port] = std::move(d);
                }
            if (const auto* mods = o.get("mods"); mods && mods->isObject())
                for (const char* side : {"in", "out"})
                    if (const auto* ports = mods->get(side); ports && ports->isObject())
                        for (const auto& [port, words] : ports->fields) {
                            std::vector<std::string> w;
                            if (words.isArray())
                                for (const json::Value& x : words.items)
                                    if (x.isString()) w.push_back(x.s);
                            unsigned m = modifiersFromWords(w);
                            if (version < 3 && (m & ModFlatten)) m &= ~unsigned(ModGraft);  // then one or the other: Flatten won
                            if (m) (side[0] == 'i' ? n.inputMods : n.outputMods)[port] = m;
                        }
            n.w = o.num("w");
            n.h = o.num("h");
            if (const auto* refs = o.get("refs"); refs && refs->isArray())
                for (const json::Value& r : refs->items)
                    if (r.isString()) n.refs.push_back(r.s);
            if (const auto* props = o.get("props"); props && props->isObject())
                for (const auto& [key, text] : props->fields)
                    if (text.isString()) n.props[key] = text.s;
            if (version < 3) migrateRuns(n);
            if (before46A) markBefore46A(n);
            // Card 44F: a saved node made with an earlier version its kind's file still keeps opens as that version.
            if (n.kind.rfind("user:", 0) == 0) n.kind = pinnedAssetKind(n.kind, n.prop(kAssetVersionProp));
            const NodeId written = n.id;
            ids[written] = g.insert(std::move(n));
        }
    if (const auto* links = root->get("links"); links && links->isArray()) {
        std::vector<Link> read;
        for (const json::Value& o : links->items) {
            const auto f = ids.find(NodeId(o.num("from"))), t = ids.find(NodeId(o.num("to")));
            if (f == ids.end() || t == ids.end()) continue;
            read.push_back({f->second, o.str("out"), t->second, o.str("in")});
        }
        // Card 38A: several links into one input stay, in order. Card 40F: one look for a loop after them all.
        g.addLinks(read);
    }
    if (const auto* groups = root->get("groups"); groups && groups->isArray())
        for (const json::Value& o : groups->items) {
            std::vector<NodeId> members;
            if (const auto* m = o.get("members"); m && m->isArray())
                for (const json::Value& v : m->items)
                    if (const auto it = ids.find(NodeId(v.n)); it != ids.end()) members.push_back(it->second);
            const int gid = g.addGroup(o.str("name"), members);
            const std::string hex = o.str("colour");
            const unsigned colour = hex.size() == 7 && hex[0] == '#' ? unsigned(std::strtoul(hex.c_str() + 1, nullptr, 16)) : 0u;
            if (gid && (o.get("note") || colour || o.get("titleSize"))) g.setGroupLook(gid, o.str("name"), o.str("note"), colour, o.num("titleSize", 0));
        }
    // Card 72A: the graph's own window; the nodes it names ("node", "nodes") follow the ids given here.
    if (const auto* ui = root->get("ui"); ui && ui->isObject()) {
        json::Value u = *ui;
        std::function<void(json::Value&)> remap = [&](json::Value& v) {
            if (v.isObject()) {
                for (auto& [key, x] : v.fields) {
                    if (key == "node" && x.isNumber()) {
                        if (const auto it = ids.find(NodeId(x.n)); it != ids.end()) x.n = double(it->second);
                    } else if (key == "nodes" && x.isArray()) {
                        for (json::Value& e : x.items)
                            if (const auto it = e.isNumber() ? ids.find(NodeId(e.n)) : ids.end(); it != ids.end()) e.n = double(it->second);
                    } else
                        remap(x);
                }
            } else if (v.isArray())
                for (json::Value& e : v.items) remap(e);
        };
        remap(u);
        g.setUi(json::write(u));
    }
    g.adoptStates(graph);  // undo and redo: what did not change is not computed again
    g.continueRevisionFrom(graph.revision());  // whoever watches the revision sees the change
    graph = std::move(g);
    return true;
}

void GraphUndo::record(const Graph& graph, const std::string& name)
{
    m_undo.push_back({name, writeGraph(graph, 0)});
    if (m_undo.size() > kLimit) m_undo.erase(m_undo.begin());
    m_redo.clear();
}

bool GraphUndo::undo(Graph& graph)
{
    if (m_undo.empty()) return false;
    Entry e = std::move(m_undo.back());
    m_undo.pop_back();
    m_redo.push_back({e.name, writeGraph(graph, 0)});
    return readGraph(e.text, graph);
}

bool GraphUndo::redo(Graph& graph)
{
    if (m_redo.empty()) return false;
    Entry e = std::move(m_redo.back());
    m_redo.pop_back();
    m_undo.push_back({e.name, writeGraph(graph, 0)});
    return readGraph(e.text, graph);
}

void GraphUndo::clear()
{
    m_undo.clear();
    m_redo.clear();
}

}  // namespace dn::nodes
