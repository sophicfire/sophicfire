// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 48D (docs/commands/proportions.md section 10): root rectangles and armatures (core/DynamicSymmetry.h). This file
// builds an armature: every point and line one construction step (written as 47A step text and computed alongside, so
// the catalogue's numbers and the graph agree), the crossings found and named, the picks resolved, the graph written.
// The drawing, the document, the analysis and compose are in DynamicSymmetryUse.cpp. Our own code; the armatures'
// definitions follow the user's own tool (Dong_Symmetry), not its code.
#include "core/DynamicSymmetry.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <functional>
#include <numeric>
#include <set>
#include <sstream>
#include <unordered_map>

namespace dn::proportion::dynamic {

namespace {

constexpr double kPi = 3.14159265358979323846;

std::string lower(std::string s)
{
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}
std::string trim(const std::string& s)
{
    const auto a = s.find_first_not_of(" \t\r\n");
    if (a == std::string::npos) return {};
    return s.substr(a, s.find_last_not_of(" \t\r\n") - a + 1);
}
// "Side-by-side" / "side by side" / "side_by_side" alike.
std::string key(const std::string& s)
{
    std::string o;
    for (char c : lower(trim(s))) o += (c == '-' || c == ' ') ? '_' : c;
    return o;
}
std::string num(double v)
{
    if (std::fabs(v) < 5e-13) v = 0;
    char b[48];
    std::snprintf(b, sizeof b, "%.12g", v);
    return b;
}

// all the digits a double has (the graph's roots)
std::string exact(double v)
{
    char b[48];
    std::snprintf(b, sizeof b, "%.17g", v);
    return b;
}

Vec2 add(Vec2 a, Vec2 b) { return {a.x + b.x, a.y + b.y}; }
Vec2 sub(Vec2 a, Vec2 b) { return {a.x - b.x, a.y - b.y}; }
Vec2 mul(Vec2 a, double s) { return {a.x * s, a.y * s}; }
double dot(Vec2 a, Vec2 b) { return a.x * b.x + a.y * b.y; }
double cross(Vec2 a, Vec2 b) { return a.x * b.y - a.y * b.x; }
double len(Vec2 a) { return std::hypot(a.x, a.y); }
Vec2 unit(Vec2 a)
{
    const double l = len(a);
    return l > 0 ? Vec2{a.x / l, a.y / l} : Vec2{1, 0};
}

struct LineV {
    Vec2 p, d;  // through p, unit direction d
};

std::optional<Vec2> meetLines(const LineV& a, const LineV& b)
{
    const double den = cross(a.d, b.d);
    if (std::fabs(den) < 1e-14) return std::nullopt;
    const double t = cross(sub(b.p, a.p), b.d) / den;
    return add(a.p, mul(a.d, t));
}
// A circle (centre, radius) and a line: the meeting point nearest `near`.
std::optional<Vec2> meetCircleLine(Vec2 c, double r, const LineV& l, Vec2 near)
{
    const Vec2 f = sub(l.p, c);
    const double b = dot(f, l.d), cc = dot(f, f) - r * r;
    const double disc = b * b - cc;
    if (disc < -1e-12 * std::max(1.0, r * r)) return std::nullopt;
    const double s = std::sqrt(std::max(0.0, disc));
    const Vec2 p1 = add(l.p, mul(l.d, -b - s)), p2 = add(l.p, mul(l.d, -b + s));
    return len(sub(p1, near)) <= len(sub(p2, near)) ? p1 : p2;
}

int gcd(int a, int b) { return b == 0 ? std::abs(a) : gcd(b, a % b); }

const json::Value* dynamicData()
{
    const System* s = findSystem("dynamic");
    return s ? s->json.get("dynamic") : nullptr;
}

}  // namespace

// ---------------------------------------------------------------- data

const std::vector<Root>& roots()
{
    static const std::vector<Root> all = [] {
        std::vector<Root> v;
        const json::Value* d = dynamicData();
        if (const json::Value* r = d ? d->get("roots") : nullptr; r && r->isArray())
            for (const json::Value& x : r->items) {
                Root q;
                q.id = x.str("id"), q.name = x.str("name"), q.what = x.str("what"), q.value = x.num("value", 1);
                // the irrational roots worked out to the last digit (the data writes ten)
                const double phi = (1 + std::sqrt(5.0)) / 2;
                if (q.id == "phi") q.value = phi;
                else if (q.id == "rootphi") q.value = std::sqrt(phi);
                else if (q.id.size() == 5 && q.id.rfind("root", 0) == 0 && std::isdigit(static_cast<unsigned char>(q.id[4]))) q.value = std::sqrt(double(q.id[4] - '0'));
                else if (q.id == "4:3") q.value = 4.0 / 3.0;
                if (const json::Value* al = x.get("aliases"); al && al->isArray())
                    for (const json::Value& a : al->items)
                        if (a.isString()) q.aliases.push_back(a.s);
                v.push_back(q);
            }
        return v;
    }();
    return all;
}

const std::vector<ArmatureInfo>& armatures()
{
    static const std::vector<ArmatureInfo> all = [] {
        std::vector<ArmatureInfo> v;
        const json::Value* d = dynamicData();
        if (const json::Value* r = d ? d->get("armatures") : nullptr; r && r->isArray())
            for (const json::Value& x : r->items) {
                ArmatureInfo a;
                a.id = x.str("id"), a.name = x.str("name"), a.nameZh = x.str("name_zh"), a.what = x.str("what");
                if (const json::Value* p = x.get("params"); p && p->isArray())
                    for (const json::Value& q : p->items)
                        if (q.isString()) a.params.push_back(q.s);
                v.push_back(a);
            }
        return v;
    }();
    return all;
}

std::optional<Root> findRoot(const std::string& name)
{
    const std::string k = lower(trim(name));
    if (k.empty()) return std::nullopt;
    for (const Root& r : roots()) {
        if (lower(r.id) == k || lower(r.name) == k) return r;
        for (const std::string& a : r.aliases)
            if (lower(a) == k) return r;
    }
    // a number or a ratio a:b
    double v = 0;
    try {
        if (const auto c = k.find(':'); c != std::string::npos) {
            const double a = std::stod(k.substr(0, c)), b = std::stod(k.substr(c + 1));
            if (a > 0 && b > 0) v = std::max(a, b) / std::min(a, b);
        } else {
            size_t used = 0;
            v = std::stod(k, &used);
            if (used != k.size()) v = 0;
            if (v > 0 && v < 1) v = 1 / v;
        }
    } catch (...) {
        v = 0;
    }
    if (!(v >= 1) || v > 20) return std::nullopt;
    Root r;
    r.id = "custom", r.name = num(std::round(v * 10000) / 10000), r.value = v, r.what = "a ratio given";
    return r;
}

const ArmatureInfo* findArmature(const std::string& name)
{
    const std::string k = key(name);
    for (const ArmatureInfo& a : armatures())
        if (key(a.id) == k || key(a.name) == k || (!a.nameZh.empty() && a.nameZh == trim(name))) return &a;
    // short words
    static const std::map<std::string, std::string> words = {{"diagonals", "basic"}, {"whirl", "whirling"}, {"whirling_squares", "whirling"},
                                                             {"rebate", "rebated"}, {"rebated_square", "rebated"}, {"overlap", "overlapping"},
                                                             {"side", "side_by_side"}, {"sidebyside", "side_by_side"}, {"mirror", "stacked"},
                                                             {"theme_of_n", "theme"}, {"overlapping+mad", "overlapping_mad"}, {"overlap_mad", "overlapping_mad"}};
    if (auto it = words.find(k); it != words.end()) return findArmature(it->second);
    return nullptr;
}

bool resolve(Spec& s, std::string& why)
{
    if (!findArmature(s.armature)) return why = "no armature \"" + s.armature + "\" (basic, mad, stacked, rebated, overlapping, overlapping_mad, theme, reciprocals, whirling, side_by_side)", false;
    s.armature = findArmature(s.armature)->id;
    s.increment = std::clamp(s.increment, 1, 8);
    s.mad = std::clamp(s.mad, 2, 20);
    s.n = std::clamp(s.n, 2, 20);
    {
        std::string e;
        for (char c : s.eye) e += char(std::toupper(static_cast<unsigned char>(c)));
        if (e != "UR" && e != "UL" && e != "LR" && e != "LL") return why = "eye: UR, UL, LR or LL", false;
        s.eye = e;
    }
    s.show = lower(s.show.empty() ? "all" : s.show);
    if (s.show != "all" && s.show != "picked") return why = "show: all (the rest faint) or picked (only the picked)", false;
    if (s.width < 0 || s.height < 0) return why = "the frame's width and height are above 0", false;
    if (s.width > 0 && s.height > 0) {
        // the frame's own ratio; named after a root when it is one
        s.ratio = std::max(s.width, s.height) / std::min(s.width, s.height);
        s.portrait = s.height > s.width;
        s.root = "custom";
        for (const Root& r : roots())
            if (std::fabs(s.ratio / r.value - 1) < 1e-3) s.root = r.id;
        return true;
    }
    if (s.root.empty() || lower(s.root) == "auto") s.root = "phi";
    const auto r = findRoot(s.root);
    if (!r) return why = "no root rectangle \"" + s.root + "\" (phi, rootphi, root2 ... root9, 3:2, 5:4, 4:3, square, or a ratio like 1.6 or 7:5)", false;
    s.root = r->id;
    if (r->id == "custom" || !(s.ratio >= 1)) s.ratio = r->value;
    if (!(s.width > 0) && !(s.height > 0)) s.width = s.portrait ? 1000 / s.ratio : 1000;
    if (s.width > 0) s.height = s.portrait ? s.width * s.ratio : s.width / s.ratio;
    else s.width = s.portrait ? s.height / s.ratio : s.height * s.ratio;
    return true;
}

// ---------------------------------------------------------------- the set's lookups

const Line* Set::line(const std::string& name) const
{
    for (const Line& l : lines)
        if (l.name == name) return &l;
    if (const auto it = lineAliases.find(name); it != lineAliases.end())
        for (const Line& l : lines)
            if (l.name == it->second) return &l;
    return nullptr;
}
const Arc* Set::arc(const std::string& name) const
{
    for (const Arc& a : arcs)
        if (a.name == name) return &a;
    return nullptr;
}
const Point* Set::point(const std::string& name) const
{
    for (const Point& p : points)
        if (p.name == name || p.graph == name || std::find(p.aliases.begin(), p.aliases.end(), name) != p.aliases.end()) return &p;
    if (const auto amp = name.find('&'); amp != std::string::npos) {
        const std::string a = trim(name.substr(0, amp)), b = trim(name.substr(amp + 1));
        for (const Point& p : points)
            if (std::find(p.lines.begin(), p.lines.end(), a) != p.lines.end() && std::find(p.lines.begin(), p.lines.end(), b) != p.lines.end()) return &p;
    }
    return nullptr;
}
const SubRect* Set::rect(const std::string& name) const
{
    for (const SubRect& r : rects)
        if (r.name == name) return &r;
    return nullptr;
}
bool Set::isPicked(const std::string& name) const { return std::find(picked.begin(), picked.end(), name) != picked.end(); }

// ---------------------------------------------------------------- building

namespace {

struct Builder {
    Set& set;
    double W = 1, H = 1, eps = 1e-9;
    std::ostringstream items;
    std::map<std::string, Vec2> pt;      // point items' values
    std::map<std::string, LineV> ln;     // line items' values
    std::map<std::string, std::pair<Vec2, double>> circ;  // circle items
    std::set<std::string> used;          // item names
    std::map<std::string, std::string> lineAlias;  // a line's other name -> its name
    std::map<std::string, std::vector<std::string>> rectLines;  // a sub-rectangle's extra lines (its diagonals)

    explicit Builder(Set& s) : set(s) {}

    // an unused valid item name from a base
    std::string fresh(const std::string& base)
    {
        std::string b;
        for (char c : base) b += (std::isalnum(static_cast<unsigned char>(c)) || c == '_') ? c : '_';
        if (b.empty() || !(std::isalpha(static_cast<unsigned char>(b[0])) || b[0] == '_')) b = "p_" + b;
        if (b.size() > 36) b = b.substr(0, 30) + "_" + std::to_string(std::hash<std::string>{}(base) % 10000);
        static const std::set<std::string> reserved = {"small", "large", "left", "right", "up", "down", "pi", "from", "to", "array", "mirror", "offsets",
                                                       "ccw", "cw", "short", "long", "nocentre", "x", "y", "r", "W", "H"};
        std::string n = b;
        for (int k = 2; used.count(n) || reserved.count(n); ++k) n = b + "_" + std::to_string(k);
        return n;
    }
    void emit(const std::string& name, const std::string& rest, const std::string& note = {})
    {
        used.insert(name);
        items << name << " = " << rest;
        if (!note.empty()) items << "  # " << note;
        items << "\n";
    }
    std::string existingPoint(Vec2 v) const
    {
        for (const Point& p : set.points)
            if (!p.graph.empty() && len(sub(p.p, v)) <= eps) return p.graph;
        return {};
    }
    // A named point made by a step; the existing one when there is a point there already (the new name an alias).
    std::string point(const std::string& name, const std::string& step, Vec2 v, const std::string& kind, const std::string& note = {})
    {
        if (const std::string e = existingPoint(v); !e.empty()) {
            for (Point& p : set.points)
                if (p.graph == e && p.name != name && std::find(p.aliases.begin(), p.aliases.end(), name) == p.aliases.end()) p.aliases.push_back(name);
            return e;
        }
        const std::string g = fresh(name);
        emit(g, step, note);
        pt[g] = v;
        Point p;
        p.name = name, p.graph = g, p.kind = kind, p.p = v, p.step = step;
        set.points.push_back(p);
        return g;
    }
    // a point item that is not in the catalogue (a construction point)
    std::string hidden(const std::string& name, const std::string& step, Vec2 v)
    {
        const std::string g = fresh(name);
        emit(g, step);
        pt[g] = v;
        return g;
    }
    std::string lineItem(const std::string& name, const std::string& step, LineV v)
    {
        const std::string g = fresh(name);
        emit(g, step);
        ln[g] = v;
        return g;
    }
    std::string circleItem(const std::string& name, const std::string& centre, const std::string& through)
    {
        const std::string g = fresh(name);
        emit(g, "circle " + centre + " " + through);
        circ[g] = {pt[centre], len(sub(pt[through], pt[centre]))};
        return g;
    }
    // where a circle about `centre` through `through` meets line item `line`, nearest `near`
    std::string meetCircle(const std::string& name, const std::string& centre, const std::string& through, const std::string& line,
                           const std::string& near, const std::string& kind, const std::string& note = {})
    {
        const Vec2 c = pt[centre];
        const double r = len(sub(pt[through], c));
        const auto v = meetCircleLine(c, r, ln[line], pt[near]);
        if (!v) return {};
        if (const std::string e = existingPoint(*v); !e.empty()) return point(name, "", *v, kind);
        const std::string k = circleItem("k_" + name, centre, through);
        return point(name, "meet " + k + " " + line + " near:" + near, *v, kind, note);
    }
    std::string meet(const std::string& name, const std::string& a, const std::string& b, const std::string& kind, const std::string& note = {})
    {
        const auto v = meetLines(ln[a], ln[b]);
        if (!v) return {};
        return point(name, "meet " + a + " " + b, *v, kind, note);
    }
    std::string perp(const std::string& name, const std::string& line, const std::string& through)
    {
        const LineV& l = ln[line];
        return lineItem(name, "perp " + line + " " + through, {pt[through], Vec2{-l.d.y, l.d.x}});
    }
    std::string through(const std::string& name, const std::string& a, const std::string& b)
    {
        return lineItem(name, "line " + a + " " + b, {pt[a], unit(sub(pt[b], pt[a]))});
    }

    // ---- the frame
    static const char* sideStart(const std::string& side) { return side == "bottom" ? "LL" : side == "top" ? "UL" : side == "left" ? "LL" : "LR"; }
    static const char* sideEnd(const std::string& side) { return side == "bottom" ? "LR" : side == "top" ? "UR" : side == "left" ? "UL" : "UR"; }
    std::string sideItem(const std::string& side) const { return "l_" + side; }

    // A point a fraction p/q along a side (bottom and top from the left, left and right from the bottom); reduced, so
    // a half is one point whoever asks for it.
    std::string sidePt(const std::string& side, int p, int q)
    {
        if (p <= 0) return sideStart(side);
        if (p >= q) return sideEnd(side);
        const int g = gcd(p, q);
        p /= g, q /= g;
        const std::string name = side + "_" + std::to_string(p) + "_" + std::to_string(q);
        if (pt.count(name)) return name;
        const Vec2 a = pt[sideStart(side)], b = pt[sideEnd(side)];
        return point(name, std::string("divide ") + sideStart(side) + " " + sideEnd(side) + " " + std::to_string(p) + "/" + std::to_string(q),
                     add(a, mul(sub(b, a), double(p) / q)), "side");
    }

    // A catalogue line from point to point. A line already there (the same ends) keeps its name; this one becomes an alias.
    std::string addLine(const std::string& name, const std::string& from, const std::string& to, const std::string& group, int weight,
                        const std::string& item = {}, bool extra = false)
    {
        if (from.empty() || to.empty()) return {};
        const Vec2 a = pt[from], b = pt[to];
        if (len(sub(a, b)) <= eps) return {};
        for (Line& l : set.lines)
            if ((l.from == from && l.to == to) || (l.from == to && l.to == from)) {
                if (l.name != name) lineAlias[name] = l.name;
                if (!extra && l.extra) l.extra = false, l.group = group, l.weight = std::max(l.weight, weight);
                if (group == "crop") l.group = "crop", l.weight = 2;  // the crop's edge drawn as the frame
                return l.name;
            }
        if (set.line(name)) return name;  // the same name with other ends: kept as it is
        Line l;
        l.name = name, l.group = group, l.from = from, l.to = to, l.a = a, l.b = b, l.weight = weight, l.extra = extra;
        l.item = item.empty() ? through("l_" + name, from, to) : item;
        set.lines.push_back(l);
        return name;
    }

    // the fan: from every corner to the q-divisions of its two far sides
    void fans(int q)
    {
        static const std::vector<std::pair<std::string, std::vector<std::string>>> far = {
            {"LL", {"top", "right"}}, {"LR", {"top", "left"}}, {"UR", {"bottom", "left"}}, {"UL", {"bottom", "right"}}};
        for (const auto& [c, sides] : far)
            for (const std::string& side : sides)
                for (int i = 1; i < q; ++i) {
                    const std::string p = sidePt(side, i, q);
                    addLine(c + "_" + p, c, p, "fan", 1);
                }
    }
    void diagonals()
    {
        addLine("LL_UR", "LL", "UR", "diagonal", 1, "l_LL_UR_d");
        addLine("UL_LR", "UL", "LR", "diagonal", 1, "l_UL_LR_d");
    }
    void grid(int n, int m = 0)
    {
        if (!set.spec.grid) return;
        if (m <= 0) m = n;
        for (int i = 1; i < n; ++i) {
            const int g = gcd(i, n);
            addLine("v_" + std::to_string(i / g) + "_" + std::to_string(n / g), sidePt("bottom", i, n), sidePt("top", i, n), "grid", 0);
        }
        for (int i = 1; i < m; ++i) {
            const int g = gcd(i, m);
            addLine("h_" + std::to_string(i / g) + "_" + std::to_string(m / g), sidePt("left", i, m), sidePt("right", i, m), "grid", 0);
        }
    }
    // a sub-rectangle bounded by four line items (axis-aligned)
    void rect(const std::string& name, const std::string& group, const std::string& left, const std::string& right, const std::string& bottom,
              const std::string& top)
    {
        if (!ln.count(left) || !ln.count(right) || !ln.count(bottom) || !ln.count(top)) return;
        SubRect r;
        r.name = name, r.group = group, r.left = left, r.right = right, r.bottom = bottom, r.top = top;
        r.x0 = ln[left].p.x, r.x1 = ln[right].p.x, r.y0 = ln[bottom].p.y, r.y1 = ln[top].p.y;
        if (r.x1 < r.x0) std::swap(r.x0, r.x1), std::swap(r.left, r.right);
        if (r.y1 < r.y0) std::swap(r.y0, r.y1), std::swap(r.bottom, r.top);
        if (r.x1 - r.x0 <= eps || r.y1 - r.y0 <= eps) return;
        set.rects.push_back(r);
    }

    // ---- the frame, the diagonals, the reciprocals and the eyes (every armature has them)
    void frame()
    {
        const Spec& s = set.spec;
        items << "r = number " << exact(s.ratio) << "  # the root: long side over short\n";
        items << "W = number " << exact(W) << "  # the frame's width\n";
        if (std::fabs((s.portrait ? W * s.ratio : W / s.ratio) - H) <= 1e-9 * std::max(W, H))
            items << "H = " << (s.portrait ? "expr W*r" : "expr W/r") << "  # the frame's height, from the root\n";
        else
            items << "H = number " << exact(H) << "  # the frame's height\n";
        used.insert("r"), used.insert("W"), used.insert("H");
        pt["LL"] = {0, 0}, pt["LR"] = {W, 0}, pt["UR"] = {W, H}, pt["UL"] = {0, H};
        for (const char* c : {"LL", "LR", "UR", "UL"}) {
            const Vec2 v = pt[c];
            emit(c, std::string("xy ") + (v.x > 0 ? "W" : "0") + " " + (v.y > 0 ? "H" : "0"), std::string("corner ") + c);
            Point p;
            p.name = p.graph = c, p.kind = "corner", p.p = v;
            p.step = std::string("xy ") + (v.x > 0 ? "W" : "0") + " " + (v.y > 0 ? "H" : "0");
            set.points.push_back(p);
        }
        ln["l_bottom"] = {pt["LL"], {1, 0}}, ln["l_top"] = {pt["UL"], {1, 0}}, ln["l_left"] = {pt["LL"], {0, 1}}, ln["l_right"] = {pt["LR"], {0, 1}};
        emit("l_bottom", "line LL LR"), emit("l_top", "line UL UR"), emit("l_left", "line LL UL"), emit("l_right", "line LR UR");
        addLine("frame_bottom", "LL", "LR", "frame", 2, "l_bottom");
        addLine("frame_right", "LR", "UR", "frame", 2, "l_right");
        addLine("frame_top", "UR", "UL", "frame", 2, "l_top");
        addLine("frame_left", "UL", "LL", "frame", 2, "l_left");
        ln["l_LL_UR_d"] = {pt["LL"], unit(sub(pt["UR"], pt["LL"]))}, ln["l_UL_LR_d"] = {pt["UL"], unit(sub(pt["LR"], pt["UL"]))};
        emit("l_LL_UR_d", "line LL UR", "the diagonals"), emit("l_UL_LR_d", "line UL LR");
        point("centre", "mid LL UR", {W / 2, H / 2}, "centre", "the centre, where the diagonals cross");
        rect("frame", "frame", "l_left", "l_right", "l_bottom", "l_top");
    }

    // From each corner the perpendicular to the diagonal it is not on: it cuts off the reciprocal (a rectangle of the
    // same shape, turned) and meets the diagonal at the eye toward that corner's neighbour.
    void reciprocals(bool drawn)
    {
        struct C {
            const char* corner;
            const char* diag;
        };
        for (const C& c : {C{"UL", "l_LL_UR_d"}, C{"LR", "l_LL_UR_d"}, C{"LL", "l_UL_LR_d"}, C{"UR", "l_UL_LR_d"}}) {
            const std::string lp = perp(std::string("lp_") + c.corner, c.diag, c.corner);
            // the eye: the foot on the diagonal; named by the quarter it lies in
            const auto foot = meetLines(ln[lp], ln[c.diag]);
            if (!foot) continue;
            const double fx = foot->x / W, fy = foot->y / H;
            std::string q;
            if (std::fabs(fx - 0.5) < 1e-9 && std::fabs(fy - 0.5) < 1e-9) {  // a square: all four at the centre
                const std::string cn = c.corner;
                q = cn == "UL" ? "LL" : cn == "LR" ? "UR" : cn == "UR" ? "LR" : "UL";
            } else
                q = std::string(fy > 0.5 ? "U" : "L") + (fx > 0.5 ? "R" : "L");
            point("eye_" + q, "meet " + lp + " " + c.diag, *foot, "eye", std::string("the eye toward ") + q + ": the reciprocal from " + c.corner + " meets the diagonal");
            // where the reciprocal leaves the frame, past the eye
            const Vec2 from = pt[c.corner];
            Vec2 dir = unit(sub(*foot, from));
            std::string side;
            double best = 1e300;
            Vec2 hit;
            for (const char* sd : {"bottom", "top", "left", "right"}) {
                const auto m = meetLines(ln[lp], ln["l_" + std::string(sd)]);
                if (!m) continue;
                const double t = dot(sub(*m, from), dir);
                if (t <= eps) continue;
                if (m->x < -eps || m->x > W + eps || m->y < -eps || m->y > H + eps) continue;
                if (t < best) best = t, side = sd, hit = *m;
            }
            if (side.empty()) continue;
            const std::string end = point(std::string("recip_") + c.corner + "_end", "meet " + lp + " l_" + side, hit, "measured",
                                          std::string("where the reciprocal from ") + c.corner + " meets the " + side);
            addLine(std::string("recip_") + c.corner, c.corner, end, "reciprocal", 1, lp, !drawn);
        }
        // the reciprocal rectangles at the ends: bounded by the line through the two reciprocals' ends on that side
        const bool land = W >= H;
        auto endOf = [&](const char* corner) { return std::string("recip_") + corner + "_end"; };
        auto graphOf = [&](const std::string& name) -> std::string {
            for (const Point& p : set.points)
                if (p.name == name || std::find(p.aliases.begin(), p.aliases.end(), name) != p.aliases.end()) return p.graph;
            return {};
        };
        if (land) {
            const std::string a = graphOf(endOf("UL")), b = graphOf(endOf("LL")), c = graphOf(endOf("UR")), d = graphOf(endOf("LR"));
            if (!a.empty() && !b.empty() && len(sub(pt[a], pt[b])) > eps) {
                const std::string l = through("l_recipv_L", a, b);
                rect("reciprocal_L", "reciprocal", "l_left", l, "l_bottom", "l_top");
            }
            if (!c.empty() && !d.empty() && len(sub(pt[c], pt[d])) > eps) {
                const std::string l = through("l_recipv_R", c, d);
                rect("reciprocal_R", "reciprocal", l, "l_right", "l_bottom", "l_top");
            }
        } else {
            const std::string a = graphOf(endOf("LR")), b = graphOf(endOf("LL")), c = graphOf(endOf("UR")), d = graphOf(endOf("UL"));
            if (!a.empty() && !b.empty() && len(sub(pt[a], pt[b])) > eps) {
                const std::string l = through("l_reciph_B", a, b);
                rect("reciprocal_B", "reciprocal", "l_left", "l_right", "l_bottom", l);
            }
            if (!c.empty() && !d.empty() && len(sub(pt[c], pt[d])) > eps) {
                const std::string l = through("l_reciph_T", c, d);
                rect("reciprocal_T", "reciprocal", "l_left", "l_right", l, "l_top");
            }
        }
    }

    // ---- rebated squares: the square on the short side from each end
    void rebated()
    {
        const bool land = W >= H;
        const double S = std::min(W, H), L = std::max(W, H);
        if (L - S <= eps) {
            set.notes.push_back("A square has no rebated squares: the square is the whole frame.");
            return;
        }
        if (land) {
            const std::string a = meetCircle("sq_L_b", "LL", "UL", "l_bottom", "LR", "measured", "the square on the short side, from the left");
            const std::string la = perp("l_rebate_L", "l_bottom", a);
            const std::string at = meet("sq_L_t", la, "l_top", "measured");
            const std::string b = meetCircle("sq_R_b", "LR", "UR", "l_bottom", "LL", "measured", "the square on the short side, from the right");
            const std::string lb = perp("l_rebate_R", "l_bottom", b);
            const std::string bt = meet("sq_R_t", lb, "l_top", "measured");
            addLine("rebate_L", a, at, "rebate", 2, la);
            addLine("rebate_R", b, bt, "rebate", 2, lb);
            addLine("sqL_d1", "LL", at, "square", 1);
            addLine("sqL_d2", a, "UL", "square", 1);
            addLine("sqR_d1", b, "UR", "square", 1);
            addLine("sqR_d2", "LR", bt, "square", 1);
            if (2 * S > L + eps) {
                addLine("ov_d1", b, at, "overlap", 1);
                addLine("ov_d2", a, bt, "overlap", 1);
            }
            rect("square_L", "square", "l_left", la, "l_bottom", "l_top");
            rect("square_R", "square", lb, "l_right", "l_bottom", "l_top");
            rect("rest_L", "rest", "l_left", lb, "l_bottom", "l_top");
            rect("rest_R", "rest", la, "l_right", "l_bottom", "l_top");
            if (2 * S > L + eps) rect("overlap", "overlap", lb, la, "l_bottom", "l_top");
            else if (2 * S < L - eps) rect("between", "overlap", la, lb, "l_bottom", "l_top");
        } else {
            const std::string a = meetCircle("sq_B_l", "LL", "LR", "l_left", "UL", "measured", "the square on the short side, from the bottom");
            const std::string la = perp("l_rebate_B", "l_left", a);
            const std::string ar = meet("sq_B_r", la, "l_right", "measured");
            const std::string b = meetCircle("sq_T_l", "UL", "UR", "l_left", "LL", "measured", "the square on the short side, from the top");
            const std::string lb = perp("l_rebate_T", "l_left", b);
            const std::string br = meet("sq_T_r", lb, "l_right", "measured");
            addLine("rebate_B", a, ar, "rebate", 2, la);
            addLine("rebate_T", b, br, "rebate", 2, lb);
            addLine("sqB_d1", "LL", ar, "square", 1);
            addLine("sqB_d2", a, "LR", "square", 1);
            addLine("sqT_d1", b, "UR", "square", 1);
            addLine("sqT_d2", "UL", br, "square", 1);
            if (2 * S > L + eps) {
                addLine("ov_d1", b, ar, "overlap", 1);
                addLine("ov_d2", a, br, "overlap", 1);
            }
            rect("square_B", "square", "l_left", "l_right", "l_bottom", la);
            rect("square_T", "square", "l_left", "l_right", lb, "l_top");
            rect("rest_B", "rest", "l_left", "l_right", "l_bottom", lb);
            rect("rest_T", "rest", "l_left", "l_right", la, "l_top");
            if (2 * S > L + eps) rect("overlap", "overlap", "l_left", "l_right", lb, la);
            else if (2 * S < L - eps) rect("between", "overlap", "l_left", "l_right", la, lb);
        }
        // the lines from the corners to the middles of the far sides
        fans(2);
        grid(std::max(2, int(std::lround(L / S * 3))));
    }

    // ---- stacked: halved across (one half over the other), each half with its diagonals and end squares
    void stacked()
    {
        const std::string ml = sidePt("left", 1, 2), mr = sidePt("right", 1, 2);
        const std::string lmid = through("l_mid_h", ml, mr);
        addLine("h_1_2", ml, mr, "half", 2, lmid);
        addLine("LL_" + mr, "LL", mr, "half", 1);
        addLine("LR_" + ml, "LR", ml, "half", 1);
        addLine("UL_" + mr, "UL", mr, "half", 1);
        addLine("UR_" + ml, "UR", ml, "half", 1);
        const double hH = H / 2, sq = std::min(W, hH);
        // the squares at the halves' ends: on the bottom, the middle line and the top, sq from each end
        std::string bL, bR, tL, tR, mL, mR;
        if (W - sq > eps) {
            bL = meetCircle("hs_b_L", "LL", ml, "l_bottom", "LR", "measured", "the bottom half's square, from the left");
            bR = meetCircle("hs_b_R", "LR", mr, "l_bottom", "LL", "measured");
            tL = meetCircle("hs_t_L", "UL", ml, "l_top", "UR", "measured");
            tR = meetCircle("hs_t_R", "UR", mr, "l_top", "UL", "measured");
            mL = meet("hs_m_L", perp("l_hs_L", "l_bottom", bL), lmid, "measured");
            mR = meet("hs_m_R", perp("l_hs_R", "l_bottom", bR), lmid, "measured");
        } else {
            bL = "LR", bR = "LL", tL = "UR", tR = "UL", mL = mr, mR = ml;
        }
        addLine("hsq_b1", "LL", mL, "square", 1);
        addLine("hsq_b2", ml, bL, "square", 1);
        addLine("hsq_b3", "LR", mR, "square", 1);
        addLine("hsq_b4", mr, bR, "square", 1);
        addLine("hsq_t1", "UL", mL, "square", 1);
        addLine("hsq_t2", ml, tL, "square", 1);
        addLine("hsq_t3", "UR", mR, "square", 1);
        addLine("hsq_t4", mr, tR, "square", 1);
        addLine("LL_UR", "LL", "UR", "diagonal", 0, "l_LL_UR_d");
        addLine("UL_LR", "UL", "LR", "diagonal", 0, "l_UL_LR_d");
        rect("half_bottom", "half", "l_left", "l_right", "l_bottom", lmid);
        rect("half_top", "half", "l_left", "l_right", lmid, "l_top");
        if (set.spec.grid) {
            grid(4, 0);
            // the halves' own quarters
            for (int i : {1, 3, 5, 7}) addLine("h_" + std::to_string(i) + "_8", sidePt("left", i, 8), sidePt("right", i, 8), "grid", 0);
        }
    }

    // ---- side by side: halved along, each half with its diagonals and end squares
    void sideBySide()
    {
        const std::string mb = sidePt("bottom", 1, 2), mt = sidePt("top", 1, 2);
        const std::string lmid = through("l_mid_v", mb, mt);
        addLine("v_1_2", mb, mt, "half", 2, lmid);
        addLine("UL_" + mb, "UL", mb, "half", 1);
        addLine("LL_" + mt, "LL", mt, "half", 1);
        addLine("LR_" + mt, "LR", mt, "half", 1);
        addLine("UR_" + mb, "UR", mb, "half", 1);
        const double hW = W / 2, sq = std::min(hW, H);
        std::string b1, b2, b3, b4, t1, t2, t3, t4;
        if (hW - sq > eps) {
            b1 = meetCircle("ss_b1", "LL", "UL", "l_bottom", mb, "measured", "the left half's square, from the left");
            b2 = meetCircle("ss_b2", mb, mt, "l_bottom", "LL", "measured", "the left half's square, from the middle");
            b3 = meetCircle("ss_b3", mb, mt, "l_bottom", "LR", "measured", "the right half's square, from the middle");
            b4 = meetCircle("ss_b4", "LR", "UR", "l_bottom", mb, "measured", "the right half's square, from the right");
            t1 = meet("ss_t1", perp("l_ss1", "l_bottom", b1), "l_top", "measured");
            t2 = meet("ss_t2", perp("l_ss2", "l_bottom", b2), "l_top", "measured");
            t3 = meet("ss_t3", perp("l_ss3", "l_bottom", b3), "l_top", "measured");
            t4 = meet("ss_t4", perp("l_ss4", "l_bottom", b4), "l_top", "measured");
        } else {
            b1 = mb, b2 = "LL", b3 = "LR", b4 = mb, t1 = mt, t2 = "UL", t3 = "UR", t4 = mt;
        }
        addLine("ssq_1", "UL", b1, "square", 1);
        addLine("ssq_2", mt, b2, "square", 1);
        addLine("ssq_3", "LL", t1, "square", 1);
        addLine("ssq_4", mb, t2, "square", 1);
        addLine("ssq_5", mt, b3, "square", 1);
        addLine("ssq_6", "UR", b4, "square", 1);
        addLine("ssq_7", mb, t3, "square", 1);
        addLine("ssq_8", "LR", t4, "square", 1);
        addLine("LL_UR", "LL", "UR", "diagonal", 0, "l_LL_UR_d");
        addLine("UL_LR", "UL", "LR", "diagonal", 0, "l_UL_LR_d");
        rect("half_left", "half", "l_left", lmid, "l_bottom", "l_top");
        rect("half_right", "half", lmid, "l_right", "l_bottom", "l_top");
        grid(4);
    }

    // ---- whirling squares: N squares cut off in turn, each from the end farther from the eye, with quarter arcs
    void whirling(int count)
    {
        const std::string eyeName = "eye_" + set.spec.eye;
        const Point* ep = set.point(eyeName);
        const Vec2 E = ep ? ep->p : Vec2{W * 0.72, H * 0.72};
        double x0 = 0, x1 = W, y0 = 0, y1 = H;
        std::string lb = "l_bottom", lt = "l_top", ll = "l_left", lr = "l_right";
        std::string cLL = "LL", cLR = "LR", cUR = "UR", cUL = "UL";
        struct Sq {
            std::string cut0, cut1, outer0, outer1;  // outer0 beside cut0 along the side, outer1 beside cut1
            double side = 0;
        };
        std::vector<Sq> sqs;
        int i = 0;
        for (; i < std::min(count, 12); ++i) {
            const double w = x1 - x0, h = y1 - y0;
            if (std::min(w, h) <= 1e-6 * std::max(W, H)) break;
            if (std::fabs(w - h) <= eps) break;  // what is left is a square
            const std::string n = std::to_string(i + 1);
            Sq q;
            std::string lc;
            if (w > h) {
                q.side = h;
                if (E.x >= (x0 + x1) / 2) {  // from the left
                    const std::string P = meetCircle("wc" + n + "a", cLL, cUL, lb, cLR, "measured", "whirling square " + n + ": its side swung down");
                    lc = perp("l_wcut" + n, lb, P);
                    const std::string Q = meet("wc" + n + "b", lc, lt, "measured");
                    q = {P, Q, cLL, cUL, h};
                    rect("wsq" + n, "whirl", ll, lc, lb, lt);
                    x0 += h, ll = lc, cLL = P, cUL = Q;
                } else {  // from the right
                    const std::string P = meetCircle("wc" + n + "a", cLR, cUR, lb, cLL, "measured", "whirling square " + n + ": its side swung down");
                    lc = perp("l_wcut" + n, lb, P);
                    const std::string Q = meet("wc" + n + "b", lc, lt, "measured");
                    q = {P, Q, cLR, cUR, h};
                    rect("wsq" + n, "whirl", lc, lr, lb, lt);
                    x1 -= h, lr = lc, cLR = P, cUR = Q;
                }
            } else {
                q.side = w;
                if (E.y >= (y0 + y1) / 2) {  // from the bottom
                    const std::string P = meetCircle("wc" + n + "a", cLL, cLR, ll, cUL, "measured", "whirling square " + n + ": its side swung up");
                    lc = perp("l_wcut" + n, ll, P);
                    const std::string Q = meet("wc" + n + "b", lc, lr, "measured");
                    q = {P, Q, cLL, cLR, w};
                    rect("wsq" + n, "whirl", ll, lr, lb, lc);
                    y0 += w, lb = lc, cLL = P, cLR = Q;
                } else {  // from the top
                    const std::string P = meetCircle("wc" + n + "a", cUL, cUR, ll, cLL, "measured", "whirling square " + n + ": its side swung down");
                    lc = perp("l_wcut" + n, ll, P);
                    const std::string Q = meet("wc" + n + "b", lc, lr, "measured");
                    q = {P, Q, cUL, cUR, w};
                    rect("wsq" + n, "whirl", ll, lr, lc, lt);
                    y1 -= w, lt = lc, cUL = P, cUR = Q;
                }
            }
            if (q.cut0.empty() || q.cut1.empty()) break;
            addLine("wcut" + n, q.cut0, q.cut1, "whirl", 2, lc);
            // the square's diagonals
            addLine("wsq" + n + "_d1", q.outer0, q.cut1, "square", 1);
            addLine("wsq" + n + "_d2", q.outer1, q.cut0, "square", 1);
            rect("wrest" + n, "whirl", ll, lr, lb, lt);
            sqs.push_back(q);
        }
        // the arcs: in each square a quarter circle about one of its corners on the cut, from the outer corner beside it to
        // the other corner on the cut, chosen so each arc starts where the one before ended (one spiral, where it can be)
        auto same = [&](const std::string& a, const std::string& b) { return !a.empty() && !b.empty() && len(sub(pt[a], pt[b])) <= eps * 10; };
        auto chain = [&](int first, std::vector<int>* pick) {
            int breaks = 0;
            std::string end;
            for (size_t k = 0; k < sqs.size(); ++k) {
                const Sq& q = sqs[k];
                int c = 0;
                if (k == 0) c = first;
                else if (same(q.outer0, end)) c = 0;
                else if (same(q.outer1, end)) c = 1;
                else {
                    ++breaks;
                    c = pick && !pick->empty() ? pick->back() : 0;
                }
                if (pick) pick->push_back(c);
                end = c == 0 ? q.cut1 : q.cut0;
            }
            return breaks;
        };
        std::vector<int> choice;
        const int b0 = chain(0, nullptr), b1 = chain(1, nullptr);
        chain(b1 < b0 ? 1 : 0, &choice);
        int breaks = std::min(b0, b1);
        for (size_t k = 0; k < sqs.size(); ++k) {
            const Sq& q = sqs[k];
            const std::string n = std::to_string(k + 1);
            const std::string centre = choice[k] == 0 ? q.cut0 : q.cut1, from = choice[k] == 0 ? q.outer0 : q.outer1, to = choice[k] == 0 ? q.cut1 : q.cut0;
            const std::string k2 = circleItem("wk" + n, centre, from);
            Arc a;
            a.name = "warc" + n, a.group = "whirl", a.centre = k2, a.from = from, a.to = to;
            a.c = pt[centre], a.r = len(sub(pt[from], a.c));
            a.a0 = std::atan2(pt[from].y - a.c.y, pt[from].x - a.c.x);
            const double a1 = std::atan2(pt[to].y - a.c.y, pt[to].x - a.c.x);
            double sw = a1 - a.a0;
            while (sw > kPi) sw -= 2 * kPi;
            while (sw < -kPi) sw += 2 * kPi;
            a.sweep = sw;
            set.arcs.push_back(a);
        }
        if (i < count) set.notes.push_back("Whirling squares: " + std::to_string(i) + " squares (what is left is too small for more" + std::string(count > 12 ? ", or 12 at most" : "") + ").");
        const bool inside = E.x >= x0 - eps && E.x <= x1 + eps && E.y >= y0 - eps && E.y <= y1 + eps;
        if (!inside)
            set.notes.push_back("For this root the squares do not whirl round " + eyeName + ": what is left after " + std::to_string(sqs.size()) +
                                " squares no longer holds it (only phi whirls exactly; the eye is still the reciprocals' pole).");
        if (breaks > 0)
            set.notes.push_back("The arcs make one spiral only for phi: here " + std::to_string(breaks) + " of them do not start where the one before ended.");
        grid(4);
    }

    // ---- the crop: what lies outside cut off at the crop's edges (by meet steps on the lines)
    void crop()
    {
        const Spec& s = set.spec;
        std::string c = lower(trim(s.crop));
        double x0 = 0, y0 = 0, x1 = 1, y1 = 1;
        if (c.empty() || c == "none" || c == "no") return;
        if (c == "left") x1 = 0.5;
        else if (c == "right") x0 = 0.5;
        else if (c == "top" || c == "upper") y0 = 0.5;
        else if (c == "bottom" || c == "lower") y1 = 0.5;
        else if (c == "lower-left" || c == "lower_left" || c == "ll") x1 = y1 = 0.5;
        else if (c == "lower-right" || c == "lower_right" || c == "lr") x0 = 0.5, y1 = 0.5;
        else if (c == "upper-left" || c == "upper_left" || c == "ul") x1 = 0.5, y0 = 0.5;
        else if (c == "upper-right" || c == "upper_right" || c == "ur") x0 = y0 = 0.5;
        else {
            double v[4] = {0, 0, 1, 1};
            int k = 0;
            std::stringstream ss(c);
            for (std::string part; std::getline(ss, part, ',') && k < 4;) {
                try {
                    v[k++] = std::stod(part);
                } catch (...) {
                    set.notes.push_back("Crop: \"" + s.crop + "\" is not left, right, top, bottom, a quarter (lower-left ...) or x0,y0,x1,y1 (fractions): not cropped.");
                    return;
                }
            }
            if (k != 4 || !(v[2] > v[0]) || !(v[3] > v[1])) {
                set.notes.push_back("Crop: x0,y0,x1,y1 as fractions of the frame (x0 < x1, y0 < y1): not cropped.");
                return;
            }
            x0 = std::clamp(v[0], 0.0, 1.0), y0 = std::clamp(v[1], 0.0, 1.0), x1 = std::clamp(v[2], 0.0, 1.0), y1 = std::clamp(v[3], 0.0, 1.0);
        }
        set.cx0 = x0, set.cy0 = y0, set.cx1 = x1, set.cy1 = y1;
        const double X0 = x0 * W, X1 = x1 * W, Y0 = y0 * H, Y1 = y1 * H;
        // the crop's sides as lines (through division points of the frame's sides, so they follow W and H)
        auto frac = [](double f) {
            // a fraction written as p/q when it is one with a small q, else as a decimal
            for (int q = 1; q <= 64; ++q) {
                const double p = std::round(f * q);
                if (std::fabs(p / q - f) < 1e-12) return std::to_string(int(p)) + "/" + std::to_string(q);
            }
            return num(f);
        };
        std::map<std::string, std::string> side;  // L, R, B, T -> line item
        auto cropLine = [&](const std::string& tag, bool vertical, double f) {
            if (vertical) {
                const std::string a = hidden("crop_" + tag + "0", "divide LL LR " + frac(f), {f * W, 0});
                const std::string b = hidden("crop_" + tag + "1", "divide UL UR " + frac(f), {f * W, H});
                side[tag] = through("l_crop_" + tag, a, b);
            } else {
                const std::string a = hidden("crop_" + tag + "0", "divide LL UL " + frac(f), {0, f * H});
                const std::string b = hidden("crop_" + tag + "1", "divide LR UR " + frac(f), {W, f * H});
                side[tag] = through("l_crop_" + tag, a, b);
            }
        };
        side["L"] = "l_left", side["R"] = "l_right", side["B"] = "l_bottom", side["T"] = "l_top";
        if (x0 > 0) cropLine("L", true, x0);
        if (x1 < 1) cropLine("R", true, x1);
        if (y0 > 0) cropLine("B", false, y0);
        if (y1 < 1) cropLine("T", false, y1);
        auto inside = [&](Vec2 p) { return p.x >= X0 - eps && p.x <= X1 + eps && p.y >= Y0 - eps && p.y <= Y1 + eps; };
        // the lines clipped (Liang-Barsky), a new end where a line leaves the crop
        std::vector<Line> kept;
        for (Line l : set.lines) {
            const Vec2 d = sub(l.b, l.a);
            double t0 = 0, t1 = 1;
            std::string s0, s1;  // the crop side each new end is on
            bool out = false;
            auto clip = [&](double p, double q, const std::string& sd) {
                if (std::fabs(p) < 1e-15) {
                    if (q < -eps) out = true;
                    return;
                }
                const double t = q / p;
                if (p < 0) {
                    if (t > t0) t0 = t, s0 = sd;
                } else if (t < t1) t1 = t, s1 = sd;
            };
            clip(-d.x, l.a.x - X0, "L");
            clip(d.x, X1 - l.a.x, "R");
            clip(-d.y, l.a.y - Y0, "B");
            clip(d.y, Y1 - l.a.y, "T");
            if (out || t1 - t0 <= 1e-9) continue;
            if (t0 > 1e-9) {
                const Vec2 p = add(l.a, mul(d, t0));
                l.from = point(l.name + "_c0", "meet " + l.item + " " + side[s0], p, "measured");
                l.a = p;
            }
            if (t1 < 1 - 1e-9) {
                const Vec2 q = add(l.b, mul(d, t1 - 1));
                l.to = point(l.name + "_c1", "meet " + l.item + " " + side[s1], q, "measured");
                l.b = q;
            }
            kept.push_back(l);
        }
        set.lines = kept;
        // the crop's own edges where they are not the frame's
        auto edge = [&](const std::string& name, Vec2 a, Vec2 b, const std::string& item, const std::string& sa, const std::string& sb) {
            const std::string pa = point(name + "_a", "meet " + item + " " + side[sa], a, "measured");
            const std::string pb = point(name + "_b", "meet " + item + " " + side[sb], b, "measured");
            addLine(name, pa, pb, "crop", 2, item);
        };
        if (x0 > 0) edge("crop_left", {X0, Y0}, {X0, Y1}, side["L"], "B", "T");
        if (x1 < 1) edge("crop_right", {X1, Y0}, {X1, Y1}, side["R"], "B", "T");
        if (y0 > 0) edge("crop_bottom", {X0, Y0}, {X1, Y0}, side["B"], "L", "R");
        if (y1 < 1) edge("crop_top", {X0, Y1}, {X1, Y1}, side["T"], "L", "R");
        std::vector<Arc> arcs;
        for (const Arc& a : set.arcs)
            if (inside(pt[a.from]) && inside(pt[a.to])) arcs.push_back(a);
        if (arcs.size() < set.arcs.size()) set.notes.push_back("Crop: " + std::to_string(set.arcs.size() - arcs.size()) + " arcs leave the crop and are left out.");
        set.arcs = arcs;
        std::vector<Point> pts;
        for (const Point& p : set.points)
            if (inside(p.p)) pts.push_back(p);
        set.points = pts;
        std::vector<SubRect> rs;
        for (const SubRect& r : set.rects)
            if (r.name == "frame" || (r.x0 >= X0 - eps && r.x1 <= X1 + eps && r.y0 >= Y0 - eps && r.y1 <= Y1 + eps)) rs.push_back(r);
        set.rects = rs;
        if (x0 > 0 || x1 < 1 || y0 > 0 || y1 < 1)
            rect("crop", "crop", side["L"], side["R"], side["B"], side["T"]);
    }

    // ---- each named sub-rectangle's centre and eyes (not the grid's cells: too many)
    void derived()
    {
        for (const SubRect& r : set.rects) {
            if (r.group == "cell" || r.name == "frame") continue;
            const double w = r.x1 - r.x0, h = r.y1 - r.y0;
            const Vec2 c{(r.x0 + r.x1) / 2, (r.y0 + r.y1) / 2};
            addDerived(r.name + ".centre", c, "centre");
            // the eyes: the foot of each corner on the diagonal it is not on
            const Vec2 LL{r.x0, r.y0}, LR{r.x1, r.y0}, UR{r.x1, r.y1}, UL{r.x0, r.y1};
            auto foot = [](Vec2 p, Vec2 a, Vec2 b) {
                const Vec2 d = sub(b, a);
                return add(a, mul(d, dot(sub(p, a), d) / dot(d, d)));
            };
            const Vec2 feet[4] = {foot(UL, LL, UR), foot(LR, LL, UR), foot(LL, UL, LR), foot(UR, UL, LR)};
            for (const Vec2& f : feet) {
                const double fx = (f.x - r.x0) / w, fy = (f.y - r.y0) / h;
                if (std::fabs(fx - 0.5) < 1e-9 && std::fabs(fy - 0.5) < 1e-9) continue;  // a square's eyes are its centre
                addDerived(r.name + ".eye_" + std::string(fy > 0.5 ? "U" : "L") + (fx > 0.5 ? "R" : "L"), f, "eye");
            }
        }
    }
    void addDerived(const std::string& name, Vec2 v, const std::string& kind)
    {
        for (Point& p : set.points)
            if (len(sub(p.p, v)) <= eps) {
                if (p.name != name && std::find(p.aliases.begin(), p.aliases.end(), name) == p.aliases.end()) p.aliases.push_back(name);
                return;
            }
        Point p;
        p.name = name, p.kind = kind == "eye" ? "derived" : "derived", p.p = v;
        set.points.push_back(p);
    }

    // ---- the crossings of every two lines (not the extras), and the lines through every point
    void crossings()
    {
        const double cell = std::max(W, H) * 1e-6;
        auto keyOf = [&](Vec2 v) { return std::make_pair(static_cast<long long>(std::llround(v.x / cell)), static_cast<long long>(std::llround(v.y / cell))); };
        struct PairHash {
            size_t operator()(const std::pair<long long, long long>& k) const { return std::hash<long long>{}(k.first * 1000003LL ^ k.second); }
        };
        std::unordered_map<std::pair<long long, long long>, std::vector<size_t>, PairHash> grid;
        auto find = [&](Vec2 v) -> long {
            const auto k = keyOf(v);
            for (long long dx = -1; dx <= 1; ++dx)
                for (long long dy = -1; dy <= 1; ++dy) {
                    auto it = grid.find({k.first + dx, k.second + dy});
                    if (it == grid.end()) continue;
                    for (size_t i : it->second)
                        if (len(sub(set.points[i].p, v)) <= eps * 10) return long(i);
                }
            return -1;
        };
        auto put = [&](size_t i) { grid[keyOf(set.points[i].p)].push_back(i); };
        for (size_t i = 0; i < set.points.size(); ++i) put(i);
        std::vector<const Line*> ls;
        for (const Line& l : set.lines)
            if (!l.extra) ls.push_back(&l);
        const double X0 = set.cx0 * W, X1 = set.cx1 * W, Y0 = set.cy0 * H, Y1 = set.cy1 * H;
        for (size_t i = 0; i < ls.size(); ++i)
            for (size_t j = i + 1; j < ls.size(); ++j) {
                const Line& a = *ls[i];
                const Line& b = *ls[j];
                const Vec2 da = sub(a.b, a.a), db = sub(b.b, b.a);
                const double den = cross(da, db);
                if (std::fabs(den) <= 1e-12 * len(da) * len(db)) continue;
                const double t = cross(sub(b.a, a.a), db) / den, u = cross(sub(b.a, a.a), da) / den;
                const double ta = eps / std::max(len(da), 1e-300), tb = eps / std::max(len(db), 1e-300);
                if (t < -ta || t > 1 + ta || u < -tb || u > 1 + tb) continue;
                const Vec2 v = add(a.a, mul(da, t));
                if (v.x < X0 - eps || v.x > X1 + eps || v.y < Y0 - eps || v.y > Y1 + eps) continue;
                if (find(v) >= 0) continue;
                Point p;
                p.name = "x_" + a.name + "__" + b.name;
                p.kind = "crossing", p.p = v;
                p.step = "meet " + a.item + " " + b.item;
                set.points.push_back(p);
                put(set.points.size() - 1);
            }
        // the lines through each point
        for (Point& p : set.points) p.lines.clear();
        for (const Line* l : ls) {
            const Vec2 d = sub(l->b, l->a);
            const double L2 = dot(d, d);
            for (Point& p : set.points) {
                const double t = dot(sub(p.p, l->a), d) / L2;
                if (t < -1e-9 || t > 1 + 1e-9) continue;
                if (std::fabs(cross(d, sub(p.p, l->a))) / std::sqrt(L2) <= eps * 10) p.lines.push_back(l->name);
            }
        }
    }
};

// glob: * any run of characters
bool glob(const std::string& pat, const std::string& s)
{
    size_t p = 0, q = 0, star = std::string::npos, mark = 0;
    while (q < s.size()) {
        if (p < pat.size() && (pat[p] == s[q] || pat[p] == '?')) ++p, ++q;
        else if (p < pat.size() && pat[p] == '*') star = p++, mark = q;
        else if (star != std::string::npos) p = star + 1, q = ++mark;
        else return false;
    }
    while (p < pat.size() && pat[p] == '*') ++p;
    return p == pat.size();
}

void resolvePicks(Set& s, const std::map<std::string, std::string>& lineAlias)
{
    std::vector<std::string> out;
    auto addName = [&](const std::string& n, bool remove) {
        auto it = std::find(out.begin(), out.end(), n);
        if (remove) {
            if (it != out.end()) out.erase(it);
        } else if (it == out.end()) out.push_back(n);
    };
    std::stringstream ss(s.spec.pick);
    const double W = s.W, H = s.H, eps = 1e-9 * std::max(W, H);
    for (std::string term; std::getline(ss, term, ',');) {
        term = trim(term);
        if (term.empty()) continue;
        bool remove = false;
        if (term[0] == '-') remove = true, term = trim(term.substr(1));
        if (term[0] == '+') term = trim(term.substr(1));
        std::vector<std::string> found;
        const std::string t = lower(term);
        auto lines = [&](const std::function<bool(const Line&)>& f, bool extras = false) {
            for (const Line& l : s.lines)
                if ((extras || !l.extra) && f(l)) found.push_back(l.name);
        };
        static const std::map<std::string, std::string> groups = {{"frame", "frame"},         {"grid", "grid"},       {"diagonals", "diagonal"},
                                                                  {"reciprocals", "reciprocal"}, {"recips", "reciprocal"}, {"fans", "fan"},
                                                                  {"halves", "half"},          {"rebates", "rebate"},  {"squares", "square"},
                                                                  {"whirl", "whirl"},          {"overlap", "overlap"}};
        if (t == "all") {
            lines([](const Line&) { return true; });
            for (const Arc& a : s.arcs) found.push_back(a.name);
        } else if (auto g = groups.find(t); g != groups.end()) {
            lines([&](const Line& l) { return l.group == g->second || (g->second == "frame" && l.group == "crop"); }, g->second == "reciprocal");
            if (t == "whirl")
                for (const Arc& a : s.arcs) found.push_back(a.name);
        } else if (t == "arcs" || t == "spiral") {
            for (const Arc& a : s.arcs) found.push_back(a.name);
        } else if (t == "eyes") {
            for (const Point& p : s.points)
                if (p.kind == "eye") found.push_back(p.name);
        } else if (t == "crossings") {
            for (const Point& p : s.points)
                if (p.kind == "crossing") found.push_back(p.name);
        } else if (t == "rects") {
            for (const SubRect& r : s.rects)
                if (r.group != "cell" && r.name != "frame") found.push_back(r.name);
        } else if (t.rfind("corner:", 0) == 0) {
            std::string c = term.substr(7);
            for (char& ch : c) ch = char(std::toupper(static_cast<unsigned char>(ch)));
            lines([&](const Line& l) { return (l.from == c || l.to == c) && l.group != "frame" && l.group != "crop" && l.group != "grid"; }, true);
        } else if (t.rfind("side:", 0) == 0) {
            const std::string sd = t.substr(5);
            auto in = [&](Vec2 p) {
                if (sd == "left") return p.x <= W / 2 + eps;
                if (sd == "right") return p.x >= W / 2 - eps;
                if (sd == "bottom" || sd == "lower") return p.y <= H / 2 + eps;
                if (sd == "top" || sd == "upper") return p.y >= H / 2 - eps;
                return false;
            };
            lines([&](const Line& l) { return in(l.a) && in(l.b); });
            for (const Arc& a : s.arcs) {
                const Vec2 m{a.c.x + a.r * std::cos(a.a0 + a.sweep / 2), a.c.y + a.r * std::sin(a.a0 + a.sweep / 2)};
                if (in(m)) found.push_back(a.name);
            }
            for (const Point& p : s.points)
                if (p.kind == "eye" && in(p.p)) found.push_back(p.name);
        } else if (t.rfind("rect:", 0) == 0) {
            const std::string rn = trim(term.substr(5));
            if (const SubRect* r = s.rect(rn)) {
                found.push_back(r->name);
                for (const Point& p : s.points)
                    if (p.name.rfind(r->name + ".", 0) == 0) found.push_back(p.name);
                    else
                        for (const std::string& a : p.aliases)
                            if (a.rfind(r->name + ".", 0) == 0) {
                                found.push_back(p.name);
                                break;
                            }
            }
        } else if (term.find('&') != std::string::npos) {
            if (const Point* p = s.point(term)) found.push_back(p->name);
            else {
                // two lines that cross outside their segments, or extras: where their lines meet, if inside the frame
                const std::string a = trim(term.substr(0, term.find('&'))), b = trim(term.substr(term.find('&') + 1));
                auto ln = [&](const std::string& n) -> const Line* {
                    if (const Line* l = s.line(n)) return l;
                    if (auto it = lineAlias.find(n); it != lineAlias.end()) return s.line(it->second);
                    return nullptr;
                };
                const Line *la = ln(a), *lb = ln(b);
                if (la && lb) {
                    const auto v = meetLines({la->a, unit(sub(la->b, la->a))}, {lb->a, unit(sub(lb->b, lb->a))});
                    if (v && v->x >= -eps && v->x <= W + eps && v->y >= -eps && v->y <= H + eps) {
                        Point p;
                        p.name = "x_" + la->name + "__" + lb->name;
                        p.kind = "crossing", p.p = *v, p.step = "meet " + la->item + " " + lb->item;
                        p.lines = {la->name, lb->name};
                        s.points.push_back(p);
                        found.push_back(p.name);
                    }
                }
            }
        } else if (term.find('*') != std::string::npos || term.find('?') != std::string::npos) {
            for (const Line& l : s.lines)
                if (glob(term, l.name)) found.push_back(l.name);
            for (const Arc& a : s.arcs)
                if (glob(term, a.name)) found.push_back(a.name);
            for (const Point& p : s.points)
                if (p.kind != "crossing" && glob(term, p.name)) found.push_back(p.name);
            for (const SubRect& r : s.rects)
                if (glob(term, r.name)) found.push_back(r.name);
        } else {
            if (const Line* l = s.line(term)) found.push_back(l->name);
            else if (auto it = lineAlias.find(term); it != lineAlias.end() && s.line(it->second)) found.push_back(it->second);
            else if (const Arc* a = s.arc(term)) found.push_back(a->name);
            else if (const SubRect* r = s.rect(term)) found.push_back(r->name);
            else if (const Point* p = s.point(term)) found.push_back(p->name);
            else if (t == "eye") {
                // the eye the whirl turns round, else all four
                if (s.spec.armature == "whirling") {
                    if (const Point* p = s.point("eye_" + s.spec.eye)) found.push_back(p->name);
                } else
                    for (const Point& p : s.points)
                        if (p.kind == "eye") found.push_back(p.name);
            }
        }
        if (found.empty() && !remove) s.pickNotes.push_back("\"" + term + "\" found nothing (names are listed by Output=Json, or dn.proportions.dynamic)");
        for (const std::string& n : found) addName(n, remove);
    }
    s.picked = out;
}

}  // namespace

std::optional<Set> build(Spec spec, const std::string& graphName, std::string* why)
{
    std::string w;
    if (!resolve(spec, w)) {
        if (why) *why = w;
        return std::nullopt;
    }
    Set s;
    s.spec = spec;
    s.W = spec.width, s.H = spec.height;
    if (const auto r = findRoot(spec.root)) s.rootName = r->id == "custom" ? "custom " + r->name : r->name;
    else s.rootName = "custom " + num(std::round(spec.ratio * 10000) / 10000);
    Builder b(s);
    b.W = s.W, b.H = s.H, b.eps = 1e-9 * std::max(s.W, s.H);
    b.frame();
    const std::string a = spec.armature;
    b.reciprocals(a == "basic");
    if (a == "basic") {
        b.diagonals();
        b.grid(4);
    } else if (a == "mad") {
        b.diagonals();
        b.fans(spec.mad);
        b.grid(spec.mad);
    } else if (a == "stacked") {
        b.stacked();
    } else if (a == "rebated") {
        b.diagonals();
        b.rebated();
    } else if (a == "overlapping") {
        b.diagonals();
        b.fans(spec.increment + 1);
        b.grid(4);
    } else if (a == "overlapping_mad") {
        b.diagonals();
        b.fans(spec.increment + 1);
        b.fans(spec.mad);
        b.grid(spec.mad);
    } else if (a == "theme") {
        b.diagonals();
        b.fans(spec.n);
        b.grid(spec.n);
    } else if (a == "reciprocals") {
        b.diagonals();
        b.fans(spec.n + 1);
        b.grid(spec.n);
    } else if (a == "whirling") {
        b.diagonals();
        b.whirling(spec.n);
    } else if (a == "side_by_side") {
        b.sideBySide();
    }
    // the grid's cells (named column, row from the lower left)
    {
        std::vector<std::pair<double, std::string>> vx = {{0, "l_left"}, {s.W, "l_right"}}, hy = {{0, "l_bottom"}, {s.H, "l_top"}};
        for (const Line& l : s.lines) {
            if (l.group != "grid") continue;
            if (std::fabs(l.a.x - l.b.x) <= b.eps) vx.push_back({l.a.x, l.item});
            else if (std::fabs(l.a.y - l.b.y) <= b.eps) hy.push_back({l.a.y, l.item});
        }
        std::sort(vx.begin(), vx.end()), std::sort(hy.begin(), hy.end());
        if (vx.size() > 2 && hy.size() > 2 && (vx.size() - 1) * (hy.size() - 1) <= 400)
            for (size_t i = 0; i + 1 < vx.size(); ++i)
                for (size_t j = 0; j + 1 < hy.size(); ++j) {
                    b.rect("cell_" + std::to_string(i + 1) + "_" + std::to_string(j + 1), "cell", vx[i].second, vx[i + 1].second, hy[j].second, hy[j + 1].second);
                }
    }
    b.crop();
    b.derived();
    b.crossings();
    s.lineAliases = b.lineAlias;
    resolvePicks(s, b.lineAlias);

    // ---- the graph: the steps made, the picked points and rectangles' steps, the products
    std::ostringstream prods;
    std::set<std::string> pnames;
    auto pname = [&](const std::string& base) {
        std::string n;
        for (char c : base) n += (std::isalnum(static_cast<unsigned char>(c)) || c == '_') ? c : '_';
        if (n.size() > 38) n = n.substr(0, 31) + "_" + std::to_string(std::hash<std::string>{}(base) % 100000);
        static const std::set<std::string> reserved = {"small", "large", "left", "right", "up", "down", "pi", "from", "to", "array", "mirror", "offsets",
                                                       "ccw", "cw", "short", "long", "nocentre"};
        std::string q = n;
        for (int k = 2; pnames.count(q) || reserved.count(q); ++k) q = n + "_" + std::to_string(k);
        pnames.insert(q);
        return q;
    };
    const bool anyPicked = !s.picked.empty();
    for (const Line& l : s.lines) {
        const bool picked = s.isPicked(l.name);
        const bool frame = l.group == "frame" || l.group == "crop";
        if (!picked && !frame && (l.extra || spec.show == "picked")) continue;
        const std::string n = pname(l.name);
        prods << n << ": segment " << l.from << " " << l.to << "\n";
        s.role[n] = picked ? "picked" : frame ? "frame" : l.group == "grid" ? "grid" : anyPicked ? "faint" : "line";
    }
    for (const Arc& a : s.arcs) {
        const bool picked = s.isPicked(a.name);
        if (!picked && spec.show == "picked") continue;
        const std::string n = pname(a.name);
        prods << n << ": arc " << a.centre << " from " << a.from << " to " << a.to << " short\n";
        s.role[n] = picked ? "picked" : anyPicked ? "faint" : "line";
    }
    // a picked point: its step (a crossing's meet, a rectangle's centre or eye) and a small ring round it
    bool markSize = false;
    auto ensureMark = [&] {
        if (markSize) return;
        markSize = true;
        b.emit("mk", "expr sqrt(W*W+H*H)*0.006", "the rings' size round the picked points");
    };
    auto rectCorners = [&](const SubRect& r) {
        std::vector<std::string> c;
        const std::string base = r.name;
        const std::pair<std::string, std::string> sides[4] = {{r.left, r.bottom}, {r.right, r.bottom}, {r.right, r.top}, {r.left, r.top}};
        const Vec2 vs[4] = {{r.x0, r.y0}, {r.x1, r.y0}, {r.x1, r.y1}, {r.x0, r.y1}};
        for (int k = 0; k < 4; ++k) {
            std::string e = b.existingPoint(vs[k]);
            if (e.empty()) {
                e = b.fresh(base + "_c" + std::to_string(k));
                b.emit(e, "meet " + sides[k].first + " " + sides[k].second);
                b.pt[e] = vs[k];
            }
            c.push_back(e);
        }
        return c;
    };
    std::map<std::string, std::vector<std::string>> corners;
    auto cornersOf = [&](const SubRect& r) -> const std::vector<std::string>& {
        auto it = corners.find(r.name);
        if (it == corners.end()) it = corners.emplace(r.name, rectCorners(r)).first;
        return it->second;
    };
    for (const std::string& name : s.picked) {
        Point* p = nullptr;
        for (Point& q : s.points)
            if (q.name == name) p = &q;
        if (!p) continue;
        if (p->graph.empty()) {
            const std::string g = b.fresh(p->name);
            std::string step = p->step;
            if (step.empty() && p->kind == "derived") {
                // a sub-rectangle's centre or eye
                const std::string rn = p->name.substr(0, p->name.find('.'));
                const std::string what = p->name.substr(p->name.find('.') + 1);
                const SubRect* r = s.rect(rn);
                if (!r) continue;
                const auto& c = cornersOf(*r);
                if (what == "centre") step = "mid " + c[0] + " " + c[2];
                else {
                    const std::string d1 = b.fresh(rn + "_d1"), d2 = b.fresh(rn + "_d2");
                    if (!b.ln.count(d1)) b.emit(d1, "line " + c[0] + " " + c[2]), b.ln[d1] = {b.pt[c[0]], unit(sub(b.pt[c[2]], b.pt[c[0]]))};
                    if (!b.ln.count(d2)) b.emit(d2, "line " + c[3] + " " + c[1]), b.ln[d2] = {b.pt[c[3]], unit(sub(b.pt[c[1]], b.pt[c[3]]))};
                    // which corner's perpendicular gives this eye: try the four
                    struct K {
                        int corner;
                        const std::string* diag;
                    };
                    const K ks[4] = {{3, &d1}, {1, &d1}, {0, &d2}, {2, &d2}};
                    for (const K& k : ks) {
                        const LineV& dl = b.ln[*k.diag];
                        const Vec2 cp = b.pt[c[size_t(k.corner)]];
                        const LineV pl{cp, Vec2{-dl.d.y, dl.d.x}};
                        const auto f = meetLines(pl, dl);
                        if (f && len(sub(*f, p->p)) <= b.eps * 10) {
                            const std::string lp = b.fresh(rn + "_p" + std::to_string(k.corner));
                            b.emit(lp, "perp " + *k.diag + " " + c[size_t(k.corner)]);
                            b.ln[lp] = pl;
                            step = "meet " + lp + " " + *k.diag;
                            break;
                        }
                    }
                }
            }
            if (step.empty()) continue;
            b.emit(g, step, p->name);
            b.pt[g] = p->p;
            p->graph = g;
            p->step = step;
        }
        ensureMark();
        const std::string k = b.fresh("k_" + p->graph);
        b.emit(k, "circle " + p->graph + " mk");
        const std::string n = pname("pt_" + p->graph);
        prods << n << ": circle " << k << "\n";
        s.role[n] = "mark";
    }
    for (const std::string& name : s.picked) {
        const SubRect* r = s.rect(name);
        if (!r) continue;
        const auto& c = cornersOf(*r);
        for (int k = 0; k < 4; ++k) {
            const std::string n = pname(r->name + "_o" + std::to_string(k + 1));
            prods << n << ": segment " << c[size_t(k)] << " " << c[size_t((k + 1) % 4)] << "\n";
            s.role[n] = "picked";
        }
    }
    std::string text = b.items.str() + prods.str();
    std::string gw;
    auto g = tracery::fromText(text, graphName, &gw);
    if (!g) {
        if (why) *why = "the armature's steps did not read: " + gw;
        return std::nullopt;
    }
    s.graph = *g;
    return s;
}

// ---------------------------------------------------------------- JSON

std::string whereWords(const Set& s, const Vec2& p)
{
    const double u = p.x / s.W, v = p.y / s.H;
    std::string a = std::fabs(u - 0.5) < 0.02 ? "on the middle upright" : u < 0.5 ? "left of centre" : "right of centre";
    std::string b = std::fabs(v - 0.5) < 0.02 ? "on the middle level" : v < 0.5 ? "below it" : "above it";
    if (std::fabs(u - 0.5) < 0.02 && std::fabs(v - 0.5) < 0.02) return "at the centre";
    char buf[64];
    std::snprintf(buf, sizeof buf, " (%.2f across, %.2f up)", u, v);
    return a + ", " + b + buf;
}

json::Value setJson(const Set& s, bool all)
{
    using J = json::Value;
    auto pt = [](Vec2 v) {
        J a = J::array();
        a.push(J::number(v.x)), a.push(J::number(v.y));
        return a;
    };
    J o = J::object();
    o.set("root", J::string(s.spec.root));
    o.set("root_name", J::string(s.rootName));
    o.set("ratio", J::number(s.spec.ratio));
    o.set("armature", J::string(s.spec.armature));
    if (const ArmatureInfo* a = findArmature(s.spec.armature)) o.set("armature_name", J::string(a->name));
    o.set("width", J::number(s.W));
    o.set("height", J::number(s.H));
    o.set("portrait", J::boolean(s.spec.portrait));
    J params = J::object();
    params.set("increment", J::number(s.spec.increment)), params.set("mad", J::number(s.spec.mad)), params.set("n", J::number(s.spec.n));
    params.set("eye", J::string(s.spec.eye));
    o.set("params", params);
    J lines = J::array();
    for (const Line& l : s.lines) {
        J x = J::object();
        x.set("name", J::string(l.name)), x.set("group", J::string(l.group)), x.set("from", J::string(l.from)), x.set("to", J::string(l.to));
        x.set("a", pt(l.a)), x.set("b", pt(l.b));
        if (l.extra) x.set("extra", J::boolean(true));
        lines.push(x);
    }
    o.set("lines", lines);
    J arcs = J::array();
    for (const Arc& a : s.arcs) {
        J x = J::object();
        x.set("name", J::string(a.name)), x.set("from", J::string(a.from)), x.set("to", J::string(a.to));
        x.set("centre", pt(a.c)), x.set("radius", J::number(a.r));
        arcs.push(x);
    }
    o.set("arcs", arcs);
    J pts = J::array();
    int crossings = 0, listed = 0;
    for (const Point& p : s.points) {
        if (p.kind == "crossing") {
            ++crossings;
            if (!all && listed >= 200 && !s.isPicked(p.name)) continue;
            ++listed;
        }
        J x = J::object();
        x.set("name", J::string(p.name)), x.set("kind", J::string(p.kind));
        x.set("x", J::number(p.p.x)), x.set("y", J::number(p.p.y));
        x.set("u", J::number(p.p.x / s.W)), x.set("v", J::number(p.p.y / s.H));
        J ls = J::array();
        for (const std::string& n : p.lines) ls.push(J::string(n));
        x.set("lines", ls);
        if (!p.aliases.empty()) {
            J al = J::array();
            for (const std::string& n : p.aliases) al.push(J::string(n));
            x.set("aliases", al);
        }
        if (p.kind == "eye" || p.kind == "centre" || s.isPicked(p.name)) x.set("where", J::string(whereWords(s, p.p)));
        pts.push(x);
    }
    o.set("points", pts);
    J rects = J::array();
    for (const SubRect& r : s.rects) {
        J x = J::object();
        x.set("name", J::string(r.name)), x.set("group", J::string(r.group));
        x.set("x0", J::number(r.x0)), x.set("y0", J::number(r.y0)), x.set("x1", J::number(r.x1)), x.set("y1", J::number(r.y1));
        const double w = r.x1 - r.x0, h = r.y1 - r.y0;
        x.set("ratio", J::number(std::max(w, h) / std::min(w, h)));
        rects.push(x);
    }
    o.set("rects", rects);
    J pk = J::array();
    for (const std::string& n : s.picked) pk.push(J::string(n));
    o.set("picked", pk);
    J pn = J::array();
    for (const std::string& n : s.pickNotes) pn.push(J::string(n));
    if (!s.pickNotes.empty()) o.set("pick_notes", pn);
    J notes = J::array();
    for (const std::string& n : s.notes) notes.push(J::string(n));
    o.set("notes", notes);
    J counts = J::object();
    counts.set("lines", J::number(double(s.lines.size()))), counts.set("arcs", J::number(double(s.arcs.size())));
    counts.set("points", J::number(double(s.points.size()))), counts.set("crossings", J::number(crossings));
    counts.set("rects", J::number(double(s.rects.size()))), counts.set("picked", J::number(double(s.picked.size())));
    o.set("counts", counts);
    return o;
}

}  // namespace dn::proportion::dynamic
