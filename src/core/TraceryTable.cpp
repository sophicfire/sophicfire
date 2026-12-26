// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "core/TraceryTable.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <set>

#include "core/Document.h"
#include "core/TraceryDesign.h"
#include "core/TraceryDoc.h"
#include "core/TraceryPattern.h"
#include "core/TraceryPlate.h"
#include "core/TracerySolid.h"

namespace dn::tracery {

std::string shortNumber(double v)
{
    if (!std::isfinite(v)) return "?";
    if (std::fabs(v) < 5e-10) return "0";
    char buf[64];
    std::snprintf(buf, sizeof buf, "%.6g", v);
    std::string s = buf;
    if (s.find('e') != std::string::npos) {  // very large or small: plain digits
        std::snprintf(buf, sizeof buf, "%.9f", v);
        s = buf;
        while (!s.empty() && s.back() == '0') s.pop_back();
        if (!s.empty() && s.back() == '.') s.pop_back();
    }
    return s;
}

namespace {

std::string pointText(Vec2 p) { return "(" + shortNumber(p.x) + ", " + shortNumber(p.y) + ")"; }

std::string trimmed(const std::string& s)
{
    size_t a = 0, b = s.size();
    while (a < b && (s[a] == ' ' || s[a] == '\t')) ++a;
    while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t')) --b;
    return s.substr(a, b - a);
}

// The names a root is used under as a count: an array's count, a product's array count.
std::set<std::string> countNames(const Graph& g)
{
    std::set<std::string> out;
    for (const Item& it : g.items)
        if (it.op == "array" && it.args.size() >= 3) out.insert(it.args[2]);
    for (const Product& p : g.products)
        if (!p.arrayCount.empty()) out.insert(p.arrayCount);
    return out;
}

// Whether a root's value is read as a whole number by anything: a count, or inside round() / floor() of an expression.
bool readWhole(const Graph& g, const std::string& name, const std::set<std::string>& counts)
{
    if (counts.count(name)) return true;
    // A motif graph's own whole roots (core/TraceryMotifs: counts and switches held as numbers).
    static const std::set<std::string> known = {"n", "lights", "layers", "cusps", "levels"};
    if (known.count(name) && g.item("motif")) return true;
    return false;
}

}  // namespace

std::string valueText(const Value& v)
{
    switch (v.kind) {
    case Value::Kind::Number: return shortNumber(v.number);
    case Value::Kind::Point: return pointText(v.p);
    case Value::Kind::Circle: return "circle at " + pointText(v.p) + ", radius " + shortNumber(v.r);
    case Value::Kind::Line: {
        double a = std::atan2(v.dir.y, v.dir.x) * 180.0 / 3.14159265358979323846;
        return "line through " + pointText(v.p) + " at " + shortNumber(std::round(a * 1000) / 1000) + " deg";
    }
    default: return {};
    }
}

std::vector<std::pair<int, std::string>> noteChoices(const std::string& note)
{
    std::vector<std::pair<int, std::string>> out;
    size_t at = 0;
    while (at <= note.size()) {
        const size_t comma = note.find(',', at);
        const std::string part = trimmed(note.substr(at, comma == std::string::npos ? std::string::npos : comma - at));
        size_t k = 0;
        while (k < part.size() && part[k] >= '0' && part[k] <= '9') ++k;
        if (k == 0 || k >= part.size() || part[k] != ' ') return {};
        const std::string words = trimmed(part.substr(k));
        if (words.empty() || words.find(':') != std::string::npos || words.find('(') != std::string::npos) return {};
        out.push_back({std::atoi(part.substr(0, k).c_str()), words});
        if (comma == std::string::npos) break;
        at = comma + 1;
    }
    if (out.size() < 2) return {};
    return out;
}

Table tableOf(const Graph& g, const Evaluation& e)
{
    Table t;
    const std::set<std::string> counts = countNames(g);
    std::vector<std::string> failedNames;
    for (size_t i = 0; i < g.items.size(); ++i) {
        const Item& it = g.items[i];
        const ItemResult* r = e.item(it.name);
        if (it.root()) {
            RootRow row;
            row.name = it.name;
            row.note = it.note;
            if (it.op == "point") {
                row.kind = RootRow::Kind::Point;
                if (r) row.point = r->value.p;
                row.text = shortNumber(row.point.x) + " " + shortNumber(row.point.y);
            } else {
                row.value = r ? r->value.number : 0;
                row.text = shortNumber(row.value);
                const bool whole = std::fabs(row.value - std::round(row.value)) < 1e-9;
                row.choices = whole ? noteChoices(it.note) : std::vector<std::pair<int, std::string>>{};
                const bool listed = std::any_of(row.choices.begin(), row.choices.end(), [&](const auto& c) { return c.first == int(std::lround(row.value)); });
                if (!row.choices.empty() && listed) row.kind = RootRow::Kind::Choice;
                else if (whole && readWhole(g, it.name, counts)) {
                    row.choices.clear();
                    row.kind = RootRow::Kind::Whole;
                    row.decimals = 0;
                    row.lo = counts.count(it.name) ? 1 : 0;
                    row.hi = std::max(12.0, 2 * row.value);
                    if (it.name == "cusps") row.hi = 1;
                } else {
                    row.choices.clear();
                    row.kind = RootRow::Kind::Number;
                    const double a = std::fabs(row.value);
                    if (a < 1e-12) row.lo = 0, row.hi = 10;  // nothing yet: a length or an amount, from 0 (a negative one is typed)
                    else if (row.value > 0) row.lo = 0, row.hi = 2 * row.value;
                    else row.lo = 2 * row.value, row.hi = 0;
                    row.decimals = a >= 100 ? 1 : a >= 1 ? 2 : 3;
                }
            }
            t.roots.push_back(std::move(row));
            continue;
        }
        StepRow row;
        row.index = int(i);
        row.name = it.name;
        row.op = it.op;
        const std::string line = itemLine(it);
        const size_t eq = line.find(" = ");
        row.text = eq == std::string::npos ? line : line.substr(eq + 3);
        if (const size_t hash = row.text.find("  #"); hash != std::string::npos) row.text = trimmed(row.text.substr(0, hash));
        row.note = it.note;
        if (const OpInfo* info = opInfo(it.op)) row.makes = info->makes;
        if (r) {
            row.status = r->status;
            row.why = r->why;
            row.blockedBy = r->blockedBy;
            row.choice = r->choice;
            row.ambiguous = r->ambiguous;
            row.stale = r->stale;
            if (r->value.kind != Value::Kind::None) {
                row.makes = kindName(r->value.kind);
                row.value = valueText(r->value);
            }
            if (!r->entries.empty()) row.value = std::to_string(r->entries.size()) + " x " + row.value;
            if (r->status == Status::Failed || r->status == Status::Error) ++t.failed, failedNames.push_back(it.name);
            else if (r->status == Status::Blocked) ++t.blocked;
            if (r->ambiguous) ++t.ambiguous;
        }
        t.steps.push_back(std::move(row));
    }
    for (size_t i = 0; i < g.products.size(); ++i) {
        const Product& p = g.products[i];
        ProductRow row;
        row.index = int(i);
        row.name = p.name;
        const std::string line = productLine(p);
        const size_t colon = line.find(": ");
        row.text = colon == std::string::npos ? line : line.substr(colon + 2);
        if (const ProductResult* r = e.product(p.name)) {
            row.status = r->status;
            row.why = r->why;
            row.blockedBy = r->blockedBy;
            row.curves = int(r->curves.size());
            if (r->status == Status::Failed || r->status == Status::Error) ++t.failed, failedNames.push_back(p.name);
            else if (r->status == Status::Blocked) ++t.blocked;
        }
        t.products.push_back(std::move(row));
    }
    t.summary = std::to_string(t.steps.size()) + (t.steps.size() == 1 ? " step, " : " steps, ") + std::to_string(t.products.size()) +
                (t.products.size() == 1 ? " product: " : " products: ");
    if (!t.failed && !t.blocked) t.summary += t.ambiguous ? "worked out, " + std::to_string(t.ambiguous) + " with more than one solution left" : "all worked out";
    else {
        t.summary += std::to_string(t.failed) + " failed (";
        for (size_t i = 0; i < failedNames.size() && i < 3; ++i) t.summary += (i ? ", " : "") + failedNames[i];
        if (failedNames.size() > 3) t.summary += " ...";
        t.summary += ")";
        if (t.blocked) t.summary += ", " + std::to_string(t.blocked) + " waiting for " + (t.failed == 1 ? "it" : "them");
    }
    return t;
}

std::vector<Entry> entries(const Document& doc)
{
    std::vector<Entry> out;
    const std::vector<std::string> designs = designNames(doc);
    const std::set<std::string> isDesign(designs.begin(), designs.end());
    for (const std::string& n : designs) out.push_back({"design", n, {}, n, barsOf(doc, n)});
    for (const std::string& n : graphNames(doc)) {
        if (isDesign.count(n)) continue;
        const auto objs = productObjects(doc, n);
        out.push_back({"graph", n, {}, n, objs.empty() ? ObjectId(0) : objs.front().first});
    }
    for (const std::string& n : patternNames(doc)) {
        Entry e{"pattern", n, {}, {}, patternBars(doc, n)};
        if (auto s = loadPattern(doc, n)) e.of = s->cell, e.graph = s->cell;
        out.push_back(std::move(e));
    }
    for (const std::string& n : solidNames(doc)) {
        Entry e{"solid", n, {}, {}, solidObject(doc, n)};
        if (auto s = loadSolid(doc, n)) {
            e.of = s->first;
            e.graph = s->first;
            if (auto p = loadPattern(doc, s->first)) e.graph = p->cell;
        }
        out.push_back(std::move(e));
    }
    return out;
}

std::string entryOf(const Document& doc, ObjectId id) { return traceryNameOf(doc, id); }

std::vector<std::string> madeFrom(const Document& doc, const std::string& name)
{
    const std::vector<Entry> es = entries(doc);
    std::set<std::string> gone{name};
    std::vector<std::string> out;
    const auto self = std::find_if(es.begin(), es.end(), [&](const Entry& e) { return e.name == name; });
    if (self == es.end() || self->kind == "solid") return out;
    for (const char* kind : {"pattern", "solid"})  // a pattern of it first, then the solids of it and of its patterns
        for (const Entry& e : es)
            if (e.kind == kind && e.name != name && gone.count(e.of) && !(self->kind == "pattern" && e.kind == "pattern")) {
                gone.insert(e.name);
                out.push_back(e.name);
            }
    return out;
}

bool deleteEntry(Document& doc, const std::string& name, const std::string& step)
{
    const std::vector<Entry> es = entries(doc);
    const auto self = std::find_if(es.begin(), es.end(), [&](const Entry& e) { return e.name == name; });
    if (self == es.end()) return false;
    const std::vector<std::string> with = madeFrom(doc, name);
    const bool own = !doc.recording();
    if (own) doc.beginUndo(step);
    auto one = [&](const Entry& e) {
        if (e.kind == "solid") deleteSolid(doc, e.name, step);
        else if (e.kind == "pattern") deletePattern(doc, e.name, step);
        else {
            if (const ObjectId bars = barsOf(doc, e.name)) doc.remove(bars);
            deleteGraph(doc, e.name, step);
        }
    };
    for (const char* kind : {"solid", "pattern"})  // what is made from it first
        for (const Entry& e : es)
            if (e.kind == kind && std::find(with.begin(), with.end(), e.name) != with.end()) one(e);
    one(*self);
    if (own) doc.endUndo();
    return true;
}

}  // namespace dn::tracery

// ---------------------------------------------------------------- batch 2: forms, what a step is built on, picking

namespace dn::tracery {

namespace {

std::vector<std::string> wordsOf(const std::string& s)
{
    std::vector<std::string> out;
    std::string cur;
    for (char c : s) {
        if (c == ' ' || c == '\t') {
            if (!cur.empty()) out.push_back(cur), cur.clear();
        } else
            cur += c;
    }
    if (!cur.empty()) out.push_back(cur);
    return out;
}

// The words a form writes for a number or an expression (everything else names an item).
bool numberWord(const std::string& op, const std::string& w)
{
    static const std::set<std::string> numbers = {"VALUE", "EXPRESSION", "DISTANCE", "ANGLE", "T", "RADIUS", "D", "FACTOR", "COUNT", "RISE"};
    if (numbers.count(w)) return true;
    return (op == "xy" || op == "point") && (w == "X" || w == "Y");
}

// The names a product refers to.
std::vector<std::string> productNames(const Product& p)
{
    std::vector<std::string> args;
    if (p.kind == "loop") return p.parts;
    for (const std::string* s : {&p.on, &p.from, &p.to, &p.arrayCentre, &p.arrayCount, &p.mirror})
        if (!s->empty()) args.push_back(*s);
    if (const size_t c = p.way.find(':'); c != std::string::npos) args.push_back(p.way.substr(c + 1));
    for (const std::string& o : p.offsets) args.push_back(o);
    return args;
}

}  // namespace

std::string baseName(const std::string& name)
{
    const size_t dot = name.rfind('.');
    if (dot == std::string::npos || dot + 1 >= name.size()) return name;
    for (size_t i = dot + 1; i < name.size(); ++i)
        if (name[i] < '0' || name[i] > '9') return name;
    return name.substr(0, dot);
}

const std::vector<OpForm>& opForms()
{
    static const std::vector<OpForm> list = [] {
        std::vector<OpForm> out;
        for (const OpInfo& info : ops()) {
            const std::string all = info.form;
            size_t at = 0;
            while (at <= all.size()) {
                const size_t bar = all.find(" | ", at);
                const std::string one = trimmed(all.substr(at, bar == std::string::npos ? std::string::npos : bar - at));
                OpForm f;
                f.op = info.op;
                f.form = one;
                f.makes = info.makes;
                f.summary = info.summary;
                const std::vector<std::string> w = wordsOf(one);
                for (size_t i = 1; i < w.size(); ++i) {
                    std::string t = w[i];
                    const bool optional = t.size() > 2 && t.front() == '[' && t.back() == ']';
                    if (optional) t = t.substr(1, t.size() - 2);
                    if (t == "rules" || t.find('|') != std::string::npos) {  // [rules], [small|large]
                        f.rules = true;
                        continue;
                    }
                    f.fields.push_back({t, !numberWord(f.op, t), optional});
                }
                out.push_back(std::move(f));
                if (bar == std::string::npos) break;
                at = bar + 3;
            }
        }
        const char* options = " Options after it: ccw, cw, short or long (which way round), array CENTRE COUNT, mirror LINE, offsets a,b (bar edges), nocentre.";
        out.push_back({"arc", "draw arc CIRCLE from P to Q", "curves", std::string("Draws the arc on a circle from point P to point Q.") + options,
                       {{"CIRCLE", true, false}, {"P", true, false}, {"Q", true, false}}, false, true});
        out.push_back({"circle", "draw circle CIRCLE", "curves", std::string("Draws a whole circle.") + options, {{"CIRCLE", true, false}}, false, true});
        out.push_back({"segment", "draw segment from P to Q", "curves", std::string("Draws the straight segment from point P to point Q.") + options,
                       {{"P", true, false}, {"Q", true, false}}, false, true});
        return out;
    }();
    return list;
}

std::string composeLine(const OpForm& f, const std::string& name, const std::vector<std::string>& values, const std::string& extra, const std::string& note)
{
    std::vector<std::string> v;
    for (size_t i = 0; i < f.fields.size(); ++i) v.push_back(i < values.size() ? trimmed(values[i]) : std::string());
    while (!v.empty() && v.back().empty() && f.fields[v.size() - 1].optional) v.pop_back();
    std::string s = trimmed(name);
    if (f.product) {
        s += ": " + f.op;
        if (f.op == "arc") s += " " + (v.size() > 0 ? v[0] : "") + " from " + (v.size() > 1 ? v[1] : "") + " to " + (v.size() > 2 ? v[2] : "");
        else if (f.op == "circle") s += " " + (v.size() > 0 ? v[0] : "");
        else s += " from " + (v.size() > 0 ? v[0] : "") + " to " + (v.size() > 1 ? v[1] : "");
    } else {
        s += " = " + f.op;
        for (const std::string& a : v) s += " " + a;
    }
    if (!trimmed(extra).empty()) s += " " + trimmed(extra);
    if (!trimmed(note).empty() && !f.product) s += "  # " + trimmed(note);
    return s;
}

std::string stepText(const Graph& g, const std::string& name)
{
    if (const Item* it = g.item(name)) {
        std::string line = itemLine(*it);
        const size_t eq = line.find(" = ");
        line = eq == std::string::npos ? line : line.substr(eq + 3);
        if (const size_t hash = line.find("  #"); hash != std::string::npos) line = line.substr(0, hash);
        return trimmed(line);
    }
    if (const Product* p = g.product(name)) {
        const std::string line = productLine(*p);
        const size_t colon = line.find(": ");
        return colon == std::string::npos ? line : line.substr(colon + 2);
    }
    return {};
}

int formOf(const Graph& g, const Evaluation& e, const std::string& name, std::vector<std::string>& values, std::string& rules)
{
    values.clear();
    rules.clear();
    const Item* it = g.item(name);
    if (!it) return -1;
    for (const std::string& r : it->rules) rules += (rules.empty() ? "" : " ") + r;
    // Whether an argument names a point, line or circle (not a number, not an expression).
    auto geometric = [&](const std::string& a) {
        const ItemResult* r = e.item(baseName(a));
        if (r && r->value.kind != Value::Kind::None) return r->value.kind != Value::Kind::Number;
        const Item* other = g.item(baseName(a));
        return other != nullptr && other->op != "number" && other->op != "expr";
    };
    const std::vector<OpForm>& forms = opForms();
    int byCount = -1;
    for (size_t i = 0; i < forms.size(); ++i) {
        const OpForm& f = forms[i];
        if (f.product || f.op != it->op) continue;
        size_t need = 0;
        for (const Slot& s : f.fields) need += s.optional ? 0 : 1;
        if (it->args.size() < need || it->args.size() > f.fields.size()) continue;
        if (byCount < 0) byCount = int(i);
        bool fits = true;
        for (size_t k = 0; k < it->args.size() && fits; ++k) fits = f.fields[k].item == geometric(it->args[k]);
        if (fits) {
            values = it->args;
            return int(i);
        }
    }
    if (byCount >= 0) values = it->args;
    return byCount;
}

std::vector<std::string> inputsOf(const Graph& g, const std::string& name)
{
    std::vector<std::string> out;
    auto add = [&](const std::string& text) {
        for (const std::string& n : exprNames(text))
            if (g.indexOf(baseName(n)) >= 0 && std::find(out.begin(), out.end(), n) == out.end()) out.push_back(n);
    };
    if (const Item* it = g.item(name)) {
        for (const std::string& a : it->args) add(a);
        for (const std::string& r : it->rules)
            if (const size_t c = r.find(':'); c != std::string::npos) add(r.substr(c + 1));
    } else if (const Product* p = g.product(name)) {
        for (const std::string& a : productNames(*p)) add(a);
    }
    return out;
}

std::vector<std::string> dependents(const Graph& g, const std::string& name)
{
    Graph copy = g;
    std::vector<std::string> removed;
    removeNamed(copy, name, &removed);
    removed.erase(std::remove(removed.begin(), removed.end(), name), removed.end());
    return removed;
}

std::string freeStepName(const Graph& g, const std::string& makes, bool product)
{
    const std::string stem = product ? "d" : makes == "point" ? "P" : makes == "line" ? "L" : makes == "circle" ? "C" : makes == "number" ? "v" : "S";
    for (int k = 1;; ++k) {
        const std::string n = stem + std::to_string(k);
        if (g.indexOf(n) < 0 && !g.product(n)) return n;
    }
}

Extent extentOf(const Evaluation& e)
{
    Extent x;
    double x0 = 1e300, x1 = -1e300, y0 = 1e300, y1 = -1e300;
    auto take = [&](const Value& v) {
        if (v.kind != Value::Kind::Point && v.kind != Value::Kind::Circle) return;
        const double r = v.kind == Value::Kind::Circle ? v.r : 0;
        x0 = std::min(x0, v.p.x - r), x1 = std::max(x1, v.p.x + r), y0 = std::min(y0, v.p.y - r), y1 = std::max(y1, v.p.y + r);
    };
    for (const auto& [name, r] : e.items) {
        if (r.entries.empty()) take(r.value);
        else
            for (const Value& v : r.entries) take(v);
    }
    if (x1 >= x0) {
        x.mid = {(x0 + x1) / 2, (y0 + y1) / 2};
        x.reach = std::max(1e-6, 0.75 * std::hypot(x1 - x0, y1 - y0));
    }
    return x;
}

std::string hitItem(const Evaluation& e, const std::function<bool(Vec2, double&, double&)>& toScreen, double x, double y, double tol)
{
    const Extent ext = extentOf(e);
    auto segmentDistance = [&](double ax, double ay, double bx, double by) {
        const double dx = bx - ax, dy = by - ay, len2 = dx * dx + dy * dy;
        double t = len2 > 0 ? ((x - ax) * dx + (y - ay) * dy) / len2 : 0;
        t = std::clamp(t, 0.0, 1.0);
        return std::hypot(x - (ax + t * dx), y - (ay + t * dy));
    };
    auto distanceTo = [&](const Value& v) {
        double sx, sy;
        if (v.kind == Value::Kind::Point) return toScreen(v.p, sx, sy) ? std::hypot(x - sx, y - sy) - 4 : 1e300;  // a point wins when as near
        if (v.kind == Value::Kind::Line) {
            const double t = (ext.mid.x - v.p.x) * v.dir.x + (ext.mid.y - v.p.y) * v.dir.y;
            const Vec2 c{v.p.x + t * v.dir.x, v.p.y + t * v.dir.y};
            double best = 1e300, px = 0, py = 0;
            bool pen = false;
            for (int i = 0; i <= 16; ++i) {  // in pieces: a perspective view may see only part of it
                const double s = ext.reach * (i / 8.0 - 1);
                if (!toScreen({c.x + s * v.dir.x, c.y + s * v.dir.y}, sx, sy)) {
                    pen = false;
                    continue;
                }
                if (pen) best = std::min(best, segmentDistance(px, py, sx, sy));
                px = sx, py = sy, pen = true;
            }
            return best;
        }
        if (v.kind == Value::Kind::Circle) {
            double best = 1e300, px = 0, py = 0;
            bool pen = false;
            for (int i = 0; i <= 96; ++i) {
                const double a = 2 * 3.14159265358979323846 * i / 96;
                if (!toScreen({v.p.x + v.r * std::cos(a), v.p.y + v.r * std::sin(a)}, sx, sy)) {
                    pen = false;
                    continue;
                }
                if (pen) best = std::min(best, segmentDistance(px, py, sx, sy));
                px = sx, py = sy, pen = true;
            }
            return best;
        }
        return 1e300;
    };
    std::string hit;
    double best = tol;
    for (const auto& [name, r] : e.items) {
        if (r.status != Status::Ok) continue;
        if (r.entries.empty()) {
            if (const double d = distanceTo(r.value); d < best) best = d, hit = name;
        } else
            for (size_t k = 0; k < r.entries.size(); ++k)
                if (const double d = distanceTo(r.entries[k]); d < best) best = d, hit = name + "." + std::to_string(k);
    }
    return hit;
}

}  // namespace dn::tracery
