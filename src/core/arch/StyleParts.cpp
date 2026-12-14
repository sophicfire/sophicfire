// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 49B: the style component library (StyleParts.h): shared helpers, the dispatch, and the classical family.
// Proportions are the usual textbook ones for the orders (column heights of 7 to 10 lower diameters, an entablature a
// quarter of the column, the upper diameter five sixths of the lower), written as our own rules; no measured building.
#include "core/arch/StyleParts.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <cstdio>
#include <cstdlib>
#include <mutex>

#include "core/TraceryArches.h"
#include "core/TraceryMouldings.h"
#include "core/arch/StylePartsImpl.h"

namespace dn::arch::parts {

using kit::Ring2;

namespace impl {

double num(const Values& a, const char* k, double def) { return a.num.count(k) ? a.num.at(k) : def; }
int whole(const Values& a, const char* k, int def) { return a.num.count(k) ? int(std::lround(a.num.at(k))) : def; }
std::string word(const Values& a, const char* k, const std::string& def)
{
    auto it = a.text.find(k);
    if (it == a.text.end() || it->second.empty()) return def;
    std::string s = it->second;
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}
bool yes(const Values& a, const char* k, bool def) { return a.num.count(k) ? a.num.at(k) != 0 : def; }

void elev(Kit& k, const std::vector<V2>& xz, double y0, double y1, const std::vector<std::vector<V2>>& holes)
{
    if (std::abs(y1 - y0) <= 0) return;
    k.extrude(ON_3dPoint(0, y0, 0), ON_3dVector(1, 0, 0), ON_3dVector(0, 0, 1), xz, holes, ON_3dVector(0, y1 - y0, 0));
}

void plan(Kit& k, const std::vector<V2>& xy, double z0, double z1, const std::vector<std::vector<V2>>& holes)
{
    if (std::abs(z1 - z0) <= 0) return;
    k.extrude(ON_3dPoint(0, 0, z0), ON_3dVector(1, 0, 0), ON_3dVector(0, 1, 0), xy, holes, ON_3dVector(0, 0, z1 - z0));
}

void side(Kit& k, const std::vector<V2>& yz, double x0, double x1)
{
    if (std::abs(x1 - x0) <= 0) return;
    k.extrude(ON_3dPoint(x0, 0, 0), ON_3dVector(0, 1, 0), ON_3dVector(0, 0, 1), yz, {}, ON_3dVector(x1 - x0, 0, 0));
}

void boxC(Kit& k, double cx, double cy, double z0, double w, double d, double h)
{
    k.box(ON_3dPoint(cx - w / 2, cy - d / 2, z0), ON_3dPoint(cx + w / 2, cy + d / 2, z0 + h));
}

void frameElev(Kit& k, double x0, double z0, double x1, double z1, double bar, double y0, double y1)
{
    if (x1 - x0 <= 2 * bar || z1 - z0 <= 2 * bar) {
        elev(k, kit::rect(x0, z0, x1, z1), y0, y1);
        return;
    }
    elev(k, kit::rect(x0, z0, x1, z1), y0, y1, {kit::rect(x0 + bar, z0 + bar, x1 - bar, z1 - bar)});
}

void gridElev(Kit& k, double x0, double z0, double x1, double z1, int nx, int nz, double bar, double y0, double y1)
{
    for (int i = 1; i <= nx; ++i) {
        const double x = x0 + (x1 - x0) * i / (nx + 1);
        elev(k, kit::rect(x - bar / 2, z0, x + bar / 2, z1), y0, y1);
    }
    for (int j = 1; j <= nz; ++j) {
        const double z = z0 + (z1 - z0) * j / (nz + 1);
        // level bars stop at the uprights (no two solids through each other where it shows): run them whole, thinner
        elev(k, kit::rect(x0, z - bar / 2, x1, z + bar / 2), y0 + (y1 - y0) * 0.1, y1 - (y1 - y0) * 0.1);
    }
}

void pane(Kit& k, const std::vector<V2>& xz, double y, double t) { elev(k, xz, y - t / 2, y + t / 2); }

std::vector<V2> strip(const std::vector<V2>& line, double w)
{
    std::vector<V2> l, r;
    const size_t n = line.size();
    if (n < 2) return {};
    for (size_t i = 0; i < n; ++i) {
        const V2& a = line[i > 0 ? i - 1 : 0];
        const V2& b = line[i + 1 < n ? i + 1 : n - 1];
        double dx = b.x - a.x, dy = b.y - a.y;
        const double len = std::hypot(dx, dy);
        if (!(len > 0)) dx = 1, dy = 0;
        else dx /= len, dy /= len;
        l.push_back({line[i].x - dy * w / 2, line[i].y + dx * w / 2});
        r.push_back({line[i].x + dy * w / 2, line[i].y - dx * w / 2});
    }
    std::reverse(r.begin(), r.end());
    l.insert(l.end(), r.begin(), r.end());
    return l;
}

std::vector<V2> grow(const std::vector<V2>& ring0, double d)
{
    std::vector<V2> ring = ring0;
    if (kit::area(ring) < 0) std::reverse(ring.begin(), ring.end());
    const size_t n = ring.size();
    std::vector<V2> out;
    for (size_t i = 0; i < n; ++i) {
        const V2& p = ring[(i + n - 1) % n];
        const V2& q = ring[i];
        const V2& r = ring[(i + 1) % n];
        auto nrm = [](V2 a, V2 b) {
            const double dx = b.x - a.x, dy = b.y - a.y, l = std::hypot(dx, dy);
            return l > 0 ? V2{dy / l, -dx / l} : V2{0, 0};
        };
        const V2 n1 = nrm(p, q), n2 = nrm(q, r);
        const double c = 1 + n1.x * n2.x + n1.y * n2.y;
        const V2 m = c > 0.05 ? V2{(n1.x + n2.x) / c, (n1.y + n2.y) / c} : n2;
        out.push_back({q.x + m.x * d, q.y + m.y * d});
    }
    return out;
}

const std::vector<V2>& voluteSpiral(bool left)
{
    static std::once_flag once;
    static std::vector<V2> right, mirrored;
    std::call_once(once, [] {
        tracery::VoluteSpec s;
        s.turns = 3, s.ratio = 0.62, s.radius = 8, s.eye = 0.9;
        std::string why;
        auto g = tracery::voluteGraph(s, "volute", &why);
        std::vector<V2> pts;
        if (g) {
            const tracery::Evaluation e = tracery::evaluate(*g);
            for (int i = 0; i < 4 * s.turns; ++i) {
                const tracery::ProductResult* pr = e.product("v" + std::to_string(i));
                if (!pr) continue;
                for (const tracery::ProductCurve& c : pr->curves) {
                    if (!c.isArc) continue;
                    const int n = std::max(3, int(std::ceil(std::abs(c.sweep) / (ON_PI / 8))));
                    for (int j = 0; j <= n; ++j) {
                        if (!pts.empty() && j == 0) continue;
                        const double t = c.a0 + c.sweep * j / n;
                        pts.push_back({c.c.x + c.r * std::cos(t), c.c.y + c.r * std::sin(t)});
                    }
                }
            }
        }
        if (pts.size() < 4) pts = kit::arcPoints({0, 0}, 1, ON_PI / 2, -2 * ON_PI * 2.5, 60);  // never: a plain spiral
        double rmax = 0;
        for (const V2& p : pts) rmax = std::max(rmax, std::hypot(p.x, p.y));
        for (V2& p : pts) p.x /= rmax, p.y /= rmax;
        right = pts;
        mirrored = pts;
        for (V2& p : mirrored) p.x = -p.x;
    });
    return left ? mirrored : right;
}

void volute(Kit& k, const ON_3dPoint& c, const ON_3dVector& n0, const ON_3dVector& up0, double R, double t, bool left, bool full)
{
    ON_3dVector n = n0, up = up0;
    n.Unitize();
    up = up - n * (up * n);
    up.Unitize();
    const ON_3dVector u = ON_CrossProduct(up, n);  // across the face, to the right seen from the front
    // The disc: from c back by t (the face at c).
    k.latheAxis(c - n * t, n, up, {{R * 1.02, 0}, {R * 1.02, t}}, full ? 24 : 10);
    if (!full) return;
    // The spiral raised on it: a strip narrowing towards the eye.
    const std::vector<V2>& sp = voluteSpiral(left);
    std::vector<V2> line;
    for (const V2& p : sp) line.push_back({p.x * R, p.y * R});
    std::vector<V2> l, r;
    const size_t m = line.size();
    for (size_t i = 0; i < m; ++i) {
        const V2& a = line[i > 0 ? i - 1 : 0];
        const V2& b = line[i + 1 < m ? i + 1 : m - 1];
        double dx = b.x - a.x, dy = b.y - a.y;
        const double len = std::hypot(dx, dy);
        dx /= len > 0 ? len : 1, dy /= len > 0 ? len : 1;
        const double w = std::max(0.02 * R, 0.13 * std::hypot(line[i].x, line[i].y));
        l.push_back({line[i].x - dy * w / 2, line[i].y + dx * w / 2});
        r.push_back({line[i].x + dy * w / 2, line[i].y - dx * w / 2});
    }
    std::reverse(r.begin(), r.end());
    l.insert(l.end(), r.begin(), r.end());
    k.extrude(c, u, up, l, {}, n * (0.35 * t));
    // The eye.
    k.latheAxis(c, n, up, {{0.12 * R, 0}, {0.12 * R, 0.5 * t}, {0.06 * R, 0.8 * t}}, 10);
}

void leaf(Kit& k, const ON_3dPoint& base, const ON_3dVector& out0, double h, double w, double curl, bool full)
{
    ON_3dVector out = out0;
    out.z = 0;
    out.Unitize();
    const ON_3dVector up(0, 0, 1), tang = ON_CrossProduct(up, out);
    const int levels = full ? 5 : 3;
    std::vector<double> zs;
    std::vector<Ring2> rings;
    for (int i = 0; i < levels; ++i) {
        const double s = double(i) / levels;
        const double width = w * (0.45 + 0.55 * std::sin(ON_PI * (0.25 + 0.6 * s)));
        const double off = curl * s * s * s;
        const double th = 0.12 * w;
        // A shallow lens round the midrib, its back against the bell.
        const std::vector<V2> lens = {{-width / 2, 0}, {-width / 4, th}, {width / 4, th}, {width / 2, 0}, {width / 4, -0.3 * th}, {-width / 4, -0.3 * th}};
        Ring2 ring;
        for (const V2& q : lens) {
            const ON_3dVector d = tang * q.x + out * (q.y + off);
            ring.push_back({d.x, d.y});
        }
        zs.push_back(h * s), rings.push_back(ring);
    }
    // The tip: out and a little down.
    const ON_3dVector tip = out * (curl * 1.35 + 0.1 * w);
    zs.push_back(h * 0.94), rings.push_back({{tip.x, tip.y}});
    k.stack(base, up, ON_3dVector(1, 0, 0), zs, rings);
}

}  // namespace impl

using namespace impl;

// ---------------------------------------------------------------- the library's builders

const std::vector<std::string>& builders()
{
    static const std::vector<std::string> b = {
        // classical
        "style.order", "style.entablature", "style.pediment", "style.balustrade", "style.arcade", "style.window_surround", "style.quoins",
        "style.cornice",
        // chinese
        "style.platform", "style.bracket_set", "style.eave_column", "style.beam", "style.queti", "style.lattice_door", "style.gable_wall",
        "style.flying_corner", "style.tile_roof", "style.hanging_gate", "style.leak_window", "style.brick_stone",
        // medieval
        "style.pointed_window", "style.buttress", "style.flying_buttress", "style.rose_window", "style.pinnacle",
        // modern
        "style.post", "style.sun_breaker", "style.board_concrete", "style.skylight", "style.cantilever", "style.space_truss",
        "style.double_skin", "style.perforated", "style.battens", "style.green_balcony", "style.membrane",
        // japanese
        "style.engawa", "style.deep_eave", "style.shoji", "style.degoshi", "style.earth_wall",
        // islamic
        "style.dome", "style.iwan", "style.mashrabiya",
        // decorative
        "style.ironwork", "style.deco_fins", "style.deco_spire", "style.secession_grid"};
    return b;
}

bool isStyleBuilder(const std::string& b) { return std::find(builders().begin(), builders().end(), b) != builders().end(); }

std::string familyOf(const std::string& b)
{
    static const std::map<std::string, std::string> f = {
        {"style.order", "classical"},          {"style.entablature", "classical"},   {"style.pediment", "classical"},
        {"style.balustrade", "classical"},     {"style.arcade", "classical"},        {"style.window_surround", "classical"},
        {"style.quoins", "classical"},         {"style.cornice", "classical"},       {"style.platform", "chinese"},
        {"style.bracket_set", "chinese"},      {"style.eave_column", "chinese"},     {"style.beam", "chinese"},
        {"style.queti", "chinese"},            {"style.lattice_door", "chinese"},    {"style.gable_wall", "chinese"},
        {"style.flying_corner", "chinese"},    {"style.tile_roof", "chinese"},       {"style.hanging_gate", "chinese"},
        {"style.leak_window", "chinese"},      {"style.brick_stone", "chinese"},     {"style.pointed_window", "medieval"},
        {"style.buttress", "medieval"},        {"style.flying_buttress", "medieval"}, {"style.rose_window", "medieval"},
        {"style.pinnacle", "medieval"},        {"style.post", "modern"},             {"style.sun_breaker", "modern"},
        {"style.louvres", "modern"},           {"style.board_concrete", "modern"},   {"style.skylight", "modern"},
        {"style.cantilever", "modern"},        {"style.space_truss", "modern"},      {"style.double_skin", "modern"},
        {"style.perforated", "modern"},        {"style.battens", "modern"},          {"style.green_balcony", "modern"},
        {"style.membrane", "modern"},          {"style.engawa", "japanese"},         {"style.deep_eave", "japanese"},
        {"style.shoji", "japanese"},           {"style.degoshi", "japanese"},        {"style.earth_wall", "japanese"},
        {"style.dome", "islamic"},             {"style.iwan", "islamic"},            {"style.mashrabiya", "islamic"},
        {"style.ironwork", "decorative"},      {"style.deco_fins", "decorative"},    {"style.deco_spire", "decorative"},
        {"style.secession_grid", "decorative"}};
    auto it = f.find(b);
    return it == f.end() ? std::string() : it->second;
}

Made build(const std::string& b, const Values& a, const Ctx& c, Kit& k)
{
    const int keepSides = k.sides;
    const std::string keepGroup = k.group;
    k.sides = c.full ? 24 : 10;
    Made m;
    if (!(c.module > 0)) {
        m.why = "the module must be more than 0";
        return m;
    }
    for (auto f : {buildClassical, buildChinese, buildMore}) {
        m = f(b, a, c, k);
        if (m.ok || !m.why.empty()) break;
    }
    if (!m.ok && m.why.empty()) m.why = b + " is not a style component builder";
    k.sides = keepSides, k.group = keepGroup;
    return m;
}

// ---------------------------------------------------------------- arches

std::vector<V2> archCurve(const std::string& type0, double span, double rise, int pieces)
{
    std::string type = type0;
    for (char& ch : type) ch = char(std::tolower(static_cast<unsigned char>(ch)));
    pieces = std::max(4, pieces);
    std::vector<V2> out;
    if (!(span > 0)) return out;
    if (type == "horseshoe") {
        // The circle's centre stands above the springing line by a fifth of the half span: the arc runs on below its
        // widest point back in to the springings.
        const double h = 0.5 * span, c = 0.36 * h, R = std::hypot(h, c), phi = std::atan2(c, h);
        for (const V2& p : kit::arcPoints({0, c}, R, ON_PI + phi, -(ON_PI + 2 * phi), pieces)) out.push_back(p);
        return out;
    }
    if (type == "flat" || type == "square" || type == "none") return {{-span / 2, 0}, {span / 2, 0}};
    std::string t = tracery::canonicalArchType(type);
    if (t.empty()) t = "semicircular";
    // At a span of 1, kept by type and rise ratio.
    static std::mutex mu;
    static std::map<std::pair<std::string, long long>, std::vector<std::vector<V2>>> cache;  // arcs, unsampled ends
    const bool fixedRise = t == "semicircular" || t == "equilateral";
    const double ratio = fixedRise || !(rise > 0) ? 0 : rise / span;
    const auto key = std::make_pair(t, (long long)std::llround(ratio * 1e6));
    struct Arc {
        V2 c;
        double r, a0, sweep;
    };
    std::vector<Arc> arcs;
    {
        std::lock_guard<std::mutex> lock(mu);
        static std::map<std::pair<std::string, long long>, std::vector<Arc>> arcCache;
        auto it = arcCache.find(key);
        if (it == arcCache.end()) {
            tracery::ArchSpec s;
            s.type = t, s.span = 1, s.rise = ratio, s.at = {-0.5, 0};
            std::string why;
            std::vector<Arc> found;
            if (auto g = tracery::archGraph(s, "arch", &why)) {
                const tracery::Evaluation e = tracery::evaluate(*g);
                for (const std::string& name : tracery::archJoints(t).arcs)
                    if (const tracery::ProductResult* pr = e.product(name))
                        for (const tracery::ProductCurve& c : pr->curves)
                            if (c.isArc) found.push_back({{c.c.x, c.c.y}, c.r, c.a0, c.sweep});
            }
            if (found.empty()) found.push_back({{0, 0}, 0.5, ON_PI, -ON_PI});  // a half circle when the type cannot be made
            it = arcCache.emplace(key, found).first;
        }
        arcs = it->second;
    }
    (void)cache;
    double total = 0;
    for (const Arc& a : arcs) total += std::abs(a.sweep);
    for (const Arc& a : arcs) {
        const int n = std::max(2, int(std::lround(pieces * std::abs(a.sweep) / std::max(total, 1e-9))));
        std::vector<V2> pts = kit::arcPoints(a.c, a.r, a.a0, a.sweep, n);
        if (!out.empty()) {
            const V2& e = out.back();
            if (std::hypot(pts.front().x - e.x, pts.front().y - e.y) > std::hypot(pts.back().x - e.x, pts.back().y - e.y))
                std::reverse(pts.begin(), pts.end());
            pts.erase(pts.begin());
        } else if (std::hypot(pts.front().x + 0.5, pts.front().y) > std::hypot(pts.back().x + 0.5, pts.back().y)) {
            std::reverse(pts.begin(), pts.end());
        }
        out.insert(out.end(), pts.begin(), pts.end());
    }
    if (!out.empty() && out.front().x > out.back().x) std::reverse(out.begin(), out.end());
    for (V2& p : out) p.x *= span, p.y *= span;
    return out;
}

std::vector<V2> archOpening(const std::string& type, double width, double spring, double rise, int pieces)
{
    std::vector<V2> out{{-width / 2, 0}, {width / 2, 0}};
    std::vector<V2> arc = archCurve(type, width, rise, pieces);
    if (arc.size() < 2 || type == "flat" || type == "square" || type == "none") {
        out.push_back({width / 2, spring}), out.push_back({-width / 2, spring});
        return out;
    }
    std::reverse(arc.begin(), arc.end());  // right springing over the crown to the left
    for (const V2& p : arc) out.push_back({p.x, spring + p.y});
    return out;
}

// ---------------------------------------------------------------- mouldings (48A) as profiles

namespace {

// A profile's front: the members of a 48A stack (module 1) from the foot at the wall (0, 0) out and up to the top's
// back (0, H), as points. Kept by stack text.
std::vector<V2> stackFront(const std::string& stack)
{
    static std::mutex mu;
    static std::map<std::string, std::vector<V2>> cache;
    std::lock_guard<std::mutex> lock(mu);
    auto it = cache.find(stack);
    if (it != cache.end()) return it->second;
    std::vector<V2> loop;
    tracery::MouldingSpec ms;
    ms.profile = "custom", ms.stack = stack, ms.module = 1;
    std::string why;
    if (auto g = tracery::mouldingGraph(ms, "m", &why)) {
        const tracery::Evaluation e = tracery::evaluate(*g);
        if (const tracery::ProductResult* pr = e.product("section"))
            for (const tracery::ProductCurve& c : pr->curves) {
                std::vector<tracery::ProductCurve> parts = c.parts;
                if (parts.empty()) parts.push_back(c);
                for (const tracery::ProductCurve& q : parts) {
                    std::vector<V2> pts;
                    if (q.isArc) {
                        const int n = std::max(2, int(std::ceil(std::abs(q.sweep) / (ON_PI / 8))));
                        pts = kit::arcPoints({q.c.x, q.c.y}, q.r, q.a0, q.sweep, n);
                    } else {
                        pts = {{q.p0.x, q.p0.y}, {q.p1.x, q.p1.y}};
                    }
                    if (!loop.empty()) {
                        const V2& e2 = loop.back();
                        if (std::hypot(pts.front().x - e2.x, pts.front().y - e2.y) > std::hypot(pts.back().x - e2.x, pts.back().y - e2.y))
                            std::reverse(pts.begin(), pts.end());
                    }
                    for (const V2& p : pts)
                        if (loop.empty() || std::hypot(p.x - loop.back().x, p.y - loop.back().y) > 1e-9) loop.push_back(p);
                }
            }
    }
    std::vector<V2> front;
    if (loop.size() >= 3) {
        double H = 0;
        for (const V2& p : loop) H = std::max(H, p.y);
        size_t i0 = 0, i1 = 0;
        double d0 = 1e300, d1 = 1e300;
        for (size_t i = 0; i < loop.size(); ++i) {
            const double a = std::hypot(loop[i].x, loop[i].y), b = std::hypot(loop[i].x, loop[i].y - H);
            if (a < d0) d0 = a, i0 = i;
            if (b < d1) d1 = b, i1 = i;
        }
        const size_t n = loop.size();
        auto walk = [&](int dir) {
            std::vector<V2> path;
            double mx = 0;
            for (size_t i = i0;; i = (i + n + size_t(dir)) % n) {
                path.push_back(loop[i]);
                mx = std::max(mx, loop[i].x);
                if (i == i1 || path.size() > n) break;
            }
            return std::make_pair(mx, path);
        };
        auto f = walk(1), b = walk(-1);
        front = f.first >= b.first ? f.second : b.second;
    }
    if (front.size() < 2) front = {{0, 0}, {0.3, 0}, {0.3, 1}, {0, 1}};
    cache[stack] = front;
    return front;
}

struct Member {
    const char* kind;
    double h, x;  // height, where it starts (projection from the wall line), modules
};
double outOf(const std::string& k, double h)
{
    if (k == "band" || k == "fillet" || k == "torus") return 0;
    if (k == "scotia") return -h / 3;
    return h;
}
std::string stackOf(const std::vector<Member>& ms)
{
    std::string s;
    double cur = 0;
    char buf[96];
    std::string prev;
    for (const Member& m : ms) {
        double step = std::round((m.x - cur) * 1e6) / 1e6;
        // A member straight on top of a curved one: a hair's step out between them (the joint reads as a fillet's
        // edge, and the 48A loop joins it cleanly).
        if (step == 0 && !prev.empty() && prev != "band" && prev != "fillet") step = 0.006;
        std::snprintf(buf, sizeof buf, "%s%s:%.6g:%.6g", s.empty() ? "" : ",", m.kind, m.h, step);
        s += buf;
        cur = cur + step + outOf(m.kind, m.h);
        prev = m.kind;
    }
    return s;
}

// An order's entablature as members (diameters), and where its features sit.
struct EntSpec {
    std::vector<Member> arch, frieze, cornice;
    double dentil0 = 0, dentil1 = 0, dentilX = 0;   // dentil band: from, to (heights from the cornice's foot), face
    double modil0 = 0, modil1 = 0, modilX0 = 0, modilX1 = 0;
    double mutuleZ = 0, mutuleX0 = 0, mutuleX1 = 0;  // Doric: under the corona
};
EntSpec entSpec(const std::string& o)
{
    EntSpec s;
    if (o == "tuscan") {
        s.arch = {{"band", 0.44, 0}, {"fillet", 0.06, 0.04}};
        s.frieze = {{"band", 0.583, 0}};
        s.cornice = {{"cavetto", 0.08, 0}, {"fillet", 0.03, 0.1}, {"ovolo", 0.16, 0.1}, {"band", 0.24, 0.34}, {"fillet", 0.03, 0.36}, {"cyma_recta", 0.13, 0.36}, {"fillet", 0.03, 0.5}};
    } else if (o == "doric") {
        s.arch = {{"band", 0.43, 0}, {"fillet", 0.07, 0.04}};
        s.frieze = {{"band", 0.75, 0}};
        s.cornice = {{"fillet", 0.06, 0.05}, {"cyma_reversa", 0.09, 0.05}, {"band", 0.13, 0.16}, {"band", 0.22, 0.55}, {"cyma_reversa", 0.06, 0.55},
                     {"fillet", 0.03, 0.62}, {"cyma_recta", 0.14, 0.62}, {"fillet", 0.03, 0.78}};
        s.mutuleZ = 0.06 + 0.09 + 0.13, s.mutuleX0 = 0.16, s.mutuleX1 = 0.55;
    } else if (o == "ionic") {
        s.arch = {{"band", 0.15, 0}, {"band", 0.18, 0.025}, {"band", 0.21, 0.05}, {"cyma_reversa", 0.06, 0.05}, {"fillet", 0.025, 0.11}};
        s.frieze = {{"band", 0.75, 0}};
        s.cornice = {{"cyma_reversa", 0.08, 0}, {"band", 0.16, 0.08}, {"fillet", 0.03, 0.2}, {"ovolo", 0.1, 0.2}, {"band", 0.22, 0.62},
                     {"cyma_reversa", 0.06, 0.62}, {"fillet", 0.025, 0.68}, {"cyma_recta", 0.16, 0.68}, {"fillet", 0.03, 0.86}};
        s.dentil0 = 0.08, s.dentil1 = 0.24, s.dentilX = 0.08;
    } else {  // corinthian, composite
        s.arch = {{"band", 0.18, 0}, {"band", 0.22, 0.03}, {"band", 0.26, 0.06}, {"cyma_reversa", 0.06, 0.06}, {"fillet", 0.03, 0.12}};
        s.frieze = {{"band", 0.75, 0}};
        s.cornice = {{"cyma_reversa", 0.09, 0}, {"band", 0.16, 0.09}, {"fillet", 0.03, 0.2}, {"ovolo", 0.1, 0.2}, {"band", 0.2, 0.3},
                     {"band", 0.2, 0.8}, {"cyma_reversa", 0.06, 0.8}, {"fillet", 0.03, 0.86}, {"cyma_recta", 0.16, 0.86}, {"fillet", 0.03, 1.04}};
        s.dentil0 = 0.09, s.dentil1 = 0.25, s.dentilX = 0.09;
        if (o == "corinthian") s.modil0 = 0.38, s.modil1 = 0.58, s.modilX0 = 0.3, s.modilX1 = 0.8;
    }
    return s;
}
double heightOf(const std::vector<Member>& ms)
{
    double h = 0;
    for (const Member& m : ms) h += m.h;
    return h;
}

}  // namespace

std::vector<V2> entablatureProfile(const Order& o, double heightD)
{
    const EntSpec s = entSpec(o.name);
    std::vector<Member> all = s.arch;
    all.insert(all.end(), s.frieze.begin(), s.frieze.end());
    all.insert(all.end(), s.cornice.begin(), s.cornice.end());
    std::vector<V2> f = stackFront(stackOf(all));
    const double H = heightOf(all), want = heightD > 0 ? heightD : o.entablature;
    // Each part to its share of the entablature (heights scaled, projections kept).
    const double ha = heightOf(s.arch), hf = heightOf(s.frieze);
    const double wa = want * o.architrave, wf = want * o.frieze, wc = want * o.cornice;
    for (V2& p : f) {
        if (p.y <= ha) p.y = p.y / ha * wa;
        else if (p.y <= ha + hf) p.y = wa + (p.y - ha) / hf * wf;
        else p.y = wa + wf + (p.y - ha - hf) / (H - ha - hf) * wc;
    }
    return f;
}

std::vector<V2> corniceProfile(const Order& o, double h)
{
    const EntSpec s = entSpec(o.name);
    std::vector<V2> f = stackFront(stackOf(s.cornice));
    const double H = heightOf(s.cornice);
    for (V2& p : f) p.x *= h / H, p.y *= h / H;
    return f;
}

// ---------------------------------------------------------------- orders

const std::vector<std::string>& orderNames()
{
    static const std::vector<std::string> n = {"tuscan", "doric", "ionic", "corinthian", "composite"};
    return n;
}

const Order& order(const std::string& name0)
{
    static const std::vector<Order> all = [] {
        std::vector<Order> v(5);
        v[0].name = "tuscan", v[0].height = 7, v[0].capital = 0.5, v[0].entablature = 1.75, v[0].architrave = 0.286, v[0].frieze = 0.333, v[0].cornice = 0.381;
        v[1].name = "doric", v[1].height = 8, v[1].capital = 0.5, v[1].entablature = 2.0, v[1].architrave = 0.25, v[1].frieze = 0.375, v[1].cornice = 0.375,
        v[1].flutes = 20;
        v[2].name = "ionic", v[2].height = 9, v[2].capital = 0.36, v[2].entablature = 2.25, v[2].architrave = 0.278, v[2].frieze = 0.333, v[2].cornice = 0.389,
        v[2].flutes = 24, v[2].fillets = true;
        v[3].name = "corinthian", v[3].height = 10, v[3].capital = 7.0 / 6.0, v[3].entablature = 2.5, v[3].architrave = 0.3, v[3].frieze = 0.3,
        v[3].cornice = 0.4, v[3].flutes = 24, v[3].fillets = true;
        v[4] = v[3];
        v[4].name = "composite";
        return v;
    }();
    std::string n = name0;
    for (char& c : n) c = char(std::tolower(static_cast<unsigned char>(c)));
    if (n.rfind("order-", 0) == 0) n = n.substr(6);
    for (const Order& o : all)
        if (o.name == n) return o;
    return all[0];
}

namespace {

// A half circle bulging out from rIn: points (r, z) from z0 up to z0 + h.
void torusPts(std::vector<V2>& p, double rIn, double z0, double h, int n)
{
    for (int i = 0; i <= n; ++i) {
        const double t = -ON_PI / 2 + ON_PI * i / n;
        p.push_back({rIn + h / 2 * std::cos(t), z0 + h / 2 + h / 2 * std::sin(t)});
    }
}
// A convex quarter (ovolo / echinus) from (r0, z0) out by w and up by h.
void ovoloPts(std::vector<V2>& p, double r0, double z0, double w, double h, int n)
{
    for (int i = 0; i <= n; ++i) {
        const double t = ON_PI / 2 * i / n;
        p.push_back({r0 + w * std::sin(t), z0 + h * (1 - std::cos(t))});
    }
}

// The base above its plinth, (r, z) in diameters: attic (two tori round a scotia) or Tuscan (one torus).
struct BaseShape {
    double plinthHalf = 0, plinthH = 0;
    std::vector<V2> profile;  // from the plinth's top to 0.5
};
BaseShape baseShape(const std::string& kind, bool full)
{
    BaseShape b;
    const int n = full ? 6 : 3;
    if (kind == "tuscan") {
        b.plinthHalf = 0.665, b.plinthH = 0.25;
        torusPts(b.profile, 0.5, 0.25, 0.2, n);
        b.profile.push_back({0.54, 0.45}), b.profile.push_back({0.54, 0.5});
    } else {  // attic
        b.plinthHalf = 0.69, b.plinthH = 1.0 / 6.0;
        torusPts(b.profile, 0.56, 1.0 / 6.0, 0.125, n);
        b.profile.push_back({0.545, 0.2917}), b.profile.push_back({0.545, 0.305});
        for (int i = 0; i <= n; ++i) {
            const double t = double(i) / n;
            b.profile.push_back({0.545 - 0.045 * std::sin(ON_PI * t), 0.305 + 0.085 * t});
        }
        b.profile.push_back({0.535, 0.40});
        torusPts(b.profile, 0.5, 0.40, 0.085, n);
        b.profile.push_back({0.5, 0.5});
    }
    return b;
}

// A fluted ring of unit radius: `k` flutes, sharp arrises (Doric) or with fillets.
Ring2 flutedRing(int k, bool fillets)
{
    Ring2 r;
    const double p = 2 * ON_PI / k;
    for (int j = 0; j < k; ++j) {
        const double a0 = j * p;
        if (fillets) {
            const double f = 0.2 * p, g = p - f;
            r.push_back({std::cos(a0), std::sin(a0)});
            r.push_back({std::cos(a0 + f), std::sin(a0 + f)});
            for (int i = 1; i <= 3; ++i) {
                const double t = a0 + f + g * i / 4, d = 1 - 0.5 * g * std::sin(ON_PI * i / 4);
                r.push_back({d * std::cos(t), d * std::sin(t)});
            }
        } else {
            r.push_back({std::cos(a0), std::sin(a0)});
            for (int i = 1; i <= 3; ++i) {
                const double t = a0 + p * i / 4, d = 1 - 0.32 * p * std::sin(ON_PI * i / 4);
                r.push_back({d * std::cos(t), d * std::sin(t)});
            }
        }
    }
    return r;
}

Ring2 scaled(const Ring2& r, double s)
{
    Ring2 o = r;
    for (V2& p : o) p.x *= s, p.y *= s;
    return o;
}

// A pilaster's moulding: a (projection from the shaft face, height) profile run round its three faces (half width
// `hw`, standing out `p` from the wall), the section reaching `back` into the shaft.
void pilasterBand(Kit& k, const std::vector<V2>& prof, double hw, double p, double z0, double back)
{
    if (prof.size() < 2) return;
    Ring2 sec;
    sec.push_back({-back, prof.front().y});
    for (const V2& q : prof) sec.push_back(q);
    sec.push_back({-back, prof.back().y});
    const std::vector<ON_3dPoint> path = {P3(-hw, 0, z0), P3(-hw, p, z0), P3(hw, p, z0), P3(hw, 0, z0)};
    k.sweep(path, false, sec, ON_3dVector(0, 0, 1), false);
}

}  // namespace

Made column(Kit& k, const Order& o, double D, double heightD, const std::string& base0, bool pilaster, bool full, int flutesIn)
{
    Made m;
    const double H = (heightD > 0 ? heightD : o.height) * D;
    std::string bk = base0.empty() || base0 == "auto" ? (o.name == "tuscan" ? "tuscan" : "attic") : base0;
    const double hb = bk == "none" ? 0 : o.base * D, hc = o.capital * D;
    const double hs = H - hb - hc;
    if (!(D > 0) || hs < 2 * D) {
        m.why = "a column must be at least 3 diameters high";
        return m;
    }
    const double r0 = D / 2, rt = r0 * o.entasis;
    int flutes = flutesIn >= 0 ? flutesIn : o.flutes;
    if (!full) flutes = 0;
    const std::string keep = k.group;
    k.group = "column";
    const int n = full ? 24 : 12;
    const double p = D / 4;  // a pilaster stands out a quarter of its width
    // ---- base
    if (bk != "none") {
        const BaseShape b = baseShape(bk, full);
        if (!pilaster) {
            k.box(ON_3dPoint(-b.plinthHalf * D, -b.plinthHalf * D, 0), ON_3dPoint(b.plinthHalf * D, b.plinthHalf * D, b.plinthH * D));
            std::vector<V2> prof;
            for (const V2& q : b.profile) prof.push_back({q.x * D, q.y * D});
            k.lathe(ON_3dPoint(0, 0, 0), prof, n);
        } else {
            std::vector<V2> prof{{(b.plinthHalf - 0.5) * D, 0}, {(b.plinthHalf - 0.5) * D, b.plinthH * D}};
            for (const V2& q : b.profile) prof.push_back({(q.x - 0.5) * D, q.y * D});
            pilasterBand(k, prof, r0, p, 0, 0.12 * D);
        }
    }
    // ---- shaft
    const double z0 = hb;
    if (!pilaster) {
        auto rAt = [&](double z) {
            if (z <= hs / 3) return r0;
            const double t = (z - hs / 3) / (2 * hs / 3);
            return r0 - (r0 - rt) * (1 - std::cos(t * ON_PI / 2));
        };
        std::vector<double> lv{0, hs / 3};
        const int steps = full ? 3 : 2;
        for (int i = 1; i <= steps; ++i) lv.push_back(hs / 3 + 2 * hs / 3 * i / steps);
        if (flutes >= 3) {
            const double band0 = 0.06 * D, band1 = 0.1 * D;
            const Ring2 fr = flutedRing(flutes, o.fillets);
            const int rn = int(fr.size());
            // Plain ends, flutes between.
            k.stack(ON_3dPoint(0, 0, z0), ON_3dVector(0, 0, 1), ON_3dVector(1, 0, 0), {0, band0}, {kit::circle(r0, rn), kit::circle(r0, rn)});
            std::vector<double> zs;
            std::vector<Ring2> rings;
            zs.push_back(band0), rings.push_back(scaled(fr, r0));
            for (double z : lv)
                if (z > band0 && z < hs - band1) zs.push_back(z), rings.push_back(scaled(fr, rAt(z)));
            zs.push_back(hs - band1), rings.push_back(scaled(fr, rAt(hs - band1)));
            k.stack(ON_3dPoint(0, 0, z0), ON_3dVector(0, 0, 1), ON_3dVector(1, 0, 0), zs, rings);
            k.stack(ON_3dPoint(0, 0, z0), ON_3dVector(0, 0, 1), ON_3dVector(1, 0, 0), {hs - band1, hs},
                    {kit::circle(rAt(hs - band1), rn), kit::circle(rt, rn)});
        } else {
            std::vector<V2> prof;
            for (double z : lv) prof.push_back({rAt(z), z});
            k.lathe(ON_3dPoint(0, 0, z0), prof, n);
        }
        // The astragal at the top of the shaft.
        std::vector<V2> a;
        torusPts(a, rt, hs - 0.07 * D, 0.07 * D, full ? 4 : 2);
        k.lathe(ON_3dPoint(0, 0, z0), a, n);
    } else {
        // A pilaster's shaft: its front fluted with channels (seven on a fluted order's face).
        std::vector<V2> sec{{-r0, 0}, {-r0, p}};
        if (flutes >= 3) {
            const int fl = 7;
            const double w = D / (fl + (fl + 1) * 0.3), f = 0.3 * w, d = 0.04 * D;
            double x = -r0 + f;
            for (int j = 0; j < fl; ++j, x += w + f) {
                sec.push_back({x, p}), sec.push_back({x, p - d}), sec.push_back({x + w, p - d}), sec.push_back({x + w, p});
            }
        }
        sec.push_back({r0, p}), sec.push_back({r0, 0});
        plan(k, sec, z0, z0 + hs);
    }
    // ---- capital
    const double zc = hb + hs;
    const std::string& on = o.name;
    if (on == "tuscan" || on == "doric") {
        const double c3 = hc / 3;
        std::vector<V2> prof{{rt, 0}, {rt, c3}};
        if (on == "doric" && full)
            for (int i = 0; i < 3; ++i) {
                const double z = c3 + i * 0.02 * D;
                prof.push_back({rt + 0.02 * D * (i + 1), z}), prof.push_back({rt + 0.02 * D * (i + 1), z + 0.015 * D});
            }
        const V2 s = prof.back();
        ovoloPts(prof, s.x, s.y, rt + 0.17 * D - s.x, 2 * c3 - s.y, full ? 6 : 3);
        const double ab = rt + 0.2 * D;
        if (!pilaster) {
            std::vector<V2> pr;
            for (const V2& q : prof) pr.push_back({q.x, q.y + zc});
            k.lathe(ON_3dPoint(0, 0, 0), pr, n);
            k.group = "column";
            k.box(ON_3dPoint(-ab, -ab, zc + 2 * c3), ON_3dPoint(ab, ab, zc + hc - (on == "doric" ? 0.05 * D : 0)));
            if (on == "doric") k.box(ON_3dPoint(-ab - 0.02 * D, -ab - 0.02 * D, zc + hc - 0.05 * D), ON_3dPoint(ab + 0.02 * D, ab + 0.02 * D, zc + hc));
        } else {
            std::vector<V2> pr;
            for (const V2& q : prof) pr.push_back({q.x - r0, q.y});
            pr.push_back({ab - r0, 2 * c3}), pr.push_back({ab - r0, hc});
            pilasterBand(k, pr, r0, p, zc, 0.12 * D);
        }
    } else if (on == "ionic") {
        const double zt = zc + hc;                  // the abacus's top
        const double abH = 0.07 * D, ab = rt + 0.3 * D;
        const double R = 0.24 * D;                  // the volute's outer radius
        const double ex = rt + 0.18 * D;            // the eyes, either side
        const double ez = zt - abH - R * 0.95;
        if (!pilaster) {
            std::vector<V2> prof{{rt, zc}};
            ovoloPts(prof, rt, zc, 0.12 * D, 0.16 * D, full ? 5 : 2);
            k.lathe(ON_3dPoint(0, 0, 0), prof, n);
            const double Y = rt + 0.06 * D;  // the volute faces, front and back
            // The cushion between the volutes and its two bolsters (pinched in the middle).
            k.group = "column";
            k.box(ON_3dPoint(-ex, -Y, ez + 0.25 * R), ON_3dPoint(ex, Y, zt - abH));
            for (int sgn : {-1, 1}) {
                std::vector<V2> bol{{R * 0.98, 0}, {R * 0.9, 0.25 * Y}, {R * 0.62, 0.8 * Y}, {R * 0.55, Y}, {R * 0.62, 1.2 * Y}, {R * 0.9, 1.75 * Y}, {R * 0.98, 2 * Y}};
                if (!full) bol = {{R * 0.98, 0}, {R * 0.75, Y}, {R * 0.98, 2 * Y}};
                k.latheAxis(ON_3dPoint(sgn * ex, -Y, ez), ON_3dVector(0, 1, 0), ON_3dVector(0, 0, 1), bol, full ? 16 : 8);
                volute(k, ON_3dPoint(sgn * ex, Y + 0.03 * D, ez), ON_3dVector(0, 1, 0), ON_3dVector(0, 0, 1), R, 0.03 * D, sgn < 0, full);
                volute(k, ON_3dPoint(sgn * ex, -Y - 0.03 * D, ez), ON_3dVector(0, -1, 0), ON_3dVector(0, 0, 1), R, 0.03 * D, sgn > 0, full);
            }
            k.box(ON_3dPoint(-ab, -ab, zt - abH), ON_3dPoint(ab, ab, zt));
        } else {
            std::vector<V2> pr{{0, 0}};
            ovoloPts(pr, 0, 0, 0.1 * D, 0.14 * D, full ? 5 : 2);
            pr.push_back({0.1 * D, hc - abH}), pr.push_back({ab - r0, hc - abH}), pr.push_back({ab - r0, hc});
            pilasterBand(k, pr, r0, p, zc, 0.12 * D);
            k.box(ON_3dPoint(-ex, p - 0.02 * D, ez + 0.25 * R), ON_3dPoint(ex, p + 0.03 * D, zt - abH));
            for (int sgn : {-1, 1}) volute(k, ON_3dPoint(sgn * ex, p + 0.06 * D, ez), ON_3dVector(0, 1, 0), ON_3dVector(0, 0, 1), R, 0.04 * D, sgn < 0, full);
        }
    } else {  // corinthian, composite
        const double abH = 0.14 * D, zt = zc + hc, zb = zt - abH;
        const double bellTop = rt + 0.09 * D;
        const double hw = rt + 0.34 * D;  // the abacus's half width at its corners
        if (!pilaster) {
            k.lathe(ON_3dPoint(0, 0, 0), {{rt, zc}, {rt + 0.01 * D, zc + 0.4 * hc}, {bellTop, zb}}, n);
            // Two rows of eight leaves, the second row between the first.
            if (full) {
                const double h1 = (zb - zc) * 0.38, h2 = (zb - zc) * 0.66;
                for (int i = 0; i < 8; ++i) {
                    const double a1 = ON_PI / 2 + i * ON_PI / 4, a2 = a1 + ON_PI / 8;
                    const ON_3dVector o1(std::cos(a1), std::sin(a1), 0), o2(std::cos(a2), std::sin(a2), 0);
                    leaf(k, ON_3dPoint(0, 0, zc) + o1 * (rt * 0.92), o1, h1, 0.36 * D, 0.1 * D, true);
                    leaf(k, ON_3dPoint(0, 0, zc + 0.02 * D) + o2 * (rt * 0.94), o2, h2, 0.34 * D, 0.13 * D, true);
                }
            } else {
                // From afar: one ring of leaf mass.
                k.lathe(ON_3dPoint(0, 0, 0), {{rt + 0.02 * D, zc}, {rt + 0.12 * D, zc + 0.55 * (zb - zc)}, {rt + 0.05 * D, zc + 0.66 * (zb - zc)}}, 12);
            }
            if (on == "composite") {
                // An echinus ring and four large diagonal volutes (Ionic, turned to the corners).
                k.lathe(ON_3dPoint(0, 0, 0), {{bellTop - 0.02 * D, zb - 0.2 * D}, {bellTop + 0.08 * D, zb - 0.06 * D}, {bellTop, zb}}, n);
                for (int i = 0; i < 4; ++i) {
                    const double a = ON_PI / 4 + i * ON_PI / 2;
                    const ON_3dVector d(std::cos(a), std::sin(a), 0);
                    volute(k, ON_3dPoint(0, 0, zb - 0.2 * D) + d * (hw * 1.12), d, ON_3dVector(0, 0, 1), 0.2 * D, 0.05 * D, false, full);
                }
            } else {
                // Corner volutes (small, on the diagonals) and the stalks they spring from.
                for (int i = 0; i < 4; ++i) {
                    const double a = ON_PI / 4 + i * ON_PI / 2;
                    const ON_3dVector d(std::cos(a), std::sin(a), 0);
                    volute(k, ON_3dPoint(0, 0, zb - 0.1 * D) + d * (hw * 1.15), d, ON_3dVector(0, 0, 1), 0.11 * D, 0.04 * D, false, full);
                    if (full) k.tube(ON_3dPoint(0, 0, zc + 0.55 * (zb - zc)) + d * (rt + 0.1 * D), ON_3dPoint(0, 0, zb - 0.12 * D) + d * (hw * 1.05), 0.03 * D, 6);
                }
            }
            // The abacus: concave sides, cut corners; a flower in the middle of each side.
            std::vector<V2> abacus;
            for (int s = 0; s < 4; ++s) {
                const double a = s * ON_PI / 2;
                const double c = std::cos(a), sn = std::sin(a);
                auto rot = [&](double x, double y) { return V2{x * c - y * sn, x * sn + y * c}; };
                // from this side's start corner (cut) along a concave arc to the next corner
                const int pcs = full ? 6 : 2;
                for (int i = 0; i <= pcs; ++i) {
                    const double t = -1 + 2.0 * i / pcs;
                    const double x = hw, y = t * (hw - 0.06 * D);
                    const double sag = 0.12 * D * (1 - t * t);
                    abacus.push_back(rot(x - sag, y));
                }
            }
            plan(k, abacus, zb, zt);
            if (full)
                for (int i = 0; i < 4; ++i) {
                    const double a = i * ON_PI / 2;
                    const ON_3dVector d(std::cos(a), std::sin(a), 0);
                    k.latheAxis(ON_3dPoint(0, 0, zb + abH / 2) + d * (hw - 0.12 * D), d, ON_3dVector(0, 0, 1), {{0.07 * D, 0}, {0.07 * D, 0.06 * D}, {0.03 * D, 0.1 * D}}, 8);
                }
        } else {
            // A pilaster: the bell flattened, leaves in rows of three on the front, volutes at its front corners.
            std::vector<V2> pr{{0, 0}, {0.06 * D, hc - abH}, {hw - r0, hc - abH}, {hw - r0, hc}};
            pilasterBand(k, pr, r0, p, zc, 0.12 * D);
            if (full) {
                const double h1 = (zb - zc) * 0.4, h2 = (zb - zc) * 0.68;
                for (int i = -1; i <= 1; ++i) {
                    leaf(k, ON_3dPoint(i * D / 3, p, zc), ON_3dVector(0, 1, 0), h1, 0.3 * D, 0.08 * D, true);
                    leaf(k, ON_3dPoint((i + 0.5) * D / 3, p, zc), ON_3dVector(0, 1, 0), h2, 0.28 * D, 0.1 * D, i < 1);
                }
            }
            for (int sgn : {-1, 1}) volute(k, ON_3dPoint(sgn * (r0 + 0.05 * D), p + 0.06 * D, zb - 0.12 * D), ON_3dVector(0, 1, 0), ON_3dVector(0, 0, 1),
                                           on == "composite" ? 0.18 * D : 0.11 * D, 0.04 * D, sgn < 0, full);
        }
    }
    k.group = keep;
    m.ok = true;
    m.width = 2 * std::max(r0 * 1.4, rt + 0.34 * D), m.height = H, m.depth = pilaster ? p : m.width;
    m.dims["shaft"] = hs, m.dims["capital"] = hc, m.dims["base"] = hb, m.dims["diameter"] = D, m.dims["top_radius"] = rt, m.dims["height_d"] = H / D;
    return m;
}

Made entablature(Kit& k, const Order& o, double D, const std::vector<ON_3dPoint>& path, bool closed, bool right, double back, bool full,
                 const std::vector<ON_3dPoint>& axes, double heightD)
{
    Made m;
    if (path.size() < 2 || !(D > 0)) {
        m.why = "an entablature needs a path of two points or more";
        return m;
    }
    const double E = (heightD > 0 ? heightD : o.entablature);
    std::vector<V2> front = entablatureProfile(o, E);
    Ring2 sec;
    sec.push_back({-back / D, 0});
    for (const V2& p : front) sec.push_back(p);
    sec.push_back({-back / D, front.back().y});
    for (V2& p : sec) p.x *= D, p.y *= D;
    const std::string keep = k.group;
    k.group = "trim";
    k.sweep(path, closed, sec, ON_3dVector(0, 0, 1), right);
    double proj = 0;
    for (const V2& p : front) proj = std::max(proj, p.x * D);
    // Features along each straight run.
    const EntSpec es = entSpec(o.name);
    const double wa = E * o.architrave * D, wf = E * o.frieze * D, wc = E * o.cornice * D;
    const double hcS = heightOf(es.cornice), cs = wc / hcS;  // cornice heights scale
    const size_t n = path.size(), runs = closed ? n : n - 1;
    const Place keepPlace = k.place;
    for (size_t i = 0; i < runs && full; ++i) {
        const ON_3dPoint a = path[i], b = path[(i + 1) % n];
        ON_3dVector u = b - a;
        u.z = 0;
        const double L = u.Length();
        if (!(L > D)) continue;
        u = u / L;
        const ON_3dVector out = right ? ON_CrossProduct(u, ON_3dVector(0, 0, 1)) : ON_CrossProduct(ON_3dVector(0, 0, 1), u);
        k.place = keepPlace.inside(a, u, out, ON_3dVector(0, 0, 1));
        const double margin = proj + 0.2 * D;
        if (o.name == "doric") {
            // Triglyphs over the axes on this run and halfway between them; mutules over them under the corona.
            std::vector<double> at;
            for (const ON_3dPoint& c : axes) {
                const ON_3dVector d = c - a;
                const double s = d * u, off = std::abs(d * out);
                if (s > -0.3 * D && s < L + 0.3 * D && off < 2 * D) at.push_back(std::clamp(s, 0.25 * D, L - 0.25 * D));
            }
            std::sort(at.begin(), at.end());
            std::vector<double> all = at;
            for (size_t j = 0; j + 1 < at.size(); ++j) all.push_back((at[j] + at[j + 1]) / 2);
            if (at.empty())
                for (double s = 0.25 * D; s <= L - 0.25 * D + 1e-9; s += 1.25 * D) all.push_back(s);
            for (double s : all) {
                for (int g = -1; g <= 1; ++g) k.box(ON_3dPoint(s + g * 0.18 * D - 0.065 * D, -0.02 * D, wa), ON_3dPoint(s + g * 0.18 * D + 0.065 * D, 0.05 * D, wa + wf));
                k.box(ON_3dPoint(s - 0.25 * D, es.mutuleX0 * D, wa + wf + es.mutuleZ * cs - 0.04 * D),
                      ON_3dPoint(s + 0.25 * D, es.mutuleX1 * D - 0.02 * D, wa + wf + es.mutuleZ * cs + 0.001 * D));
            }
        }
        if (es.dentil1 > es.dentil0) {
            const double w = D / 6, gap = D / 12, z0 = wa + wf + es.dentil0 * cs, z1 = wa + wf + es.dentil1 * cs;
            for (double s = margin; s + w <= L - margin + 1e-9; s += w + gap)
                k.box(ON_3dPoint(s, es.dentilX * D - 0.01 * D, z0), ON_3dPoint(s + w, es.dentilX * D + 0.11 * D, z1));
        }
        if (es.modil1 > es.modil0) {
            const double z0 = wa + wf + es.modil0 * cs, z1 = wa + wf + es.modil1 * cs, x0 = es.modilX0 * D, x1 = es.modilX1 * D - 0.02 * D;
            const double w = 0.2 * D, pitch = 0.8 * D;
            const std::vector<V2> prof = {{x0, z0}, {x0, z1}, {x1, z1}, {x1, z1 - 0.06 * D}, {x0 + 0.62 * (x1 - x0), z1 - 0.09 * D}, {x0 + 0.3 * (x1 - x0), z0 + 0.06 * D},
                                          {x0 + 0.15 * (x1 - x0), z0}};
            for (double s = margin; s + w <= L - margin + 1e-9; s += pitch) side(k, prof, s, s + w);
        }
    }
    k.place = keepPlace;
    k.group = keep;
    m.ok = true;
    m.height = E * D, m.depth = proj + back;
    m.dims["architrave"] = wa, m.dims["frieze"] = wf, m.dims["cornice"] = wc, m.dims["projection"] = proj;
    return m;
}

Made pediment(Kit& k, const Order& o, double D, double width, double pitchDeg, double depth, bool full)
{
    Made m;
    const double pitch = std::clamp(pitchDeg, 8.0, 35.0) * ON_PI / 180;
    const double wc = o.entablature * o.cornice * D;  // the raking cornice as high as the level one
    std::vector<V2> cf = corniceProfile(o, wc);
    double proj = 0;
    for (const V2& p : cf) proj = std::max(proj, p.x);
    const double hw = width / 2 - proj;  // the raking cornice's foot runs from the frieze line's ends
    if (!(hw > D)) {
        m.why = "a pediment narrower than its cornices";
        return m;
    }
    const double apex = hw * std::tan(pitch);
    const std::string keep = k.group;
    // The tympanum, flush with the frieze, up to the raking cornices' foot.
    k.group = "trim";
    elev(k, {{-hw, 0}, {hw, 0}, {0, apex}}, -depth, 0.0);
    // The raking cornices: the cornice's profile turned to stand square to the slope.
    Ring2 sec;
    sec.push_back({0, -depth});
    for (const V2& p : cf) sec.push_back({p.y, p.x});
    sec.push_back({cf.back().y, -depth});
    k.sweep({P3(-hw, 0, 0), P3(0, 0, apex), P3(hw, 0, 0)}, false, sec, ON_3dVector(0, 1, 0), true);
    // The roof behind it, back to the wall.
    k.group = "roof";
    const double lift = wc / std::cos(pitch);
    elev(k, {{-hw - proj * 0.6, wc}, {hw + proj * 0.6, wc}, {0, apex + lift}}, -depth, -0.02 * D);
    (void)full;
    k.group = keep;
    m.ok = true;
    m.width = width, m.height = apex + lift, m.depth = depth + proj;
    m.dims["apex"] = apex + lift;
    return m;
}

Made balustrade(Kit& k, double L, double H, double ped, bool full, bool light)
{
    Made m;
    if (!(L > 0) || !(H > 0)) {
        m.why = "a balustrade needs a length and a height";
        return m;
    }
    const std::string keep = k.group;
    k.group = "trim";
    const double t = 0.24 * H, plinthH = 0.16 * H, railH = 0.14 * H, d = 0.09 * H;
    k.box(ON_3dPoint(0, -0.55 * t, 0), ON_3dPoint(L, 0.55 * t, plinthH));
    k.box(ON_3dPoint(0, -0.62 * t, H - railH), ON_3dPoint(L, 0.62 * t, H));
    // Pedestals at the ends and about every `ped`.
    std::vector<double> ps{0, L};
    if (ped > 0 && L > 1.5 * ped) {
        const int nb = std::max(1, int(std::lround(L / ped)));
        for (int i = 1; i < nb; ++i) ps.push_back(L * i / nb);
    }
    std::sort(ps.begin(), ps.end());
    const double pw = 1.3 * t;
    for (double x : ps) k.box(ON_3dPoint(std::clamp(x - pw / 2, 0.0, L - pw), -0.6 * t, 0), ON_3dPoint(std::clamp(x - pw / 2, 0.0, L - pw) + pw, 0.6 * t, H));
    const double hb = H - plinthH - railH;
    if (full) {
        const std::vector<V2> vase = {{0.75, 0}, {0.75, 0.07}, {0.55, 0.1}, {1.0, 0.3}, {0.8, 0.5}, {0.42, 0.68}, {0.62, 0.76}, {0.75, 0.88}, {0.75, 1.0}};
        std::vector<V2> prof;
        for (const V2& q : vase) prof.push_back({q.x * d, plinthH + q.y * hb});
        std::vector<V2> lightProf;
        for (const V2& q : std::vector<V2>{{0.75, 0}, {1.0, 0.33}, {0.42, 0.7}, {0.75, 0.88}, {0.75, 1.0}}) lightProf.push_back({q.x * d, plinthH + q.y * hb});
        const double pitch = (light ? 3.4 : 2.6) * d;  // light (a tall building's roof, seen from afar): fewer, plainer balusters
        for (size_t j = 0; j + 1 < ps.size(); ++j) {
            const double a = std::clamp(ps[j] - pw / 2, 0.0, L - pw) + pw, b = std::clamp(ps[j + 1] - pw / 2, 0.0, L - pw);
            const int cnt = int(std::floor((b - a) / pitch));
            if (cnt < 1) continue;
            const double s = (b - a) / cnt;
            for (int i = 0; i < cnt; ++i) k.lathe(ON_3dPoint(a + s * (i + 0.5), 0, 0), light ? lightProf : prof, light ? 4 : 6, light ? ON_PI / 4 : ON_PI / 6);
        }
    } else {
        k.box(ON_3dPoint(0, -0.2 * t, plinthH), ON_3dPoint(L, 0.2 * t, H - railH));
    }
    k.group = keep;
    m.ok = true;
    m.width = L, m.height = H, m.depth = 1.24 * t;
    return m;
}

// ---------------------------------------------------------------- the classical builders

namespace impl {

namespace {

// An arcade (or a blind arcade) of `bays` arches `span` wide between piers or columns `pier` wide, springing at
// `spring`; all in model units. Centred on x = 0, its face at y = 0, `depth` thick.
Made arcade(Kit& k, const std::string& arch, int bays, double span, double pier, double spring, double rise, double depth, const std::string& support,
            double band, bool blind, bool full)
{
    Made m;
    bays = std::clamp(bays, 1, 60);
    const double W = bays * span + (bays + 1) * pier;
    const int pcs = full ? 24 : 10;
    const std::vector<V2> a0 = archCurve(arch, span, rise, pcs);
    double top = 0;
    for (const V2& p : a0) top = std::max(top, p.y);
    const double crown = spring + top, H = crown + band + 0.6 * pier;
    const std::string keep = k.group;
    const double y0 = -depth, y1 = 0;
    // Above the springing: the wall with the arches cut in from below.
    std::vector<V2> wall{{-W / 2, spring}};
    for (int i = 0; i < bays; ++i) {
        const double cx = -W / 2 + pier + span / 2 + i * (span + pier);
        for (const V2& p : a0) wall.push_back({cx + p.x, spring + p.y});
    }
    wall.push_back({W / 2, spring}), wall.push_back({W / 2, H}), wall.push_back({-W / 2, H});
    k.group = "stone";
    elev(k, wall, y0, y1);
    // Below it: piers, or columns with a block over each.
    for (int i = 0; i <= bays; ++i) {
        const double cx = -W / 2 + pier / 2 + i * (span + pier);
        if (support == "column") {
            const double d = pier * 0.62;
            k.group = "column";
            k.lathe(ON_3dPoint(cx, -depth / 2, 0), {{d * 0.7, 0}, {d * 0.7, 0.08 * spring}, {d / 2, 0.1 * spring}, {d / 2 * 0.9, spring - 0.16 * spring}, {d * 0.6, spring - 0.12 * spring}, {d * 0.75, spring - 0.04 * spring}}, full ? 16 : 8);
            k.group = "stone";
            boxC(k, cx, -depth / 2, spring - 0.04 * spring, pier, depth, 0.04 * spring);
        } else {
            k.group = "stone";
            k.box(ON_3dPoint(cx - pier / 2, y0, 0), ON_3dPoint(cx + pier / 2, y1, spring));
            // the impost: a band where the arch springs
            if (full) k.box(ON_3dPoint(cx - pier / 2 - 0.06 * pier, y1 - 0.02 * depth, spring - 0.12 * pier), ON_3dPoint(cx + pier / 2 + 0.06 * pier, y1 + 0.06 * pier, spring));
        }
    }
    // Archivolts round each arch, standing a little proud.
    if (band > 0) {
        k.group = "trim";
        for (int i = 0; i < bays; ++i) {
            const double cx = -W / 2 + pier + span / 2 + i * (span + pier);
            std::vector<ON_3dPoint> path;
            for (const V2& p : a0) path.push_back(ON_3dPoint(cx + p.x, y1, spring + p.y));
            k.sweep(path, false, {{0, -0.02 * depth}, {band, -0.02 * depth}, {band, 0.08 * band}, {0, 0.08 * band}}, ON_3dVector(0, 1, 0), true);
        }
    }
    if (blind) {
        // The wall behind the recesses.
        k.group = "stone";
        k.box(ON_3dPoint(-W / 2, y0 - 0.5 * depth, 0), ON_3dPoint(W / 2, y0, H));
    }
    k.group = keep;
    m.ok = true;
    m.width = W, m.height = H, m.depth = depth;
    m.dims["spring"] = spring, m.dims["crown"] = crown;
    return m;
}

// A window surround round an opening W x H (its sill's middle at the origin, the wall's face y = 0): an architrave band
// `band` wide standing out `proj`, a sill, and a head (none, cornice, triangular, segmental); an arched opening when
// `arch` names an arch.
Made surround(Kit& k, double W, double H, double band, double proj, const std::string& head, const std::string& arch, bool sill, bool key, bool full)
{
    Made m;
    if (!(W > 0) || !(H > W * 0.3)) {
        m.why = "a window surround needs an opening at least as high as a third of its width";
        return m;
    }
    const bool arched = !arch.empty() && arch != "none" && arch != "flat";
    std::vector<V2> outline = arched ? archOpening(arch, W, H - W * 0.5, 0, full ? 16 : 8) : kit::rect(-W / 2, 0, W / 2, H);
    double top = 0;
    for (const V2& p : outline) top = std::max(top, p.y);
    std::vector<ON_3dPoint> path;
    for (const V2& p : outline) path.push_back(ON_3dPoint(p.x, 0, p.y));
    const std::string keep = k.group;
    k.group = "trim";
    // The band: offset outwards from the opening (its loop runs counterclockwise seen from the front: outwards is right).
    const Ring2 sec = full ? Ring2{{0, -0.03 * band}, {band, -0.03 * band}, {band, 0.55 * proj}, {0.75 * band, proj}, {0.1 * band, proj}, {0, 0.6 * proj}}
                           : Ring2{{0, -0.03 * band}, {band, -0.03 * band}, {band, proj}, {0, proj}};
    k.sweep(path, true, sec, ON_3dVector(0, 1, 0), false);
    if (sill) k.box(ON_3dPoint(-W / 2 - 1.3 * band, -0.02 * band, -0.55 * band), ON_3dPoint(W / 2 + 1.3 * band, 1.6 * proj, 0));
    if (key && arched) {
        const double kw = 0.4 * band;
        elev(k, {{-kw, top - 0.2 * band}, {kw, top - 0.2 * band}, {1.4 * kw, top + band * 1.25}, {-1.4 * kw, top + band * 1.25}}, -0.02 * band, 1.4 * proj);
    }
    const double zHead = top + band;
    if (head == "cornice" || head == "triangular" || head == "segmental") {
        // A frieze strip and a small cornice over it, on brackets in full detail.
        const double fh = 0.9 * band, ch = 0.8 * band, ext = 0.5 * band;
        const double x0 = -W / 2 - band - ext, x1 = W / 2 + band + ext;
        k.box(ON_3dPoint(-W / 2 - band, -0.02 * band, zHead), ON_3dPoint(W / 2 + band, proj, zHead + fh));
        const std::vector<V2> cp = corniceProfile(order("tuscan"), ch);
        Ring2 cs{{-0.3 * band, 0}};
        for (const V2& q : cp) cs.push_back({q.x + proj, q.y});
        cs.push_back({-0.3 * band, cp.back().y});
        k.sweep({P3(x0, 0, zHead + fh), P3(x1, 0, zHead + fh)}, false, cs, ON_3dVector(0, 0, 1), false);
        if (full)
            for (int sgn : {-1, 1})
                side(k, {{0, zHead - 1.6 * band}, {proj * 1.6, zHead - 0.2 * band}, {proj * 1.6, zHead + fh}, {0, zHead + fh}}, sgn * (W / 2 + band) - 0.25 * band, sgn * (W / 2 + band) + 0.25 * band);
        double cproj = 0;
        for (const V2& q : cp) cproj = std::max(cproj, q.x);
        const double zc = zHead + fh + ch;
        if (head == "triangular") {
            const double hw = (x1 - x0) / 2, apex = hw * std::tan(22.0 * ON_PI / 180);
            elev(k, {{-hw + cproj, zc}, {hw - cproj, zc}, {0, zc + apex - cproj * 0.4}}, -0.02 * band, proj);
            Ring2 rs{{0, -0.02 * band}, {ch * 0.8, -0.02 * band}, {ch * 0.8, proj + cproj * 0.7}, {0, proj + cproj * 0.4}};
            k.sweep({P3(-hw, 0, zc), P3(0, 0, zc + apex), P3(hw, 0, zc)}, false, rs, ON_3dVector(0, 1, 0), true);
        } else if (head == "segmental") {
            const double hw = (x1 - x0) / 2;
            std::vector<ON_3dPoint> arc;
            const double rise = 0.22 * hw, R = (hw * hw + rise * rise) / (2 * rise), cz = zc + rise - R, a = std::asin(hw / R);
            const int pcs = full ? 10 : 4;
            for (int i = 0; i <= pcs; ++i) {
                const double t = -a + 2 * a * i / pcs;
                arc.push_back(ON_3dPoint(R * std::sin(t), 0, cz + R * std::cos(t)));
            }
            std::vector<V2> fill{{-hw, zc}, {hw, zc}};
            for (int i = pcs; i >= 0; --i) fill.push_back({arc[size_t(i)].x, arc[size_t(i)].z});
            elev(k, fill, -0.02 * band, proj * 0.6);
            Ring2 rs{{0, -0.02 * band}, {ch * 0.8, -0.02 * band}, {ch * 0.8, proj + cproj * 0.7}, {0, proj + cproj * 0.4}};
            k.sweep(arc, false, rs, ON_3dVector(0, 1, 0), true);
        }
        m.dims["head"] = zc - top;
    }
    k.group = keep;
    m.ok = true;
    m.width = W + 2 * band, m.height = top + band, m.depth = proj;
    return m;
}

}  // namespace

// Quoins at a corner: the corner's edge at the origin; one face along -x (the plane y = 0), the other along -y (the
// plane x = 0); blocks of `course` height (a joint `gap` between) alternately long and short on the two faces, standing
// out by `proj`, from 0 to `height`.
Made quoins(Kit& k, double height, double course, double lng, double shrt, double proj, double gap, double depthIn)
{
    Made m;
    if (!(course > 2 * gap) || !(height > course)) {
        m.why = "quoins need courses higher than their joints and a height of a course or more";
        return m;
    }
    const std::string keep = k.group;
    k.group = "stone";
    const int n = int(std::floor((height + gap) / course));
    for (int i = 0; i < n; ++i) {
        const double z0 = i * course, z1 = z0 + course - gap;
        const double la = i % 2 == 0 ? lng : shrt, lb = i % 2 == 0 ? shrt : lng;
        const double t = depthIn;
        // An L in plan round the corner.
        plan(k, {{proj, proj}, {-la, proj}, {-la, -t}, {-t, -t}, {-t, -lb}, {proj, -lb}}, z0, z1);
    }
    k.group = keep;
    m.ok = true;
    m.height = n * course, m.width = lng, m.depth = proj;
    return m;
}

Made buildClassical(const std::string& b, const Values& a, const Ctx& c, Kit& k)
{
    const double M = c.module;
    Made m;
    if (b == "style.order") {
        const Order& o = order(word(a, "order", "tuscan"));
        m = column(k, o, M, num(a, "height", 0), word(a, "base", "auto"), yes(a, "pilaster", false), c.full, whole(a, "flutes", -1));
    } else if (b == "style.entablature") {
        const Order& o = order(word(a, "order", "tuscan"));
        const double L = num(a, "length", 8) * M, back = num(a, "depth", 1) * M;
        m = entablature(k, o, M, {P3(-L / 2, 0, 0), P3(L / 2, 0, 0)}, false, false, back, c.full, {}, num(a, "height", 0));
        m.width = L;
    } else if (b == "style.pediment") {
        const Order& o = order(word(a, "order", "tuscan"));
        m = pediment(k, o, M, num(a, "width", 10) * M, num(a, "pitch", 15), num(a, "depth", 2) * M, c.full);
    } else if (b == "style.cornice") {
        const Order& o = order(word(a, "order", "tuscan"));
        const double L = num(a, "length", 8) * M, h = num(a, "height", 0.7) * M;
        std::vector<V2> f = corniceProfile(o, h);
        Ring2 sec{{-num(a, "depth", 0.5) * M, 0}};
        for (const V2& p : f) sec.push_back(p);
        sec.push_back({-num(a, "depth", 0.5) * M, f.back().y});
        const std::string keep = k.group;
        k.group = "trim";
        k.sweep({P3(-L / 2, 0, 0), P3(L / 2, 0, 0)}, false, sec, ON_3dVector(0, 0, 1), false);
        k.group = keep;
        m.ok = true, m.width = L, m.height = h;
    } else if (b == "style.balustrade") {
        m = balustrade(k, num(a, "length", 12) * M, num(a, "height", 3) * M, num(a, "pedestal", 10) * M, c.full);
    } else if (b == "style.arcade") {
        m = arcade(k, word(a, "arch", "semicircular"), whole(a, "bays", 3), num(a, "span", 4) * M, num(a, "pier", 1) * M, num(a, "spring", 6) * M,
                   num(a, "rise", 0) * M, num(a, "depth", 1.5) * M, word(a, "support", "pier"), num(a, "archivolt", 0.35) * M, yes(a, "blind", false), c.full);
    } else if (b == "style.window_surround") {
        m = surround(k, num(a, "width", 6) * M, num(a, "height", 12) * M, num(a, "band", 1) * M, num(a, "projection", 0.3) * M, word(a, "head", "cornice"),
                     word(a, "arch", "none"), yes(a, "sill", true), yes(a, "keystone", true), c.full);
    } else if (b == "style.quoins") {
        m = quoins(k, num(a, "height", 16) * M, M, num(a, "long", 2.2) * M, num(a, "short", 1.4) * M, num(a, "projection", 0.08) * M, num(a, "joint", 0.06) * M,
                   num(a, "depth", 0.3) * M);
    } else {
        return m;  // not a classical builder
    }
    return m;
}

}  // namespace impl

}  // namespace dn::arch::parts
