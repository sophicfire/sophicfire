// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 48C: the operations of a grammar rule's right side (core/Grammar.h, docs/commands/grammar.md). Our own code.
//   crack     a polygon cut in two by a straight line chosen by the ice-ray rules (no slivers, no sharp corners, the cut
//             not near parallel to the polygon's sides, not near square to the sides it lands on, its ends away from
//             corners and from other joints, the two areas within a balance);
//   obb_split a polygon cut across its oriented box, the long axis first, a seeded step off the middle, pieces too small,
//             too narrow or too thin along the street refused (card 45B's lot split, as a rule);
//   divide    a convex polygon divided across an axis by ratios (bays, a tripartite plan);
//   fill      a gap filled with the circle touching its three sides, leaving three smaller gaps (card 47C's fill);
//   relabel   the same shape under another label.
#include "core/GrammarOps.h"

#include <algorithm>
#include <cmath>
#include <complex>
#include <limits>

#include "core/UrbanPlan.h"

namespace dn::grammar::detail {

namespace {

constexpr double kPi = 3.14159265358979323846;

Vec2 add(Vec2 a, Vec2 b) { return {a.x + b.x, a.y + b.y}; }
Vec2 sub(Vec2 a, Vec2 b) { return {a.x - b.x, a.y - b.y}; }
Vec2 mul(Vec2 a, double s) { return {a.x * s, a.y * s}; }
double dot(Vec2 a, Vec2 b) { return a.x * b.x + a.y * b.y; }
double cross(Vec2 a, Vec2 b) { return a.x * b.y - a.y * b.x; }
double len(Vec2 a) { return std::hypot(a.x, a.y); }
Vec2 lerp(Vec2 a, Vec2 b, double t) { return {a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t}; }

// The angle between two lines (not directions), in degrees from 0 to 90.
double lineAngle(Vec2 a, Vec2 b)
{
    const double la = len(a), lb = len(b);
    if (la <= 0 || lb <= 0) return 0;
    const double c = std::min(1.0, std::fabs(dot(a, b)) / (la * lb));
    return std::acos(c) * 180 / kPi;
}

bool convex(const std::vector<Vec2>& r)
{
    const size_t n = r.size();
    for (size_t i = 0; i < n; ++i) {
        const Vec2 a = r[i], b = r[(i + 1) % n], c = r[(i + 2) % n];
        if (cross(sub(b, a), sub(c, b)) < -1e-12 * (len(sub(b, a)) * len(sub(c, b)) + 1e-300)) return false;
    }
    return true;
}

// Whether segments pq and rs cross at a point inside both (not at their ends).
bool properCross(Vec2 p, Vec2 q, Vec2 r, Vec2 s)
{
    const double d1 = cross(sub(q, p), sub(r, p)), d2 = cross(sub(q, p), sub(s, p));
    const double d3 = cross(sub(s, r), sub(p, r)), d4 = cross(sub(s, r), sub(q, r));
    return ((d1 > 0 && d2 < 0) || (d1 < 0 && d2 > 0)) && ((d3 > 0 && d4 < 0) || (d3 < 0 && d4 > 0));
}

// The ring cut by the chord from `a` on edge i to `b` on edge j (i != j): the piece from a round to b, and the other.
void splitRing(const std::vector<Vec2>& P, int i, Vec2 a, int j, Vec2 b, std::vector<Vec2>& A, std::vector<Vec2>& B)
{
    const int n = int(P.size());
    A.clear(), B.clear();
    A.push_back(a);
    for (int k = (i + 1) % n;; k = (k + 1) % n) {
        A.push_back(P[size_t(k)]);
        if (k == j) break;
    }
    A.push_back(b);
    B.push_back(b);
    for (int k = (j + 1) % n;; k = (k + 1) % n) {
        B.push_back(P[size_t(k)]);
        if (k == i) break;
    }
    B.push_back(a);
}

double compactness(const std::vector<Vec2>& r)
{
    const double p = ringPerimeter(r);
    return p > 0 ? 4 * kPi * std::fabs(ringArea(r)) / (p * p) : 0;
}

// ---------------------------------------------------------------- crack (ice-ray)

bool opCrack(const OpCall& c, OpOut& o)
{
    const Shape& s = c.shape;
    const std::vector<Vec2>& P = s.pts;
    const int n = int(P.size());
    if (s.kind != "polygon" || n < 3) return o.why = "crack takes a polygon", false;
    auto num = [&](const char* k, double f) { return c.num(k, f); };
    const auto minArea = num("min_area", 0), minWidth = num("min_width", 0), minAngle = num("min_angle", 30), parallel = num("parallel", 12),
               square = num("square", 8), gap = num("gap", 0), tries = num("tries", 120), reach = num("reach", 0),
               aspect = num("aspect", 0), relax = num("relax", 0);
    const auto bal = c.nums("balance", {0.28, 0.5});
    for (const auto* v : {&minArea, &minWidth, &minAngle, &parallel, &square, &gap, &tries, &reach, &aspect, &relax})
        if (!*v) return o.why = "a parameter of crack does not work out", false;
    const double balLo = bal.size() > 0 ? bal[0] : 0.28, balHi = bal.size() > 1 ? bal[1] : 0.5;

    auto finish = [&](int i, double t, int j, double u) {
        const Vec2 a = lerp(P[size_t(i)], P[size_t((i + 1) % n)], t), b = lerp(P[size_t(j)], P[size_t((j + 1) % n)], u);
        std::vector<Vec2> A, B;
        splitRing(P, i, a, j, b, A, B);
        if (std::fabs(ringArea(A)) < std::fabs(ringArea(B))) std::swap(A, B);  // the larger first
        Shape x, y;
        x.kind = y.kind = "polygon";
        x.pts = std::move(A), y.pts = std::move(B);
        o.made = {x, y};
        o.lines.push_back(segmentCurve(a, b, "cut"));
        o.chosen = json::Value::object();
        o.chosen.set("edges", json::Value::array({json::Value::number(i), json::Value::number(j)}));
        o.chosen.set("at", json::Value::array({json::Value::number(t), json::Value::number(u)}));
        return true;
    };
    if (c.replay) {
        const json::Value* e = c.replay->get("edges");
        const json::Value* t = c.replay->get("at");
        if (!e || !t || e->items.size() != 2 || t->items.size() != 2) return o.why = "the recorded cut does not read", false;
        const int i = int(e->items[0].n), j = int(e->items[1].n);
        if (i < 0 || j < 0 || i >= n || j >= n || i == j) return o.why = "the recorded cut's sides are not the shape's", false;
        return finish(i, t->items[0].n, j, t->items[1].n);
    }

    // the joints (every live polygon's corners) the ends keep away from, and the cuts nearby a new one should not repeat
    std::vector<Vec2> joints;
    for (const Shape& x : c.state.shapes)
        if (x.live && x.kind == "polygon")
            for (const Vec2& p : x.pts) joints.push_back(p);
    std::vector<std::pair<Vec2, Vec2>> cuts;
    if (*reach > 0)
        for (const Application& a : c.state.derivation)
            for (const ProductCurve& l : a.lines)
                if (!l.isArc) cuts.emplace_back(l.p0, l.p1);
    const bool isConvex = convex(P);
    std::vector<double> edgeLen(static_cast<size_t>(n)), cum(static_cast<size_t>(n) + 1, 0.0);
    for (int k = 0; k < n; ++k) edgeLen[size_t(k)] = len(sub(P[size_t((k + 1) % n)], P[size_t(k)])), cum[size_t(k) + 1] = cum[size_t(k)] + edgeLen[size_t(k)];
    const double perim = cum[size_t(n)];
    const double total = std::fabs(ringArea(P));
    if (!(perim > 0) || !(total > 0)) return o.why = "the polygon has no size", false;

    Rng rng(mix(std::uint64_t(c.state.seed), std::uint64_t(s.id) + 1, textHash(c.rule.name)));
    const double target = rng.range(balLo + 0.35 * (balHi - balLo), balHi);  // this shape's balance, a little uneven
    auto pick = [&](int& e, double& t) {
        const double d = rng.next() * perim;
        e = int(std::upper_bound(cum.begin(), cum.end(), d) - cum.begin()) - 1;
        e = std::clamp(e, 0, n - 1);
        t = edgeLen[size_t(e)] > 0 ? (d - cum[size_t(e)]) / edgeLen[size_t(e)] : 0.5;
    };
    double best = -1e300;
    int bi = -1, bj = -1;
    double bt = 0, bu = 0;
    const int count = std::clamp(int(*tries), 1, 5000);
    // when no cut keeps to the rules, the soft ones (joint gap, parallel, square, balance, aspect, a little of the angle)
    // are eased step by step, `relax` times at most; the pass is recorded
    const int passes = std::clamp(int(*relax), 0, 4);
    int used = 0;
    for (int pass = 0; pass <= passes && bi < 0; ++pass) {
        const double ease = 1 - 0.2 * pass;
        const double G = *gap * ease, PAR = *parallel * ease, SQ = *square * ease, MA = *minAngle * (1 - 0.06 * pass), BL = balLo * ease,
                     AS = *aspect > 0 ? *aspect * (1 + 0.2 * pass) : 0;
        used = pass;
        for (int k = 0; k < count; ++k) {
            int i, j;
            double t, u;
            pick(i, t);
            pick(j, u);
            if (i == j) continue;
            const Vec2 a = lerp(P[size_t(i)], P[size_t((i + 1) % n)], t), b = lerp(P[size_t(j)], P[size_t((j + 1) % n)], u);
            const Vec2 d = sub(b, a);
            if (len(d) <= 1e-9 * std::sqrt(total)) continue;
            // ends away from corners and other joints (no X joints, no stubs)
            bool near = false;
            for (const Vec2& q : joints)
                if (len(sub(q, a)) < G || len(sub(q, b)) < G) near = true;
            if (near) continue;
            // corners: no sharp ones where it lands, and not square either
            const Vec2 ei = sub(P[size_t((i + 1) % n)], P[size_t(i)]), ej = sub(P[size_t((j + 1) % n)], P[size_t(j)]);
            const double ai = lineAngle(ei, d), aj = lineAngle(ej, d);
            if (ai < MA || aj < MA || ai > 90 - SQ || aj > 90 - SQ) continue;
            // not near parallel to any other side
            bool par = false;
            for (int e = 0; e < n && !par; ++e)
                if (e != i && e != j && lineAngle(sub(P[size_t((e + 1) % n)], P[size_t(e)]), d) < PAR) par = true;
            if (par) continue;
            // nor to a cut close by
            if (*reach > 0) {
                const Vec2 m = lerp(a, b, 0.5);
                for (const auto& [p, q] : cuts) {
                    const Vec2 pq = sub(q, p);
                    const double L2 = dot(pq, pq);
                    const double tt = L2 > 0 ? std::clamp(dot(sub(m, p), pq) / L2, 0.0, 1.0) : 0;
                    if (len(sub(m, lerp(p, q, tt))) < *reach && lineAngle(pq, d) < PAR) {
                        par = true;
                        break;
                    }
                }
                if (par) continue;
            }
            if (!isConvex) {  // inside a polygon that is not convex: no crossing, the middle inside
                bool crosses = false;
                for (int e = 0; e < n && !crosses; ++e)
                    if (e != i && e != j && properCross(a, b, P[size_t(e)], P[size_t((e + 1) % n)])) crosses = true;
                if (crosses || !pointInRing(P, lerp(a, b, 0.5))) continue;
            }
            std::vector<Vec2> A, B;
            splitRing(P, i, a, j, b, A, B);
            const double aa = std::fabs(ringArea(A)), ab = std::fabs(ringArea(B));
            const double f = std::min(aa, ab) / total;
            if (f < BL || f > balHi + 1e-12) continue;
            if (std::min(aa, ab) < *minArea) continue;
            if (ringWidth(A) < *minWidth || ringWidth(B) < *minWidth) continue;
            if (AS > 0 && (ringLength(A) > AS * ringWidth(A) || ringLength(B) > AS * ringWidth(B))) continue;  // no long thin pieces
            const double comp = std::min(compactness(A), compactness(B));
            const double corner = std::min(std::min(ai, aj), 60.0) / 60;
            const double score = comp + 0.4 * corner - 1.5 * std::fabs(f - target) + 0.3 * rng.next();
            if (score > best) best = score, bi = i, bj = j, bt = t, bu = u;
        }
    }
    if (bi < 0) return o.why = "no cut keeps to the rules (the shape stays whole)", false;
    finish(bi, bt, bj, bu);
    if (used > 0) o.chosen.set("relaxed", json::Value::number(used));
    return true;
}

// ---------------------------------------------------------------- obb_split (card 45B's lots)

urban::Region regionOf(const std::vector<Vec2>& pts)
{
    urban::Region r;
    for (const Vec2& p : pts) r.outer.emplace_back(p.x, p.y);
    return r;
}

std::vector<Vec2> ptsOf(const urban::Ring& r)
{
    std::vector<Vec2> v;
    for (const auto& p : r) v.push_back({p.x, p.y});
    return v;
}

// The pieces of the line through p along dir inside the ring.
std::vector<std::pair<Vec2, Vec2>> chords(const std::vector<Vec2>& P, Vec2 p, Vec2 dir)
{
    std::vector<double> ts;
    const size_t n = P.size();
    for (size_t k = 0; k < n; ++k) {
        const Vec2 a = P[k], b = P[(k + 1) % n], e = sub(b, a);
        const double den = cross(dir, e);
        if (std::fabs(den) < 1e-15) continue;
        const double t = cross(sub(a, p), e) / den, u = cross(sub(a, p), dir) / den;
        if (u >= -1e-12 && u <= 1 + 1e-12) ts.push_back(t);
    }
    std::sort(ts.begin(), ts.end());
    std::vector<std::pair<Vec2, Vec2>> out;
    for (size_t k = 0; k + 1 < ts.size(); ++k) {
        if (ts[k + 1] - ts[k] < 1e-12) continue;
        const Vec2 a = add(p, mul(dir, ts[k])), b = add(p, mul(dir, ts[k + 1]));
        if (pointInRing(P, lerp(a, b, 0.5))) out.emplace_back(a, b);
    }
    return out;
}

bool opObbSplit(const OpCall& c, OpOut& o)
{
    const Shape& s = c.shape;
    if (s.kind != "polygon" || s.pts.size() < 3) return o.why = "obb_split takes a polygon", false;
    const auto target = c.num("target_area", 900), minFront = c.num("min_frontage", 14), part = c.num("part", 0.3), aspect = c.num("aspect", 3.5),
               narrow = c.num("narrow", 0.8), jitterPart = c.num("jitter", 0.24);
    for (const auto* v : {&target, &minFront, &part, &aspect, &narrow, &jitterPart})
        if (!*v) return o.why = "a parameter of obb_split does not work out", false;
    std::vector<urban::Seg> street;
    for (const auto& [a, b] : c.state.streets) street.push_back({urban::Pt(a.x, a.y), urban::Pt(b.x, b.y)});
    const double eps = c.state.eps;
    auto frontage = [&](const urban::Region& g) {
        const auto f = urban::frontEdges(g.outer, street, eps);
        double l = 0;
        for (size_t i = 0; i < f.size(); ++i)
            if (f[i]) {
                const auto d = g.outer[(i + 1) % g.outer.size()] - g.outer[i];
                l += std::sqrt(d.x * d.x + d.y * d.y);
            }
        return l;
    };
    const urban::Region r = regionOf(s.pts);
    const urban::Obb ob = urban::orientedBox(r.outer);
    const ON_2dVector v(-ob.u.y, ob.u.x);
    const urban::Pt cen = urban::centroid(r.outer);
    const int only = c.replay ? int(c.replay->num("axis", -1)) : -1;
    for (int axis = 0; axis < 2; ++axis) {
        if (only >= 0 && axis != only) continue;
        const ON_2dVector along = axis == 0 ? ob.u : v;
        const double half = axis == 0 ? ob.hu : ob.hv;
        // the same seeded step off the middle as card 45B (a function of the seed, the depth and where the piece is)
        double jitter = 0;
        if (c.state.seed != 0) {
            std::uint64_t z = std::uint64_t(c.state.seed) * 0x9E3779B97F4A7C15ull + std::uint64_t(s.depth * 2 + axis) * 0xBF58476D1CE4E5B9ull +
                              std::uint64_t((long long)std::llround(cen.x * 7 + cen.y * 13)) * 0x94D049BB133111EBull;
            z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
            z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
            z ^= z >> 31;
            jitter = (double(z >> 11) / double(1ull << 53) - 0.5) * *jitterPart * half;
        }
        const urban::Pt through(ob.c.x + along.x * jitter, ob.c.y + along.y * jitter);
        const ON_2dVector dir = axis == 0 ? v : ob.u;
        auto pieces = urban::splitByLine(r, through, dir, eps);
        if (pieces.size() < 2) continue;
        bool ok = true;
        for (const urban::Region& g : pieces)
            if (frontage(g) < *minFront || g.area() < *target * *part || [&] {
                    const urban::Obb q = urban::orientedBox(g.outer);
                    return q.hu > *aspect * q.hv || 2 * q.hv < *narrow * *minFront;
                }()) {
                ok = false;
                break;
            }
        if (!ok) continue;
        for (const urban::Region& g : pieces) {
            Shape x;
            x.kind = "polygon";
            x.pts = ptsOf(g.outer);
            x.street = urban::frontEdges(g.outer, street, eps);
            o.made.push_back(std::move(x));
        }
        for (const auto& [a, b] : chords(s.pts, {through.x, through.y}, {dir.x, dir.y})) o.lines.push_back(segmentCurve(a, b, "cut"));
        o.chosen = json::Value::object();
        o.chosen.set("axis", json::Value::number(axis));
        return true;
    }
    return o.why = "no split leaves pieces wide, deep and big enough", false;
}

// ---------------------------------------------------------------- divide

// The convex ring clipped to the side of the line through p where dot(x - p, nrm) >= 0.
std::vector<Vec2> clipHalf(const std::vector<Vec2>& P, Vec2 p, Vec2 nrm)
{
    std::vector<Vec2> out;
    const size_t n = P.size();
    for (size_t k = 0; k < n; ++k) {
        const Vec2 a = P[k], b = P[(k + 1) % n];
        const double da = dot(sub(a, p), nrm), db = dot(sub(b, p), nrm);
        if (da >= 0) out.push_back(a);
        if ((da >= 0) != (db >= 0)) out.push_back(lerp(a, b, da / (da - db)));
    }
    // points closer than a hair are one
    std::vector<Vec2> clean;
    for (const Vec2& q : out)
        if (clean.empty() || len(sub(q, clean.back())) > 1e-12) clean.push_back(q);
    if (clean.size() > 1 && len(sub(clean.front(), clean.back())) <= 1e-12) clean.pop_back();
    return clean;
}

bool opDivide(const OpCall& c, OpOut& o)
{
    const Shape& s = c.shape;
    if (s.kind != "polygon" || s.pts.size() < 3) return o.why = "divide takes a polygon", false;
    if (!convex(s.pts)) return o.why = "divide takes a convex polygon", false;
    const std::vector<double> ratios = c.nums("ratios", {1, 1});
    double sum = 0;
    for (double r : ratios) {
        if (!(r > 0)) return o.why = "divide's ratios must be above 0", false;
        sum += r;
    }
    if (ratios.size() < 2) return o.why = "divide wants two ratios or more", false;
    const std::string axis = c.rule.params.str("axis", "long");
    Vec2 u{1, 0};
    if (axis == "y") u = {0, 1};
    else if (axis == "long" || axis == "short") {
        std::vector<urban::Pt> pts;
        for (const Vec2& p : s.pts) pts.emplace_back(p.x, p.y);
        const urban::Obb ob = urban::orientedBox(pts);
        u = {ob.u.x, ob.u.y};
        if (axis == "short") u = {-u.y, u.x};
    } else if (axis != "x")
        return o.why = "divide's axis: long, short, x or y", false;
    double lo = 1e300, hi = -1e300;
    for (const Vec2& p : s.pts) lo = std::min(lo, dot(p, u)), hi = std::max(hi, dot(p, u));
    double at = 0;
    for (size_t k = 0; k < ratios.size(); ++k) {
        const double a = lo + (hi - lo) * at / sum, b = lo + (hi - lo) * (at + ratios[k]) / sum;
        at += ratios[k];
        std::vector<Vec2> piece = clipHalf(s.pts, mul(u, a), u);
        piece = clipHalf(piece, mul(u, b), mul(u, -1));
        if (piece.size() < 3) return o.why = "a part came out empty", false;
        Shape x;
        x.kind = "polygon";
        x.pts = std::move(piece);
        o.made.push_back(std::move(x));
        if (k + 1 < ratios.size())
            for (const auto& [p, q] : chords(s.pts, mul(u, b), {-u.y, u.x})) o.lines.push_back(segmentCurve(p, q, "cut"));
    }
    o.chosen = json::Value::object();
    o.chosen.set("parts", json::Value::number(double(ratios.size())));
    return true;
}

// ---------------------------------------------------------------- fill (the circle in a gap)

// The circles touching all three of three touching circles (Descartes' theorem, both signs, checked).
std::vector<Circle> soddy(const Circle& a, const Circle& b, const Circle& c)
{
    using C = std::complex<double>;
    const double k1 = (a.container ? -1 : 1) / a.r, k2 = (b.container ? -1 : 1) / b.r, k3 = (c.container ? -1 : 1) / c.r;
    const C z1(a.c.x, a.c.y), z2(b.c.x, b.c.y), z3(c.c.x, c.c.y);
    const double root = std::sqrt(std::max(0.0, k1 * k2 + k2 * k3 + k3 * k1));
    const C zroot = std::sqrt(k1 * k2 * z1 * z2 + k2 * k3 * z2 * z3 + k3 * k1 * z3 * z1);
    std::vector<Circle> out;
    for (int sk : {1, -1})
        for (int sz : {1, -1}) {
            const double k4 = k1 + k2 + k3 + sk * 2 * root;
            if (!(k4 > 1e-300)) continue;  // a line or a circle holding them
            const C z4 = (k1 * z1 + k2 * z2 + k3 * z3 + double(sz) * 2.0 * zroot) / k4;
            Circle x;
            x.c = {z4.real(), z4.imag()};
            x.r = 1 / k4;
            bool ok = true;
            for (const Circle* t : {&a, &b, &c}) {
                const double d = len(sub(x.c, t->c));
                const double want = t->container ? t->r - x.r : t->r + x.r;
                if (std::fabs(d - want) > 1e-7 * (t->r + x.r)) ok = false;
            }
            if (ok) out.push_back(x);
        }
    return out;
}

bool opFill(const OpCall& c, OpOut& o)
{
    const Shape& s = c.shape;
    if (s.kind != "gap" || s.sides.size() != 3) return o.why = "fill takes a gap", false;
    const auto minR = c.num("min_radius", 0);
    if (!minR) return o.why = "fill's min_radius does not work out", false;
    const Circle &A = s.sides[0], &B = s.sides[1], &Cc = s.sides[2];
    Circle x;
    if (c.replay) {
        const json::Value* p = c.replay->get("c");
        if (!p || p->items.size() != 2) return o.why = "the recorded circle does not read", false;
        x.c = {p->items[0].n, p->items[1].n};
        x.r = c.replay->num("r", 0);
    } else {
        // the one in this gap: nearest the middle of its three touching points (as card 47C's fill)
        const Vec2 t1 = touchPoint(A, B), t2 = touchPoint(B, Cc), t3 = touchPoint(Cc, A);
        const Vec2 m{(t1.x + t2.x + t3.x) / 3, (t1.y + t2.y + t3.y) / 3};
        const auto cand = soddy(A, B, Cc);
        if (cand.empty()) return o.why = "the gap's circles do not touch", false;
        double bd = 1e300;
        for (const Circle& k : cand)
            if (len(sub(k.c, m)) < bd) bd = len(sub(k.c, m)), x = k;
    }
    if (x.r < *minR) return o.why = "the circle would be smaller than min_radius", false;
    Shape circle;
    circle.kind = "circle";
    circle.circle = x;
    o.made.push_back(circle);
    for (const auto& [p, q] : std::vector<std::pair<Circle, Circle>>{{A, B}, {B, Cc}, {Cc, A}}) {
        Shape g;
        g.kind = "gap";
        g.sides = {p, q, x};
        o.made.push_back(std::move(g));
    }
    o.lines.push_back(circleCurve(x.c, x.r, "circle"));
    o.chosen = json::Value::object();
    o.chosen.set("c", json::Value::array({json::Value::number(x.c.x), json::Value::number(x.c.y)}));
    o.chosen.set("r", json::Value::number(x.r));
    return true;
}

// ---------------------------------------------------------------- relabel

bool opRelabel(const OpCall& c, OpOut& o)
{
    Shape x = c.shape;
    x.live = true;
    x.label.clear();  // the rule's label
    o.made.push_back(std::move(x));
    return true;
}

}  // namespace

std::uint64_t mix(std::uint64_t a, std::uint64_t b, std::uint64_t c)
{
    std::uint64_t z = a * 0x9E3779B97F4A7C15ull + b * 0xBF58476D1CE4E5B9ull + c * 0x94D049BB133111EBull + 0x2545F4914F6CDD1Dull;
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
    return z ^ (z >> 31);
}
double unit01(std::uint64_t h) { return double(h >> 11) / double(1ull << 53); }
std::uint64_t textHash(const std::string& s)
{
    std::uint64_t h = 1469598103934665603ull;
    for (unsigned char ch : s) h = (h ^ ch) * 1099511628211ull;
    return h;
}
double Rng::next()
{
    state += 0x9E3779B97F4A7C15ull;
    return unit01(mix(state));
}
double Rng::range(double lo, double hi) { return lo + (hi - lo) * next(); }

OpFn opFunction(const std::string& name)
{
    if (name == "crack") return opCrack;
    if (name == "obb_split") return opObbSplit;
    if (name == "divide") return opDivide;
    if (name == "fill") return opFill;
    if (name == "relabel") return opRelabel;
    return nullptr;
}

double ringArea(const std::vector<Vec2>& r)
{
    double a = 0;
    for (size_t i = 0; i < r.size(); ++i) a += cross(r[i], r[(i + 1) % r.size()]);
    return a / 2;
}

Vec2 ringCentroid(const std::vector<Vec2>& r)
{
    double a = 0, x = 0, y = 0;
    for (size_t i = 0; i < r.size(); ++i) {
        const Vec2 p = r[i], q = r[(i + 1) % r.size()];
        const double k = cross(p, q);
        a += k, x += (p.x + q.x) * k, y += (p.y + q.y) * k;
    }
    if (std::fabs(a) < 1e-300) return r.empty() ? Vec2{} : r[0];
    return {x / (3 * a), y / (3 * a)};
}

double ringPerimeter(const std::vector<Vec2>& r)
{
    double p = 0;
    for (size_t i = 0; i < r.size(); ++i) p += len(sub(r[(i + 1) % r.size()], r[i]));
    return p;
}

double ringWidth(const std::vector<Vec2>& r)
{
    // the least, over the sides, of the farthest corner from that side's line (exact for a convex ring)
    double w = 1e300;
    const size_t n = r.size();
    for (size_t i = 0; i < n; ++i) {
        const Vec2 a = r[i], e = sub(r[(i + 1) % n], a);
        const double L = len(e);
        if (L <= 0) continue;
        double far = 0;
        for (const Vec2& p : r) far = std::max(far, std::fabs(cross(e, sub(p, a))) / L);
        w = std::min(w, far);
    }
    return w == 1e300 ? 0 : w;
}

double ringLength(const std::vector<Vec2>& r)
{
    std::vector<urban::Pt> pts;
    for (const Vec2& p : r) pts.emplace_back(p.x, p.y);
    return 2 * urban::orientedBox(pts).hu;
}

bool pointInRing(const std::vector<Vec2>& r, Vec2 p)
{
    bool in = false;
    for (size_t i = 0, j = r.size() - 1; i < r.size(); j = i++) {
        const Vec2 a = r[i], b = r[j];
        if ((a.y > p.y) != (b.y > p.y) && p.x < (b.x - a.x) * (p.y - a.y) / (b.y - a.y) + a.x) in = !in;
    }
    return in;
}

Vec2 touchPoint(const Circle& a, const Circle& b)
{
    Vec2 d = sub(b.c, a.c);
    const double L = len(d);
    if (L <= 0) return a.c;
    d = mul(d, 1 / L);
    if (b.container) return sub(b.c, mul(d, b.r));  // a inside b: on b, on the far side from a's centre
    return add(a.c, mul(d, a.r));                    // outside each other, or b inside a: on a towards b
}

double gapArea(const std::vector<Circle>& sides)
{
    if (sides.size() != 3) return 0;
    // the outline: from each touching point to the next along the circle between them, the short way round
    std::vector<Vec2> ring;
    const Vec2 t[3] = {touchPoint(sides[0], sides[1]), touchPoint(sides[1], sides[2]), touchPoint(sides[2], sides[0])};
    for (int k = 0; k < 3; ++k) {
        const Circle& c = sides[size_t((k + 1) % 3)];  // between t[k] and t[k+1] runs circle k+1
        const Vec2 p = t[k], q = t[(k + 1) % 3];
        double a0 = std::atan2(p.y - c.c.y, p.x - c.c.x), a1 = std::atan2(q.y - c.c.y, q.x - c.c.x);
        double sw = a1 - a0;
        while (sw > kPi) sw -= 2 * kPi;
        while (sw < -kPi) sw += 2 * kPi;
        for (int i = 0; i < 16; ++i) ring.push_back({c.c.x + c.r * std::cos(a0 + sw * i / 16), c.c.y + c.r * std::sin(a0 + sw * i / 16)});
    }
    return std::fabs(ringArea(ring));
}

ProductCurve segmentCurve(Vec2 a, Vec2 b, const std::string& key)
{
    ProductCurve c;
    c.key = key;
    c.isArc = false;
    c.p0 = a, c.p1 = b;
    return c;
}

ProductCurve circleCurve(Vec2 c, double r, const std::string& key)
{
    ProductCurve k;
    k.key = key;
    k.isArc = true;
    k.full = true;
    k.c = c, k.r = r;
    k.a0 = 0, k.sweep = 2 * kPi;
    return k;
}

}  // namespace dn::grammar::detail
