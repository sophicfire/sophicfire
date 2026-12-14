// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 48C: a grammar's derivation kept in a document, and run_code's dn.grammar (core/GrammarDoc.h).
#include "core/GrammarDoc.h"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <map>
#include <set>
#include <sstream>

#include "core/Document.h"

namespace dn::grammar {

using json::Value;

namespace {

inline bool setWhy(std::string* w, const std::string& m)
{
    if (w) *w = m;
    return false;
}


std::string userString(const Object& o, const std::string& key)
{
    for (const auto& [k, v] : o.userStrings)
        if (k == key) return v;
    return {};
}

std::string trim(const std::string& s)
{
    size_t a = 0, b = s.size();
    while (a < b && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
    return s.substr(a, b - a);
}

std::string num(double v)
{
    char b[48];
    std::snprintf(b, sizeof b, "%.6g", v);
    return b;
}

int findChild(const Document& doc, const std::string& name, int parent)
{
    const auto& L = doc.layers();
    for (size_t i = 0; i < L.size(); ++i)
        if (L[i].parent == parent && L[i].name == name) return int(i);
    return -1;
}

// Grammar, and its sublayers Lines and Bars.
std::pair<int, int> grammarLayers(Document& doc)
{
    int top = findChild(doc, "Grammar", -1);
    if (top < 0) {
        Layer l;
        l.name = "Grammar";
        l.color = ON_Color(70, 78, 92);
        top = doc.addLayer(l);
    }
    if (top < 0) return {-1, -1};
    auto child = [&](const char* name, ON_Color c) {
        int i = findChild(doc, name, top);
        if (i >= 0) return i;
        Layer l;
        l.name = name;
        l.color = c;
        l.parent = top;
        return doc.addLayer(l);
    };
    return {child("Lines", ON_Color(60, 90, 140)), child("Bars", ON_Color(96, 74, 56))};
}

Value pointJson(const ON_3dPoint& p) { return Value::array({Value::number(p.x), Value::number(p.y), Value::number(p.z)}); }
Value vectorJson(const ON_3dVector& p) { return Value::array({Value::number(p.x), Value::number(p.y), Value::number(p.z)}); }
std::optional<ON_3dPoint> pointOf(const Value* v)
{
    if (!v || !v->isArray() || v->items.size() < 2) return std::nullopt;
    return ON_3dPoint(v->items[0].n, v->items[1].n, v->items.size() > 2 ? v->items[2].n : 0);
}

double outputValue(const DocDerivation& d, const char* key, double given)
{
    if (given >= 0) return given;
    const Value* v = d.state.g.output.get(key);
    if (!v) return 0;
    if (v->isNumber()) return v->n;
    if (v->isString()) {
        auto x = tracery::evalExpr(v->s, [&](const std::string& n) -> std::optional<tracery::Value> {
            if (auto y = d.state.value(n)) return tracery::Value::num(*y);
            return std::nullopt;
        });
        return x ? *x : 0;
    }
    return 0;
}

Value err(const std::string& why)
{
    Value o = Value::object();
    o.set("ok", Value::boolean(false));
    o.set("error", Value::string(why));
    return o;
}

}  // namespace

double barWidth(const DocDerivation& d) { return outputValue(d, "bars", d.out.bar); }
double frameWidth(const DocDerivation& d) { return outputValue(d, "frame", d.out.frame); }

std::vector<std::string> derivationNames(const Document& doc)
{
    std::vector<std::string> out;
    for (const Object& o : doc.objects()) {
        if (userString(o, kStateKey).empty()) continue;
        const std::string v = userString(o, kObjectKey);
        const std::string n = v.substr(0, v.find('|'));
        if (!n.empty() && std::find(out.begin(), out.end(), n) == out.end()) out.push_back(n);
    }
    return out;
}

std::string nextDerivationName(const Document& doc, const std::string& base)
{
    const auto names = derivationNames(doc);
    for (int i = 1;; ++i) {
        const std::string n = base + std::to_string(i);
        if (std::find(names.begin(), names.end(), n) == names.end()) return n;
    }
}

std::vector<std::pair<ObjectId, std::string>> derivationObjects(const Document& doc, const std::string& name)
{
    std::vector<std::pair<ObjectId, std::string>> out;
    const std::string prefix = name + "|";
    for (const Object& o : doc.objects()) {
        const std::string v = userString(o, kObjectKey);
        if (v.rfind(prefix, 0) == 0) out.emplace_back(o.id, v.substr(prefix.size()));
    }
    return out;
}

std::string derivationOf(const Document& doc, ObjectId id)
{
    const Object* o = doc.find(id);
    if (!o) return {};
    const std::string v = userString(*o, kObjectKey);
    const size_t bar = v.find('|');
    return bar == std::string::npos ? std::string() : v.substr(0, bar);
}

std::optional<DocDerivation> loadDerivation(const Document& doc, const std::string& name, std::string* why)
{
    const std::string prefix = name + "|";
    for (const Object& o : doc.objects()) {
        if (userString(o, kObjectKey).rfind(prefix, 0) != 0) continue;
        const std::string st = userString(o, kStateKey);
        if (st.empty()) continue;
        std::string w;
        auto v = json::parse(st, &w);
        if (!v) return setWhy(why, "derivation " + name + " does not read: " + w), std::nullopt;
        auto d = derivationFromJson(*v, why);
        if (d) d->name = name;
        return d;
    }
    if (why) *why = "no derivation " + name;
    return std::nullopt;
}

Value derivationJson(const DocDerivation& d, bool shapes)
{
    Value o = stateJson(d.state, shapes);
    o.set("name", Value::string(d.name));
    Value p = Value::object();
    p.set("origin", pointJson(d.plane.origin));
    p.set("x", vectorJson(d.plane.xaxis));
    p.set("y", vectorJson(d.plane.yaxis));
    o.set("plane", p);
    Value out = Value::object();
    out.set("bar", Value::number(d.out.bar));
    out.set("frame", Value::number(d.out.frame));
    out.set("depth", Value::number(d.out.depth));
    out.set("layers", Value::number(d.out.layers));
    o.set("output", out);
    return o;
}

std::optional<DocDerivation> derivationFromJson(const Value& v, std::string* why)
{
    auto st = stateFromJson(v, why);
    if (!st) return std::nullopt;
    DocDerivation d;
    d.state = std::move(*st);
    d.name = v.str("name");
    if (const Value* p = v.get("plane")) {
        const auto o = pointOf(p->get("origin")), x = pointOf(p->get("x")), y = pointOf(p->get("y"));
        if (o && x && y) d.plane = ON_Plane(*o, ON_3dVector(*x), ON_3dVector(*y));
    }
    if (const Value* o = v.get("output")) {
        d.out.bar = o->num("bar", -1), d.out.frame = o->num("frame", -1), d.out.depth = o->num("depth", 0);
        d.out.layers = std::max(1, int(o->num("layers", 1)));
    }
    return d;
}

Applied applyDerivation(Document& doc, const DocDerivation& d, const std::string& step)
{
    Applied res;
    tracery::Graph g;
    g.plane = d.plane;
    const bool own = !doc.recording();
    if (own) doc.beginUndo(step);
    const auto [linesLayer, barsLayer] = grammarLayers(doc);
    std::map<std::string, ObjectId> existing;
    for (const auto& [id, key] : derivationObjects(doc, d.name)) existing.emplace(key, id);
    std::set<std::string> made;
    auto put = [&](const std::string& key, const ON_Geometry& geom, int layer) -> ObjectId {
        made.insert(key);
        auto it = existing.find(key);
        if (it != existing.end()) {
            if (doc.replace(it->second, geom)) ++res.replaced;
            return it->second;
        }
        const ObjectId id = doc.add(geom, layer);
        if (id) {
            doc.setObjectUserStrings(id, {{kObjectKey, d.name + "|" + key}});
            ++res.added;
        }
        return id;
    };
    for (const ProductCurve& c : skeleton(d.state)) {
        const ON_NurbsCurve nc = tracery::toNurbs(g, c);
        if (const ObjectId id = put(c.key, nc, linesLayer)) res.objects.push_back(id);
    }
    const double bar = barWidth(d), frame = frameWidth(d);
    if (bar > 0) {
        const tracery::CutResult cut = bars(d.state, bar, frame, d.out.layers);
        if (cut.ok()) {
            std::string why;
            auto b = tracery::barsBrep(g, cut.regions, d.out.depth, doc.absoluteTolerance(), why);
            if (b) {
                res.bars = put("bars", *b, barsLayer);
                if (res.bars) res.objects.push_back(res.bars);
                res.pieces = cut.pieces();
                const auto open = cut.openingLoops();
                res.openings = open.empty() ? 0 : int(open[0].size());
            } else
                res.why = "bars: " + why;
        } else
            res.why = "bars: " + cut.why;
    }
    for (const auto& [key, id] : existing)
        if (!made.count(key)) {
            doc.remove(id);
            ++res.removed;
        }
    // the derivation on the first object
    if (!res.objects.empty()) {
        for (ObjectId id : res.objects) {
            const Object* o = doc.find(id);
            if (o && !userString(*o, kStateKey).empty() && id != res.objects.front())
                doc.setObjectUserStrings(id, {{kObjectKey, userString(*o, kObjectKey)}});
        }
        const Object* first = doc.find(res.objects.front());
        if (first)
            doc.setObjectUserStrings(res.objects.front(), {{kObjectKey, userString(*first, kObjectKey)}, {kStateKey, json::write(derivationJson(d, false))}});
        res.ok = true;
    } else
        res.why = "nothing to draw";
    if (own) doc.endUndo();
    int live = d.state.liveCount();
    res.summary = d.name + " (" + d.state.g.id + ", seed " + std::to_string(d.state.seed) + "): " + std::to_string(d.state.derivation.size()) +
                  " applications, " + std::to_string(live) + " shapes, " + std::to_string(res.objects.size() - (res.bars ? 1 : 0)) + " lines";
    if (res.bars) res.summary += ", bars " + num(bar) + (frame > 0 ? " with a frame " + num(frame) : std::string()) + (d.out.depth > 0 ? ", " + num(d.out.depth) + " deep" : std::string(", flat"));
    if (!res.why.empty()) res.summary += " (" + res.why + ")";
    res.summary += ".";
    return res;
}

bool deleteDerivation(Document& doc, const std::string& name, const std::string& step)
{
    const auto objs = derivationObjects(doc, name);
    if (objs.empty()) return false;
    const bool own = !doc.recording();
    if (own) doc.beginUndo(step);
    for (const auto& [id, key] : objs) doc.remove(id);
    if (own) doc.endUndo();
    return true;
}

std::optional<Grammar> resolveGrammar(const std::string& raw, std::string* why)
{
    const std::string t = trim(raw);
    std::string text;
    if (!t.empty() && t[0] == '{') text = t;
    else if (t.size() > 5 && t.substr(t.size() - 5) == ".json") {
        std::ifstream f(t);
        if (!f) return setWhy(why, "cannot read " + t), std::nullopt;
        std::stringstream ss;
        ss << f.rdbuf();
        text = ss.str();
    } else {
        if (const Grammar* g = findGrammar(t)) return *g;
        std::string all;
        for (const Grammar& g : library()) all += (all.empty() ? "" : ", ") + g.id;
        if (why) *why = "no grammar \"" + t + "\" (" + all + ", or JSON, or a .json file)";
        return std::nullopt;
    }
    std::string w;
    auto j = json::parse(text, &w);
    if (!j) return setWhy(why, "not JSON: " + w), std::nullopt;
    return grammarFromJson(*j, why);
}

bool readParams(const std::string& text, std::map<std::string, std::string>& out, std::string* why)
{
    std::string t = text;
    for (char& c : t)
        if (c == ',' || c == ';') c = ' ';
    std::istringstream in(t);
    for (std::string w; in >> w;) {
        size_t k = w.find(':');
        if (k == std::string::npos) k = w.find('=');
        if (k == std::string::npos || k == 0 || k + 1 >= w.size()) return setWhy(why, "\"" + w + "\" is not name:value"), false;
        out[w.substr(0, k)] = w.substr(k + 1);
    }
    return true;
}

Grammar iceRayOn(const std::vector<Vec2>& polygon)
{
    Grammar g = *findGrammar("ice-ray");
    Value pts = Value::array();
    for (const Vec2& p : polygon) pts.push(Value::array({Value::number(p.x), Value::number(p.y)}));
    Value ax = Value::object();
    ax.set("kind", Value::string("polygon"));
    ax.set("label", Value::string("ice"));
    ax.set("points", pts);
    g.axiom = Value::array({ax});
    g.source.set("axiom", g.axiom);
    return g;
}

// ---------------------------------------------------------------- run_code

bool scriptWrites(const std::string& op)
{
    return op == "start" || op == "step" || op == "run" || op == "undo" || op == "rule" || op == "set" || op == "delete";
}

namespace {

Value grammarSummary(const Grammar& g)
{
    Value o = Value::object();
    o.set("id", Value::string(g.id));
    o.set("name", Value::string(g.name));
    o.set("name_zh", Value::string(g.nameZh));
    o.set("summary", Value::string(g.summary));
    Value ps = Value::array();
    for (const Param& p : g.params) {
        Value x = Value::object();
        x.set("name", Value::string(p.name));
        x.set("value", Value::string(p.value));
        x.set("what", Value::string(p.what));
        ps.push(x);
    }
    o.set("params", ps);
    Value rs = Value::array();
    for (const Rule& r : g.rules) rs.push(Value::string(r.name + ": " + r.label + " -> " + r.op));
    o.set("rules", rs);
    return o;
}

std::optional<Grammar> grammarArg(const Value& a, std::string* why)
{
    const Value* g = a.get("grammar");
    if (!g) return setWhy(why, "grammar: a name or a grammar object"), std::nullopt;
    if (g->isObject()) return grammarFromJson(*g, why);
    return resolveGrammar(g->s, why);
}

std::map<std::string, std::string> paramsArg(const Value& a)
{
    std::map<std::string, std::string> p;
    if (const Value* x = a.get("params"); x && x->isObject())
        for (const auto& [k, v] : x->fields) {
            if (v.isNumber()) {
                char b[48];
                std::snprintf(b, sizeof b, "%.17g", v.n);
                p[k] = b;
            } else if (v.isString())
                p[k] = v.s;
        }
    return p;
}

Value linesJson(const State& s)
{
    Value l = Value::array();
    for (const ProductCurve& c : skeleton(s)) {
        Value x = Value::object();
        x.set("key", Value::string(c.key));
        if (c.isArc) {
            x.set("circle", Value::array({Value::number(c.c.x), Value::number(c.c.y)}));
            x.set("r", Value::number(c.r));
        } else {
            x.set("from", Value::array({Value::number(c.p0.x), Value::number(c.p0.y)}));
            x.set("to", Value::array({Value::number(c.p1.x), Value::number(c.p1.y)}));
        }
        l.push(x);
    }
    return l;
}

// How many steps: a number, "all" (0 for run), none.
int countArg(const Value& a, const char* key, int fallback)
{
    const Value* v = a.get(key);
    if (!v) return fallback;
    if (v->isString()) return v->s == "all" ? 0 : std::max(0, std::atoi(v->s.c_str()));
    return std::max(0, int(v->n));
}

Value answer(Document& doc, const DocDerivation& d, const Applied* ap, bool shapes)
{
    (void)doc;
    Value o = derivationJson(d, shapes);
    o.set("ok", Value::boolean(true));
    o.set("text", Value::string(derivationText(d.state, 20)));
    if (ap) {
        Value ids = Value::array();
        for (ObjectId id : ap->objects) ids.push(Value::number(double(id)));
        o.set("objects", ids);
        if (ap->bars) o.set("bars", Value::number(double(ap->bars)));
        o.set("summary", Value::string(ap->summary));
        if (!ap->why.empty()) o.set("warning", Value::string(ap->why));
    }
    return o;
}

}  // namespace

Value scriptCall(Document& doc, const std::string& op, const Value& a)
{
    std::string why;
    if (op == "grammars") {
        Value l = Value::array();
        for (const Grammar& g : library()) l.push(grammarSummary(g));
        return l;
    }
    if (op == "grammar") {
        auto g = resolveGrammar(a.str("name", a.str("grammar")), &why);
        if (!g) return err(why);
        return grammarJson(*g);
    }
    if (op == "ops") {
        Value l = Value::array();
        for (const OpInfo& o : ops()) {
            Value x = Value::object();
            x.set("op", Value::string(o.name));
            x.set("takes", Value::string(o.takes));
            x.set("outs", Value::number(o.outs));
            x.set("params", Value::string(o.params));
            x.set("summary", Value::string(o.summary));
            l.push(x);
        }
        return l;
    }
    if (op == "check") {
        const Value* g = a.get("grammar");
        Value o = Value::object();
        Value p = Value::array();
        if (!g || !g->isObject()) p.push(Value::string("grammar: a grammar object wanted"));
        else
            for (const std::string& x : validateGrammar(*g)) p.push(Value::string(x));
        o.set("ok", Value::boolean(p.items.empty()));
        o.set("problems", p);
        return o;
    }
    if (op == "derive") {  // no document: try a grammar out
        auto g = grammarArg(a, &why);
        if (!g) return err(why);
        auto s = begin(*g, paramsArg(a), (long long)a.num("seed", 1), &why);
        if (!s) return err(why);
        run(*s, countArg(a, "steps", 0), 5000, &why);
        Value o = stateJson(*s, true);
        o.set("ok", Value::boolean(true));
        o.set("lines", linesJson(*s));
        o.set("text", Value::string(derivationText(*s, 20)));
        if (a.flag("svg", false)) {
            DocDerivation d;
            d.state = *s;
            const double bar = barWidth(d);
            if (bar > 0) {
                const auto br = bars(*s, bar, frameWidth(d));
                o.set("svg", Value::string(drawingSvg(*s, &br, 800)));
            } else
                o.set("svg", Value::string(drawingSvg(*s, nullptr, 800, true)));
        }
        return o;
    }
    if (op == "list") {
        Value l = Value::array();
        for (const std::string& n : derivationNames(doc)) l.push(Value::string(n));
        return l;
    }
    if (op == "start") {
        auto g = grammarArg(a, &why);
        if (!g) return err(why);
        auto s = begin(*g, paramsArg(a), (long long)a.num("seed", 1), &why);
        if (!s) return err(why);
        DocDerivation d;
        d.state = std::move(*s);
        d.name = a.str("name");
        if (d.name.empty()) d.name = nextDerivationName(doc, g->id == "ice-ray" ? "IceRay" : "Grammar");
        else if (!derivationObjects(doc, d.name).empty()) return err("there is a derivation " + d.name + " already");
        if (auto at = pointOf(a.get("at"))) d.plane.origin = *at, d.plane.UpdateEquation();
        d.out.bar = a.num("bar", -1), d.out.frame = a.num("frame", -1), d.out.depth = a.num("depth", 0), d.out.layers = std::max(1, int(a.num("layers", 1)));
        if (a.get("steps")) run(d.state, countArg(a, "steps", 0));
        const Applied ap = applyDerivation(doc, d, "Grammar");
        if (!ap.ok) return err(ap.why);
        return answer(doc, d, &ap, a.flag("shapes", false));
    }
    // the rest name a derivation in the document (the last when none is named)
    std::string name = a.str("name");
    if (name.empty()) {
        const auto all = derivationNames(doc);
        if (all.empty()) return err("no derivation in the document (dn.grammar.start first)");
        name = all.back();
    }
    auto d = loadDerivation(doc, name, &why);
    if (!d) return err(why);
    if (op == "get") return answer(doc, *d, nullptr, true);
    if (op == "svg") {
        const double bar = barWidth(*d);
        Value o = Value::object();
        if (bar > 0) {
            const auto br = bars(d->state, bar, frameWidth(*d), d->out.layers);
            o.set("svg", Value::string(drawingSvg(d->state, &br, int(a.num("size", 800)))));
        } else
            o.set("svg", Value::string(drawingSvg(d->state, nullptr, int(a.num("size", 800)), true)));
        return o;
    }
    if (op == "replay") {
        auto r = replay(d->state.g, d->state.overrides, d->state.seed, d->state.derivation, &why);
        if (!r) return err(why);
        Value o = Value::object();
        o.set("ok", Value::boolean(sameShapes(*r, d->state, 1e-9, &why)));
        o.set("steps", Value::number(double(r->derivation.size())));
        Value seq = Value::array();
        for (const Application& x : r->derivation) seq.push(applicationJson(x));
        o.set("derivation", seq);
        return o;
    }
    if (op == "delete") {
        Value o = Value::object();
        o.set("ok", Value::boolean(deleteDerivation(doc, name, "Grammar")));
        return o;
    }
    if (op == "step") {
        const int count = std::max(1, countArg(a, "count", 1));
        int made = 0;
        for (int i = 0; i < count; ++i) {
            const StepResult r = step(d->state, a.str("rule"), int(a.num("shape", -1)));
            if (!r.applied) {
                if (made == 0) return err(r.why);
                why = r.why;
                break;
            }
            ++made;
        }
        const Applied ap = applyDerivation(doc, *d, "Grammar");
        Value o = answer(doc, *d, &ap, a.flag("shapes", false));
        o.set("applied", Value::number(made));
        if (!why.empty()) o.set("stopped", Value::string(why));
        return o;
    }
    if (op == "run") {
        const int made = run(d->state, countArg(a, "count", 0), 5000, &why);
        const Applied ap = applyDerivation(doc, *d, "Grammar");
        Value o = answer(doc, *d, &ap, a.flag("shapes", false));
        o.set("applied", Value::number(made));
        return o;
    }
    if (op == "undo") {
        if (!undo(d->state, std::max(1, countArg(a, "count", 1)), &why)) return err(why);
        const Applied ap = applyDerivation(doc, *d, "Grammar");
        return answer(doc, *d, &ap, a.flag("shapes", false));
    }
    if (op == "rule") {  // add or replace a rule, checked with the whole grammar
        const Value* r = a.get("rule");
        if (!r || !r->isObject()) return err("rule: a rule object");
        Value src = d->state.g.source;
        Value rules = Value::array();
        bool replaced = false;
        if (const Value* old = src.get("rules"))
            for (const Value& x : old->items) {
                if (x.str("name") == r->str("name")) rules.push(*r), replaced = true;
                else rules.push(x);
            }
        if (!replaced) rules.push(*r);
        src.set("rules", rules);
        auto g = grammarFromJson(src, &why);
        if (!g) return err(why);
        auto s = replay(*g, d->state.overrides, d->state.seed, d->state.derivation, &why);
        if (!s) return err("the derivation does not replay with that rule: " + why);
        d->state = std::move(*s);
        const Applied ap = applyDerivation(doc, *d, "Grammar");
        return answer(doc, *d, &ap, false);
    }
    if (op == "set") {  // parameters or seed: derived afresh (as many steps); output: made again
        auto params = d->state.overrides;
        for (const auto& [k, v] : paramsArg(a)) params[k] = v;
        const long long seed = (long long)a.num("seed", double(d->state.seed));
        if (a.get("bar")) d->out.bar = a.num("bar", -1);
        if (a.get("frame")) d->out.frame = a.num("frame", -1);
        if (a.get("depth")) d->out.depth = a.num("depth", 0);
        if (a.get("layers")) d->out.layers = std::max(1, int(a.num("layers", 1)));
        if (params != d->state.overrides || seed != d->state.seed) {
            const int steps = int(d->state.derivation.size());
            State probe = d->state;
            const bool finished = !step(probe).applied;  // run to its end: so again
            auto s = begin(d->state.g, params, seed, &why);
            if (!s) return err(why);
            run(*s, finished || a.flag("all", false) ? 0 : steps);
            d->state = std::move(*s);
        }
        const Applied ap = applyDerivation(doc, *d, "Grammar");
        return answer(doc, *d, &ap, false);
    }
    return err("no such call: " + op + " (grammars, grammar, ops, check, derive, list, get, svg, replay, start, step, run, undo, rule, set, delete)");
}

}  // namespace dn::grammar
