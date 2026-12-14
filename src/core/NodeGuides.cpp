// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Batch 27D: the node guides (docs/commands/mcp_ai_modeling.md).
#include "core/NodeGuides.h"

#include <cmath>

#include <cstdio>
#include "core/NodeKindLookup.h"  // card 44F

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <fstream>
#include <sstream>

#include "core/CommandSearch.h"
#include "core/nodes/GraphBuild.h"
#include "core/nodes/Json.h"
#include "core/nodes/NodeKinds.h"
#include "core/nodes/ScriptNode.h"

namespace dn {

namespace {

// Built in from data/mcp/node_guides.json by CMake.
const char* builtInGuides()
{
    static const char* text =
#include "core/NodeGuidesData.inc"
        ;
    return text;
}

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

std::vector<std::pair<std::string, std::string>> pairs(const json::Value* v)
{
    std::vector<std::pair<std::string, std::string>> out;
    if (!v || !v->isObject()) return out;
    for (const auto& [k, x] : v->fields) {
        if (x.isString()) out.emplace_back(k, x.s);
        else if (x.isNumber()) {
            std::ostringstream s;
            s << x.n;
            out.emplace_back(k, s.str());
        } else if (x.isBool())
            out.emplace_back(k, x.b ? "Yes" : "No");
    }
    return out;
}

// "a.Line -> b.Curve"
std::optional<NodeGuideLink> readLink(const std::string& text)
{
    const auto arrow = text.find("->");
    if (arrow == std::string::npos) return std::nullopt;
    const std::string l = trim(text.substr(0, arrow)), r = trim(text.substr(arrow + 2));
    const auto dl = l.find('.'), dr = r.find('.');
    if (dl == std::string::npos || dr == std::string::npos) return std::nullopt;
    return NodeGuideLink{l.substr(0, dl), l.substr(dl + 1), r.substr(0, dr), r.substr(dr + 1)};
}

const nodes::Port* findPort(const std::vector<nodes::Port>& ports, const std::string& name)
{
    for (const auto& p : ports)
        if (p.name == name) return &p;
    return nullptr;
}

}  // namespace

std::string nodeGuidesText()
{
    if (const char* f = std::getenv("DNURBS_NODE_GUIDES"); f && *f) {
        std::ifstream in(f, std::ios::binary);
        if (in) {
            std::ostringstream s;
            s << in.rdbuf();
            return s.str();
        }
    }
    return builtInGuides();
}

std::vector<NodeGuide> parseNodeGuides(const std::string& text, std::string* why)
{
    std::vector<NodeGuide> out;
    const auto root = json::parse(text, why);
    if (!root) return out;
    const json::Value* list = root->isObject() ? root->get("guides") : &*root;
    if (!list || !list->isArray()) {
        if (why) *why = "no \"guides\" list";
        return out;
    }
    for (const auto& e : list->items) {
        if (!e.isObject()) continue;
        NodeGuide g;
        g.kind = e.str("kind");
        g.what = e.str("what");
        g.inputs = pairs(e.get("inputs"));
        g.outputs = pairs(e.get("outputs"));
        g.notes = e.str("notes");
        if (const auto* ex = e.get("example"); ex && ex->isObject()) {
            g.needs = ex->str("needs");
            if (const auto* su = ex->get("setup"); su && su->isArray())
                for (const auto& l : su->items)
                    if (l.isString()) g.setup.push_back(l.s);
            if (const auto* fs = ex->get("files"); fs && fs->isArray())
                for (const auto& f : fs->items)
                    if (f.isObject()) g.files.push_back({f.str("path"), f.str("text"), f.str("base64"), f.get("model") != nullptr});
            bool whole = false;  // settings or an inside: one build request
            if (const auto* ns = ex->get("nodes"); ns && ns->isArray())
                for (const auto& n : ns->items) {
                    if (!n.isObject()) continue;
                    g.nodes.push_back({n.str("name"), n.str("kind"), pairs(n.get("set")), {}});
                    if (const auto* pr = n.get("props"); pr && pr->isObject()) {
                        g.nodes.back().metres = pr->str("metres");
                        for (const auto& [key, v] : pr->fields) whole = whole || key != "metres";
                    }
                    whole = whole || n.get("inside") || n.get("refs") || n.get("mods");
                }
            if (whole) {
                json::Value b = json::Value::object();
                b.set("nodes", *ex->get("nodes"));
                if (const auto* ls = ex->get("links")) b.set("links", *ls);
                g.build = json::write(b);
            }
            if (const auto* ls = ex->get("links"); ls && ls->isArray())
                for (const auto& l : ls->items)
                    if (l.isString())
                        if (auto link = readLink(l.s)) g.links.push_back(*link);
            if (const auto* c = ex->get("check"); c && c->isObject()) {
                g.check.node = c->str("node");
                g.check.output = c->str("output");
                if (const auto* n = c->get("count"); n && n->isNumber()) g.check.count = int(n->n);
                if (const auto* v = c->get("values"); v && v->isArray())
                    for (const auto& x : v->items) {
                        if (x.isString()) g.check.values.push_back(x.s);
                        else if (x.isNumber()) {
                            std::ostringstream s;
                            s.precision(12);
                            s << x.n;
                            g.check.values.push_back(s.str());
                        } else if (x.isBool())
                            g.check.values.push_back(x.b ? "Yes" : "No");
                    }
                g.check.geometry = c->str("geometry");
                if (const auto* me = c->get("metres"); me && me->isBool()) g.check.metres = me->b;
            }
        }
        out.push_back(std::move(g));
    }
    return out;
}

const std::vector<NodeGuide>& nodeGuides()
{
    static const std::vector<NodeGuide> guides = parseNodeGuides(nodeGuidesText());
    return guides;
}

const NodeGuide* findNodeGuide(const std::string& keyOrName)
{
    const std::string n = lower(trim(keyOrName));
    for (const auto& g : nodeGuides())
        if (lower(g.kind) == n) return &g;
    for (const auto& g : nodeGuides())
        if (const nodes::NodeKind* k = nodes::findKind(g.kind); k && lower(k->name) == n) return &g;
    if (n.rfind("cmd:", 0) == 0)
        for (const auto& g : nodeGuides())
            if (g.kind == kCommandNodeGuide) return &g;
    return nullptr;
}

bool nodeGuideCovers(const NodeGuide& g, const std::string& key)
{
    return g.kind == key || (key.rfind("cmd:", 0) == 0 && g.kind == kCommandNodeGuide);
}

std::vector<NodeKindHit> searchNodeKinds(const std::string& query)
{
    const std::vector<std::string> words = searchWords(query);
    const std::string whole = lower(trim(query));
    std::vector<NodeKindHit> hits;
    for (const nodes::NodeKind& k : nodes::nodeKinds()) {
        if (nodes::kindPrivate(k.key) || nodes::kindHidden(k.key)) continue;
        const NodeGuide* guide = findNodeGuide(k.key);
        const bool ownGuide = guide && guide->kind == k.key;
        const std::string name = lower(k.name), key = lower(k.key);
        const std::string hay = lower(k.key + ' ' + k.name + ' ' + k.category + ' ' + k.group + ' ' + k.command + ' ' +
                                      nodes::kindDescription(k.key) + (ownGuide ? ' ' + guide->what : std::string()));
        NodeKindHit h{ownGuide ? 5 : 0, 0, &k};
        for (const std::string& w : words) {
            // The whole name is what was asked only when it is one word ("plane"); among several it is one of them.
            if (name == w || key == w) h.score += words.size() == 1 ? 100 : 40;
            if (name.find(w) != std::string::npos) h.score += 30;
            else if (key.find(w) != std::string::npos) h.score += 20;
            if (hay.find(w) != std::string::npos) ++h.found, h.score += 10;
        }
        if (!whole.empty() && name == whole) h.score += 200;
        if (!words.empty() && h.found == 0) continue;
        if (words.size() > 1 && h.found == int(words.size())) h.score += 40;  // every word found
        hits.push_back(h);
    }
    if (words.size() > 1) {
        int best = 0;
        for (const NodeKindHit& h : hits) best = std::max(best, h.found);
        const int need = (best + 1) / 2;
        hits.erase(std::remove_if(hits.begin(), hits.end(), [&](const NodeKindHit& h) { return h.found < need; }), hits.end());
    }
    // Card 44F: concept words naming one kind ("construct plane", "cross product") put it first; a query holding such words
    // among others lifts it.
    if (const std::string exact = kindForConcept(query); !exact.empty()) {
        auto it = std::find_if(hits.begin(), hits.end(), [&](const NodeKindHit& h) { return h.kind->key == exact; });
        if (it == hits.end())
            if (const nodes::NodeKind* k = nodes::findKind(exact); k && !nodes::kindPrivate(k->key) && !nodes::kindHidden(k->key))
                it = hits.insert(hits.end(), NodeKindHit{0, int(words.size()), k});
        if (it != hits.end()) it->score += 1000;
    } else if (words.size() > 1) {
        const std::string q = " " + lower(trim(query)) + " ";
        for (const auto& [phrase, key] : kindConcepts())
            if (q.find(" " + std::string(phrase) + " ") != std::string::npos)
                for (NodeKindHit& h : hits)
                    if (h.kind->key == key) h.score += 150;
    }
    std::stable_sort(hits.begin(), hits.end(), [](const NodeKindHit& a, const NodeKindHit& b) { return a.score > b.score; });
    return hits;
}

std::string nodePortsText(const nodes::NodeKind& kind, bool inputs)
{
    std::string s;
    for (const auto& p : inputs ? kind.inputs : kind.outputs) {
        if (!s.empty()) s += ", ";
        s += p.name + ":" + nodes::typeName(p.type);
        if (inputs && p.wholeList) s += " (list)";
    }
    return s;
}

namespace {
// Card 58H (batch58_scores item 14): a value written in metres in the model's units: every number in it times k ("60" ->
// "60000", "0,0,2" -> "0,0,2000", "24;16" -> "24000;16000"), at most 6 significant digits.
std::string scaledNumbers(const std::string& v, double k)
{
    std::string out, num;
    auto flush = [&] {
        if (num.empty()) return;
        char* end = nullptr;
        const double x = std::strtod(num.c_str(), &end);
        if (end && *end == 0) {
            char buf[64];
            std::snprintf(buf, sizeof buf, "%.6g", x * k);
            out += buf;
        } else out += num;
        num.clear();
    };
    for (char c : v) {
        if (std::isdigit(static_cast<unsigned char>(c)) || c == '.' || c == '-' || c == '+' || c == 'e' || c == 'E') num += c;
        else flush(), out += c;
    }
    flush();
    return out;
}
}  // namespace

std::string nodeGuideJson(const NodeGuide& g, const nodes::NodeKind& kind, double unitsPerMetre)
{
    auto note = [](const std::vector<std::pair<std::string, std::string>>& notes, const std::string& name) {
        for (const auto& [n, t] : notes)
            if (n == name) return t;
        return std::string();
    };
    json::Value o = json::Value::object();
    o.set("kind", json::Value::string(kind.key));
    o.set("name", json::Value::string(kind.name));
    o.set("category", json::Value::string(kind.category));
    o.set("what", json::Value::string(g.what));
    json::Value ins = json::Value::array();
    for (const auto& p : kind.inputs) {
        json::Value v = json::Value::object();
        v.set("name", json::Value::string(p.name));
        v.set("type", json::Value::string(nodes::typeName(p.type)));
        if (!p.defaults.empty()) {
            std::string d;
            for (const auto& x : p.defaults) d += (d.empty() ? "" : "; ") + nodes::toText(x);
            v.set("default", json::Value::string(d));
        }
        if (p.wholeList) v.set("whole_list", json::Value::boolean(true));
        if (p.optional) v.set("optional", json::Value::boolean(true));
        if (const std::string t = note(g.inputs, p.name); !t.empty()) v.set("what", json::Value::string(t));
        ins.push(std::move(v));
    }
    o.set("inputs", std::move(ins));
    json::Value outs = json::Value::array();
    for (const auto& p : kind.outputs) {
        json::Value v = json::Value::object();
        v.set("name", json::Value::string(p.name));
        v.set("type", json::Value::string(nodes::typeName(p.type)));
        if (const std::string t = note(g.outputs, p.name); !t.empty()) v.set("what", json::Value::string(t));
        outs.push(std::move(v));
    }
    o.set("outputs", std::move(outs));
    // The example as the calls that build it (`nodes` op=add, set, connect), with node names in place of the ids the
    // adds give back, and what it gives.
    json::Value steps = json::Value::array();
    // Card 77F: what the example needs first (a file, objects in the model), then a build request given whole.
    if (!g.needs.empty()) steps.push(json::Value::string("needs the " + g.needs + " permission"));
    for (const std::string& c : g.setup) steps.push(json::Value::string("run_command " + c));
    for (const NodeGuideFile& f : g.files)
        steps.push(json::Value::string(f.model ? "save that model as " + f.path + " (save_as, or run_command SaveACopy " + f.path + "; needs Full)"
                                       : !f.text.empty() ? "write the text file " + f.path + ":\n" + f.text
                                                         : "write the file " + f.path + " from this base64: " + f.base64));
    if (!g.build.empty()) steps.push(json::Value::string("build " + g.build));
    for (const auto& n : g.build.empty() ? g.nodes : std::vector<NodeGuideNode>{}) {
        steps.push(json::Value::string("add kind=" + n.kind + "  (call it " + n.name + ")"));
        for (const auto& [port, value] : n.set) {
            // Card 46A: a value written in metres says so (the AI's model may be in millimetres).
            const bool inMetres = !n.metres.empty() && ("," + n.metres + ",").find("," + port + ",") != std::string::npos;
            // Card 58H: with the model's units known, the value is given in them (the example runs as it is in any model).
            if (inMetres && unitsPerMetre > 0) {
                const std::string v = std::abs(unitsPerMetre - 1) < 1e-12 ? value : scaledNumbers(value, unitsPerMetre);
                steps.push(json::Value::string("set id=" + n.name + " port=" + port + " value=" + v + "  (" + value +
                                               " m, in the model's units)"));
                continue;
            }
            steps.push(json::Value::string("set id=" + n.name + " port=" + port + " value=" + value +
                                           (inMetres ? "  (metres: in the model's units, e.g. x1000 in a millimetre model)" : "")));
        }
    }
    // Card 77H: a second link into the same input is added beside the first (connect replaces unless add=true).
    for (size_t i = 0; g.build.empty() && i < g.links.size(); ++i) {
        const auto& l = g.links[i];
        const bool again = std::any_of(g.links.begin(), g.links.begin() + long(i), [&](const NodeGuideLink& e) { return e.to == l.to && e.in == l.in; });
        steps.push(json::Value::string("connect from=" + l.from + " out=" + l.out + " to=" + l.to + " in=" + l.in + (again ? " add=true" : "")));
    }
    json::Value ex = json::Value::object();
    ex.set("steps", std::move(steps));
    std::string gives = g.check.node + "." + g.check.output;
    if (g.check.count >= 0) gives += ": " + std::to_string(g.check.count) + " item" + (g.check.count == 1 ? "" : "s");
    if (!g.check.values.empty()) {
        gives += g.check.count >= 0 ? ", starting " : ": ";
        for (size_t i = 0; i < g.check.values.size(); ++i) gives += (i ? "; " : "") + (g.check.metres && unitsPerMetre > 0 && std::abs(unitsPerMetre - 1) > 1e-12 ? scaledNumbers(g.check.values[i], unitsPerMetre) : g.check.values[i]);
    }
    if (!g.check.geometry.empty()) gives += " (" + g.check.geometry + ")";
    ex.set("gives", json::Value::string(gives));
    o.set("example", std::move(ex));
    if (!g.notes.empty()) o.set("notes", json::Value::string(g.notes));
    return json::write(o, 2);
}

bool buildNodeGuideExample(const NodeGuide& g, nodes::Graph& graph, std::vector<std::pair<std::string, unsigned long long>>* idsOut,
                           std::string* why)
{
    std::vector<std::pair<std::string, unsigned long long>> ids;
    auto idOf = [&](const std::string& name) -> nodes::NodeId {
        for (const auto& [n, i] : ids)
            if (n == name) return i;
        return 0;
    };
    auto fail = [&](const std::string& w) {
        if (why) *why = w;
        return false;
    };
    if (!g.build.empty()) {  // card 77F: as nodes op=build makes it
        const auto req = json::parse(g.build, why);
        if (!req) return false;
        const nodes::BuildResult r = nodes::buildGraph(graph, *req);
        if (!r.ok) return fail(r.error);
        for (const auto& [n, i] : r.names) ids.emplace_back(n, i);
        if (idsOut) *idsOut = std::move(ids);
        return true;
    }
    double x = 0;
    for (const auto& n : g.nodes) {
        const nodes::NodeId id = graph.add(n.kind, x, 0);
        x += 220;
        if (!id) return fail("no node kind " + n.kind);
        ids.emplace_back(n.name, id);
        const nodes::NodeKind* k = graph.kindOf(id);
        for (const auto& [port, text] : n.set) {
            const nodes::Port* p = k ? findPort(k->inputs, port) : nullptr;
            if (!p) return fail(n.name + " (" + n.kind + ") has no input " + port);
            // As the editor reads a typed value: ';' separates several, the port's type decides how each reads.
            nodes::Data d;
            // Card 46D: Element Code's Code is one text as typed (a ';' may be in a comment).
            const bool whole = p->type == nodes::Type::Text && p->multiline && p->wholeList;
            // Card 77H: a text with no ';' is kept as written, spaces and all (" " as Replace With was read as nothing).
            for (const std::string& part : whole ? std::vector<std::string>{text} : p->type == nodes::Type::Text ? nodes::splitTextValues(text) : nodes::splitValues(text)) {  // N-B: not inside {} or []
                const auto v = p->type == nodes::Type::Any ? std::optional<nodes::Value>(nodes::readInput(part))
                                                           : nodes::convert(nodes::Value::text(part), p->type);
                if (!v) return fail(n.name + "." + port + " does not take \"" + part + "\" (" + nodes::typeName(p->type) + ")");
                d.push_back(*v);
            }
            if (!graph.setValue(id, port, std::move(d))) return fail("could not set " + n.name + "." + port);
        }
        if (!n.metres.empty()) graph.setProp(id, "metres", n.metres, false);  // card 46A
    }
    for (const auto& l : g.links) {
        std::string w;
        if (!idOf(l.from) || !idOf(l.to)) return fail("a link names a node not in the example: " + l.from + " -> " + l.to);
        // Card 77H: the first link into an input replaces what it held; later ones into the same input join it (addLink), as
        // the example's links mean (a.Point -> n.List and b.Point -> n.List give a list of two, not one).
        const bool again = std::any_of(g.links.begin(), g.links.begin() + (&l - g.links.data()), [&](const NodeGuideLink& e) { return e.to == l.to && e.in == l.in; });
        const bool ok = again ? graph.addLink(idOf(l.from), l.out, idOf(l.to), l.in, &w) : graph.connect(idOf(l.from), l.out, idOf(l.to), l.in, &w);
        if (!ok) return fail(l.from + "." + l.out + " -> " + l.to + "." + l.in + ": " + w);
    }
    if (idsOut) *idsOut = std::move(ids);
    return true;
}

}  // namespace dn
