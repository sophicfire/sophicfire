// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 47B: dragging a construction step graph's arcs and circles (core/TraceryDrag.h, docs/commands/tracery.md §13).
#include "core/TraceryDrag.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <set>

#include "core/nodes/Json.h"

namespace dn::tracery {

namespace {

constexpr double kPi = 3.14159265358979323846;

// Card 58A (batch46 L09): a step's name as a handle's words say it. Construction steps (named "c_...": the helper
// lines a generated drawing keeps out of its bars) read as "construction P2", not as the internal "c_p2".
std::string spoken(const std::string& n)
{
    if (n.rfind("c_", 0) != 0 || n.size() < 3) return n;
    std::string r = n.substr(2);
    for (char& c : r) c = char(std::toupper(static_cast<unsigned char>(c)));
    return "construction " + r;
}
// A point's: "point P", "construction point P2".
std::string pointWords(const std::string& n)
{
    const std::string s = spoken(n);
    return s.rfind("construction ", 0) == 0 ? "construction point " + s.substr(13) : "point " + s;
}

Vec2 add(Vec2 a, Vec2 b) { return {a.x + b.x, a.y + b.y}; }
Vec2 sub(Vec2 a, Vec2 b) { return {a.x - b.x, a.y - b.y}; }
Vec2 mul(Vec2 a, double s) { return {a.x * s, a.y * s}; }
double dot(Vec2 a, Vec2 b) { return a.x * b.x + a.y * b.y; }
double cross(Vec2 a, Vec2 b) { return a.x * b.y - a.y * b.x; }
double len(Vec2 a) { return std::hypot(a.x, a.y); }
double dist(Vec2 a, Vec2 b) { return len(sub(a, b)); }
Vec2 unit(Vec2 a)
{
    const double l = len(a);
    return l > 0 ? mul(a, 1 / l) : Vec2{1, 0};
}
Vec2 leftNormal(Vec2 d) { return {-d.y, d.x}; }
double deg(double r) { return r * 180 / kPi; }

std::string num(double v)
{
    if (std::fabs(v) < 1e-12) v = 0;
    char b[40];
    std::snprintf(b, sizeof b, "%.15g", v);
    return b;
}

std::pair<std::string, int> entryOf(const std::string& s)
{
    const size_t dotAt = s.rfind('.');
    if (dotAt == std::string::npos || dotAt == 0 || dotAt + 1 >= s.size()) return {s, -1};
    for (size_t i = dotAt + 1; i < s.size(); ++i)
        if (!std::isdigit(static_cast<unsigned char>(s[i]))) return {s, -1};
    return {s.substr(0, dotAt), std::atoi(s.c_str() + dotAt + 1)};
}

bool literal(const std::string& s, double* v = nullptr)
{
    if (s.empty()) return false;
    char* end = nullptr;
    const double d = std::strtod(s.c_str(), &end);
    if (!end || *end || !std::isfinite(d)) return false;
    if (v) *v = d;
    return true;
}

// The size of the graph (as 47A's evaluator takes it): the largest root number, at least 1.
double scaleOf(const Graph& g)
{
    double s = 1;
    for (const Item& it : g.items) {
        if (!it.root()) continue;
        for (const std::string& a : it.args) {
            double v;
            if (literal(a, &v)) s = std::max(s, std::fabs(v));
        }
    }
    return s;
}

// The base names an item mentions (arguments, expressions, rules).
std::vector<std::string> mentions(const std::vector<std::string>& args, const std::vector<std::string>& rules)
{
    std::vector<std::string> out;
    auto put = [&](const std::string& n) {
        const std::string b = entryOf(n).first;
        if (std::find(out.begin(), out.end(), b) == out.end()) out.push_back(b);
    };
    for (const std::string& a : args)
        for (const std::string& n : exprNames(a)) put(n);
    for (const std::string& r : rules)
        if (const size_t c = r.find(':'); c != std::string::npos) put(r.substr(c + 1));
    return out;
}
std::vector<std::string> mentionsOf(const Item& it) { return mentions(it.args, it.rules); }
std::vector<std::string> mentionsOf(const Product& p)
{
    std::vector<std::string> a;
    for (const std::string* s : {&p.on, &p.from, &p.to, &p.arrayCentre, &p.arrayCount, &p.mirror})
        if (!s->empty()) a.push_back(*s);
    for (const std::string& o : p.offsets) a.push_back(o);
    if (const size_t c = p.way.find(':'); c != std::string::npos) a.push_back(p.way.substr(c + 1));
    return mentions(a, {});
}
bool usedAnywhere(const Graph& g, const std::string& name, const std::string& except = {})
{
    for (const Item& it : g.items)
        if (it.name != except && it.name != name) {
            const auto m = mentionsOf(it);
            if (std::find(m.begin(), m.end(), name) != m.end()) return true;
        }
    for (const Product& p : g.products) {
        const auto m = mentionsOf(p);
        if (std::find(m.begin(), m.end(), name) != m.end()) return true;
    }
    return false;
}

// An argument naming a point, line or circle item (not a number, not an expression).
bool isGeomName(const Graph& g, const std::string& s)
{
    const Item* it = g.item(entryOf(s).first);
    return it && it->op != "number" && it->op != "expr";
}

// Where a number argument's value lives: written in the step (literal), or a number root of its own.
struct Slot {
    int kind = 0;  // 0: neither (an expression: worked out), 1: literal, 2: root
    std::string root;
    explicit operator bool() const { return kind != 0; }
};
Slot slotOf(const Graph& g, const std::string& arg)
{
    Slot s;
    if (literal(arg)) s.kind = 1;
    else if (const Item* it = g.item(arg); it && it->op == "number" && it->args.size() == 1 && literal(it->args[0])) {
        s.kind = 2;
        s.root = arg;
    }
    return s;
}
bool setSlot(Graph& g, const std::string& item, size_t arg, double v)
{
    Item* it = g.item(item);
    if (!it || arg >= it->args.size()) return false;
    const Slot s = slotOf(g, it->args[arg]);
    if (s.kind == 1) it->args[arg] = num(v);
    else if (s.kind == 2) g.item(s.root)->args[0] = num(v);
    else return false;
    return true;
}

std::optional<double> numberIn(const Evaluation& e, const std::string& expr)
{
    return evalExpr(expr, [&e](const std::string& n) { return valueIn(e, n); });
}

std::string joinAnd(const std::vector<std::string>& v)
{
    std::string s;
    for (size_t i = 0; i < v.size(); ++i) s += (i == 0 ? "" : i + 1 == v.size() ? " and " : ", ") + v[i];
    return s;
}

struct Resolved {
    std::string item;  // the base item
    Map2 map;          // its frame to the one asked for
};

// Follows array entries, mirrors, rotations and scalings back to the item they copy.
Resolved resolve(const Graph& g, const Evaluation& e, const std::string& ref)
{
    Resolved r;
    std::string n = ref;
    for (int guard = 0; guard < 32; ++guard) {
        const auto [base, k] = entryOf(n);
        const Item* it = g.item(base);
        r.item = base;
        if (!it) return r;
        const auto& a = it->args;
        if (it->op == "array") {
            auto c = valueIn(e, a[1]);
            auto cnt = numberIn(e, a[2]);
            if (!c || !cnt) return r;
            double step = 360.0 / std::max(1L, std::lround(*cnt));
            if (a.size() == 4)
                if (auto s = numberIn(e, a[3])) step = *s;
            r.map = r.map.after(Map2::rotation(c->p, std::max(k, 0) * step * kPi / 180));
            n = a[0];
            continue;
        }
        if (it->op == "mirror") {
            auto l = valueIn(e, a[1]);
            if (!l) return r;
            r.map = r.map.after(Map2::mirror(l->p, l->dir));
            n = a[0];
            continue;
        }
        if (it->op == "rotate" || it->op == "scale") {
            auto c = valueIn(e, a[1]);
            auto v = numberIn(e, a[2]);
            if (!c || !v) return r;
            r.map = r.map.after(it->op == "rotate" ? Map2::rotation(c->p, *v * kPi / 180) : Map2::scaling(c->p, *v));
            n = a[0];
            continue;
        }
        return r;
    }
    return r;
}

struct KeyParts {
    std::string product;
    int copy = 0;
    bool mirrored = false;
};
KeyParts parseKey(const std::string& key)
{
    KeyParts k;
    k.product = key.substr(0, key.find_first_of("#/~"));
    if (const size_t h = key.find('#'); h != std::string::npos) k.copy = std::atoi(key.c_str() + h + 1);
    k.mirrored = key.find("~m") != std::string::npos;
    return k;
}

Map2 productMap(const Graph& g, const Evaluation& e, const Product& p, const KeyParts& k)
{
    (void)g;
    Map2 m;
    if (k.copy > 0 && !p.arrayCentre.empty()) {
        auto c = valueIn(e, p.arrayCentre);
        auto n = numberIn(e, p.arrayCount);
        if (c && n && *n >= 1) m = Map2::rotation(c->p, 2 * kPi * k.copy / std::lround(*n));
    }
    if (k.mirrored && !p.mirror.empty())
        if (auto l = valueIn(e, p.mirror)) m = Map2::mirror(l->p, l->dir).after(m);
    return m;
}

double mapScale(const Map2& m) { return std::sqrt(std::fabs(m.a * m.d - m.b * m.c)); }

// Where a circle touches (or comes nearest) something: a circle, a line, a point.
Vec2 touchPoint(const Value& k, const Value& x)
{
    if (x.kind == Value::Kind::Line) return add(x.p, mul(x.dir, dot(sub(k.p, x.p), x.dir)));
    if (x.kind == Value::Kind::Point) return x.p;
    const Vec2 u = unit(sub(x.p, k.p));
    const Vec2 a = add(k.p, mul(u, k.r)), b = sub(k.p, mul(u, k.r));
    return std::fabs(dist(a, x.p) - x.r) <= std::fabs(dist(b, x.p) - x.r) ? a : b;
}
// How far a circle is from touching something (0: it touches).
double touchGap(const Value& k, const Value& x)
{
    if (x.kind == Value::Kind::Line) return std::fabs(std::fabs(cross(x.dir, sub(k.p, x.p))) - k.r);
    if (x.kind == Value::Kind::Point) return std::fabs(dist(k.p, x.p) - k.r);
    const double d = dist(k.p, x.p);
    return std::min(std::fabs(d - (k.r + x.r)), std::fabs(d - std::fabs(k.r - x.r)));
}

// ---------------------------------------------------------------- handles

class Builder {
public:
    Builder(const Graph& g, const Evaluation& e) : m_g(g), m_e(e), m_scale(scaleOf(g)) {}
    std::vector<Handle> out;

    void put(Handle h)
    {
        for (const Handle& x : out)
            if (x.id == h.id) return;
        out.push_back(std::move(h));
    }

    // A point's grip: what its step lets it do.
    void point(const std::string& ref, const Map2& m, bool upstream)
    {
        const Resolved r = resolve(m_g, m_e, ref);
        const Item* it = m_g.item(r.item);
        auto v = valueIn(m_e, r.item);
        if (!it || !v || v->kind != Value::Kind::Point) return;
        Handle h;
        h.map = m.after(r.map);
        h.item = r.item;
        h.at = h.map.apply(v->p);
        h.upstream = upstream;
        const auto& a = it->args;
        if (it->op == "point") {
            h.id = "point:" + r.item;
            h.role = "point";
            h.holds = "where " + pointWords(r.item) + " is (x, y)";
        } else if (it->op == "xy") {
            h.id = "point:" + r.item;
            h.role = "point";
            h.holds = "where " + pointWords(r.item) + " is (x, y)";
            h.editable = slotOf(m_g, a[0]) && slotOf(m_g, a[1]);
            if (!h.editable) h.why = "the coordinates of " + pointWords(r.item) + " are worked out (" + itemLine(*it) + "): change its line";
        } else if (it->op == "polar" && a.size() == 2) {
            h.id = "slide:" + r.item;
            h.role = "slide";
            h.holds = "the angle of " + pointWords(r.item) + " on " + spoken(a[0]);
            h.editable = bool(slotOf(m_g, a[1]));
            if (auto ang = numberIn(m_e, a[1])) {
                h.value = *ang;
                h.hasValue = true;
            }
            if (!h.editable) h.why = "the angle of " + pointWords(r.item) + " is worked out (" + a[1] + "): change its line";
        } else if (it->op == "polar") {
            h.id = "point:" + r.item;
            h.role = "point";
            h.holds = "the distance and angle of " + pointWords(r.item) + " from " + spoken(a[0]);
            h.editable = slotOf(m_g, a[1]) && slotOf(m_g, a[2]);
            if (!h.editable) h.why = pointWords(r.item) + " is worked out (" + itemLine(*it) + "): change its line";
        } else if (it->op == "divide") {
            h.id = "slide:" + r.item;
            h.role = "slide";
            h.holds = "where " + pointWords(r.item) + " is between " + spoken(a[0]) + " and " + spoken(a[1]);
            h.editable = bool(slotOf(m_g, a[2]));
            if (auto t = numberIn(m_e, a[2])) {
                h.value = *t;
                h.hasValue = true;
            }
            if (!h.editable) h.why = "the fraction is worked out (" + a[2] + ")";
        } else if (it->op == "apex" || it->op == "apexr") {
            h.id = "rise:" + r.item;
            h.role = "rise";
            h.holds = it->op == "apex" ? "the rise (the radius follows)" : "the radius (the rise follows)";
            h.editable = bool(slotOf(m_g, a[2]));
            auto p = valueIn(m_e, a[0]), q = valueIn(m_e, a[1]);
            if (p && q) {
                h.from = h.map.apply(mul(add(p->p, q->p), 0.5));
                h.stem = true;
            }
            if (auto x = numberIn(m_e, a[2])) {
                h.value = it->op == "apex" ? *x : std::fabs(*x);
                h.hasValue = true;
            }
            if (!h.editable) h.why = "the " + std::string(it->op == "apex" ? "rise" : "radius") + " is worked out (" + a[2] + ")";
        } else if (it->op == "meet" || it->op == "touch") {
            h.id = "fixed:" + ref;
            h.role = "fixed";
            h.editable = false;
            h.why = std::string("where ") + spoken(a[0]) + " and " + spoken(a[1]) + (it->op == "meet" ? " meet" : " touch") + ": move those";
        } else {
            h.id = "fixed:" + ref;
            h.role = "fixed";
            h.editable = false;
            h.why = "made by its step (" + itemLine(*it) + ")";
        }
        put(h);
    }

    // A circle's grips; rimDir: where on the rim (as shown) a radius grip sits.
    void circle(const std::string& ref, const Map2& m, Vec2 rimDir, bool upstream, int depth = 0)
    {
        const Resolved r = resolve(m_g, m_e, ref);
        const Item* it = m_g.item(r.item);
        auto v = valueIn(m_e, r.item);
        if (!it || !v || v->kind != Value::Kind::Circle) return;
        const Map2 M = m.after(r.map);
        const Vec2 c = M.apply(v->p);
        const double rr = v->r * mapScale(M);
        const Vec2 rim = add(c, mul(unit(rimDir), rr));
        const auto& a = it->args;
        Handle centre;
        centre.id = "centre:" + r.item;
        centre.circle = r.item;
        centre.role = "centre";
        centre.at = c;
        centre.map = M;
        centre.upstream = upstream;
        centre.dof = freedomOf(m_g, r.item, &centre.touches);
        auto radiusGrip = [&](const std::string& holds, double value) {
            Handle h;
            h.id = "radius:" + r.item;
            h.circle = r.item;
            h.item = r.item;
            h.role = "radius";
            h.holds = holds;
            h.at = rim;
            h.from = c;
            h.stem = true;
            h.map = M;
            h.upstream = upstream;
            h.value = value;
            h.hasValue = true;
            return h;
        };
        if (it->op == "circle") {
            // the centre: its point's grip, as the circle's
            Builder sub(m_g, m_e);
            sub.point(a[0], M, upstream);
            if (!sub.out.empty()) {
                Handle p = sub.out[0];
                centre.item = p.item;
                centre.map = p.map;
                centre.editable = p.editable && p.role == "point";
                centre.holds = "the centre " + spoken(p.item) + " (the radius stays)";
                centre.why = p.role == "point" ? p.why : "the centre " + spoken(a[0]) + " is made by its own step: move what it is made from";
            } else {
                centre.editable = false;
                centre.why = "the centre is not a point";
            }
            put(centre);
            if (isGeomName(m_g, a[1])) point(a[1], M, upstream);
            else {
                Handle h = radiusGrip("the radius " + spoken(a[1]), v->r);
                h.editable = bool(slotOf(m_g, a[1]));
                if (!h.editable) h.why = "the radius is worked out (" + a[1] + "): change the line";
                put(h);
            }
            return;
        }
        if (it->op == "circle3") {
            for (const std::string& p : a) point(p, M, upstream);
            centre.role = "fixed";
            centre.id = "fixed:" + r.item;
            centre.editable = false;
            centre.why = "the circle runs through " + joinAnd(a) + ": move those";
            put(centre);
            return;
        }
        if (it->op == "arcto") {
            point(a[0], M, upstream);
            point(a[2], M, upstream);
            auto p = valueIn(m_e, a[0]), q = valueIn(m_e, a[2]), l = valueIn(m_e, a[1]);
            if (p && q && l && l->kind == Value::Kind::Line) {
                const Resolved lr = resolve(m_g, m_e, a[1]);
                const Item* li = m_g.item(lr.item);
                Handle h;
                h.id = "turn:" + lr.item;
                h.item = lr.item;
                h.circle = r.item;
                h.role = "turn";
                h.map = M;
                h.from = M.apply(p->p);
                h.at = M.apply(add(p->p, mul(l->dir, std::max(0.18 * dist(p->p, q->p), 1e-3 * m_scale))));
                h.stem = true;
                h.upstream = upstream;
                h.value = deg(std::atan2(l->dir.y, l->dir.x));
                h.hasValue = true;
                h.holds = "the start direction " + spoken(lr.item);
                if (li && li->op == "line" && li->args.size() == 2 && !isGeomName(m_g, li->args[1]) && lr.map.a == 1 && lr.map.d == 1 &&
                    lr.map.b == 0) {
                    h.editable = bool(slotOf(m_g, li->args[1]));
                    if (!h.editable) h.why = "the angle is worked out (" + li->args[1] + ")";
                } else if (li && li->op == "arcend") {
                    h.editable = false;
                    h.why = "it leaves along the arc before it (" + li->args[0] + " to " + li->args[2] + "), so the chain stays tangent (G1)";
                } else {
                    h.editable = false;
                    h.why = "the direction is made by its step (" + (li ? itemLine(*li) : lr.item) + ")";
                }
                put(h);
            }
            centre.role = "fixed";
            centre.id = "fixed:" + r.item;
            centre.editable = false;
            centre.why = "a tangent arc: drag its end or its start direction";
            put(centre);
            return;
        }
        if (it->op == "tangent") {
            centre.item = r.item;
            if (centre.dof == 0) {
                centre.editable = false;
                centre.why = "determined by " + joinAnd(centre.touches) + ": drag those, or hold Alt to let go of one";
                centre.holds = "nothing (tangent to " + joinAnd(centre.touches) + ")";
            } else {
                centre.editable = bool(slotOf(m_g, a[2]));
                centre.holds = "the radius; the centre runs along its locus (tangent to " + joinAnd(centre.touches) + ")";
                if (!centre.editable) centre.why = "the radius is worked out (" + a[2] + "): change the line";
                centre.value = v->r;
                centre.hasValue = true;
            }
            put(centre);
            if (depth == 0)
                for (const std::string& x : centre.touches) {
                    auto xv = valueIn(m_e, x);
                    if (!xv) continue;
                    if (xv->kind == Value::Kind::Circle) circle(x, M, rimDir, true, depth + 1);
                    else if (xv->kind == Value::Kind::Point) point(x, M, true);
                }
            return;
        }
        if (it->op == "touching") {
            Builder sub(m_g, m_e);
            sub.point(a[0], M, upstream);
            if (!sub.out.empty()) {
                centre.item = sub.out[0].item;
                centre.map = sub.out[0].map;
                centre.editable = sub.out[0].editable && sub.out[0].role == "point";
                centre.why = sub.out[0].why;
            } else
                centre.editable = false;
            centre.holds = "the centre " + spoken(a[0]) + " (the radius follows: tangent to " + spoken(a[1]) + ")";
            put(centre);
            if (depth == 0)
                if (auto xv = valueIn(m_e, a[1]); xv && xv->kind == Value::Kind::Circle) circle(a[1], M, rimDir, true, depth + 1);
            return;
        }
        if (it->op == "offset") {
            Handle h = radiusGrip("the offset " + spoken(a[1]), 0);
            if (auto d = numberIn(m_e, a[1])) h.value = *d;
            h.editable = bool(slotOf(m_g, a[1]));
            if (!h.editable) h.why = "the offset is worked out (" + a[1] + ")";
            put(h);
            if (depth == 0) circle(a[0], M, rimDir, true, depth + 1);
            return;
        }
        centre.role = "fixed";
        centre.id = "fixed:" + r.item;
        centre.editable = false;
        centre.why = "made by its step (" + itemLine(*it) + ")";
        put(centre);
    }

private:
    const Graph& m_g;
    const Evaluation& m_e;
    double m_scale;
};

}  // namespace

// ---------------------------------------------------------------- Map2

Map2 Map2::inverse() const
{
    const double det = a * d - b * c;
    Map2 m;
    if (std::fabs(det) < 1e-300) return m;
    m.a = d / det;
    m.b = -b / det;
    m.c = -c / det;
    m.d = a / det;
    m.t = {-(m.a * t.x + m.b * t.y), -(m.c * t.x + m.d * t.y)};
    return m;
}

Map2 Map2::after(const Map2& f) const
{
    Map2 m;
    m.a = a * f.a + b * f.c;
    m.b = a * f.b + b * f.d;
    m.c = c * f.a + d * f.c;
    m.d = c * f.b + d * f.d;
    m.t = {a * f.t.x + b * f.t.y + t.x, c * f.t.x + d * f.t.y + t.y};
    return m;
}

Map2 Map2::rotation(Vec2 centre, double r)
{
    Map2 m;
    m.a = std::cos(r);
    m.b = -std::sin(r);
    m.c = std::sin(r);
    m.d = std::cos(r);
    m.t = {centre.x - (m.a * centre.x + m.b * centre.y), centre.y - (m.c * centre.x + m.d * centre.y)};
    return m;
}

Map2 Map2::mirror(Vec2 o, Vec2 dir)
{
    const Vec2 u = unit(dir);
    Map2 m;
    m.a = 2 * u.x * u.x - 1;
    m.b = 2 * u.x * u.y;
    m.c = m.b;
    m.d = 2 * u.y * u.y - 1;
    m.t = {o.x - (m.a * o.x + m.b * o.y), o.y - (m.c * o.x + m.d * o.y)};
    return m;
}

Map2 Map2::scaling(Vec2 centre, double k)
{
    Map2 m;
    m.a = m.d = k;
    m.t = {centre.x * (1 - k), centre.y * (1 - k)};
    return m;
}

// ---------------------------------------------------------------- reading

std::optional<Value> valueIn(const Evaluation& e, const std::string& name)
{
    const auto [base, k] = entryOf(name);
    const ItemResult* r = e.item(base);
    if (!r || r->value.kind == Value::Kind::None) return std::nullopt;
    if (k < 0) return r->value;
    if (r->entries.empty()) return k == 0 ? std::optional<Value>(r->value) : std::nullopt;
    if (k >= int(r->entries.size())) return std::nullopt;
    return r->entries[size_t(k)];
}

int freedomOf(const Graph& g, const std::string& item, std::vector<std::string>* touches)
{
    const Item* it = g.item(item);
    if (!it) return -1;
    std::vector<std::string> t;
    int dof = -1;
    if (it->op == "tangent") {
        for (const std::string& a : it->args)
            if (isGeomName(g, a)) t.push_back(a);
        dof = 3 - int(t.size());
    } else if (it->op == "touching") {
        t.push_back(it->args[1]);
        dof = 2;
    } else if (it->op == "circle" || it->op == "circle3" || it->op == "arcto" || it->op == "offset")
        dof = 3;
    else if (it->op == "array" || it->op == "mirror" || it->op == "rotate" || it->op == "scale")
        return freedomOf(g, entryOf(it->args[0]).first, touches);
    if (touches) *touches = t;
    return dof;
}

std::vector<Handle> handlesFor(const Graph& g, const Evaluation& e, const std::string& key)
{
    Builder b(g, e);
    const KeyParts k = parseKey(key);
    if (const Product* p = g.product(k.product)) {
        if (p->kind == "loop") {  // card 48A: a loop's handles are its pieces'
            for (const std::string& part : p->parts)
                for (Handle& h : handlesFor(g, e, part)) b.put(std::move(h));
            return b.out;
        }
        const Map2 m = productMap(g, e, *p, k);
        Vec2 rimDir{1, 0};
        if (const ProductResult* pr = e.product(p->name))
            for (const ProductCurve& c : pr->curves)
                if (c.key == p->name && c.isArc) {
                    const double mid = c.a0 + c.sweep / 2;
                    rimDir = m.applyDir({std::cos(mid), std::sin(mid)});
                }
        if (p->kind == "arc" || p->kind == "circle") {
            if (p->kind == "arc") {
                b.point(p->from, m, false);
                b.point(p->to, m, false);
                if (p->way.rfind("via:", 0) == 0) b.point(p->way.substr(4), m, false);
            }
            b.circle(p->on, m, rimDir, false);
        } else {
            b.point(p->from, m, false);
            b.point(p->to, m, false);
        }
        return b.out;
    }
    if (auto v = valueIn(e, key)) {
        if (v->kind == Value::Kind::Circle) b.circle(key, Map2{}, {0.7071, 0.7071}, false);
        else if (v->kind == Value::Kind::Point) b.point(key, Map2{}, false);
    }
    return b.out;
}

// ---------------------------------------------------------------- holds

const std::vector<std::string>& holdNames()
{
    static const std::vector<std::string> n = {"centre", "points", "rise", "radius", "tangent"};
    return n;
}

namespace {

bool polarOn(const Graph& g, const std::string& point, const std::string& circle)
{
    const Item* it = g.item(point);
    return it && it->op == "polar" && it->args.size() == 2 && it->args[0] == circle;
}

std::string currentHold(const Graph& g, const Product& p, std::string* why)
{
    const Item* k = g.item(p.on);
    if (!k) {
        if (why) *why = p.on + " is a copy (an array entry): drag the item it copies";
        return "derived";
    }
    const auto& a = k->args;
    if (k->op == "circle" && !isGeomName(g, a[1]) && polarOn(g, p.from, p.on) && polarOn(g, p.to, p.on)) return "centre";
    if (k->op == "circle3" && ((a[0] == p.from && a[2] == p.to) || (a[0] == p.to && a[2] == p.from)) && p.way == "via:" + a[1]) {
        const Item* h = g.item(a[1]);
        if (h && h->op == "apex" && ((h->args[0] == a[0] && h->args[1] == a[2]))) return "rise";
        if (h && h->op == "apexr" && ((h->args[0] == a[0] && h->args[1] == a[2]))) return "radius";
        return "points";
    }
    if (k->op == "arcto" && a[0] == p.from && a[2] == p.to && p.way == "along:" + a[1]) return "tangent";
    if (why) *why = p.on + " is made by '" + itemLine(*k) + "'" + (k->op == "tangent" || k->op == "touching" ? ": it drags by its relations" : "");
    return "derived";
}

bool freeOrOn(const Graph& g, const std::string& point, const std::string& circle)
{
    const Item* it = g.item(point);
    return it && (it->op == "point" || polarOn(g, point, circle));
}

}  // namespace

ArcHold holdOf(const Graph& g, const std::string& product)
{
    ArcHold h;
    h.product = product;
    const Product* p = g.product(product);
    if (!p || p->kind != "arc") {
        h.why = p ? product + " is not an arc" : "no product " + product;
        return h;
    }
    h.circle = p->on;
    h.hold = currentHold(g, *p, &h.why);
    if (h.hold == "derived") return h;
    for (const std::string& n : holdNames()) {
        if (n == h.hold) continue;
        if (n == "centre" && !(freeOrOn(g, p->from, p->on) && freeOrOn(g, p->to, p->on))) continue;
        h.holds.push_back(n);
    }
    if (std::find(h.holds.begin(), h.holds.end(), "centre") == h.holds.end() && h.hold != "centre")
        h.why = "centre and radius needs both ends free (they would slide on the circle)";
    return h;
}

std::string nextHold(const Graph& g, const std::string& product)
{
    const ArcHold h = holdOf(g, product);
    if (h.holds.empty()) return {};
    const auto& all = holdNames();
    const auto at = std::find(all.begin(), all.end(), h.hold);
    const size_t start = at == all.end() ? 0 : size_t(at - all.begin());
    for (size_t i = 1; i <= all.size(); ++i) {
        const std::string& n = all[(start + i) % all.size()];
        if (std::find(h.holds.begin(), h.holds.end(), n) != h.holds.end()) return n;
    }
    return {};
}

namespace {

// Puts an item in (replacing one of that name) just before `before` (at the end when there is none).
void putItem(Graph& g, const Item& it, const std::string& before)
{
    if (Item* old = g.item(it.name)) {
        const std::string note = old->note;
        *old = it;
        if (old->note.empty()) old->note = note;
        return;
    }
    const int at = g.indexOf(before);
    if (at < 0) g.items.push_back(it);
    else g.items.insert(g.items.begin() + at, it);
}

Item makeItem(const std::string& name, const std::string& op, std::vector<std::string> args, std::vector<std::string> rules = {},
              std::string note = {})
{
    Item it;
    it.name = name;
    it.op = op;
    it.args = std::move(args);
    it.rules = std::move(rules);
    it.note = std::move(note);
    return it;
}

// A name for a helper item of `base`, free in the graph (or already this helper).
// (An item of that name already there is this helper from an earlier switch: it is taken over.)
std::string helperName(const Graph& g, const std::string& base, const std::string& suffix)
{
    (void)g;
    return base + "_" + suffix;
}

void dropUnused(Graph& g, const std::vector<std::string>& names)
{
    for (int pass = 0; pass < 3; ++pass)
        for (const std::string& n : names)
            if (g.item(n) && !usedAnywhere(g, n)) {
                g.items.erase(g.items.begin() + g.indexOf(n));
                g.last.erase(n);
            }
}

bool sameArc(const ProductCurve& a, const ProductCurve& b, double tol)
{
    if (a.isArc != b.isArc) return false;
    if (!a.isArc) return dist(a.p0, b.p0) < tol && dist(a.p1, b.p1) < tol;
    const Vec2 a0{a.c.x + a.r * std::cos(a.a0), a.c.y + a.r * std::sin(a.a0)}, b0{b.c.x + b.r * std::cos(b.a0), b.c.y + b.r * std::sin(b.a0)};
    return dist(a.c, b.c) < tol && std::fabs(a.r - b.r) < tol && dist(a0, b0) < tol && std::fabs(a.sweep - b.sweep) * std::max(1.0, a.r) < tol * 10;
}

}  // namespace

bool switchHold(Graph& g, const std::string& product, const std::string& hold, std::string* why)
{
    auto no = [&](const std::string& w) {
        if (why) *why = w;
        return false;
    };
    const ArcHold ah = holdOf(g, product);
    if (ah.hold.empty() || ah.hold == "derived") return no(ah.why.empty() ? product + " cannot switch its hold" : ah.why);
    if (std::find(holdNames().begin(), holdNames().end(), hold) == holdNames().end())
        return no("no hold '" + hold + "' (centre, points, rise, radius, tangent)");
    if (hold == ah.hold) return true;
    if (std::find(ah.holds.begin(), ah.holds.end(), hold) == ah.holds.end()) return no(ah.why.empty() ? "it cannot be held by its " + hold : ah.why);
    const Evaluation e = evaluate(g);
    const ProductResult* pr = e.product(product);
    if (!pr || pr->status != Status::Ok) return no(product + " is not worked out now (" + (pr ? pr->why : std::string("?")) + "): fix it first");
    const ProductCurve* base = nullptr;
    for (const ProductCurve& c : pr->curves)
        if (c.key == product) base = &c;
    if (!base || !base->isArc || base->full) return no(product + " is not a part of a circle now");
    const ProductCurve before = *base;
    Graph h = g;
    Product& p = *[&] {
        for (Product& x : h.products)
            if (x.name == product) return &x;
        return &h.products[0];
    }();
    const std::string K = p.on;
    const Vec2 c = before.c;
    const double r = before.r, a0 = before.a0, sw = before.sweep;
    const Vec2 P{c.x + r * std::cos(a0), c.y + r * std::sin(a0)}, Q{c.x + r * std::cos(a0 + sw), c.y + r * std::sin(a0 + sw)};
    const Vec2 mid{c.x + r * std::cos(a0 + sw / 2), c.y + r * std::sin(a0 + sw / 2)};
    std::vector<std::string> helpers = {K + "_p", K + "_h", K + "_t", K + "_o", K + "_r"};
    // the arc's own middle (an apex step) goes too once nothing uses it
    if (const Item* k = h.item(K); k && k->op == "circle3")
        if (const Item* mi = h.item(k->args[1]); mi && (mi->op == "apex" || mi->op == "apexr")) helpers.push_back(mi->name);
    // the ends: free points (out of the centre hold), or on the circle (into it)
    auto freeEnd = [&](const std::string& name, Vec2 at) {
        if (polarOn(h, name, K)) putItem(h, makeItem(name, "point", {num(at.x), num(at.y)}, {}, h.item(name)->note), K);
    };
    if (hold != "centre") {
        freeEnd(p.from, P);
        freeEnd(p.to, Q);
    }
    if (hold == "points") {
        const std::string B = ah.hold == "points" ? h.item(K)->args[1] : helperName(h, K, "p");
        putItem(h, makeItem(B, "point", {num(mid.x), num(mid.y)}, {}, "the arc's third point"), K);
        putItem(h, makeItem(K, "circle3", {p.from, B, p.to}, {}, h.item(K)->note), K);
        p.way = "via:" + B;
    } else if (hold == "rise" || hold == "radius") {
        const std::string H = (ah.hold == "rise" || ah.hold == "radius") ? h.item(K)->args[1] : helperName(h, K, "h");
        const Vec2 u = unit(sub(Q, P));
        const double rise = dot(sub(mid, mul(add(P, Q), 0.5)), leftNormal(u));
        if (hold == "rise") putItem(h, makeItem(H, "apex", {p.from, p.to, num(rise)}, {}, "the arc's middle: its rise kept"), K);
        else
            putItem(h, makeItem(H, "apexr", {p.from, p.to, num(rise >= 0 ? r : -r)}, {std::fabs(sw) > kPi ? "large" : "small"}, "the arc's middle: its radius kept"),
                    K);
        putItem(h, makeItem(K, "circle3", {p.from, H, p.to}, {}, h.item(K)->note), K);
        p.way = "via:" + H;
    } else if (hold == "tangent") {
        const Vec2 dir = mul(unit(leftNormal(sub(P, c))), sw > 0 ? 1 : -1);  // the way the arc leaves P
        const std::string L = helperName(h, K, "t");
        Item line = makeItem(L, "line", {p.from, num(deg(std::atan2(dir.y, dir.x)))}, {}, "the start direction");
        // the arc before it, when it is a tangent arc arriving at this one's start along this direction: chained (G1)
        for (const Product& q : h.products) {
            if (q.name == p.name || q.to != p.from) continue;
            const Item* qk = h.item(q.on);
            if (!qk || qk->op != "arcto" || q.way != "along:" + qk->args[1]) continue;
            auto pq = valueIn(e, qk->args[0]), lq = valueIn(e, qk->args[1]), qq = valueIn(e, qk->args[2]);
            if (!pq || !lq || !qq) continue;
            const Vec2 arrive{2 * dot(lq->dir, unit(sub(qq->p, pq->p))) * unit(sub(qq->p, pq->p)).x - lq->dir.x,
                              2 * dot(lq->dir, unit(sub(qq->p, pq->p))) * unit(sub(qq->p, pq->p)).y - lq->dir.y};
            if (dist(unit(arrive), dir) < 1e-7) {
                line = makeItem(L, "arcend", {qk->args[0], qk->args[1], qk->args[2]}, {}, "leaves along the arc before it (G1)");
                break;
            }
        }
        // a direction through the start already there (the one it was held by before, or a chain's): taken again
        std::string use;
        const auto down = downstreamOf(h, K);
        for (const Item& it : h.items) {
            if (it.name == K || std::find(down.begin(), down.end(), it.name) != down.end()) continue;
            if (!((it.op == "line" && it.args.size() == 2 && it.args[0] == p.from) || (it.op == "arcend" && it.args[2] == p.from))) continue;
            auto lv = valueIn(e, it.name);
            if (lv && lv->kind == Value::Kind::Line && dist(lv->dir, dir) < 1e-7 && (use.empty() || it.op == "arcend")) use = it.name;
        }
        if (use.empty()) putItem(h, line, K);
        const std::string Lu = use.empty() ? L : use;
        putItem(h, makeItem(K, "arcto", {p.from, Lu, p.to}, {}, h.item(K)->note), K);
        p.way = "along:" + Lu;
    } else {  // centre
        const std::string O = helperName(h, K, "o"), R = helperName(h, K, "r");
        putItem(h, makeItem(O, "point", {num(c.x), num(c.y)}, {}, "the arc's centre"), K);
        putItem(h, makeItem(R, "number", {num(r)}, {}, "the arc's radius"), K);
        putItem(h, makeItem(K, "circle", {O, R}, {}, h.item(K)->note), K);
        for (const auto& [name, ang] : {std::pair<std::string, double>{p.from, a0}, {p.to, a0 + sw}}) {
            const Item* old = h.item(name);
            putItem(h, makeItem(name, "polar", {K, num(deg(std::remainder(ang, 2 * kPi)))}, {}, old ? old->note : std::string()), K);
        }
        p.way = sw > 0 ? "ccw" : "cw";
    }
    dropUnused(h, helpers);
    std::string w;
    if (!reorderItems(h, &w)) return no("the steps would need each other: " + w);
    if (const auto problems = validate(h); !problems.empty()) return no(problems.front());
    const Evaluation e2 = evaluate(h);
    const ProductResult* pr2 = e2.product(product);
    const ProductCurve* after = nullptr;
    if (pr2)
        for (const ProductCurve& x : pr2->curves)
            if (x.key == product) after = &x;
    if (!pr2 || pr2->status != Status::Ok || !after || !sameArc(before, *after, 1e-7 * scaleOf(h)))
        return no("the arc would move (" + (pr2 ? pr2->why : std::string("?")) + ")");
    h.last = e2.last;
    g = std::move(h);
    return true;
}

// ---------------------------------------------------------------- order

bool reorderItems(Graph& g, std::string* why)
{
    const size_t n = g.items.size();
    std::vector<std::vector<int>> deps(n);
    for (size_t i = 0; i < n; ++i)
        for (const std::string& m : mentionsOf(g.items[i])) {
            const int at = g.indexOf(m);
            if (at >= 0 && size_t(at) != i) deps[i].push_back(at);
        }
    std::vector<char> placed(n, 0);
    std::vector<Item> out;
    out.reserve(n);
    while (out.size() < n) {
        bool any = false;
        for (size_t i = 0; i < n; ++i) {
            if (placed[i]) continue;
            bool ready = true;
            for (int d : deps[i]) ready = ready && placed[size_t(d)];
            if (!ready) continue;
            placed[i] = 1;
            out.push_back(g.items[i]);
            any = true;
            break;
        }
        if (!any) {
            if (why) {
                std::string s;
                for (size_t i = 0; i < n; ++i)
                    if (!placed[i]) s += (s.empty() ? "" : ", ") + g.items[i].name;
                *why = s;
            }
            return false;
        }
    }
    g.items = std::move(out);
    return true;
}

std::vector<std::string> downstreamOf(const Graph& g, const std::string& name)
{
    std::set<std::string> s = {name};
    std::vector<std::string> out;
    for (const Item& it : g.items) {
        if (it.name == name) continue;
        for (const std::string& m : mentionsOf(it))
            if (s.count(m)) {
                s.insert(it.name);
                out.push_back(it.name);
                break;
            }
    }
    return out;
}

// ---------------------------------------------------------------- relations

bool releaseRelation(Graph& g, const std::string& item, const std::string& object, std::string* why)
{
    auto no = [&](const std::string& w) {
        if (why) *why = w;
        return false;
    };
    Item* it = g.item(item);
    if (!it) return no("no step " + item);
    const Evaluation e = evaluate(g);
    auto v = valueIn(e, item);
    if (!v || v->kind != Value::Kind::Circle) return no(item + " has no circle to keep");
    std::vector<std::string> touches;
    const int dof = freedomOf(g, item, &touches);
    if (std::find(touches.begin(), touches.end(), object) == touches.end())
        return no(item + " is not tangent to " + object + (touches.empty() ? "" : " (it is to " + joinAnd(touches) + ")"));
    auto rulesWithout = [&](const std::vector<std::string>& rules) {
        std::vector<std::string> out;
        for (const std::string& r : rules) {
            const size_t c = r.find(':');
            if (c != std::string::npos && entryOf(r.substr(c + 1)).first == entryOf(object).first) continue;
            out.push_back(r);
        }
        return out;
    };
    Graph h = g;
    h.last = e.last;  // ties go to the circle as it is
    Item& k = *h.item(item);
    if (k.op == "tangent" && dof == 0) {
        std::vector<std::string> args;
        for (const std::string& a : k.args)
            if (a != object) args.push_back(a);
        // rules that say which side of each thing it keeps to (a sorter like near:A could pick another branch now)
        std::vector<std::string> rules;
        const double tol = 1e-6 * scaleOf(g);
        for (const std::string& a : args) {
            auto ov = valueIn(e, a);
            if (!ov) continue;
            if (ov->kind == Value::Kind::Line) rules.push_back((cross(ov->dir, sub(v->p, ov->p)) > 0 ? "left:" : "right:") + a);
            else if (ov->kind == Value::Kind::Circle) {
                const double d = dist(v->p, ov->p);
                rules.push_back(d + v->r <= ov->r + tol ? "in:" + a : d + ov->r <= v->r + tol ? "around:" + a : "out:" + a);
            }
        }
        (void)rulesWithout;
        args.push_back(num(v->r));
        k.args = args;
        k.rules = rules;
    } else if (k.op == "tangent" && dof == 1) {
        const std::string other = touches[0] == object ? touches[1] : touches[0];
        std::string centre = item + "_c";
        for (int i = 2; h.item(centre); ++i) centre = item + "_c" + std::to_string(i);
        std::vector<std::string> rules;
        for (const std::string& r : k.rules) {
            const size_t c = r.find(':');
            if (c == std::string::npos) continue;
            const std::string key = r.substr(0, c);
            if ((key == "in" || key == "out" || key == "around" || key == "inside" || key == "outside") && r.substr(c + 1) == other) rules.push_back(r);
        }
        if (rules.empty())
            if (auto ov = valueIn(e, other); ov && ov->kind == Value::Kind::Circle) {
                const double d = dist(v->p, ov->p), tol = 1e-6 * scaleOf(g);
                rules.push_back(d + v->r <= ov->r + tol ? "in:" + other : d + ov->r <= v->r + tol ? "around:" + other : "out:" + other);
            }
        const std::string note = k.note;
        k = makeItem(item, "touching", {centre, other}, rules, note);
        putItem(h, makeItem(centre, "point", {num(v->p.x), num(v->p.y)}, {}, item + "'s centre (let go of " + object + ")"), item);
    } else if (k.op == "touching") {
        k.op = "circle";
        k.args = {k.args[0], num(v->r)};
        k.rules.clear();
    } else
        return no(item + " is not made from relations");
    std::string w;
    if (!reorderItems(h, &w)) return no(w);
    if (const auto problems = validate(h); !problems.empty()) return no(problems.front());
    const Evaluation e2 = evaluate(h);
    auto v2 = valueIn(e2, item);
    const ItemResult* r2 = e2.item(item);
    if (!r2 || r2->status != Status::Ok || !v2 || dist(v2->p, v->p) > 1e-6 * scaleOf(g) || std::fabs(v2->r - v->r) > 1e-6 * scaleOf(g))
        return no("letting go of " + object + " would move " + item);
    h.last = e2.last;
    g = std::move(h);
    return true;
}

// ---------------------------------------------------------------- the drag

namespace {

// A circle's value with its radius slot set to exp(lr), worked out from the steps before it only.
std::optional<Value> circleWith(const Graph& g, const std::string& item, double lr)
{
    const int at = g.indexOf(item);
    if (at < 0) return std::nullopt;
    Graph pg;
    pg.plane = g.plane;
    pg.items.assign(g.items.begin(), g.items.begin() + at + 1);
    pg.last = g.last;
    if (!setSlot(pg, item, 2, std::exp(lr))) return std::nullopt;
    const Evaluation e = evaluate(pg);
    const ItemResult* r = e.item(item);
    if (!r || r->status != Status::Ok) return std::nullopt;
    return r->value;
}

}  // namespace

Drag::Drag(const Graph& g, const std::string& key, const std::string& handleId, Vec2 grab, DragOptions o)
    : m_start(g), m_original(g), m_key(key), m_o(o)
{
    m_scale = scaleOf(g);
    if (m_o.snapRadius <= 0) m_o.snapRadius = 0.015 * m_scale;
    Evaluation e0 = evaluate(m_start);
    m_start.last = e0.last;
    auto find = [&](const std::vector<Handle>& hs) -> std::optional<Handle> {
        for (const Handle& h : hs)
            if (h.id == handleId) return h;
        return std::nullopt;
    };
    std::vector<Handle> hs = handlesFor(m_start, e0, key);
    auto h = find(hs);
    if (!h) {
        std::string have;
        for (const Handle& x : hs) have += (have.empty() ? "" : ", ") + x.id;
        m_why = "no handle " + handleId + " on " + key + (have.empty() ? "" : " (it has " + have + ")");
        return;
    }
    if (h->role == "centre" && !m_o.release.empty() && !h->touches.empty()) {
        // let go of one relation: the one asked for, or the one whose touching point is nearest the grab
        std::string obj = m_o.release;
        const std::string circle = h->circle;
        auto kv = valueIn(e0, circle);
        if (obj == "*" || std::find(h->touches.begin(), h->touches.end(), obj) == h->touches.end()) {
            if (obj != "*") {
                m_why = circle + " is not tangent to " + obj + " (it is to " + joinAnd(h->touches) + ")";
                return;
            }
            double best = 1e300;
            const Vec2 g0 = h->map.inverse().apply(grab);
            for (const std::string& t : h->touches)
                if (auto tv = valueIn(e0, t); tv && kv) {
                    const double d = dist(touchPoint(*kv, *tv), g0);
                    if (d < best) {
                        best = d;
                        obj = t;
                    }
                }
        }
        if (kv)
            if (auto tv = valueIn(e0, obj)) m_releasedAt = touchPoint(*kv, *tv);
        m_releasedItem = *m_start.item(circle);
        const size_t before = m_start.items.size();
        std::string w;
        if (!releaseRelation(m_start, circle, obj, &w)) {
            m_why = w;
            return;
        }
        if (m_start.items.size() > before) m_helper = m_start.item(circle)->args[0];
        m_released = obj;
        m_releasedFrom = circle;
        e0 = evaluate(m_start);
        m_start.last = e0.last;
        h = find(handlesFor(m_start, e0, key));
        if (!h) {
            m_why = "the circle lost its handle when letting go of " + obj;
            return;
        }
    }
    if (!h->editable) {
        m_why = h->why.empty() ? h->id + " cannot be dragged" : h->why;
        m_h = *h;
        return;
    }
    m_h = *h;
    m_offset = sub(h->at, grab);
    m_graph = m_start;
    m_eval = e0;
    // a circle tangent to two things: its centre's locus (sampled over the radius), for the search and to draw
    if (const Item* it = m_start.item(m_h.item); m_h.role == "centre" && it && it->op == "tangent") {
        auto v = valueIn(e0, m_h.item);
        const double lr0 = v ? std::log(std::max(v->r, 1e-9 * m_scale)) : 0;
        std::vector<Vec2> piece;
        Vec2 last{};
        bool have = false;
        for (int i = -90; i <= 90; ++i) {
            const double lr = lr0 + i * 0.045;
            auto c = circleWith(m_start, m_h.item, lr);
            if (!c || (have && dist(c->p, last) > 0.25 * m_scale)) {
                if (piece.size() > 1) m_locus.push_back(piece);
                piece.clear();
                have = false;
                if (!c) continue;
            }
            piece.push_back(c->p);
            m_locusSamples.emplace_back(lr, c->p);
            last = c->p;
            have = true;
        }
        if (piece.size() > 1) m_locus.push_back(piece);
    }
    if (m_o.snap && (m_h.role == "point" || m_h.role == "slide")) findTargets();
    m_ok = true;
}

void Drag::findTargets()
{
    const Item* it = m_start.item(m_h.item);
    if (!it || !(it->op == "point" || (it->op == "polar" && it->args.size() == 2))) return;
    std::set<std::string> excluded;
    for (const std::string& d : downstreamOf(m_start, m_h.item)) excluded.insert(d);
    excluded.insert(m_h.item);
    std::optional<Value> on;
    if (it->op == "polar") on = valueIn(m_eval, it->args[0]);
    struct G {
        std::string name;
        Value v;
    };
    std::vector<G> geoms;
    auto same = [&](const Value& a, const Value& b) {
        if (a.kind != b.kind) return false;
        const double tol = 1e-9 * m_scale;
        if (a.kind == Value::Kind::Circle) return dist(a.p, b.p) < tol && std::fabs(a.r - b.r) < tol;
        return std::fabs(cross(a.dir, b.dir)) < 1e-12 && std::fabs(cross(a.dir, sub(b.p, a.p))) < tol;
    };
    auto put = [&](const std::string& n, const Value& v) {
        if (v.kind != Value::Kind::Circle && v.kind != Value::Kind::Line) return;
        for (const G& x : geoms)
            if (same(x.v, v)) return;
        if (geoms.size() < 80) geoms.push_back({n, v});
    };
    std::vector<G> points;
    for (size_t i = 0; i < m_start.items.size(); ++i) {
        const std::string& n = m_start.items[i].name;
        if (excluded.count(n)) continue;
        const ItemResult* r = m_eval.item(n);
        if (!r || r->status != Status::Ok) continue;
        if (r->entries.size() > 1) {
            for (size_t k = 0; k < r->entries.size(); ++k) {
                put(n + "." + std::to_string(k), r->entries[k]);
                if (r->entries[k].kind == Value::Kind::Point) points.push_back({n + "." + std::to_string(k), r->entries[k]});
            }
        } else {
            put(n, r->value);
            if (r->value.kind == Value::Kind::Point) points.push_back({n, r->value});
        }
    }
    const double ttol = 0.5e-6 * m_scale;
    auto ruleFor = [&](Vec2 want, Vec2 other) -> std::vector<std::string> {
        std::string best;
        double bestD = 1e300;
        for (const G& p : points) {
            const double a = dist(p.v.p, want), b = dist(p.v.p, other);
            if (a < 0.5 * b && a < bestD) {
                bestD = a;
                best = p.name;
            }
        }
        if (!best.empty()) return {"near:" + best};
        const double dx = want.x - other.x, dy = want.y - other.y;
        if (std::fabs(dy) >= std::fabs(dx)) return {dy > 0 ? "up" : "down"};
        return {dx < 0 ? "left" : "right"};
    };
    auto target = [&](Vec2 at, const std::string& op, const std::string& a, const std::string& b, std::vector<std::string> rules) {
        if (on && std::fabs(dist(at, on->p) - on->r) > 1e-6 * m_scale) return;
        for (const Target& t : m_targets)
            if (dist(t.at, at) < 1e-9 * m_scale) return;
        Target t;
        t.at = at;
        t.line = m_h.item + " = " + op + " " + a + " " + b;
        for (const std::string& r : rules) t.line += " " + r;
        t.text = op + " " + a + ", " + b;
        m_targets.push_back(t);
    };
    using K = Value::Kind;
    for (size_t i = 0; i < geoms.size(); ++i)
        for (size_t j = i + 1; j < geoms.size(); ++j) {
            const Value &A = geoms[i].v, &B = geoms[j].v;
            const std::string &an = geoms[i].name, &bn = geoms[j].name;
            std::vector<Vec2> pts;
            if (A.kind == K::Circle && B.kind == K::Circle) {
                const double d = dist(A.p, B.p);
                if (d < 1e-9 * m_scale) continue;
                const Vec2 u = mul(sub(B.p, A.p), 1 / d);
                if (std::fabs(d - (A.r + B.r)) < ttol) {
                    target(add(A.p, mul(u, A.r)), "touch", an, bn, {});
                    continue;
                }
                if (std::fabs(d - std::fabs(A.r - B.r)) < ttol) {
                    target(A.r >= B.r ? add(A.p, mul(u, A.r)) : sub(A.p, mul(u, A.r)), "touch", an, bn, {});
                    continue;
                }
                const double x = (d * d + A.r * A.r - B.r * B.r) / (2 * d), h2 = A.r * A.r - x * x;
                if (h2 <= 0) continue;
                const double hh = std::sqrt(h2);
                const Vec2 m = add(A.p, mul(u, x));
                pts = {add(m, mul(leftNormal(u), hh)), sub(m, mul(leftNormal(u), hh))};
            } else if (A.kind == K::Line && B.kind == K::Line) {
                const double den = cross(A.dir, B.dir);
                if (std::fabs(den) < 1e-12) continue;
                const double t = cross(sub(B.p, A.p), B.dir) / den;
                target(add(A.p, mul(A.dir, t)), "meet", an, bn, {});
                continue;
            } else {
                const Value& C = A.kind == K::Circle ? A : B;
                const Value& L = A.kind == K::Circle ? B : A;
                const Vec2 foot = add(L.p, mul(L.dir, dot(sub(C.p, L.p), L.dir)));
                const double dd = dist(C.p, foot);
                if (std::fabs(dd - C.r) < ttol) {
                    target(foot, "touch", an, bn, {});
                    continue;
                }
                if (dd > C.r) continue;
                const double hh = std::sqrt(C.r * C.r - dd * dd);
                pts = {add(foot, mul(L.dir, hh)), sub(foot, mul(L.dir, hh))};
            }
            if (pts.size() == 2) {
                target(pts[0], "meet", an, bn, ruleFor(pts[0], pts[1]));
                target(pts[1], "meet", an, bn, ruleFor(pts[1], pts[0]));
            }
        }
}

bool Drag::place(Graph& g, Vec2 q)
{
    Item* it = g.item(m_h.item);
    if (!it) return false;
    const auto& a = it->args;
    if (m_h.role == "point" || m_h.role == "slide" || (m_h.role == "centre" && it->op != "tangent")) {
        if (it->op == "point") return setRoot(g, it->name, num(q.x) + "," + num(q.y));
        if (it->op == "xy") return setSlot(g, it->name, 0, q.x) && setSlot(g, it->name, 1, q.y);
        if (it->op == "polar" && a.size() == 2) {
            auto c = valueIn(m_eval, a[0]);
            if (!c) return false;
            return setSlot(g, it->name, 1, deg(std::atan2(q.y - c->p.y, q.x - c->p.x)));
        }
        if (it->op == "polar") {
            auto b = valueIn(m_eval, a[0]);
            if (!b) return false;
            return setSlot(g, it->name, 1, dist(q, b->p)) && setSlot(g, it->name, 2, deg(std::atan2(q.y - b->p.y, q.x - b->p.x)));
        }
        if (it->op == "divide") {
            auto p = valueIn(m_eval, a[0]), r = valueIn(m_eval, a[1]);
            if (!p || !r) return false;
            const Vec2 d = sub(r->p, p->p);
            const double l2 = dot(d, d);
            if (l2 <= 0) return false;
            return setSlot(g, it->name, 2, dot(sub(q, p->p), d) / l2);
        }
        return false;
    }
    if (m_h.role == "rise") {
        auto p = valueIn(m_eval, a[0]), r = valueIn(m_eval, a[1]);
        if (!p || !r) return false;
        const double c = dist(p->p, r->p);
        if (c <= 0) return false;
        const Vec2 u = unit(sub(r->p, p->p));
        double h = dot(sub(q, mul(add(p->p, r->p), 0.5)), leftNormal(u));
        const double minRise = 1e-4 * c;
        if (std::fabs(h) < minRise) h = h < 0 ? -minRise : minRise;
        if (it->op == "apex") return setSlot(g, it->name, 2, h);
        const double rad = (c * c / 4 + h * h) / (2 * std::fabs(h));
        if (!setSlot(g, it->name, 2, h > 0 ? rad : -rad)) return false;
        Item* w = g.item(it->name);
        w->rules.erase(std::remove_if(w->rules.begin(), w->rules.end(), [](const std::string& s) { return s == "small" || s == "large"; }), w->rules.end());
        w->rules.push_back(std::fabs(h) > c / 2 ? "large" : "small");
        return true;
    }
    if (m_h.role == "radius") {
        auto c = valueIn(m_eval, m_h.item);
        if (!c) return false;
        if (it->op == "circle") return setSlot(g, it->name, 1, std::max(dist(q, c->p), 1e-6 * m_scale));
        if (it->op == "offset") {
            auto x = valueIn(m_eval, a[0]);
            if (!x) return false;
            return setSlot(g, it->name, 1, dist(q, c->p) - x->r);
        }
        return false;
    }
    if (m_h.role == "turn") {
        auto p = valueIn(m_eval, a[0]);
        if (!p || dist(q, p->p) < 1e-12) return false;
        return setSlot(g, it->name, 1, deg(std::atan2(q.y - p->p.y, q.x - p->p.x)));
    }
    if (m_h.role == "centre" && it->op == "tangent") {
        if (m_locusSamples.empty()) return false;
        size_t best = 0;
        for (size_t i = 1; i < m_locusSamples.size(); ++i)
            if (dist(m_locusSamples[i].second, q) < dist(m_locusSamples[best].second, q)) best = i;
        double lo = m_locusSamples[best > 0 ? best - 1 : 0].first, hi = m_locusSamples[std::min(best + 1, m_locusSamples.size() - 1)].first;
        auto cost = [&](double lr) {
            auto c = circleWith(g, m_h.item, lr);
            return c ? dist(c->p, q) : 1e300;
        };
        const double gr = 0.6180339887498949;
        double x1 = hi - gr * (hi - lo), x2 = lo + gr * (hi - lo), f1 = cost(x1), f2 = cost(x2);
        for (int i = 0; i < 24; ++i) {
            if (f1 < f2) {
                hi = x2;
                x2 = x1;
                f2 = f1;
                x1 = hi - gr * (hi - lo);
                f1 = cost(x1);
            } else {
                lo = x1;
                x1 = x2;
                f1 = f2;
                x2 = lo + gr * (hi - lo);
                f2 = cost(x2);
            }
        }
        const double lr = f1 < f2 ? x1 : x2;
        if (std::min(f1, f2) >= 1e299) return setSlot(g, it->name, 2, std::exp(m_locusSamples[best].first));
        return setSlot(g, it->name, 2, std::exp(lr));
    }
    return false;
}

bool Drag::move(Vec2 to)
{
    if (!m_ok) return false;
    Vec2 q = m_h.map.inverse().apply(add(to, m_offset));
    m_snap.reset();
    if (!m_targets.empty()) {
        Vec2 probe = q;
        const Item* it = m_start.item(m_h.item);
        if (it && it->op == "polar")
            if (auto c = valueIn(m_eval, it->args[0])) probe = add(c->p, mul(unit(sub(q, c->p)), c->r));
        double best = m_o.snapRadius / std::max(mapScale(m_h.map), 1e-12);
        for (const Target& t : m_targets)
            if (const double d = dist(t.at, probe); d <= best) {
                best = d;
                m_snap = Snap{t.at, t.line, t.text};
            }
        if (m_snap) q = m_snap->at;
    }
    Graph g = m_start;
    g.last = m_eval.last;
    if (!place(g, q)) return false;
    const auto t0 = std::chrono::steady_clock::now();
    Evaluation e = evaluate(g);
    m_evalUs = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count();
    g.last = e.last;
    m_graph = std::move(g);
    m_eval = std::move(e);
    return true;
}

std::vector<Handle> Drag::handles() const { return handlesFor(m_graph, m_eval, m_key); }

std::vector<Marker> Drag::markers() const
{
    std::vector<Marker> out;
    const Map2& M = m_h.map;
    if (!m_locus.empty()) {
        Marker m;
        m.kind = "locus";
        for (const auto& piece : m_locus) {
            std::vector<Vec2> p;
            for (const Vec2& x : piece) p.push_back(M.apply(x));
            m.paths.push_back(p);
        }
        if (!m.paths.empty() && !m.paths[0].empty()) m.at = m.paths[0][0];
        m.text = "centre of " + m_h.item;
        out.push_back(m);
    }
    // the kept tangent points: of the dragged circle, and of the arc's own circle
    std::vector<std::pair<std::string, Map2>> circles;
    if (!m_h.circle.empty()) circles.emplace_back(m_h.circle, M);
    const KeyParts kp = parseKey(m_key);
    if (const Product* p = m_graph.product(kp.product); p && !p->on.empty()) {
        const Resolved r = resolve(m_graph, m_eval, p->on);
        if (r.item != m_h.circle) circles.emplace_back(r.item, productMap(m_graph, m_eval, *p, kp).after(r.map));
    }
    for (const auto& [circle, cm] : circles)
        if (auto kv = valueIn(m_eval, circle); kv && kv->kind == Value::Kind::Circle) {
            std::vector<std::string> touches;
            freedomOf(m_graph, circle, &touches);
            for (const std::string& t : touches)
                if (auto tv = valueIn(m_eval, t)) {
                    Marker m;
                    m.kind = "touch";
                    m.at = cm.apply(touchPoint(*kv, *tv));
                    m.text = t;
                    out.push_back(m);
                }
        }
    for (const Handle& h : handles())
        if (h.role == "fixed")
            if (const Item* it = m_graph.item(h.item); it && (it->op == "meet" || it->op == "touch")) {
                Marker m;
                m.kind = it->op;
                m.at = h.at;
                m.text = it->args[0] + ", " + it->args[1];
                out.push_back(m);
            }
    if (!m_released.empty()) {
        Marker m;
        m.kind = "released";
        m.at = M.apply(m_releasedAt);
        m.text = m_released;
        out.push_back(m);
    }
    if (m_snap) {
        Marker m;
        m.kind = "snap";
        m.at = M.apply(m_snap->at);
        m.text = m_snap->text;
        out.push_back(m);
    }
    if (!m_eval.ok()) {
        Marker m;
        m.kind = "note";
        m.at = m_h.at;
        const ItemResult* r = m_eval.item(m_eval.firstFailure);
        m.text = m_eval.firstFailure + ": " + (r ? r->why : std::string("failed"));
        out.push_back(m);
    }
    return out;
}

Graph Drag::finish(std::string* note)
{
    Graph g = m_ok ? m_graph : m_original;
    std::string said;
    if (m_ok && m_snap) {
        // the end joins: its step becomes the meet / touch there
        Graph h = g;
        std::string w;
        Item* p = h.item(m_h.item);
        // parse "P = op A B rules"
        std::vector<std::string> words;
        {
            std::string cur;
            for (char ch : m_snap->line.substr(m_snap->line.find('=') + 1)) {
                if (ch == ' ') {
                    if (!cur.empty()) words.push_back(cur);
                    cur.clear();
                } else
                    cur += ch;
            }
            if (!cur.empty()) words.push_back(cur);
        }
        if (p && words.size() >= 3) {
            p->op = words[0];
            p->args = {words[1], words[2]};
            p->rules.assign(words.begin() + 3, words.end());
            if (reorderItems(h, &w) && validate(h).empty()) {
                const Evaluation e = evaluate(h);
                auto v = valueIn(e, m_h.item);
                const ItemResult* r = e.item(m_h.item);
                if (r && r->status == Status::Ok && v && dist(v->p, m_snap->at) < 1e-6 * m_scale) {
                    g = std::move(h);
                    said = m_h.item + " now sits where " + words[1] + " and " + words[2] +
                           (words[0] == "meet" ? " meet" : " touch") + " (" + m_snap->line + ")";
                }
            }
        }
    }
    if (m_ok && !m_released.empty()) {
        auto kv = valueIn(m_eval, m_releasedFrom);
        auto tv = valueIn(m_eval, m_released);
        if (kv && tv && touchGap(*kv, *tv) <= m_o.snapRadius) {
            Graph h = g;
            *h.item(m_releasedFrom) = m_releasedItem;
            if (!m_helper.empty() && h.item(m_helper) && !usedAnywhere(h, m_helper)) h.items.erase(h.items.begin() + h.indexOf(m_helper));
            std::string w;
            if (reorderItems(h, &w) && validate(h).empty()) {
                const Evaluation e = evaluate(h);
                const ItemResult* r = e.item(m_releasedFrom);
                if (r && r->status == Status::Ok) {
                    g = std::move(h);
                    said += std::string(said.empty() ? "" : "; ") + m_releasedFrom + " touches " + m_released + " again: kept tangent";
                }
            }
        }
        const Item* now = g.item(m_releasedFrom);
        if (now && (now->op != m_releasedItem.op || now->args != m_releasedItem.args))
            said += std::string(said.empty() ? "" : "; ") + m_releasedFrom + " let go of " + m_released + " (" + itemLine(*now) + ")";
    }
    const Evaluation e = evaluate(g);
    g.last = e.last;
    m_graph = g;
    m_eval = e;
    if (note) *note = said;
    return g;
}

std::optional<Graph> dragTo(const Graph& g, const std::string& key, const std::string& handleId, Vec2 to, DragOptions o, std::string* note,
                            std::string* why)
{
    const Evaluation e = evaluate(g);
    Vec2 grab{};
    bool found = false;
    for (const Handle& h : handlesFor(g, e, key))
        if (h.id == handleId) {
            grab = h.at;
            found = true;
        }
    if (!found) {
        Drag probe(g, key, handleId, grab, o);  // says what handles there are
        if (why) *why = probe.why();
        return std::nullopt;
    }
    Drag d(g, key, handleId, grab, o);
    if (!d.ok()) {
        if (why) *why = d.why();
        return std::nullopt;
    }
    if (!d.move(to)) {
        if (why) *why = "the handle could not go there";
        return std::nullopt;
    }
    return d.finish(note);
}

bool setHandleValue(Graph& g, const std::string& key, const std::string& handleId, const std::vector<double>& value, std::string* why)
{
    auto no = [&](const std::string& w) {
        if (why) *why = w;
        return false;
    };
    const Evaluation e = evaluate(g);
    std::optional<Handle> h;
    for (const Handle& x : handlesFor(g, e, key))
        if (x.id == handleId) h = x;
    if (!h) return no("no handle " + handleId + " on " + key);
    if (!h->editable) return no(h->why);
    if (value.empty()) return no("no value");
    Graph n = g;
    const Item* it = n.item(h->item);
    bool ok = false;
    if (h->role == "point" || (h->role == "centre" && it && it->op != "tangent")) {
        if (value.size() < 2) return no(h->id + " takes x,y");
        // the point as shown, through a drag (the same arithmetic)
        DragOptions o;
        o.snap = false;
        std::string w;
        auto r = dragTo(g, key, handleId, {value[0], value[1]}, o, nullptr, &w);
        if (!r) return no(w);
        g = *r;
        return true;
    }
    if (h->role == "slide") ok = setSlot(n, h->item, it && it->op == "divide" ? 2 : 1, value[0]);
    else if (h->role == "radius") ok = setSlot(n, h->item, 1, value[0]);
    else if (h->role == "turn") ok = setSlot(n, h->item, 1, value[0]);
    else if (h->role == "centre") ok = setSlot(n, h->item, 2, value[0]);
    else if (h->role == "rise") {
        if (it && it->op == "apex") ok = std::fabs(value[0]) > 0 && setSlot(n, h->item, 2, value[0]);
        else if (it) {
            ok = setSlot(n, h->item, 2, value[0]);
            if (ok && value.size() > 1) {
                Item* w = n.item(h->item);
                w->rules.erase(std::remove_if(w->rules.begin(), w->rules.end(), [](const std::string& s) { return s == "small" || s == "large"; }),
                               w->rules.end());
                w->rules.push_back(value[1] > 0 ? "large" : "small");
            }
        }
    }
    if (!ok) return no(h->id + " did not take " + num(value[0]));
    const Evaluation e2 = evaluate(n);
    n.last = e2.last;
    g = std::move(n);
    return true;
}

bool addChain(Graph& g, const std::string& prefix, Vec2 start, double angleDeg, const std::vector<Vec2>& ends, std::string* why)
{
    auto no = [&](const std::string& w) {
        if (why) *why = w;
        return false;
    };
    if (ends.empty()) return no("a chain needs at least one end");
    Graph h = g;
    auto P = [&](size_t i) { return prefix + "_p" + std::to_string(i); };
    auto T = [&](size_t i) { return prefix + "_t" + std::to_string(i); };
    auto K = [&](size_t i) { return prefix + "_k" + std::to_string(i); };
    std::vector<std::string> lines;
    lines.push_back(P(0) + " = point " + num(start.x) + " " + num(start.y));
    lines.push_back(T(0) + " = line " + P(0) + " " + num(angleDeg) + "  # the chain's start direction");
    Vec2 prev = start;
    for (size_t i = 0; i < ends.size(); ++i) {
        if (dist(prev, ends[i]) < 1e-9 * std::max(1.0, scaleOf(g))) return no("two points of the chain are the same");
        lines.push_back(P(i + 1) + " = point " + num(ends[i].x) + " " + num(ends[i].y));
        lines.push_back(K(i) + " = arcto " + P(i) + " " + T(i) + " " + P(i + 1));
        if (i + 1 < ends.size()) lines.push_back(T(i + 1) + " = arcend " + P(i) + " " + T(i) + " " + P(i + 1) + "  # leaves along the arc before (G1)");
        prev = ends[i];
    }
    for (size_t i = 0; i < ends.size(); ++i)
        lines.push_back(prefix + std::to_string(i) + ": arc " + K(i) + " from " + P(i) + " to " + P(i + 1) + " along:" + T(i));
    for (const std::string& l : lines) {
        std::string name = l.substr(0, l.find_first_of(" :"));
        if (h.item(name) || h.product(name)) return no(name + " is taken: give the chain another name");
        std::string w;
        if (!putLine(h, l, &w)) return no(w);
    }
    const Evaluation e = evaluate(h);
    h.last = e.last;
    g = std::move(h);
    return true;
}

json::Value handlesJson(const Graph& g, const Evaluation& e, const std::string& key)
{
    json::Value o = json::Value::object();
    o.set("key", json::Value::string(key));
    const KeyParts k = parseKey(key);
    if (g.product(k.product)) {
        const ArcHold h = holdOf(g, k.product);
        o.set("product", json::Value::string(k.product));
        if (!h.hold.empty()) o.set("hold", json::Value::string(h.hold));
        json::Value hs = json::Value::array();
        for (const std::string& n : h.holds) hs.push(json::Value::string(n));
        o.set("holds", hs);
        if (!h.why.empty()) o.set("hold_note", json::Value::string(h.why));
    }
    auto xy = [](Vec2 p) { return json::Value::array({json::Value::number(p.x), json::Value::number(p.y)}); };
    json::Value arr = json::Value::array();
    for (const Handle& h : handlesFor(g, e, key)) {
        json::Value x = json::Value::object();
        x.set("id", json::Value::string(h.id));
        x.set("role", json::Value::string(h.role));
        x.set("item", json::Value::string(h.item));
        x.set("at", xy(h.at));
        const ON_3dPoint w = g.plane.PointAt(h.at.x, h.at.y);
        x.set("world", json::Value::array({json::Value::number(w.x), json::Value::number(w.y), json::Value::number(w.z)}));
        x.set("editable", json::Value::boolean(h.editable));
        if (!h.holds.empty()) x.set("holds", json::Value::string(h.holds));
        if (!h.why.empty()) x.set("why", json::Value::string(h.why));
        if (h.hasValue) x.set("value", json::Value::number(h.value));
        if (h.dof >= 0) x.set("dof", json::Value::number(h.dof));
        if (!h.touches.empty()) {
            json::Value t = json::Value::array();
            for (const std::string& s : h.touches) t.push(json::Value::string(s));
            x.set("touches", t);
        }
        if (h.stem) x.set("stem_from", xy(h.from));
        if (h.upstream) x.set("upstream", json::Value::boolean(true));
        arr.push(x);
    }
    o.set("handles", arr);
    return o;
}

}  // namespace dn::tracery
