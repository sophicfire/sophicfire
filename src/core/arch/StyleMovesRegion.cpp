// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 74C2: the facade region the facade moves share (StyleMovesRegion.h).
#include "core/arch/StyleMovesRegion.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <sstream>

namespace dn::arch::moves::impl {

namespace {

std::string lowerOf(std::string s)
{
    for (char& c : s)
        if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
    return s;
}

std::vector<std::string> tokensOf(std::string s)
{
    for (char& c : s)
        if (c == ',' || c == ';' || c == '/' || c == '-' || c == '|') c = ' ';
    std::istringstream is(s);
    std::vector<std::string> out;
    for (std::string t; is >> t;) out.push_back(lowerOf(t));
    return out;
}

// A share pair [a, b] (0..1, a < b).
bool sharePair(const Json* v, const char* name, double& a, double& b, std::string& why)
{
    if (!v) return true;
    if (!v->isArray() || v->items.size() != 2 || !v->items[0].isNumber() || !v->items[1].isNumber())
        return why = std::string("region.") + name + ": [from, to] as shares of the facade (0 to 1)", false;
    a = std::clamp(v->items[0].n, 0.0, 1.0), b = std::clamp(v->items[1].n, 0.0, 1.0);
    if (b - a < 1e-6) return why = std::string("region.") + name + ": [from, to] with from before to (not [" + num(v->items[0].n) + ", " + num(v->items[1].n) + "])", false;
    return true;
}

// The building's bay when the move gives no widths: the style's bay width, else by the upper storeys' use.
double defaultBay(const Work& w)
{
    if (w.rules.bayWidth > 0) return std::max(w.rules.bayWidth, 1.2) * w.m;
    const int n = w.base ? int(w.base->storeys.size()) : 0;
    const std::string f = functionOf(w, n > 0 ? n - 1 : 0);
    return (f == "office" || f == "public" ? 8.4 : f == "retail" ? 7.2 : 3.6) * w.m;
}

}  // namespace

bool readRegion(const Json& mv, const Work& w, FacadeRegion& r, std::string& why)
{
    r = FacadeRegion{};
    r.bay = defaultBay(w);
    const Json* reg = mv.get("region");
    if (reg && !reg->isObject()) return why = "region: {x: [from, to], y: [from, to], on, bays, widths} (shares of the facade, 0 to 1)", false;
    // keys read from the region, else from the move itself
    auto key = [&](const char* k) -> const Json* {
        if (reg)
            if (const Json* v = reg->get(k)) return v;
        return mv.get(k);
    };
    if (reg) {
        r.given = true;
        if (!sharePair(reg->get("x"), "x", r.x0, r.x1, why) || !sharePair(reg->get("y"), "y", r.y0, r.y1, why)) return false;
        if (const Json* o = reg->get("on")) {
            if (!o->isString()) return why = "region.on: the facades (all, N S E W ..., long, short, front, back, ends, sides, court, street)", false;
            r.on = lowerOf(o->s);
        }
    }
    // undulating_wall's span: the stretch of the facade the wave takes (region.x's shares)
    if (const Json* sp = mv.get("span"); sp && !(reg && reg->get("x"))) {
        if (!sharePair(sp, "x", r.x0, r.x1, why)) return why = "span: [from, to] as shares of the facade (0 to 1)", false;
        r.given = true;
    }
    if (const Json* b = key("bays")) {
        r.given = true;
        if (b->isString()) {
            const std::vector<std::string> t = tokensOf(b->s);
            if (t.empty()) return why = "bays: every, alternate, a pattern \"A B A B\" or a list of bay numbers [1, 3]", false;
            if (t.size() == 1 && (t[0] == "every" || t[0] == "all")) r.bays = "every";
            else if (t.size() == 1 && t[0] == "alternate") r.bays = "alternate";
            else {
                for (const std::string& x : t)
                    if (x.size() != 1 || x[0] < 'a' || x[0] > 'z')
                        return why = "bays: every, alternate or a pattern of letters \"A B A B\" (not \"" + b->s + "\")", false;
                r.bays = "pattern";
                for (const std::string& x : t) r.mark += x;  // the pattern, one letter a bay
            }
        } else if (b->isArray()) {
            for (const Json& x : b->items) {
                if (!x.isNumber() || std::fabs(x.n - std::round(x.n)) > 1e-9 || std::lround(x.n) == 0)
                    return why = "bays: a list of bay numbers from 1 (negative from the far end), not 0 or fractions", false;
                r.list.push_back(int(std::lround(x.n)));
            }
            if (r.list.empty()) return why = "bays: a list of bay numbers from 1", false;
            r.bays = "list";
        } else {
            return why = "bays: every, alternate, a pattern \"A B A B\" or a list of bay numbers [1, 3]", false;
        }
    }
    if (const Json* wd = key("widths")) {
        std::vector<double> ws;
        if (wd->isNumber()) ws.push_back(wd->n);
        else if (wd->isArray())
            for (const Json& x : wd->items) {
                if (!x.isNumber()) return why = "widths: a bay width in metres or a list of them [6, 3]", false;
                ws.push_back(x.n);
            }
        else return why = "widths: a bay width in metres or a list of them [6, 3]", false;
        for (double x : ws) {
            if (x < 0.6 || x > 30) return why = "widths: each bay 0.6 to 30 m (not " + num(x) + ")", false;
            r.widths.push_back(x * w.m);
        }
        if (r.widths.empty()) return why = "widths: a bay width in metres or a list of them [6, 3]", false;
        if (r.bays.empty()) r.bays = "every", r.given = true;
    }
    // the pattern's letter treated: `mark`, else the pattern's first
    if (r.bays == "pattern") {
        std::string pattern = r.mark, mk;
        if (const Json* k = key("mark"); k && k->isString() && !k->s.empty()) mk = lowerOf(k->s).substr(0, 1);
        if (mk.empty()) mk = pattern.substr(0, 1);
        if (pattern.find(mk[0]) == std::string::npos) return why = "mark: \"" + mk + "\" is not in the bays' pattern", false;
        r.mark = pattern + ":" + mk;  // "abb:a"
    }
    return true;
}

std::vector<std::pair<double, double>> baysOf(const FacadeRegion& r, double L, double m)
{
    std::vector<std::pair<double, double>> out;
    if (L <= 0) return out;
    const std::vector<double> ws = r.widths.empty() ? std::vector<double>{r.bay > 0 ? r.bay : 3.6 * m} : r.widths;
    if (ws.size() == 1) {
        const int n = std::max(1, roundCount(L / ws[0]));
        for (int i = 0; i < n; ++i) out.push_back({L * i / n, L * (i + 1) / n});
        return out;
    }
    // several widths cycled: as many bays as come nearest to L, stretched to fit it
    std::vector<double> chosen;
    double sum = 0;
    for (size_t i = 0; chosen.size() < 400; ++i) {
        const double next = ws[i % ws.size()];
        if (!chosen.empty() && std::fabs(sum + next - L) >= std::fabs(sum - L)) break;
        chosen.push_back(next), sum += next;
    }
    double at = 0;
    for (double x : chosen) {
        const double e = at + x * L / sum;
        out.push_back({at, e});
        at = e;
    }
    out.back().second = L;
    return out;
}

std::vector<FacadeRect> rectsOn(const FacadeRegion& r, const Facade& f, double zLo, double zHi, double m)
{
    std::vector<FacadeRect> out;
    const double L = f.length;
    const double a = r.x0 * L, b = r.x1 * L, z0 = zLo + r.y0 * (zHi - zLo), z1 = zLo + r.y1 * (zHi - zLo);
    const double least = 0.05 * m;
    if (z1 - z0 < least) return out;
    if (r.bays.empty()) {
        if (b - a >= least) out.push_back({a, b, z0, z1, 0});
        return out;
    }
    const auto bs = baysOf(r, L, m);
    const int n = int(bs.size());
    std::string pattern, mk;
    if (r.bays == "pattern") pattern = r.mark.substr(0, r.mark.find(':')), mk = r.mark.substr(r.mark.find(':') + 1);
    for (int i = 0; i < n; ++i) {
        bool on = false;
        if (r.bays == "every") on = true;
        else if (r.bays == "alternate") on = i % 2 == 0;
        else if (r.bays == "pattern") on = !pattern.empty() && pattern[size_t(i) % pattern.size()] == mk[0];
        else if (r.bays == "list")
            for (int k : r.list) on = on || (k > 0 ? k - 1 == i : n + k == i);
        if (!on) continue;
        const double s0 = std::max(a, bs[size_t(i)].first), s1 = std::min(b, bs[size_t(i)].second);
        if (s1 - s0 >= least) out.push_back({s0, s1, z0, z1, i + 1});
    }
    return out;
}

Facade subFacade(const Facade& f, double s0, double s1)
{
    Facade g = f;
    const double eps = 1e-9 * std::max(1.0, f.length);
    s0 = std::clamp(s0, 0.0, f.length), s1 = std::clamp(s1, s0, f.length);
    g.a = Pt(f.a.x + f.x.x * s0, f.a.y + f.x.y * s0);
    g.b = Pt(f.a.x + f.x.x * s1, f.a.y + f.x.y * s1);
    g.length = s1 - s0;
    g.convexStart = f.convexStart && s0 <= eps;
    g.convexEnd = f.convexEnd && s1 >= f.length - eps;
    return g;
}

std::string regionText(const FacadeRegion& r)
{
    if (!r.given) return {};
    std::string s;
    auto pair = [](double a, double b) { return num(std::round(a * 100) / 100) + "-" + num(std::round(b * 100) / 100); };
    if (r.x0 > 0 || r.x1 < 1) s += "x " + pair(r.x0, r.x1);
    if (r.y0 > 0 || r.y1 < 1) s += std::string(s.empty() ? "" : ", ") + "y " + pair(r.y0, r.y1);
    if (r.bays == "every") s += std::string(s.empty() ? "" : ", ") + "every bay";
    else if (r.bays == "alternate") s += std::string(s.empty() ? "" : ", ") + "alternate bays";
    else if (r.bays == "pattern") {
        const std::string p = r.mark.substr(0, r.mark.find(':')), mk = r.mark.substr(r.mark.find(':') + 1);
        std::string up;
        for (char c : p) up += std::string(up.empty() ? "" : " ") + char(c - 'a' + 'A');
        s += std::string(s.empty() ? "" : ", ") + "bays " + up + " (the " + char(mk[0] - 'a' + 'A') + "s)";
    } else if (r.bays == "list") {
        std::string l;
        for (int k : r.list) l += (l.empty() ? "" : " ") + std::to_string(k);
        s += std::string(s.empty() ? "" : ", ") + "bays " + l;
    }
    if (!r.on.empty()) s += std::string(s.empty() ? "" : ", ") + "on " + r.on;
    return s.empty() ? "the whole facade" : s;
}

bool takesRegion(const std::string& op)
{
    static const char* const ops[] = {"light_slits", "deep_openings",   "long_window", "scattered_openings", "undulating_wall", "stick_lattice", "louvres",
                                      "perforated_panels", "double_skin", "brick_bond", "tile_wall", "vertical_ribs", "layered_courses"};
    for (const char* o : ops)
        if (op == o) return true;
    return false;
}

}  // namespace dn::arch::moves::impl
