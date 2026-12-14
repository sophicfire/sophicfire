// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 48C: the shape grammar engine (core/Grammar.h, docs/commands/grammar.md). Our own code.
#include "core/Grammar.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <set>

#include "core/GrammarOps.h"
#include "core/UrbanPlan.h"

namespace dn::grammar {

using json::Value;
using namespace detail;

namespace {

inline bool setWhy(std::string* w, const std::string& m)
{
    if (w) *w = m;
    return false;
}


constexpr double kPi = 3.14159265358979323846;

struct GrammarText {
    const char* name;
    const char* text;
};
const GrammarText kTexts[] = {
#include "core/GrammarsData.inc"
};

// The library's order: the first grammar, then the re-expressed recursions, then the rest by id.
const std::vector<std::string>& kOrder()
{
    static const std::vector<std::string> v = {"ice-ray", "tangent-fill", "lot-split", "tripartite"};
    return v;
}

std::string fmt(double v)
{
    char b[48];
    std::snprintf(b, sizeof b, "%.17g", v);
    return b;
}

std::string px(double v)
{
    char b[32];
    std::snprintf(b, sizeof b, "%.2f", v);
    return b;
}

std::string trim(const std::string& s)
{
    size_t a = 0, b = s.size();
    while (a < b && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
    return s.substr(a, b - a);
}

std::string lower(std::string s)
{
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

// A number or an expression as text.
std::optional<std::string> exprOf(const Value* v)
{
    if (!v) return std::nullopt;
    if (v->isNumber()) return fmt(v->n);
    if (v->isString()) return v->s;
    return std::nullopt;
}

// The shape attributes conditions and rule parameters may use.
const std::vector<std::string>& attributeNames()
{
    static const std::vector<std::string> v = {"area", "width", "length", "perimeter", "depth", "sides", "r", "u", "id"};
    return v;
}

using Lookup = std::function<std::optional<double>(const std::string&)>;

std::optional<double> evalWith(const std::string& text, const Lookup& look, std::string* why)
{
    return tracery::evalExpr(
        text,
        [&](const std::string& n) -> std::optional<tracery::Value> {
            if (auto v = look(n)) return tracery::Value::num(*v);
            return std::nullopt;
        },
        why);
}

// A condition: two expressions with a comparison between (>=, <=, >, <, ==, !=). Where the comparison is.
bool splitCondition(const std::string& c, std::string& lhs, std::string& op, std::string& rhs)
{
    int depth = 0;
    for (size_t i = 0; i < c.size(); ++i) {
        const char ch = c[i];
        if (ch == '(') ++depth;
        else if (ch == ')') --depth;
        if (depth != 0) continue;
        if (ch == '>' || ch == '<' || ch == '=' || ch == '!') {
            const bool two = i + 1 < c.size() && c[i + 1] == '=';
            if ((ch == '=' || ch == '!') && !two) continue;
            op = c.substr(i, two ? 2 : 1);
            lhs = trim(c.substr(0, i));
            rhs = trim(c.substr(i + op.size()));
            return !lhs.empty() && !rhs.empty();
        }
    }
    return false;
}

std::optional<bool> evalCondition(const std::string& c, const Lookup& look, std::string* why)
{
    std::string l, op, r;
    if (!splitCondition(c, l, op, r)) {
        if (why) *why = "'" + c + "' is not a comparison";
        return std::nullopt;
    }
    const auto a = evalWith(l, look, why), b = evalWith(r, look, why);
    if (!a || !b) return std::nullopt;
    const double tol = 1e-12 * std::max({1.0, std::fabs(*a), std::fabs(*b)});
    if (op == ">=") return *a >= *b - tol;
    if (op == "<=") return *a <= *b + tol;
    if (op == ">") return *a > *b + tol;
    if (op == "<") return *a < *b - tol;
    if (op == "==") return std::fabs(*a - *b) <= tol;
    return std::fabs(*a - *b) > tol;
}

// Names an expression uses that are not in `known`.
void checkNames(const std::string& where, const std::string& text, const std::set<std::string>& known, std::vector<std::string>& p)
{
    for (const std::string& n : tracery::exprNames(text))
        if (!known.count(n)) p.push_back(where + ": '" + n + "' is not a parameter or a shape attribute");
}

}  // namespace

// ---------------------------------------------------------------- shapes, grammar

double Shape::area() const
{
    if (kind == "polygon") return std::fabs(ringArea(pts));
    if (kind == "circle") return kPi * circle.r * circle.r;
    if (kind == "gap") return gapArea(sides);
    return 0;
}

const Rule* Grammar::rule(const std::string& n) const
{
    for (const Rule& r : rules)
        if (r.name == n) return &r;
    return nullptr;
}

std::optional<double> State::value(const std::string& name) const
{
    for (const auto& [k, v] : values)
        if (k == name) return v;
    return std::nullopt;
}

int State::liveCount() const
{
    int n = 0;
    for (const Shape& s : shapes) n += s.live ? 1 : 0;
    return n;
}

const std::vector<OpInfo>& ops()
{
    static const std::vector<OpInfo> v = {
        {"crack", "polygon", 2, "min_area,min_width,min_angle,parallel,square,gap,balance,tries,reach,aspect,relax",
         "cut a polygon in two by a straight line chosen by the ice-ray rules: no slivers (min_area, min_width; aspect: at most this long for its width), no sharp "
         "corners where it lands (min_angle, degrees) nor square ones (within `square` degrees of 90), not within "
         "`parallel` degrees of the polygon's other sides (nor of a cut within `reach`), its ends at least `gap` from every "
         "joint, the smaller piece's share of the area within `balance` [lo, hi]; the best of `tries` seeded tries; when none keeps to them the soft rules are eased by a fifth, `relax` times at most (recorded as chosen.relaxed)"},
        {"obb_split", "polygon", 2, "target_area,min_frontage,part,aspect,narrow,jitter",
         "cut a polygon across its oriented box (the long axis first, then the short), a seeded step off the middle "
         "(jitter: a part of the half length); refused when a piece is smaller than part*target_area, has less street "
         "front than min_frontage, is more than `aspect` times as long as wide, or narrower than narrow*min_frontage (card 45B's lots)"},
        {"divide", "polygon", -1, "ratios,axis",
         "divide a convex polygon across an axis (long, short, x, y) into parts by ratios ([1, 2, 1]); the labels in turn"},
        {"fill", "gap", 2, "min_radius",
         "fill a gap with the circle touching its three sides (labelled out[0]), leaving three smaller gaps (out[1]); "
         "refused when the circle would be smaller than min_radius (card 47C's fill)"},
        {"relabel", "any", 1, "", "the same shape under another label (a terminal mark, or a hand-over to other rules)"},
    };
    return v;
}

const OpInfo* opInfo(const std::string& name)
{
    for (const OpInfo& o : ops())
        if (name == o.name) return &o;
    return nullptr;
}

std::vector<std::string> validateGrammar(const Value& j)
{
    std::vector<std::string> p;
    if (!j.isObject()) return {"a grammar is a JSON object"};
    static const std::set<std::string> known = {"id", "name", "name_zh", "summary", "summary_zh", "params", "axiom", "rules", "order", "output", "notes", "sources"};
    for (const auto& [k, v] : j.fields)
        if (!k.empty() && k[0] != '_' && !known.count(k)) p.push_back(k + ": no such key");
    for (const char* k : {"id", "name"})
        if (j.str(k).empty()) p.push_back(std::string(k) + ": missing");
    const std::string id = j.str("id");
    for (char c : id)
        if (!(std::islower(static_cast<unsigned char>(c)) || std::isdigit(static_cast<unsigned char>(c)) || c == '-')) {
            p.push_back("id: \"" + id + "\" is not lower case letters, digits and -");
            break;
        }
    const std::string order = j.str("order", "largest");
    if (order != "largest" && order != "oldest" && order != "newest") p.push_back("order: \"" + order + "\" is not largest, oldest or newest");

    std::set<std::string> names;  // parameters, in order
    if (const Value* ps = j.get("params")) {
        if (!ps->isArray()) p.push_back("params: not an array");
        else
            for (size_t i = 0; i < ps->items.size(); ++i) {
                const Value& x = ps->items[i];
                const std::string w = "params[" + std::to_string(i) + "]";
                const std::string n = x.str("name");
                if (n.empty()) {
                    p.push_back(w + ".name: missing");
                    continue;
                }
                if (!(std::isalpha(static_cast<unsigned char>(n[0])) || n[0] == '_')) p.push_back(w + ".name: \"" + n + "\" does not start with a letter");
                if (names.count(n)) p.push_back(w + ".name: \"" + n + "\" given twice");
                const auto e = exprOf(x.get("value"));
                if (!e) p.push_back(w + ".value: a number or an expression wanted");
                else checkNames(w + ".value", *e, names, p);
                names.insert(n);
            }
    }
    std::set<std::string> withAttrs = names;
    for (const std::string& a : attributeNames()) withAttrs.insert(a);

    const Value* ax = j.get("axiom");
    if (!ax || !ax->isArray() || ax->items.empty()) p.push_back("axiom: an array of shapes wanted");
    else {
        std::set<std::string> axNames = names;
        axNames.insert("i");
        std::set<std::string> shapeNames;
        static const std::set<std::string> kinds = {"rectangle", "polygon", "regular", "circle", "gap"};
        static const std::set<std::string> axKeys = {"kind", "label", "name", "repeat", "only_if", "street", "draw", "x0", "y0", "x1", "y1",
                                                     "points", "n", "r", "cx", "cy", "angle", "container", "sides"};
        for (size_t i = 0; i < ax->items.size(); ++i) {
            const Value& a = ax->items[i];
            const std::string w = "axiom[" + std::to_string(i) + "]";
            if (!a.isObject()) {
                p.push_back(w + ": an object wanted");
                continue;
            }
            for (const auto& [k, v] : a.fields)
                if (!k.empty() && k[0] != '_' && !axKeys.count(k)) p.push_back(w + "." + k + ": no such key");
            const std::string kind = a.str("kind");
            if (!kinds.count(kind)) p.push_back(w + ".kind: \"" + kind + "\" is not rectangle, polygon, regular, circle or gap");
            if (a.str("label").empty()) p.push_back(w + ".label: missing");
            for (const char* k : {"x0", "y0", "x1", "y1", "n", "r", "cx", "cy", "angle", "repeat", "only_if"})
                if (const Value* v = a.get(k)) {
                    if (auto e = exprOf(v)) checkNames(w + "." + k, *e, axNames, p);
                    else p.push_back(w + "." + k + ": a number or an expression wanted");
                }
            if (kind == "rectangle")
                for (const char* k : {"x0", "y0", "x1", "y1"})
                    if (!a.get(k)) p.push_back(w + "." + k + ": missing");
            if (kind == "polygon") {
                const Value* pts = a.get("points");
                if (!pts || !pts->isArray() || pts->items.size() < 3) p.push_back(w + ".points: three points [x, y] or more wanted");
                else
                    for (const Value& q : pts->items) {
                        if (!q.isArray() || q.items.size() != 2) {
                            p.push_back(w + ".points: each point is [x, y]");
                            break;
                        }
                        for (const Value& c : q.items)
                            if (auto e = exprOf(&c)) checkNames(w + ".points", *e, axNames, p);
                    }
            }
            if ((kind == "regular" || kind == "circle") && !a.get("r")) p.push_back(w + ".r: missing");
            if (kind == "regular" && !a.get("n")) p.push_back(w + ".n: missing");
            if (kind == "gap") {
                const Value* s = a.get("sides");
                if (!s || !s->isArray() || s->items.size() != 3) p.push_back(w + ".sides: three circles wanted (names, \"foil[i]\")");
                else
                    for (const Value& r : s->items) {
                        const std::string ref = r.s;
                        const std::string base = ref.substr(0, ref.find('['));
                        if (!shapeNames.count(base)) p.push_back(w + ".sides: \"" + base + "\" is not an earlier circle's name");
                        if (ref.find('[') != std::string::npos) checkNames(w + ".sides", ref.substr(ref.find('[') + 1, ref.rfind(']') - ref.find('[') - 1), axNames, p);
                    }
            }
            if (!a.str("name").empty()) shapeNames.insert(a.str("name"));
        }
    }

    const Value* rs = j.get("rules");
    if (!rs || !rs->isArray() || rs->items.empty()) p.push_back("rules: an array of rules wanted");
    else {
        std::set<std::string> ruleNames;
        static const std::set<std::string> ruleKeys = {"name", "label", "kind", "when", "op", "params", "out", "weight", "priority", "note"};
        for (size_t i = 0; i < rs->items.size(); ++i) {
            const Value& r = rs->items[i];
            const std::string w = "rules[" + std::to_string(i) + "]";
            if (!r.isObject()) {
                p.push_back(w + ": an object wanted");
                continue;
            }
            for (const auto& [k, v] : r.fields)
                if (!k.empty() && k[0] != '_' && !ruleKeys.count(k)) p.push_back(w + "." + k + ": no such key");
            const std::string n = r.str("name");
            if (n.empty()) p.push_back(w + ".name: missing");
            else if (ruleNames.count(n)) p.push_back(w + ".name: \"" + n + "\" given twice");
            ruleNames.insert(n);
            if (r.str("label").empty()) p.push_back(w + ".label: missing (the left side's label)");
            const std::string kind = r.str("kind");
            if (!kind.empty() && kind != "polygon" && kind != "circle" && kind != "gap") p.push_back(w + ".kind: \"" + kind + "\" is not polygon, circle or gap");
            const OpInfo* op = opInfo(r.str("op"));
            if (!op) {
                std::string all;
                for (const OpInfo& o : ops()) all += std::string(all.empty() ? "" : ", ") + o.name;
                p.push_back(w + ".op: \"" + r.str("op") + "\" is not one of " + all);
            }
            const Value* out = r.get("out");
            size_t outs = 0;
            if (!out || !out->isArray()) p.push_back(w + ".out: the labels of what it makes, an array");
            else {
                outs = out->items.size();
                for (const Value& o : out->items)
                    if (!o.isString() || o.s.empty()) p.push_back(w + ".out: labels are words");
            }
            if (op && out && out->isArray()) {
                if (op->outs > 0 && int(outs) != op->outs) p.push_back(w + ".out: " + std::string(op->name) + " makes " + std::to_string(op->outs) + " (labels), not " + std::to_string(outs));
                if (op->outs < 0 && outs < 1) p.push_back(w + ".out: at least one label");
            }
            if (const Value* wh = r.get("when")) {
                if (!wh->isArray()) p.push_back(w + ".when: an array of conditions");
                else
                    for (const Value& c : wh->items) {
                        std::string l, o, rr;
                        if (!c.isString() || !splitCondition(c.s, l, o, rr)) p.push_back(w + ".when: \"" + c.s + "\" is not a comparison (a >= b)");
                        else checkNames(w + ".when", l + " + " + rr, withAttrs, p);
                    }
            }
            if (const Value* ps = r.get("params")) {
                if (!ps->isObject()) p.push_back(w + ".params: an object");
                else if (op) {
                    std::set<std::string> allowed;
                    std::string list = op->params;
                    for (size_t a = 0; a < list.size();) {
                        size_t b = list.find(',', a);
                        if (b == std::string::npos) b = list.size();
                        allowed.insert(list.substr(a, b - a));
                        a = b + 1;
                    }
                    for (const auto& [k, v] : ps->fields) {
                        if (!k.empty() && k[0] == '_') continue;
                        if (!allowed.count(k)) p.push_back(w + ".params." + k + ": " + std::string(op->name) + " takes " + (list.empty() ? std::string("none") : list));
                        if (k == "axis") continue;
                        auto one = [&](const Value& x) {
                            if (auto e = exprOf(&x)) checkNames(w + ".params." + k, *e, withAttrs, p);
                            else p.push_back(w + ".params." + k + ": a number, an expression or an array of them");
                        };
                        if (v.isArray())
                            for (const Value& x : v.items) one(x);
                        else
                            one(v);
                    }
                }
            }
            if (const Value* wt = r.get("weight"); wt && !(wt->isNumber() && wt->n > 0)) p.push_back(w + ".weight: a number above 0");
            if (const Value* pr = r.get("priority"); pr && !pr->isNumber()) p.push_back(w + ".priority: a number");
        }
    }
    if (const Value* o = j.get("output")) {
        if (!o->isObject()) p.push_back("output: an object");
        else
            for (const auto& [k, v] : o->fields) {
                if (!k.empty() && k[0] == '_') continue;
                if (k != "bars" && k != "frame" && k != "layers") p.push_back("output." + k + ": no such key (bars, frame, layers)");
                else if (auto e = exprOf(&v)) checkNames("output." + k, *e, names, p);
                else p.push_back("output." + k + ": a number or an expression");
            }
    }
    return p;
}

std::optional<Grammar> grammarFromJson(const Value& j, std::string* why)
{
    const auto problems = validateGrammar(j);
    if (!problems.empty()) {
        if (why) {
            *why = problems.front();
            if (problems.size() > 1) *why += " (and " + std::to_string(problems.size() - 1) + " more)";
        }
        return std::nullopt;
    }
    Grammar g;
    g.id = j.str("id"), g.name = j.str("name"), g.nameZh = j.str("name_zh"), g.summary = j.str("summary"), g.summaryZh = j.str("summary_zh");
    if (const Value* ps = j.get("params"))
        for (const Value& x : ps->items) g.params.push_back({x.str("name"), *exprOf(x.get("value")), x.str("what")});
    g.axiom = *j.get("axiom");
    g.order = j.str("order", "largest");
    for (const Value& r : j.get("rules")->items) {
        Rule x;
        x.name = r.str("name"), x.label = r.str("label"), x.kind = r.str("kind"), x.op = r.str("op"), x.note = r.str("note");
        if (const Value* wh = r.get("when"))
            for (const Value& c : wh->items) x.when.push_back(c.s);
        x.params = r.get("params") ? *r.get("params") : Value::object();
        for (const Value& o : r.get("out")->items) x.out.push_back(o.s);
        x.weight = r.num("weight", 1);
        x.priority = int(r.num("priority", 0));
        g.rules.push_back(std::move(x));
    }
    g.output = j.get("output") ? *j.get("output") : Value::object();
    g.source = j;
    return g;
}

const std::vector<Grammar>& library()
{
    static const std::vector<Grammar> all = [] {
        std::vector<Grammar> v;
        for (const GrammarText& t : kTexts) {
            if (std::string(t.name) == "schema") continue;
            auto j = json::parse(t.text);
            if (!j) continue;
            auto g = grammarFromJson(*j);
            if (g) v.push_back(std::move(*g));  // the tests say why one is left out (libraryProblems)
        }
        std::stable_sort(v.begin(), v.end(), [](const Grammar& a, const Grammar& b) {
            auto rank = [](const std::string& id) {
                const auto& o = kOrder();
                const auto it = std::find(o.begin(), o.end(), id);
                return it == o.end() ? int(o.size()) : int(it - o.begin());
            };
            return rank(a.id) < rank(b.id) || (rank(a.id) == rank(b.id) && a.id < b.id);
        });
        return v;
    }();
    return all;
}

std::vector<std::pair<std::string, std::vector<std::string>>> libraryProblems()
{
    std::vector<std::pair<std::string, std::vector<std::string>>> out;
    for (const GrammarText& t : kTexts) {
        if (std::string(t.name) == "schema") continue;
        std::string why;
        auto j = json::parse(t.text, &why);
        if (!j) {
            out.push_back({t.name, {"not JSON: " + why}});
            continue;
        }
        auto p = validateGrammar(*j);
        if (j->str("id") != t.name) p.push_back("id \"" + j->str("id") + "\" is not the file's name");
        if (!p.empty()) out.push_back({t.name, p});
    }
    return out;
}

const Grammar* findGrammar(const std::string& name)
{
    const std::string n = lower(trim(name));
    if (n.empty()) return nullptr;
    for (const Grammar& g : library())
        if (g.id == n || lower(g.name) == n || g.nameZh == trim(name)) return &g;
    const Grammar* found = nullptr;
    for (const Grammar& g : library())
        if (g.id.rfind(n, 0) == 0) {
            if (found) return nullptr;
            found = &g;
        }
    return found;
}

// ---------------------------------------------------------------- the engine

namespace {

// A shape's attribute.
std::optional<double> attribute(const State& st, const Shape& s, const std::string& n)
{
    if (n == "area") return s.area();
    if (n == "depth") return double(s.depth);
    if (n == "id") return double(s.id);
    if (n == "u") return unit01(mix(std::uint64_t(st.seed), std::uint64_t(s.id) + 1, 0x75));
    if (n == "sides") return s.kind == "polygon" ? double(s.pts.size()) : s.kind == "gap" ? 3.0 : 0.0;
    if (n == "r") return s.kind == "circle" ? s.circle.r : std::sqrt(s.area() / kPi);
    if (n == "width") return s.kind == "polygon" ? ringWidth(s.pts) : 2 * std::sqrt(s.area() / kPi);
    if (n == "length") return s.kind == "polygon" ? ringLength(s.pts) : 2 * std::sqrt(s.area() / kPi);
    if (n == "perimeter") return s.kind == "polygon" ? ringPerimeter(s.pts) : s.kind == "circle" ? 2 * kPi * s.circle.r : 0.0;
    return std::nullopt;
}

Lookup shapeLookup(const State& st, const Shape& s)
{
    return [&st, &s](const std::string& n) -> std::optional<double> {
        if (auto v = st.value(n)) return v;
        return attribute(st, s, n);
    };
}

bool takesKind(const Rule& r, const std::string& kind)
{
    if (!r.kind.empty() && r.kind != kind) return false;
    const OpInfo* o = opInfo(r.op);
    if (!o) return false;
    const std::string t = o->takes;
    return t == "any" || t == kind;
}

bool matches(const State& st, const Rule& r, const Shape& s, std::string* why = nullptr)
{
    if (!s.live) return setWhy(why, "shape " + std::to_string(s.id) + " was rewritten already"), false;
    if (r.label != s.label) return setWhy(why, "shape " + std::to_string(s.id) + " is labelled " + s.label + ", the rule wants " + r.label), false;
    if (!takesKind(r, s.kind)) return setWhy(why, "rule " + r.name + " does not take a " + s.kind), false;
    const Lookup look = shapeLookup(st, s);
    for (const std::string& c : r.when) {
        std::string w;
        const auto ok = evalCondition(c, look, &w);
        if (!ok || !*ok) {
            if (why) *why = ok ? "shape " + std::to_string(s.id) + " fails \"" + c + "\"" : w;
            return false;
        }
    }
    return true;
}

// The rules to try on a shape, in order: higher priority first, then a seeded draw by weight.
std::vector<const Rule*> rulesFor(const State& st, const Shape& s, const std::string& only)
{
    std::vector<const Rule*> m;
    for (const Rule& r : st.g.rules)
        if ((only.empty() || r.name == only) && matches(st, r, s)) m.push_back(&r);
    std::stable_sort(m.begin(), m.end(), [](const Rule* a, const Rule* b) { return a->priority > b->priority; });
    std::vector<const Rule*> out;
    Rng rng(mix(std::uint64_t(st.seed), std::uint64_t(s.id) + 1, 0x52));
    for (size_t a = 0; a < m.size();) {
        size_t b = a;
        while (b < m.size() && m[b]->priority == m[a]->priority) ++b;
        std::vector<const Rule*> group(m.begin() + long(a), m.begin() + long(b));
        while (!group.empty()) {
            double total = 0;
            for (const Rule* r : group) total += r->weight;
            double d = rng.next() * total;
            size_t k = 0;
            for (; k + 1 < group.size(); ++k) {
                d -= group[k]->weight;
                if (d < 0) break;
            }
            out.push_back(group[k]);
            group.erase(group.begin() + long(k));
        }
        a = b;
    }
    return out;
}

OpCall makeCall(const State& st, const Rule& r, const Shape& s, const Value* replay)
{
    OpCall c{st, r, s, {}, {}, replay};
    const Lookup look = shapeLookup(st, s);
    c.num = [&r, look](const std::string& key, double fallback) -> std::optional<double> {
        const Value* v = r.params.get(key);
        if (!v) return fallback;
        const auto e = exprOf(v);
        if (!e) return std::nullopt;
        return evalWith(*e, look, nullptr);
    };
    c.nums = [&r, look](const std::string& key, std::vector<double> fallback) {
        const Value* v = r.params.get(key);
        if (!v) return fallback;
        std::vector<double> out;
        if (!v->isArray()) {
            if (auto e = exprOf(v))
                if (auto x = evalWith(*e, look, nullptr)) out.push_back(*x);
            return out;
        }
        for (const Value& x : v->items)
            if (auto e = exprOf(&x))
                if (auto d = evalWith(*e, look, nullptr)) out.push_back(*d);
        return out;
    };
    return c;
}

// The rule applied to the shape (the choices given when replaying). False with `why` when the operation refuses.
bool apply(State& st, const Rule& r, int shapeId, const Value* replay, std::string* why)
{
    // the call reads the shape by reference: work on a copy, the shapes vector grows below
    const Shape shape = st.shapes[size_t(shapeId)];
    OpOut out;
    {
        const OpCall c = makeCall(st, r, shape, replay);
        const OpFn fn = opFunction(r.op);
        if (!fn || !fn(c, out)) {
            if (why) *why = "rule " + r.name + " on shape " + std::to_string(shapeId) + ": " + (out.why.empty() ? "refused" : out.why);
            return false;
        }
    }
    Application a;
    a.rule = r.name;
    a.shape = shapeId;
    a.label = shape.label;
    a.chosen = out.chosen;
    const int entry = int(st.derivation.size());
    st.shapes[size_t(shapeId)].live = false;
    for (size_t k = 0; k < out.made.size(); ++k) {
        Shape m = std::move(out.made[k]);
        m.id = int(st.shapes.size());
        m.parent = shapeId;
        m.depth = shape.depth + 1;
        m.madeBy = entry;
        m.live = true;
        if (m.label.empty() && !r.out.empty()) m.label = r.op == "fill" ? r.out[std::min<size_t>(k, 1)] : r.out[k % r.out.size()];
        a.made.push_back(m.id);
        st.shapes.push_back(std::move(m));
    }
    for (size_t k = 0; k < out.lines.size(); ++k) {
        ProductCurve l = out.lines[k];
        l.key = "s" + std::to_string(entry) + "." + std::to_string(k);
        a.lines.push_back(std::move(l));
    }
    st.derivation.push_back(std::move(a));
    return true;
}

double orderKey(const State& st, const Shape& s)
{
    if (st.g.order == "oldest") return -double(s.id);
    if (st.g.order == "newest") return double(s.id);
    return s.area();
}

// The axiom's shapes.
bool layAxiom(State& st, std::string* why)
{
    std::map<std::string, std::vector<int>> named;
    const Value& ax = st.g.axiom;
    for (size_t idx = 0; idx < ax.items.size(); ++idx) {
        const Value& a = ax.items[idx];
        const std::string where = "axiom[" + std::to_string(idx) + "]";
        double iNow = 0;
        const Lookup look = [&](const std::string& n) -> std::optional<double> {
            if (n == "i") return iNow;
            return st.value(n);
        };
        auto num = [&](const char* key, double fallback) -> std::optional<double> {
            const Value* v = a.get(key);
            if (!v) return fallback;
            std::string w;
            auto e = exprOf(v);
            auto x = e ? evalWith(*e, look, &w) : std::nullopt;
            if (!x && why) *why = where + "." + key + ": " + (w.empty() ? "not a number" : w);
            return x;
        };
        const auto rep = num("repeat", 1);
        if (!rep) return false;
        const int count = int(std::lround(*rep));
        if (count < 0 || count > 10000) return setWhy(why, where + ".repeat: from 0 to 10000"), false;
        const std::string kind = a.str("kind"), name = a.str("name");
        for (int i = 0; i < count; ++i) {
            iNow = i;
            if (a.get("only_if")) {
                const auto k = num("only_if", 0);
                if (!k) return false;
                if (*k < 0) continue;
            }
            Shape s;
            s.label = a.str("label");
            if (kind == "rectangle") {
                const auto x0 = num("x0", 0), y0 = num("y0", 0), x1 = num("x1", 0), y1 = num("y1", 0);
                if (!x0 || !y0 || !x1 || !y1) return false;
                s.kind = "polygon";
                s.pts = {{std::min(*x0, *x1), std::min(*y0, *y1)}, {std::max(*x0, *x1), std::min(*y0, *y1)},
                         {std::max(*x0, *x1), std::max(*y0, *y1)}, {std::min(*x0, *x1), std::max(*y0, *y1)}};
            } else if (kind == "polygon") {
                s.kind = "polygon";
                for (const Value& q : a.get("points")->items) {
                    double xy[2];
                    for (int k = 0; k < 2; ++k) {
                        std::string w;
                        auto e = exprOf(&q.items[size_t(k)]);
                        auto v = e ? evalWith(*e, look, &w) : std::nullopt;
                        if (!v) return setWhy(why, where + ".points: " + w), false;
                        xy[k] = *v;
                    }
                    s.pts.push_back({xy[0], xy[1]});
                }
                if (ringArea(s.pts) < 0) std::reverse(s.pts.begin(), s.pts.end());
            } else if (kind == "regular") {
                const auto n = num("n", 6), r = num("r", 1), cx = num("cx", 0), cy = num("cy", 0), ang = num("angle", 90);
                if (!n || !r || !cx || !cy || !ang) return false;
                const int k = int(std::lround(*n));
                if (k < 3 || k > 1000) return setWhy(why, where + ".n: 3 sides or more"), false;
                s.kind = "polygon";
                for (int v = 0; v < k; ++v) {
                    const double t = (*ang + 360.0 * v / k) * kPi / 180;
                    s.pts.push_back({*cx + *r * std::cos(t), *cy + *r * std::sin(t)});
                }
            } else if (kind == "circle") {
                const auto r = num("r", 1), cx = num("cx", 0), cy = num("cy", 0);
                if (!r || !cx || !cy) return false;
                if (!(*r > 0)) return setWhy(why, where + ".r: above 0"), false;
                s.kind = "circle";
                s.circle.c = {*cx, *cy};
                s.circle.r = *r;
                s.circle.container = a.flag("container", false);
            } else if (kind == "gap") {
                s.kind = "gap";
                bool missing = false;
                for (const Value& ref : a.get("sides")->items) {
                    const std::string t = ref.s;
                    const size_t b = t.find('[');
                    const std::string base = t.substr(0, b);
                    auto it = named.find(base);
                    if (it == named.end() || it->second.empty()) {
                        missing = true;  // left out (only_if): so is the gap
                        break;
                    }
                    int at = 0;
                    if (b != std::string::npos) {
                        std::string w;
                        auto v = evalWith(t.substr(b + 1, t.rfind(']') - b - 1), look, &w);
                        if (!v) return setWhy(why, where + ".sides: " + w), false;
                        const int m = int(it->second.size());
                        at = ((int(std::lround(*v)) % m) + m) % m;
                    }
                    const Shape& c = st.shapes[size_t(it->second[size_t(at)])];
                    if (c.kind != "circle") return setWhy(why, where + ".sides: \"" + base + "\" is not a circle"), false;
                    s.sides.push_back(c.circle);
                }
                if (missing) continue;
            }
            if (s.kind == "polygon") {
                if (s.pts.size() < 3 || !(std::fabs(ringArea(s.pts)) > 0)) return setWhy(why, where + ": the polygon has no area"), false;
                s.street.assign(s.pts.size(), a.flag("street", false) ? 1 : 0);
            }
            s.id = int(st.shapes.size());
            if (!name.empty()) named[name].push_back(s.id);
            // its outline drawn (circles that hold a gap, polygons), unless draw is false
            if (a.flag("draw", kind != "gap")) {
                const std::string key = "a" + std::to_string(s.id);
                if (s.kind == "polygon")
                    for (size_t k = 0; k < s.pts.size(); ++k)
                        st.axiomLines.push_back(segmentCurve(s.pts[k], s.pts[(k + 1) % s.pts.size()], key + "." + std::to_string(k)));
                else if (s.kind == "circle")
                    st.axiomLines.push_back(circleCurve(s.circle.c, s.circle.r, key));
            }
            st.shapes.push_back(std::move(s));
        }
    }
    if (st.shapes.empty()) return setWhy(why, "the axiom has no shapes"), false;
    // the plane's tolerance and street edges
    std::vector<urban::Pt> all;
    for (const Shape& s : st.shapes) {
        for (const Vec2& p : s.pts) all.emplace_back(p.x, p.y);
        for (size_t k = 0; k < s.street.size(); ++k)
            if (s.street[k]) st.streets.emplace_back(s.pts[k], s.pts[(k + 1) % s.pts.size()]);
    }
    if (!all.empty()) st.eps = urban::epsFor(all);
    return true;
}

}  // namespace

std::optional<State> begin(const Grammar& g, const std::map<std::string, std::string>& overrides, long long seed, std::string* why)
{
    State st;
    st.g = g;
    st.seed = seed;
    for (const auto& [k, v] : overrides) {
        bool found = false;
        for (const Param& p : g.params) found = found || p.name == k;
        if (!found) {
            if (why) *why = "\"" + k + "\" is not a parameter of " + g.id;
            return std::nullopt;
        }
    }
    st.overrides = overrides;
    for (const Param& p : g.params) {
        auto it = overrides.find(p.name);
        const std::string text = it != overrides.end() ? it->second : p.value;
        std::string w;
        auto v = evalWith(text, [&](const std::string& n) { return st.value(n); }, &w);
        if (!v) {
            if (why) *why = "parameter " + p.name + ": " + w;
            return std::nullopt;
        }
        st.values.emplace_back(p.name, *v);
    }
    if (!layAxiom(st, why)) return std::nullopt;
    return st;
}

StepResult step(State& s, const std::string& rule, int shape)
{
    StepResult res;
    if (!rule.empty() && !s.g.rule(rule)) {
        res.why = "no rule " + rule + " in " + s.g.id;
        return res;
    }
    if (shape >= 0) {
        if (shape >= int(s.shapes.size())) {
            res.why = "no shape " + std::to_string(shape);
            return res;
        }
        const Shape& sh = s.shapes[size_t(shape)];
        const auto rules = rulesFor(s, sh, rule);
        if (rules.empty()) {
            std::string w = "no rule applies to shape " + std::to_string(shape) + " (" + sh.label + ")";
            if (!rule.empty()) matches(s, *s.g.rule(rule), sh, &w);
            res.why = w;
            return res;
        }
        for (const Rule* r : rules)
            if (apply(s, *r, shape, nullptr, &res.why)) {
                res.applied = true, res.index = int(s.derivation.size()) - 1, res.why.clear();
                return res;
            }
        return res;
    }
    // the next shape by the grammar's order (ties: the lower id), passing over those no rule could rewrite
    std::set<int> stuck(s.stuck.begin(), s.stuck.end());
    for (;;) {
        int best = -1;
        double key = 0;
        for (const Shape& sh : s.shapes) {
            if (!sh.live || stuck.count(sh.id)) continue;
            bool any = false;
            for (const Rule& r : s.g.rules)
                if ((rule.empty() || r.name == rule) && matches(s, r, sh)) {
                    any = true;
                    break;
                }
            if (!any) continue;
            const double k = orderKey(s, sh);
            if (best < 0 || k > key + 1e-12 * std::max(1.0, std::fabs(key))) best = sh.id, key = k;
        }
        if (best < 0) {
            res.done = true;
            res.why = rule.empty() ? "no rule applies to any shape" : "rule " + rule + " applies to no shape";
            s.stuck.assign(stuck.begin(), stuck.end());
            return res;
        }
        std::string w;
        for (const Rule* r : rulesFor(s, s.shapes[size_t(best)], rule))
            if (apply(s, *r, best, nullptr, &w)) {
                res.applied = true, res.index = int(s.derivation.size()) - 1;
                s.stuck.assign(stuck.begin(), stuck.end());
                return res;
            }
        stuck.insert(best);  // no rule could: it stays as it is
    }
}

int run(State& s, int count, int cap, std::string* why)
{
    int made = 0;
    const int limit = count > 0 ? count : cap;
    while (made < limit) {
        const StepResult r = step(s);
        if (!r.applied) {
            if (why && !r.done) *why = r.why;
            break;
        }
        ++made;
    }
    if (count <= 0 && made >= cap && why) *why = "stopped after " + std::to_string(cap) + " applications";
    return made;
}

std::optional<State> replay(const Grammar& g, const std::map<std::string, std::string>& overrides, long long seed, const std::vector<Application>& d,
                            std::string* why)
{
    auto st = begin(g, overrides, seed, why);
    if (!st) return std::nullopt;
    for (size_t i = 0; i < d.size(); ++i) {
        const Application& a = d[i];
        const std::string at = "derivation entry " + std::to_string(i) + ": ";
        const Rule* r = st->g.rule(a.rule);
        if (!r) return setWhy(why, at + "no rule " + a.rule), std::nullopt;
        if (a.shape < 0 || a.shape >= int(st->shapes.size())) return setWhy(why, at + "no shape " + std::to_string(a.shape)), std::nullopt;
        std::string w;
        if (!matches(*st, *r, st->shapes[size_t(a.shape)], &w)) return setWhy(why, at + w), std::nullopt;
        if (!apply(*st, *r, a.shape, &a.chosen, &w)) return setWhy(why, at + w), std::nullopt;
        const Application& b = st->derivation.back();
        if (!a.made.empty() && b.made != a.made) return setWhy(why, at + "it made other shapes than recorded"), std::nullopt;
    }
    return st;
}

bool undo(State& s, int count, std::string* why)
{
    if (count <= 0) return true;
    if (s.derivation.empty()) return setWhy(why, "nothing to take back"), false;
    std::vector<Application> keep(s.derivation.begin(), s.derivation.end() - std::min<long>(count, long(s.derivation.size())));
    auto r = replay(s.g, s.overrides, s.seed, keep, why);
    if (!r) return false;
    s = std::move(*r);
    return true;
}

bool sameShapes(const State& a, const State& b, double tol, std::string* why)
{
    if (a.shapes.size() != b.shapes.size()) return setWhy(why, std::to_string(a.shapes.size()) + " shapes against " + std::to_string(b.shapes.size())), false;
    for (size_t i = 0; i < a.shapes.size(); ++i) {
        const Shape &x = a.shapes[i], &y = b.shapes[i];
        const std::string at = "shape " + std::to_string(i) + ": ";
        if (x.label != y.label || x.kind != y.kind || x.live != y.live) return setWhy(why, at + "label, kind or live differ"), false;
        if (x.pts.size() != y.pts.size()) return setWhy(why, at + "corners differ"), false;
        for (size_t k = 0; k < x.pts.size(); ++k)
            if (std::hypot(x.pts[k].x - y.pts[k].x, x.pts[k].y - y.pts[k].y) > tol) return setWhy(why, at + "a corner moved"), false;
        if (std::hypot(x.circle.c.x - y.circle.c.x, x.circle.c.y - y.circle.c.y) > tol || std::fabs(x.circle.r - y.circle.r) > tol)
            return setWhy(why, at + "the circle differs"), false;
    }
    return true;
}

std::vector<const Shape*> leaves(const State& s)
{
    std::vector<const Shape*> v;
    for (const Shape& x : s.shapes)
        if (x.live) v.push_back(&x);
    return v;
}

std::vector<ProductCurve> cutLines(const State& s)
{
    std::vector<ProductCurve> v;
    for (const Application& a : s.derivation) v.insert(v.end(), a.lines.begin(), a.lines.end());
    return v;
}

std::vector<ProductCurve> skeleton(const State& s)
{
    std::vector<ProductCurve> v = s.axiomLines;
    const auto c = cutLines(s);
    v.insert(v.end(), c.begin(), c.end());
    return v;
}

std::string derivationText(const State& s, int last)
{
    std::string t;
    const size_t from = last < 0 ? 0 : s.derivation.size() - std::min<size_t>(size_t(last), s.derivation.size());
    for (size_t i = from; i < s.derivation.size(); ++i) {
        const Application& a = s.derivation[i];
        t += "  " + std::to_string(i + 1) + ". " + a.rule + " on " + a.label + " #" + std::to_string(a.shape) + " ->";
        for (int m : a.made) t += " " + s.shapes[size_t(m)].label + " #" + std::to_string(m);
        t += "\n";
    }
    return t;
}

tracery::CutResult bars(const State& s, double bar, double frame, int layers)
{
    tracery::Field f;
    tracery::CutSpec spec;
    // the axiom's polygons as the boundary (their outlines are the frame)
    tracery::Boundary b;
    for (const Shape& x : s.shapes) {
        if (x.madeBy >= 0 || x.kind != "polygon") continue;
        tracery::BarLoop l;
        for (size_t k = 0; k < x.pts.size(); ++k) {
            l.edges.push_back(segmentCurve(x.pts[k], x.pts[(k + 1) % x.pts.size()], "frame"));
            b.box.grow(x.pts[k]);
        }
        l.area = ringArea(x.pts);
        b.loops.push_back(std::move(l));
    }
    if (frame > 0 && b.ok()) {
        f.curves = cutLines(s);
        spec.mode = "frame";
        spec.frame = frame;
        return tracery::cutField(f, &b, spec, bar, std::max(1, layers));
    }
    f.curves = skeleton(s);
    spec.mode = "none";
    return tracery::cutField(f, nullptr, spec, bar, std::max(1, layers));
}

std::string drawingSvg(const State& s, const tracery::CutResult* br, int size, bool labels)
{
    tracery::Box2 box;
    for (const ProductCurve& c : skeleton(s)) box.grow(c);
    if (br)
        for (const tracery::BarLoop& l : br->outerLoops())
            for (const Vec2& p : tracery::loopPoints(l)) box.grow(p);
    if (!box.valid()) return "<svg xmlns=\"http://www.w3.org/2000/svg\"/>";
    const double pad = 0.04 * std::max(box.width(), box.height()) + 1e-9;
    const double w = box.width() + 2 * pad, h = box.height() + 2 * pad;
    const double k = size / w;
    const int H = int(std::lround(h * k));
    auto X = [&](double x) { return px((x - box.x0 + pad) * k); };
    auto Y = [&](double y) { return px((box.y1 + pad - y) * k); };
    std::string o = "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"" + std::to_string(size) + "\" height=\"" + std::to_string(H) + "\" viewBox=\"0 0 " +
                    std::to_string(size) + " " + std::to_string(H) + "\">\n<rect width=\"100%\" height=\"100%\" fill=\"#ffffff\"/>\n";
    auto path = [&](const std::vector<Vec2>& pts) {
        std::string d;
        for (size_t i = 0; i < pts.size(); ++i) d += (i ? "L" : "M") + X(pts[i].x) + " " + Y(pts[i].y);
        return d + "Z";
    };
    if (br && br->ok()) {
        std::string d;
        for (const tracery::BarLoop& l : br->outerLoops()) d += path(tracery::loopPoints(l, 2));
        const auto openings = br->openingLoops();
        if (!openings.empty())
            for (const tracery::BarLoop& l : openings[0]) d += path(tracery::loopPoints(l, 2));
        o += "<path d=\"" + d + "\" fill=\"#3b2f26\" fill-rule=\"evenodd\" stroke=\"none\"/>\n";
    } else {
        for (const ProductCurve& c : skeleton(s)) {
            if (c.isArc) {
                o += "<circle cx=\"" + X(c.c.x) + "\" cy=\"" + Y(c.c.y) + "\" r=\"" + px(c.r * k) + "\" fill=\"none\" stroke=\"#17191c\" stroke-width=\"1.2\"/>\n";
            } else
                o += "<line x1=\"" + X(c.p0.x) + "\" y1=\"" + Y(c.p0.y) + "\" x2=\"" + X(c.p1.x) + "\" y2=\"" + Y(c.p1.y) +
                     "\" stroke=\"#17191c\" stroke-width=\"1.2\"/>\n";
        }
    }
    if (labels)
        for (const Shape* x : leaves(s)) {
            Vec2 c = x->kind == "polygon" ? ringCentroid(x->pts) : x->kind == "circle" ? x->circle.c : Vec2{};
            if (x->kind == "gap") continue;
            o += "<text x=\"" + X(c.x) + "\" y=\"" + Y(c.y) + "\" font-family=\"Helvetica\" font-size=\"10\" fill=\"#e8472b\" text-anchor=\"middle\">" +
                 x->label + " " + std::to_string(x->id) + "</text>\n";
        }
    return o + "</svg>\n";
}

// ---------------------------------------------------------------- JSON

Value applicationJson(const Application& a)
{
    Value o = Value::object();
    o.set("rule", Value::string(a.rule));
    o.set("shape", Value::number(a.shape));
    o.set("label", Value::string(a.label));
    o.set("chosen", a.chosen);
    Value m = Value::array();
    for (int k : a.made) m.push(Value::number(k));
    o.set("made", m);
    return o;
}

std::optional<Application> applicationFromJson(const Value& v, std::string* why)
{
    if (!v.isObject() || v.str("rule").empty() || !v.get("shape")) return setWhy(why, "a derivation entry wants rule and shape"), std::nullopt;
    Application a;
    a.rule = v.str("rule");
    a.shape = int(v.num("shape", -1));
    a.label = v.str("label");
    if (const Value* c = v.get("chosen")) a.chosen = *c;
    if (const Value* m = v.get("made"))
        for (const Value& k : m->items) a.made.push_back(int(k.n));
    return a;
}

Value grammarJson(const Grammar& g) { return g.source; }

namespace {

Value pointJson(Vec2 p) { return Value::array({Value::number(p.x), Value::number(p.y)}); }

}  // namespace

Value stateJson(const State& s, bool shapes)
{
    Value o = Value::object();
    o.set("grammar", s.g.source);
    o.set("seed", Value::number(double(s.seed)));
    Value p = Value::object();
    for (const auto& [k, v] : s.overrides) p.set(k, Value::string(v));
    o.set("params", p);
    Value d = Value::array();
    for (const Application& a : s.derivation) d.push(applicationJson(a));
    o.set("derivation", d);
    if (!shapes) return o;
    Value vals = Value::object();
    for (const auto& [k, v] : s.values) vals.set(k, Value::number(v));
    o.set("values", vals);
    Value live = Value::array();
    for (const Shape* x : leaves(s)) {
        Value j = Value::object();
        j.set("id", Value::number(x->id));
        j.set("label", Value::string(x->label));
        j.set("kind", Value::string(x->kind));
        j.set("depth", Value::number(x->depth));
        j.set("area", Value::number(x->area()));
        if (x->kind == "polygon") {
            Value pts = Value::array();
            for (const Vec2& q : x->pts) pts.push(pointJson(q));
            j.set("points", pts);
        } else if (x->kind == "circle") {
            j.set("center", pointJson(x->circle.c));
            j.set("r", Value::number(x->circle.r));
        } else if (x->kind == "gap") {
            Value sides = Value::array();
            for (const Circle& c : x->sides) {
                Value k = Value::object();
                k.set("center", pointJson(c.c));
                k.set("r", Value::number(c.r));
                if (c.container) k.set("container", Value::boolean(true));
                sides.push(k);
            }
            j.set("sides", sides);
        }
        live.push(j);
    }
    o.set("shapes", live);
    o.set("steps", Value::number(double(s.derivation.size())));
    // which rules could still apply, and to how many shapes
    Value next = Value::object();
    for (const Rule& r : s.g.rules) {
        int n = 0;
        for (const Shape& x : s.shapes)
            if (matches(s, r, x) && std::find(s.stuck.begin(), s.stuck.end(), x.id) == s.stuck.end()) ++n;
        next.set(r.name, Value::number(n));
    }
    o.set("applicable", next);
    return o;
}

std::optional<State> stateFromJson(const Value& v, std::string* why)
{
    if (!v.isObject()) return setWhy(why, "a derivation is a JSON object"), std::nullopt;
    const Value* gj = v.get("grammar");
    std::optional<Grammar> g;
    if (gj && gj->isObject()) g = grammarFromJson(*gj, why);
    else if (gj && gj->isString()) {
        if (const Grammar* f = findGrammar(gj->s)) g = *f;
        else if (why) *why = "no grammar " + gj->s;
    } else if (why)
        *why = "the derivation names no grammar";
    if (!g) return std::nullopt;
    std::map<std::string, std::string> overrides;
    if (const Value* p = v.get("params"))
        for (const auto& [k, x] : p->fields)
            if (auto e = exprOf(&x)) overrides[k] = *e;
    std::vector<Application> d;
    if (const Value* dj = v.get("derivation"))
        for (const Value& a : dj->items) {
            auto x = applicationFromJson(a, why);
            if (!x) return std::nullopt;
            d.push_back(std::move(*x));
        }
    return replay(*g, overrides, (long long)v.num("seed", 1), d, why);
}

double foilRadius(double R, int n)
{
    const double s = std::sin(kPi / n);
    return R * s / (1 + s);
}

}  // namespace dn::grammar
