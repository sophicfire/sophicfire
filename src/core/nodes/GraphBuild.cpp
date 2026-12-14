// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 34E (docs/commands/ai_freeform.md): a node graph set up in one request, parameters by name, templates.
#include "core/nodes/GraphBuild.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <set>
#include <sstream>

#include "core/nodes/DataTree.h"
#include "core/nodes/NodeKinds.h"
#include "core/nodes/ScriptNode.h"
#include "core/nodes/ModelRefs.h"  // card 37A
#include "core/nodes/Subnet.h"

namespace dn::nodes {

namespace {

std::string lower(std::string s)
{
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string trim(const std::string& s)
{
    size_t a = 0, b = s.size();
    while (a < b && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
    return s.substr(a, b - a);
}

std::string numText(double v)
{
    std::ostringstream s;
    s.precision(12);
    s << v;
    return s.str();
}

bool validName(const std::string& n)
{
    if (n.empty() || std::isdigit(static_cast<unsigned char>(n[0]))) return false;
    return std::all_of(n.begin(), n.end(), [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '-'; });
}

// A port of the kind by name; any case when no exact match.
const Port* portNamed(const std::vector<Port>& ports, const std::string& name)
{
    for (const Port& p : ports)
        if (p.name == name) return &p;
    for (const Port& p : ports)
        if (lower(p.name) == lower(name)) return &p;
    return nullptr;
}

std::string portList(const std::vector<Port>& ports)
{
    std::string s;
    for (const Port& p : ports) s += (s.empty() ? "" : ", ") + p.name;
    return s.empty() ? std::string("none") : s;
}

// One JSON value as the port reads it: text as typed (';' separates several), a number, Yes/No, a list (one value per
// element; three numbers are one point).
// Card 46D: a text written on several lines and read whole (Element Code's and Element Python's Code) is one value as
// typed: ';' ends a statement there and may stand in a comment ("# south faces; the rest stay"), so it does not split.
std::optional<Data> valuesFor(const json::Value& v, Type type, std::string& why, bool wholeText = false)
{
    auto one = [&](const std::string& typed) -> std::optional<Value> {
        if (type == Type::Any) return readInput(typed);
        return convert(Value::text(typed), type);
    };
    Data d;
    if (v.isString() && wholeText) {
        d.push_back(Value::text(v.s));
        return d;
    }
    if (v.isString()) {
        for (const std::string& part : type == Type::Text ? splitTextValues(v.s) : splitValues(v.s)) {  // card 77H: " " stays a space
            const auto x = one(part);
            if (!x) return why = "\"" + part + "\" is not a " + typeName(type), std::nullopt;
            d.push_back(*x);
        }
        return d;
    }
    if (v.isNumber()) {
        const auto x = type == Type::Any ? std::optional<Value>(Value::number(v.n)) : convert(Value::number(v.n), type);
        if (!x) return why = numText(v.n) + " is not a " + typeName(type), std::nullopt;
        d.push_back(*x);
        return d;
    }
    if (v.isBool()) {
        const auto x = type == Type::Any ? std::optional<Value>(Value::boolean(v.b)) : convert(Value::boolean(v.b), type);
        if (!x) return why = std::string(v.b ? "Yes" : "No") + " is not a " + typeName(type), std::nullopt;
        d.push_back(*x);
        return d;
    }
    if (v.isArray()) {
        const bool point = (v.items.size() == 2 || v.items.size() == 3) &&
                           std::all_of(v.items.begin(), v.items.end(), [](const json::Value& x) { return x.isNumber(); }) &&
                           (type == Type::Point || type == Type::Vector || type == Type::Plane || type == Type::Any || type == Type::Geometry);
        if (point) {
            std::string t;
            for (const auto& x : v.items) t += (t.empty() ? "" : ",") + numText(x.n);
            const auto x = one(t);
            if (!x) return why = "[" + t + "] is not a " + typeName(type), std::nullopt;
            d.push_back(*x);
            return d;
        }
        for (const auto& item : v.items) {
            std::optional<Data> sub;
            if (item.isString()) {  // one value per element: ';' inside it stays ("{0;0;4}")
                const auto x = one(item.s);
                if (!x) return why = "\"" + item.s + "\" is not a " + typeName(type), std::nullopt;
                d.push_back(*x);
                continue;
            }
            sub = valuesFor(item, type, why);
            if (!sub) return std::nullopt;
            d.insert(d.end(), sub->begin(), sub->end());
        }
        return d;
    }
    why = "a value is text, a number, Yes/No or a list";
    return std::nullopt;
}

// "a.Out -> b.In [graft,flatten]" read into its four names and the modifier words.
struct LinkSpec {
    std::string from, out, to, in, mods;
    bool hasMods = false;
};

std::optional<LinkSpec> readLinkText(const std::string& text, std::string& why)
{
    std::string t = trim(text);
    LinkSpec l;
    if (const auto b = t.find('['); b != std::string::npos && t.back() == ']') {
        l.mods = trim(t.substr(b + 1, t.size() - b - 2));
        l.hasMods = true;
        t = trim(t.substr(0, b));
    }
    const auto arrow = t.find("->");
    if (arrow == std::string::npos) return why = "a link is written \"a.Output -> b.Input\" (optionally \" [graft]\")", std::nullopt;
    const std::string a = trim(t.substr(0, arrow)), b = trim(t.substr(arrow + 2));
    const auto da = a.find('.'), db = b.find('.');
    if (da == std::string::npos || db == std::string::npos) return why = "\"" + text + "\": each side is node.Port", std::nullopt;
    l.from = trim(a.substr(0, da)), l.out = trim(a.substr(da + 1));
    l.to = trim(b.substr(0, db)), l.in = trim(b.substr(db + 1));
    return l;
}

// "b.In": a node and one of its inputs.
std::optional<std::pair<std::string, std::string>> readPortRef(const std::string& text)
{
    const std::string t = trim(text);
    const auto d = t.find('.');
    if (d == std::string::npos) return std::nullopt;
    return std::pair{trim(t.substr(0, d)), trim(t.substr(d + 1))};
}

std::string refText(const json::Value& v)
{
    if (v.isNumber()) return numText(v.n);
    return v.isString() ? trim(v.s) : std::string();
}

unsigned modsFrom(const std::string& text, std::string& why, bool& ok)
{
    ok = true;
    std::vector<std::string> words;
    std::string w;
    std::stringstream s(text);
    while (std::getline(s, w, ',')) {
        w = lower(trim(w));
        if (w.empty()) continue;
        if (!isModifierWord(w)) {
            ok = false;
            why = "no modifier \"" + w + "\" (graft, flatten, simplify, reverse)";
            return 0;
        }
        words.push_back(w);
    }
    return modifiersFromWords(words);
}

bool sliderLike(const std::string& kind) { return kind == "slider" || kind == "number" || kind == "integer"; }

// A slider set to a value outside its range: the range widens to take it (said in a note); Min / Max given in the same
// request count.
void widenSlider(Graph& g, NodeId id, const std::string& name, std::vector<std::string>& notes)
{
    const Node* n = g.node(id);
    if (!n || n->kind != "slider") return;
    auto num = [&](const char* port) {
        const Data d = g.inputData(id, port);
        const auto v = d.empty() ? std::nullopt : convert(d[0], Type::Number);
        return v && v->asNumber() ? *v->asNumber() : 0.0;
    };
    const double lo = num("Min"), hi = num("Max"), v = num("Value");
    if (v < std::min(lo, hi)) {
        g.setValue(id, "Min", {Value::number(v)});
        notes.push_back(name + ": Min lowered from " + numText(lo) + " to " + numText(v) + " to take the value");
    } else if (v > std::max(lo, hi)) {
        g.setValue(id, "Max", {Value::number(v)});
        notes.push_back(name + ": Max raised from " + numText(hi) + " to " + numText(v) + " to take the value");
    }
}

}  // namespace

NodeId findNamedNode(const Graph& g, const std::string& refIn, std::string* why)
{
    const std::string ref = trim(refIn);
    if (ref.empty()) return 0;
    if (std::all_of(ref.begin(), ref.end(), [](char c) { return std::isdigit(static_cast<unsigned char>(c)); })) {
        const NodeId id = NodeId(std::stoull(ref));
        return g.node(id) ? id : 0;
    }
    std::vector<NodeId> found;
    for (const Node& n : g.nodes())
        if (!isSubnetIo(n) && lower(n.prop("name")) == lower(ref)) found.push_back(n.id);
    if (found.size() > 1 && why) {
        *why = "\"" + ref + "\" names " + std::to_string(found.size()) + " nodes (";
        for (size_t i = 0; i < found.size(); ++i) *why += (i ? ", " : "") + std::to_string(found[i]);
        *why += "): use the id";
    }
    return found.size() == 1 ? found[0] : 0;
}

BuildResult buildGraph(Graph& g, const json::Value& request, const BuildOptions& options)
{
    BuildResult r;
    auto fail = [&](const std::string& why) {
        r.ok = false;
        r.error = why;
        return r;
    };
    if (!request.isObject()) return fail("the request is an object with nodes, links, disconnect, remove, clear");
    for (const auto& [key, v] : request.fields)
        if (key != "nodes" && key != "links" && key != "disconnect" && key != "remove" && key != "clear")
            return fail("unknown key \"" + key + "\" (nodes, links, disconnect, remove, clear)");
    if (request.flag("clear")) {
        std::vector<NodeId> all;
        for (const Node& n : g.nodes()) all.push_back(n.id);
        for (NodeId id : all) g.remove(id), r.removed.push_back(id);
    }
    std::map<std::string, NodeId> local;  // lower-case name -> id, for this request
    auto resolve = [&](const std::string& refIn, std::string& why) -> NodeId {
        const std::string ref = trim(refIn);
        if (auto it = local.find(lower(options.prefix + ref)); it != local.end()) return it->second;
        if (auto it = local.find(lower(ref)); it != local.end()) return it->second;
        std::string many;
        NodeId id = findNamedNode(g, options.prefix + ref, &many);
        if (!id && many.empty()) id = findNamedNode(g, ref, &many);
        if (!id) why = many.empty() ? "no node \"" + ref + "\" (not named in this request nor in the graph; an id is a number)" : many;
        return id;
    };
    auto named = [&](const std::string& name, NodeId id) {
        for (auto& [n, i] : r.names)
            if (n == name) return void(i = id);
        r.names.emplace_back(name, id);
    };

    // ---- remove first (a request may replace a node by one of the same name)
    if (const json::Value* rm = request.get("remove")) {
        if (!rm->isArray()) return fail("remove is a list of node names or ids");
        for (const auto& x : rm->items) {
            std::string why;
            const NodeId id = resolve(refText(x), why);
            if (!id) return fail("remove: " + why);
            g.remove(id);
            r.removed.push_back(id);
        }
    }

    // ---- nodes: new ones (kind given) and changes to ones there (no kind)
    const json::Value* nodes = request.get("nodes");
    if (nodes && !nodes->isArray()) return fail("nodes is a list of {name, kind, set, props, preview, watch}");
    std::vector<NodeId> fresh;
    if (nodes)
        for (size_t i = 0; i < nodes->items.size(); ++i) {
            const json::Value& e = nodes->items[i];
            const std::string at = "nodes[" + std::to_string(i) + "]";
            if (!e.isObject()) return fail(at + " is not an object");
            for (const auto& [key, v] : e.fields)
                if (key != "name" && key != "kind" && key != "id" && key != "set" && key != "props" && key != "preview" && key != "watch" &&
                    key != "x" && key != "y" && key != "mods" && key != "refs" && key != "inside" && key != "port" && key != "type" &&
                    key != "collapsed")
                    return fail(at + ": unknown key \"" + key + "\" (name, kind, id, set, props, preview, watch, collapsed, mods, refs, inside, port, type, x, y)");
            std::string name = e.get("name") ? refText(*e.get("name")) : std::string();
            const std::string kind = e.str("kind");
            NodeId id = 0;
            if (!kind.empty()) {
                if (!name.empty() && !validName(name)) return fail(at + ": a name is letters, digits, _ and - (not starting with a digit): \"" + name + "\"");
                const NodeKind* k = findKind(kind);
                if (!k || kindPrivate(kind)) return fail(at + ": no node kind \"" + kind + "\" (nodes_kinds finds kinds by words)");
                const bool io = kind == kSubnetInput || kind == kSubnetOutput;
                if (io && !options.inside)
                    return fail(at + ": subnet inputs and outputs are made inside a subnet or loop (a node's \"inside\"), or by op=subnet");
                if (options.allowKind)
                    if (const std::string why = options.allowKind(*k); !why.empty()) return fail(at + ": " + why);
                const std::string full = name.empty() ? std::string() : options.prefix + name;
                if (!full.empty()) {
                    if (local.count(lower(full))) return fail(at + ": the name \"" + name + "\" is given twice in this request");
                    std::string many;
                    if (findNamedNode(g, full, &many) || !many.empty())
                        return fail(at + ": the graph already has a node named \"" + full + "\" (leave out kind to change it, or remove it first)");
                }
                id = g.add(kind, e.num("x", 0), e.num("y", 0));
                if (!id) return fail(at + ": could not add a " + kind);
                if (!full.empty()) {
                    g.setProp(id, "name", full, false);
                    local[lower(full)] = id;
                    named(name, id);
                }
                // Card 38A: a Subnet Input / Output's port: its name (else the node's name) and type.
                if (io) {
                    const std::string port = e.str("port").empty() ? name : e.str("port");
                    if (port.empty()) return fail(at + ": a " + kind + " needs a port (its name)");
                    g.setProp(id, "name", port, false);
                    const std::string type = e.str("type").empty() ? std::string("Any") : e.str("type");
                    g.setProp(id, "type", type, false);
                }
                r.added.push_back(id);
                if (!e.get("x")) fresh.push_back(id);
            } else {
                std::string ref = name;
                if (const json::Value* idv = e.get("id")) ref = refText(*idv);
                if (ref.empty()) return fail(at + ": give kind (a new node) or name / id (a node already there)");
                std::string why;
                id = resolve(ref, why);
                if (!id) return fail(at + ": " + why + "; give kind to add it");
                if (!name.empty()) named(name, id);
                if (std::find(r.added.begin(), r.added.end(), id) == r.added.end() &&
                    std::find(r.edited.begin(), r.edited.end(), id) == r.edited.end())
                    r.edited.push_back(id);
            }
            const NodeKind* k = g.kindOf(id);
            const std::string label = name.empty() ? std::to_string(id) : name;
            // Card 38A: a subnet's or Loop's inside first (it decides the node's ports), as a request of its own.
            if (const json::Value* inside = e.get("inside")) {
                const Node* sn = g.node(id);
                if (!sn || !isSubnetNode(*sn)) return fail(label + ": inside goes on a subnet or loop node");
                Graph inner;
                std::string why;
                if (!innerGraphOf(g, id, inner, &why)) return fail(label + ": " + why);
                BuildOptions o = options;
                o.inside = true;
                o.prefix.clear();
                const BuildResult ir = buildGraph(inner, *inside, o);
                if (!ir.ok) return fail(label + " inside: " + ir.error);
                if (!setInnerGraph(g, id, inner)) return fail(label + ": its inside could not be set");
                for (const std::string& n : ir.notes) r.notes.push_back(label + " inside: " + n);
                k = g.kindOf(id);
            }
            if ((e.get("port") || e.get("type")) && !(g.node(id)->kind == kSubnetInput || g.node(id)->kind == kSubnetOutput))
                return fail(label + ": port and type go on subnet.in and subnet.out nodes (inside a subnet or loop)");
            // Settings first (an Expression's text decides its ports), then inputs in the order given.
            if (const json::Value* props = e.get("props")) {
                if (!props->isObject()) return fail(at + ": props is an object of setting: value");
                for (const auto& [key, v] : props->fields) {
                    if (options.allowProp)
                        if (const std::string why = options.allowProp(*g.node(id), key); !why.empty()) return fail(label + ": " + why);
                    const std::string text = v.isString() ? v.s : v.isNumber() ? numText(v.n) : v.isBool() ? (v.b ? "1" : "0") : json::write(v);
                    g.setProp(id, key, text, true);
                }
                // Card 38A: a script node's ports given as settings make its kind (its inputs and outputs) follow them.
                if (const Node* sn = g.node(id); sn && isScriptNode(*sn) && (props->get("script.inputs") || props->get("script.outputs"))) {
                    std::string why;
                    if (!setScriptSpec(g, id, scriptSpecOf(*sn), &why)) return fail(label + ": " + why);
                    k = g.kindOf(id);
                }
            }
            if (const json::Value* set = e.get("set")) {
                if (!set->isObject()) return fail(at + ": set is an object of input: value");
                bool touchedSlider = false;
                for (const auto& [port, v] : set->fields) {
                    k = g.kindOf(id);  // an Expression may have changed its ports
                    const Port* p = k ? portNamed(k->inputs, port) : nullptr;
                    if (!p) return fail(label + " (" + (k ? k->key : "?") + ") has no input \"" + port + "\" (its inputs: " + (k ? portList(k->inputs) : "") + ")");
                    std::string why;
                    const auto d = valuesFor(v, p->type, why, p->type == Type::Text && p->multiline && p->wholeList);  // card 46D
                    if (!d) return fail(label + "." + p->name + ": " + why);
                    g.setValue(id, p->name, *d);
                    touchedSlider = touchedSlider || lower(p->name) == "value";
                }
                if (touchedSlider) widenSlider(g, id, label, r.notes);
            }
            if (const json::Value* mods = e.get("mods")) {  // {"Z": "graft"}: an input's modifiers
                if (!mods->isObject()) return fail(at + ": mods is an object of input: \"graft\"");
                for (const auto& [port, v] : mods->fields) {
                    k = g.kindOf(id);
                    const Port* p = k ? portNamed(k->inputs, port) : nullptr;
                    if (!p) return fail(label + " has no input \"" + port + "\" (its inputs: " + (k ? portList(k->inputs) : "") + ")");
                    std::string why;
                    bool ok = true;
                    const unsigned m = modsFrom(v.isString() ? v.s : std::string(), why, ok);
                    if (!ok) return fail(label + "." + p->name + ": " + why);
                    g.setModifiers(id, false, p->name, m);
                }
            }
            if (const json::Value* rv = e.get("refs")) {  // card 37A: a Pick from Model node's objects
                if (g.node(id)->kind != kPickKind) return fail(label + ": refs go on a Pick from Model node (kind model.pick)");
                if (!rv->isObject()) return fail(label + ": refs is {\"object_ids\": [ids]} or {\"name\": .., \"layer\": .., \"type\": ..}");
                for (const auto& [key, v] : rv->fields)
                    if (key != "objects" && key != "object_ids" && key != "name" && key != "layer" && key != "type" && key != "mode")
                        return fail(label + ": refs has no \"" + key + "\" (object_ids, mode, name, layer, type)");
                const std::string byName = rv->str("name"), byLayer = rv->str("layer"), byType = rv->str("type"), mode = lower(rv->str("mode"));
                const json::Value* objs = rv->get("object_ids") ? rv->get("object_ids") : rv->get("objects");
                if (objs && (!byName.empty() || !byLayer.empty() || !byType.empty())) return fail(label + ": refs takes objects or name / layer / type, not both");
                if (!mode.empty() && mode != "replace" && mode != "add" && mode != "remove") return fail(label + ": refs mode is replace, add or remove");
                g.setProp(id, kRefName, byName, false);
                g.setProp(id, kRefLayer, byLayer, false);
                g.setProp(id, kRefType, byType, false);
                if (objs) {
                    if (!options.objectRefs) return fail(label + ": refs objects need the model");
                    std::vector<long long> ids;
                    for (const auto& x : objs->isArray() ? objs->items : std::vector<json::Value>{*objs}) {
                        if (!x.isNumber()) return fail(label + ": refs objects are object ids (numbers, from get_scene)");
                        ids.push_back((long long)x.n);
                    }
                    std::string why;
                    const auto uuids = options.objectRefs(ids, why);
                    if (!why.empty()) return fail(label + ": " + why);
                    const RefEdit how = mode == "add" ? RefEdit::Add : mode == "remove" ? RefEdit::Remove : RefEdit::Replace;
                    g.setRefs(id, editRefs(g.node(id)->refs, uuids, how));
                } else {
                    g.setRefs(id, {});
                }
            }
            if (const json::Value* pv = e.get("preview")) g.setPreview(id, pv->isBool() ? pv->b : pv->n != 0);
            if (const json::Value* cv = e.get("collapsed")) g.setCollapsed(id, cv->isBool() ? cv->b : cv->n != 0);  // card 58F
            if (const json::Value* w = e.get("watch")) {  // true (every output), an output's name, or several "A,B"
                std::string out = w->isString() ? trim(w->s) : (w->isBool() && w->b) || (w->isNumber() && w->n != 0) ? "*" : "";
                if (!out.empty() && out != "*") {
                    std::string names, part;
                    std::stringstream parts(out);
                    while (std::getline(parts, part, ',')) {
                        if (trim(part).empty()) continue;
                        const Port* p = k ? portNamed(k->outputs, trim(part)) : nullptr;
                        if (!p) return fail(label + " has no output \"" + trim(part) + "\" to watch (its outputs: " + (k ? portList(k->outputs) : "") + ")");
                        names += (names.empty() ? "" : ",") + p->name;
                    }
                    out = names;
                }
                g.setProp(id, "watch", out, false);
            }
        }

    // ---- disconnect, then links
    if (const json::Value* dc = request.get("disconnect")) {
        if (!dc->isArray()) return fail("disconnect is a list of \"node.Input\"");
        for (const auto& x : dc->items) {
            const auto pr = x.isString() ? readPortRef(x.s) : std::nullopt;
            if (!pr) return fail("disconnect: \"" + refText(x) + "\" is not node.Input");
            std::string why;
            const NodeId id = resolve(pr->first, why);
            if (!id) return fail("disconnect: " + why);
            const NodeKind* k = g.kindOf(id);
            const Port* p = k ? portNamed(k->inputs, pr->second) : nullptr;
            if (!p) return fail("disconnect: " + pr->first + " has no input \"" + pr->second + "\"");
            g.disconnect(id, p->name);
        }
    }
    if (const json::Value* links = request.get("links")) {
        if (!links->isArray()) return fail("links is a list of \"a.Output -> b.Input\" (or {from, out, to, in, mods})");
        // Card 38A: several links into one input in a request all stay, in the order given (the input takes them in
        // that order). The first one into an input replaces what it took before the request, unless it says "add": true.
        std::set<std::pair<NodeId, std::string>> wired;
        for (size_t i = 0; i < links->items.size(); ++i) {
            const json::Value& x = links->items[i];
            std::string why;
            std::optional<LinkSpec> l;
            if (x.isString()) l = readLinkText(x.s, why);
            else if (x.isObject()) {
                LinkSpec s{refText(x.get("from") ? *x.get("from") : json::Value()), x.str("out"), refText(x.get("to") ? *x.get("to") : json::Value()),
                           x.str("in"), x.str("mods"), x.get("mods") != nullptr};
                if (s.from.empty() || s.out.empty() || s.to.empty() || s.in.empty()) why = "a link object has from, out, to, in (and mods)";
                else l = s;
            } else why = "a link is text \"a.Output -> b.Input\" or an object";
            const std::string at = "links[" + std::to_string(i) + "]";
            if (!l) return fail(at + ": " + why);
            const NodeId from = resolve(l->from, why);
            if (!from) return fail(at + ": " + why);
            const NodeId to = resolve(l->to, why);
            if (!to) return fail(at + ": " + why);
            const NodeKind *kf = g.kindOf(from), *kt = g.kindOf(to);
            const Port* po = kf ? portNamed(kf->outputs, l->out) : nullptr;
            const Port* pi = kt ? portNamed(kt->inputs, l->in) : nullptr;
            if (!po) return fail(at + ": " + l->from + " (" + (kf ? kf->key : "?") + ") has no output \"" + l->out + "\" (its outputs: " + (kf ? portList(kf->outputs) : "") + ")");
            if (!pi) return fail(at + ": " + l->to + " (" + (kt ? kt->key : "?") + ") has no input \"" + l->in + "\" (its inputs: " + (kt ? portList(kt->inputs) : "") + ")");
            bool ok = true;
            const unsigned mods = l->hasMods ? modsFrom(l->mods, why, ok) : 0;
            if (!ok) return fail(at + ": " + why);
            const bool add = !wired.insert({to, pi->name}).second || (x.isObject() && x.get("add") && x.get("add")->isBool() && x.get("add")->b);
            if (!(add ? g.addLink(from, po->name, to, pi->name, &why) : g.connect(from, po->name, to, pi->name, &why))) return fail(at + ": " + why);
            // The modifiers with the link, in the same step (card N-A): the pairing is never computed without them.
            if (l->hasMods) g.setModifiers(to, false, pi->name, mods);
            ++r.links;
        }
    }

    // ---- place the new nodes left to right by how far down the links they are
    if (!fresh.empty()) {
        std::map<NodeId, int> depth;
        const std::set<NodeId> isFresh(fresh.begin(), fresh.end());
        for (NodeId id : g.order()) {
            int d = 0;
            for (const Link& l : g.links())
                if (l.to == id && isFresh.count(l.from)) d = std::max(d, depth[l.from] + 1);
            depth[id] = d;
        }
        std::map<int, int> rows;
        for (NodeId id : fresh) {
            const int d = depth[id];
            const int row = rows[d]++;
            g.move(id, options.x + 260.0 * d, options.y + 150.0 * row);
        }
    }
    r.ok = true;
    return r;
}

BuildResult setParams(Graph& g, const json::Value& values)
{
    BuildResult r;
    if (!values.isObject() || values.fields.empty()) {
        r.error = "values is an object of parameter: value ({\"columns\": 16})";
        return r;
    }
    struct Set {
        NodeId id;
        std::string port;
        Data data;
        std::string name;
    };
    std::vector<Set> sets;
    for (const auto& [name, v] : values.fields) {
        std::string why;
        const NodeId id = findNamedNode(g, name, &why);
        const Node* n = id ? g.node(id) : nullptr;
        if (!n) {
            std::string names;
            for (const Node& x : g.nodes())
                if (sliderLike(x.kind) && !x.prop("name").empty()) names += (names.empty() ? "" : ", ") + x.prop("name");
            r.error = why.empty() ? "no parameter \"" + name + "\" (the graph's named sliders and numbers: " + (names.empty() ? "none" : names) + ")" : why;
            return r;
        }
        const NodeKind* k = g.kindOf(id);
        const Port* p = !k ? nullptr : n->kind == "slider" ? portNamed(k->inputs, "Value") : !k->inputs.empty() ? &k->inputs[0] : nullptr;
        if (!p) {
            r.error = "\"" + name + "\" is a " + n->kind + ", not a slider or number: set its inputs with op=build";
            return r;
        }
        const auto d = valuesFor(v, p->type, why);
        if (!d) {
            r.error = name + ": " + why;
            return r;
        }
        sets.push_back({id, p->name, *d, name});
    }
    // Every name found and every value read: now set them (nothing was changed when one was wrong).
    for (const auto& x : sets) {
        g.setValue(x.id, x.port, x.data);
        widenSlider(g, x.id, x.name, r.notes);
        r.edited.push_back(x.id);
        r.names.emplace_back(x.name, x.id);
    }
    r.ok = true;
    return r;
}

// ---- templates --------------------------------------------------------------------------------------------------

namespace {

const char* builtInTemplates()
{
    static const char* text =
#include "core/NodeTemplatesData.inc"
        ;
    return text;
}

std::vector<GraphTemplate> parseTemplates(const std::string& text)
{
    std::vector<GraphTemplate> out;
    const auto root = json::parse(text);
    const json::Value* list = root && root->isObject() ? root->get("templates") : nullptr;
    if (!list || !list->isArray()) return out;
    for (const auto& e : list->items) {
        if (!e.isObject()) continue;
        GraphTemplate t;
        t.name = e.str("name");
        t.what = e.str("what");
        t.bake = e.str("bake");
        t.tryChange = e.str("try");
        if (const auto* ps = e.get("params"); ps && ps->isArray())
            for (const auto& p : ps->items) {
                TemplateParam q;
                q.name = p.str("name");
                q.what = p.str("what");
                q.value = p.num("default");
                q.min = p.num("min", std::min(0.0, q.value));
                q.max = p.num("max", std::max(1.0, q.value * 2));
                q.integer = p.flag("integer");
                t.params.push_back(q);
            }
        if (const auto* ws = e.get("watch"); ws && ws->isArray())
            for (const auto& w : ws->items)
                if (w.isString()) t.watch.push_back(w.s);
        t.graph = json::Value::object();
        if (const auto* n = e.get("nodes")) t.graph.set("nodes", *n);
        if (const auto* l = e.get("links")) t.graph.set("links", *l);
        out.push_back(std::move(t));
    }
    return out;
}

}  // namespace

const std::vector<GraphTemplate>& graphTemplates()
{
    static const std::vector<GraphTemplate> all = parseTemplates(builtInTemplates());
    return all;
}

const GraphTemplate* findGraphTemplate(const std::string& name)
{
    for (const auto& t : graphTemplates())
        if (lower(t.name) == lower(trim(name))) return &t;
    return nullptr;
}

std::optional<json::Value> templateRequest(const GraphTemplate& t, const json::Value* params, std::string* why)
{
    if (params && !params->isNull() && !params->isObject()) {
        if (why) *why = "params is an object of parameter: value";
        return std::nullopt;
    }
    if (params && params->isObject())
        for (const auto& [name, v] : params->fields) {
            const bool known = std::any_of(t.params.begin(), t.params.end(), [&](const TemplateParam& p) { return lower(p.name) == lower(name); });
            if (!known) {
                std::string names;
                for (const auto& p : t.params) names += (names.empty() ? "" : ", ") + p.name;
                if (why) *why = "the template " + t.name + " has no parameter \"" + name + "\" (its parameters: " + names + ")";
                return std::nullopt;
            }
            if (!v.isNumber()) {
                if (why) *why = "parameter " + name + " takes a number";
                return std::nullopt;
            }
        }
    json::Value nodes = json::Value::array();
    double y = 0;
    for (const auto& p : t.params) {
        double v = p.value;
        if (params && params->isObject())
            for (const auto& [name, x] : params->fields)
                if (lower(name) == lower(p.name)) v = x.n;
        if (p.integer) v = std::round(v);
        json::Value n = json::Value::object();
        n.set("name", json::Value::string(p.name));
        n.set("kind", json::Value::string("slider"));
        json::Value set = json::Value::object();
        set.set("Min", json::Value::number(std::min(p.min, v)));
        set.set("Max", json::Value::number(std::max(p.max, v)));
        set.set("Value", json::Value::number(v));
        n.set("set", std::move(set));
        if (p.integer) {
            json::Value props = json::Value::object();
            props.set("slider.decimals", json::Value::string("0"));
            n.set("props", std::move(props));
        }
        n.set("preview", json::Value::boolean(false));
        n.set("x", json::Value::number(-300));
        n.set("y", json::Value::number(y));
        y += 110;
        nodes.push(std::move(n));
    }
    std::set<std::string> watched;
    for (const std::string& w : t.watch) watched.insert(w.substr(0, w.find('.')));
    if (const json::Value* ns = t.graph.get("nodes"))
        for (json::Value n : ns->items) {
            const std::string name = n.str("name");
            if (watched.count(name)) {
                std::string outs;
                for (const std::string& w : t.watch)
                    if (w.substr(0, w.find('.')) == name) {
                        if (w.find('.') == std::string::npos) outs = "*";
                        else if (outs != "*") outs += (outs.empty() ? "" : ",") + w.substr(w.find('.') + 1);
                    }
                n.set("watch", json::Value::string(outs));
            }
            if (!t.bake.empty() && name == t.bake) {  // the node op=params ... bake=true bakes
                json::Value props = n.get("props") ? *n.get("props") : json::Value::object();
                props.set("bake", json::Value::string("yes"));
                n.set("props", std::move(props));
            }
            nodes.push(std::move(n));
        }
    json::Value req = json::Value::object();
    req.set("nodes", std::move(nodes));
    if (const json::Value* l = t.graph.get("links")) req.set("links", *l);
    return req;
}

json::Value templateJson(const GraphTemplate& t)
{
    json::Value o = json::Value::object();
    o.set("name", json::Value::string(t.name));
    o.set("what", json::Value::string(t.what));
    json::Value ps = json::Value::array();
    for (const auto& p : t.params) {
        json::Value q = json::Value::object();
        q.set("name", json::Value::string(p.name));
        q.set("default", json::Value::number(p.value));
        q.set("range", json::Value::string(numText(p.min) + " .. " + numText(p.max)));
        if (p.integer) q.set("integer", json::Value::boolean(true));
        q.set("what", json::Value::string(p.what));
        ps.push(std::move(q));
    }
    o.set("params", std::move(ps));
    json::Value ws = json::Value::array();
    for (const auto& w : t.watch) ws.push(json::Value::string(w));
    o.set("reports", std::move(ws));
    if (!t.bake.empty()) o.set("bake", json::Value::string(t.bake));
    if (!t.tryChange.empty()) o.set("try", json::Value::string(t.tryChange));
    int n = 0;
    if (const json::Value* ns = t.graph.get("nodes")) n = int(ns->items.size());
    o.set("nodes", json::Value::number(double(n + int(t.params.size()))));
    return o;
}

}  // namespace dn::nodes

// ---- card 37A (docs/commands/batch37_plan.md): templates found by words (find_commands) and listed in get_guide

namespace dn::nodes {

std::vector<const GraphTemplate*> templatesForQuery(const std::string& query)
{
    static const std::set<std::string> skip = {"the", "and", "with", "for", "along", "from", "into", "onto", "that", "make", "made", "some", "each"};
    std::vector<std::string> words;
    std::string w;
    for (char c : lower(query) + " ") {
        if (std::isalnum((unsigned char)c)) w += c;
        else {
            if (w.size() >= 3 && !skip.count(w)) words.push_back(w);
            w.clear();
        }
    }
    const bool asked = std::find(words.begin(), words.end(), "template") != words.end() ||
                       std::find(words.begin(), words.end(), "templates") != words.end();
    std::vector<std::pair<int, const GraphTemplate*>> hits;
    for (const auto& t : graphTemplates()) {
        std::string name = lower(t.name);
        std::replace(name.begin(), name.end(), '_', ' ');
        const std::string what = lower(t.what);
        int score = 0;
        for (const std::string& x : words) {
            if (x == "template" || x == "templates") continue;
            // "panel" finds "panels"; "components" finds "component" too.
            const std::string stem = x.size() > 4 && x.back() == 's' ? x.substr(0, x.size() - 1) : x;
            if (name.find(stem) != std::string::npos) score += 2;
            else if (what.find(stem) != std::string::npos) score += 1;
        }
        if (score >= 3 || (asked && (score > 0 || words.size() <= 2))) hits.emplace_back(score, &t);
    }
    std::stable_sort(hits.begin(), hits.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
    std::vector<const GraphTemplate*> out;
    for (const auto& h : hits) out.push_back(h.second);
    return out;
}

std::string templateLine(const GraphTemplate& t)
{
    std::string ps;
    for (const auto& p : t.params) ps += (ps.empty() ? "" : ", ") + p.name;
    return "- nodes op=template name=" + t.name + ": " + t.what + " Parameters (sliders; op=params values={...} changes them): " + ps + ".";
}

std::string templatesGuideText()
{
    std::string s = "## Templates\n\nReady-made graphs loaded in one call: nodes op=template name=NAME params={...} (bake=true bakes; "
                    "offset=[x,y,z] or at=[x,y,z] places the bake); then nodes op=params values={...} bake=true replace=true. The node "
                    "editor's Templates button loads the same graphs. nodes op=templates lists them with defaults and ranges.\n\n";
    for (const auto& t : graphTemplates()) s += templateLine(t) + "\n";
    return s;
}

}  // namespace dn::nodes
