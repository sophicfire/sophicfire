// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 47C: trimmed tracery bars (core/TraceryBars.h). Our own planar arrangement of circles and lines and our own
// mitred offset of its faces; exact arcs throughout.
#include "core/TraceryBars.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <optional>
#include <tuple>
#include <sstream>
#include <unordered_map>

#include "core/ExtrudeSrf.h"
#include "core/SurfaceTools.h"

namespace dn::tracery {

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr double kTau = 2 * kPi;

Vec2 operator+(Vec2 a, Vec2 b) { return {a.x + b.x, a.y + b.y}; }
Vec2 operator-(Vec2 a, Vec2 b) { return {a.x - b.x, a.y - b.y}; }
Vec2 operator*(Vec2 a, double s) { return {a.x * s, a.y * s}; }
double dot(Vec2 a, Vec2 b) { return a.x * b.x + a.y * b.y; }
double cross(Vec2 a, Vec2 b) { return a.x * b.y - a.y * b.x; }
double len(Vec2 a) { return std::hypot(a.x, a.y); }
double dist(Vec2 a, Vec2 b) { return len(a - b); }
Vec2 unit(Vec2 a)
{
    const double l = len(a);
    return l > 0 ? a * (1 / l) : Vec2{1, 0};
}
Vec2 leftNormal(Vec2 d) { return {-d.y, d.x}; }
Vec2 polar(Vec2 c, double r, double a) { return {c.x + r * std::cos(a), c.y + r * std::sin(a)}; }
double angleOf(Vec2 c, Vec2 p) { return std::atan2(p.y - c.y, p.x - c.x); }
// a into [0, 2π)
double wrap(double a)
{
    a = std::fmod(a, kTau);
    if (a < 0) a += kTau;
    if (a >= kTau) a -= kTau;
    return a;
}
// a into (lo, lo + 2π]
double wrapAbove(double a, double lo)
{
    while (a <= lo) a += kTau;
    while (a > lo + kTau) a -= kTau;
    return a;
}

// ---------------------------------------------------------------- supports: circles and lines

struct Support {
    bool arc = true;
    Vec2 c;       // circle: centre; line: a point on it
    double r = 0; // circle
    Vec2 dir;     // line: unit direction
};

// Where two supports meet (two points, one where they touch, none). `tolT`: how near counts as touching.
std::vector<Vec2> meet(const Support& a, const Support& b, double tolT)
{
    std::vector<Vec2> out;
    if (a.arc && b.arc) {
        const Vec2 d = b.c - a.c;
        const double D = len(d);
        if (D < tolT) return out;  // the same centre: none (or the same circle)
        const Vec2 u = d * (1 / D);
        if (std::fabs(D - (a.r + b.r)) <= tolT) return {a.c + u * a.r};
        if (std::fabs(D - std::fabs(a.r - b.r)) <= tolT) return {a.r > b.r ? a.c + u * a.r : a.c - u * a.r};
        if (D > a.r + b.r || D < std::fabs(a.r - b.r)) return out;
        const double x = (D * D + a.r * a.r - b.r * b.r) / (2 * D);
        const double h = std::sqrt(std::max(0.0, a.r * a.r - x * x));
        const Vec2 m = a.c + u * x, n = leftNormal(u);
        return {m + n * h, m - n * h};
    }
    if (!a.arc && !b.arc) {
        const double den = cross(a.dir, b.dir);
        if (std::fabs(den) < 1e-14) return out;
        const double t = cross(b.c - a.c, b.dir) / den;
        return {a.c + a.dir * t};
    }
    const Support& c = a.arc ? a : b;
    const Support& l = a.arc ? b : a;
    const double t = dot(c.c - l.c, l.dir);
    const Vec2 foot = l.c + l.dir * t;
    const double h = dist(foot, c.c);
    if (std::fabs(h - c.r) <= tolT) return {c.c + unit(foot - c.c) * c.r};
    if (h > c.r) return out;
    const double s = std::sqrt(std::max(0.0, c.r * c.r - h * h));
    return {foot + l.dir * s, foot - l.dir * s};
}

// ---------------------------------------------------------------- the arrangement

struct Curve {
    Support s;
    bool full = false;
    double a0 = 0, sweep = 0;  // arc: start angle, sweep (> 0)
    Vec2 p0, p1;               // segment
    double length = 0;         // segment
    double hw = 0;             // card 47D: its half bar width
    int src = -1;              // card 47D: which input curve it is
    Vec2 at(double t) const { return s.arc ? polar(s.c, s.r, a0 + t) : p0 + s.dir * t; }
    double extent() const { return s.arc ? sweep : length; }
};

Curve curveOf(const ProductCurve& pc)
{
    Curve c;
    if (pc.isArc) {
        c.s = {true, pc.c, pc.r, {}};
        c.full = pc.full || std::fabs(std::fabs(pc.sweep) - kTau) < 1e-12;
        c.a0 = pc.sweep < 0 ? pc.a0 + pc.sweep : pc.a0;
        c.sweep = c.full ? kTau : std::fabs(pc.sweep);
        if (c.full) c.a0 = 0;
    } else {
        c.s = {false, pc.p0, 0, unit(pc.p1 - pc.p0)};
        c.p0 = pc.p0;
        c.p1 = pc.p1;
        c.length = dist(pc.p0, pc.p1);
    }
    return c;
}

// The parameter of a point on a curve (angle past a0, or length past p0), or nothing when it is not on the curve.
std::optional<double> paramOn(const Curve& c, Vec2 p, double tol)
{
    if (c.s.arc) {
        if (std::fabs(dist(p, c.s.c) - c.s.r) > tol * 10) return std::nullopt;
        double t = wrap(angleOf(c.s.c, p) - c.a0);
        if (c.full) return t;
        const double at = tol / c.s.r;
        if (t <= c.sweep + at) return std::min(t, c.sweep);
        if (t >= kTau - at) return 0.0;
        return std::nullopt;
    }
    const double t = dot(p - c.p0, c.s.dir);
    if (std::fabs(cross(c.s.dir, p - c.p0)) > tol * 10) return std::nullopt;
    if (t < -tol || t > c.length + tol) return std::nullopt;
    return std::clamp(t, 0.0, c.length);
}

struct Edge {
    int curve = -1;
    int a = -1, b = -1;
    double t0 = 0, t1 = 0;
};

struct Arrangement {
    std::vector<Curve> curves;
    std::vector<Vec2> verts;
    std::vector<Edge> edges;
    std::vector<std::vector<int>> out;  // per vertex: outgoing half-edges in counter-clockwise order
    std::vector<int> next;              // per half-edge
    double scale = 1, tolT = 1e-9, tolM = 1e-8;
    std::unordered_map<long long, std::vector<int>> grid;  // card 47D: vertices by cell, so finding one is quick
    double cell = 1;

    int tail(int h) const { return h % 2 ? edges[size_t(h / 2)].b : edges[size_t(h / 2)].a; }
    int head(int h) const { return h % 2 ? edges[size_t(h / 2)].a : edges[size_t(h / 2)].b; }

    static long long cellKey(long long i, long long j) { return i * 2000003LL + j; }
    int vertex(Vec2 p)
    {
        const long long ci = (long long)std::floor(p.x / cell), cj = (long long)std::floor(p.y / cell);
        for (long long di = -1; di <= 1; ++di)
            for (long long dj = -1; dj <= 1; ++dj) {
                auto it = grid.find(cellKey(ci + di, cj + dj));
                if (it == grid.end()) continue;
                for (int i : it->second)
                    if (dist(verts[size_t(i)], p) <= tolM) return i;
            }
        verts.push_back(p);
        grid[cellKey(ci, cj)].push_back(int(verts.size() - 1));
        return int(verts.size() - 1);
    }

    // Leaving the tail of half-edge h: its direction and its signed curvature (positive: turning left).
    std::pair<Vec2, double> leaving(int h) const
    {
        const Edge& e = edges[size_t(h / 2)];
        const Curve& c = curves[size_t(e.curve)];
        const bool fwd = h % 2 == 0;
        if (!c.s.arc) return {fwd ? c.s.dir : c.s.dir * -1, 0.0};
        const double th = c.a0 + (fwd ? e.t0 : e.t1);
        const Vec2 t{-std::sin(th), std::cos(th)};
        return {fwd ? t : t * -1, (fwd ? 1 : -1) / c.s.r};
    }
};

double cycleArea(const Arrangement& A, const std::vector<int>& cyc)
{
    double a = 0;
    for (int h : cyc) {
        const Edge& e = A.edges[size_t(h / 2)];
        const Curve& c = A.curves[size_t(e.curve)];
        const bool fwd = h % 2 == 0;
        if (!c.s.arc) {
            const Vec2 p = c.at(fwd ? e.t0 : e.t1), q = c.at(fwd ? e.t1 : e.t0);
            a += cross(p, q) / 2;
            continue;
        }
        const double th0 = c.a0 + e.t0, th1 = c.a0 + e.t1, r = c.s.r;
        const double fw = 0.5 * (r * c.s.c.x * (std::sin(th1) - std::sin(th0)) - r * c.s.c.y * (std::cos(th1) - std::cos(th0)) + r * r * (th1 - th0));
        a += fwd ? fw : -fw;
    }
    return a;
}

Arrangement arrange(const std::vector<ProductCurve>& in, const std::vector<double>& hws = {})
{
    Arrangement A;
    double x0 = 1e300, y0 = 1e300, x1 = -1e300, y1 = -1e300;
    for (size_t ii = 0; ii < in.size(); ++ii) {
        const ProductCurve& pc = in[ii];
        Curve c = curveOf(pc);
        c.hw = ii < hws.size() ? hws[ii] : 0;
        c.src = int(ii);
        if (c.s.arc ? !(c.s.r > 0) || !(c.sweep > 1e-12) : !(c.length > 0)) continue;
        // the same curve twice (arrays and mirrors may make one twice): once
        bool twice = false;
        for (const Curve& d : A.curves) {
            if (d.s.arc != c.s.arc) continue;
            if (c.s.arc)
                twice = twice || (dist(d.s.c, c.s.c) < 1e-9 && std::fabs(d.s.r - c.s.r) < 1e-9 && std::fabs(d.sweep - c.sweep) < 1e-9 &&
                                  (c.full || std::fabs(wrap(d.a0 - c.a0 + 1e-12) - 1e-12) < 1e-9));
            else
                twice = twice || (dist(d.p0, c.p0) < 1e-9 && dist(d.p1, c.p1) < 1e-9) || (dist(d.p0, c.p1) < 1e-9 && dist(d.p1, c.p0) < 1e-9);
        }
        if (twice) continue;
        A.curves.push_back(c);
        if (c.s.arc) {
            x0 = std::min(x0, c.s.c.x - c.s.r), x1 = std::max(x1, c.s.c.x + c.s.r);
            y0 = std::min(y0, c.s.c.y - c.s.r), y1 = std::max(y1, c.s.c.y + c.s.r);
        } else
            for (Vec2 p : {c.p0, c.p1}) x0 = std::min(x0, p.x), x1 = std::max(x1, p.x), y0 = std::min(y0, p.y), y1 = std::max(y1, p.y);
    }
    if (A.curves.empty()) return A;
    A.scale = std::max(1e-9, std::hypot(x1 - x0, y1 - y0));
    A.tolT = 1e-8 * A.scale;
    A.tolM = 1e-8 * A.scale;
    A.cell = std::max(A.tolM * 4, 1e-6 * A.scale);
    const size_t n = A.curves.size();
    // card 47D: each curve's box, so curves far apart are not tried against each other (fields have many)
    std::vector<std::array<double, 4>> box(n);
    for (size_t i = 0; i < n; ++i) {
        const Curve& c = A.curves[i];
        if (c.s.arc) box[i] = {c.s.c.x - c.s.r, c.s.c.y - c.s.r, c.s.c.x + c.s.r, c.s.c.y + c.s.r};
        else box[i] = {std::min(c.p0.x, c.p1.x), std::min(c.p0.y, c.p1.y), std::max(c.p0.x, c.p1.x), std::max(c.p0.y, c.p1.y)};
    }
    const double slack = 1e-7 * A.scale;
    std::vector<std::vector<std::pair<double, int>>> marks(n);
    auto mark = [&](size_t i, Vec2 p) {
        auto t = paramOn(A.curves[i], p, A.tolM);
        if (t) marks[i].push_back({*t, A.vertex(p)});
    };
    for (size_t i = 0; i < n; ++i) {
        const Curve& c = A.curves[i];
        if (!c.full) {
            marks[i].push_back({0.0, A.vertex(c.at(0))});
            marks[i].push_back({c.extent(), A.vertex(c.at(c.extent()))});
        }
    }
    for (size_t i = 0; i < n; ++i)
        for (size_t j = i + 1; j < n; ++j) {
            if (box[i][0] > box[j][2] + slack || box[j][0] > box[i][2] + slack || box[i][1] > box[j][3] + slack || box[j][1] > box[i][3] + slack)
                continue;
            for (Vec2 p : meet(A.curves[i].s, A.curves[j].s, A.tolT)) {
                if (!paramOn(A.curves[i], p, A.tolM) || !paramOn(A.curves[j], p, A.tolM)) continue;
                mark(i, p);
                mark(j, p);
            }
        }
    // a curve's ends where they lie on another curve (a segment ending on a circle: the meeting point found above may
    // stand a hair off its end; the merge takes care of it)
    for (size_t i = 0; i < n; ++i) {
        auto& m = marks[i];
        const Curve& c = A.curves[i];
        if (c.full && m.empty()) m.push_back({0.0, A.vertex(c.at(0))});
        std::sort(m.begin(), m.end());
        std::vector<std::pair<double, int>> u;
        for (const auto& x : m)
            if (u.empty() || u.back().second != x.second) u.push_back(x);
        if (c.full && u.size() > 1 && u.front().second == u.back().second) u.pop_back();
        const double minLen = A.tolM;
        auto lenOf = [&](double t0, double t1) { return c.s.arc ? (t1 - t0) * c.s.r : t1 - t0; };
        for (size_t k = 0; k + 1 < u.size(); ++k)
            if (lenOf(u[k].first, u[k + 1].first) > minLen) A.edges.push_back({int(i), u[k].second, u[k + 1].second, u[k].first, u[k + 1].first});
        if (c.full && !u.empty()) {
            const double t0 = u.back().first, t1 = u.front().first + kTau;
            if (lenOf(t0, t1) > minLen) A.edges.push_back({int(i), u.back().second, u.front().second, t0, t1});
        }
    }
    // around each vertex, counter-clockwise: by direction, then (leaving the same way) the more left-turning later
    A.out.assign(A.verts.size(), {});
    for (int h = 0; h < int(A.edges.size() * 2); ++h) A.out[size_t(A.tail(h))].push_back(h);
    for (auto& o : A.out) {
        std::vector<std::tuple<double, double, int>> k;
        for (int h : o) {
            auto [d, kappa] = A.leaving(h);
            double ang = wrap(std::atan2(d.y, d.x));
            if (ang > kTau - 1e-9) ang = 0;
            k.emplace_back(ang, kappa, h);
        }
        std::sort(k.begin(), k.end(), [](const auto& a, const auto& b) {
            if (std::fabs(std::get<0>(a) - std::get<0>(b)) > 1e-7) return std::get<0>(a) < std::get<0>(b);
            return std::get<1>(a) < std::get<1>(b);
        });
        o.clear();
        for (const auto& x : k) o.push_back(std::get<2>(x));
    }
    A.next.assign(A.edges.size() * 2, -1);
    for (int h = 0; h < int(A.edges.size() * 2); ++h) {
        const auto& o = A.out[size_t(A.head(h))];
        const auto it = std::find(o.begin(), o.end(), h ^ 1);
        if (it == o.end()) continue;
        const size_t pos = size_t(it - o.begin());
        A.next[size_t(h)] = o[(pos + o.size() - 1) % o.size()];
    }
    return A;
}

// ---------------------------------------------------------------- loops of pieces and their offsets

// One piece of a face's boundary: part of a circle (run counter-clockwise when sense is +1) or of a line.
struct Piece {
    Support s;
    double hw = 0;  // card 47D: its half bar width
    int sense = 1;
    double th0 = 0, th = 0;  // arc: start angle, signed sweep
    Vec2 s0, s1;             // where it starts and ends
};

bool sameSupport(const Piece& a, const Piece& b, double tol)
{
    if (a.s.arc != b.s.arc) return false;
    if (std::fabs(a.hw - b.hw) > 1e-12 * (1 + std::fabs(a.hw))) return false;  // card 47D: widths differ: a step between
    if (a.s.arc) return a.sense == b.sense && dist(a.s.c, b.s.c) < tol && std::fabs(a.s.r - b.s.r) < tol;
    return dot(a.s.dir, b.s.dir) > 1 - 1e-12 && std::fabs(cross(a.s.dir, b.s.c - a.s.c)) < tol;
}

std::vector<Piece> piecesOf(const Arrangement& A, const std::vector<int>& cyc)
{
    std::vector<Piece> ps;
    for (int h : cyc) {
        const Edge& e = A.edges[size_t(h / 2)];
        const Curve& c = A.curves[size_t(e.curve)];
        const bool fwd = h % 2 == 0;
        Piece p;
        p.s = c.s;
        p.hw = c.hw;
        p.s0 = A.verts[size_t(A.tail(h))];
        p.s1 = A.verts[size_t(A.head(h))];
        if (c.s.arc) {
            p.sense = fwd ? 1 : -1;
            p.th0 = c.a0 + (fwd ? e.t0 : e.t1);
            p.th = (fwd ? 1 : -1) * (e.t1 - e.t0);
        } else if (!fwd)
            p.s.dir = c.s.dir * -1;
        ps.push_back(p);
    }
    // neighbours on the same circle or line, the same way: one piece
    std::vector<Piece> m;
    for (const Piece& p : ps) {
        if (!m.empty() && sameSupport(m.back(), p, A.tolM)) {
            m.back().th += p.th;
            m.back().s1 = p.s1;
        } else
            m.push_back(p);
    }
    while (m.size() > 1 && sameSupport(m.back(), m.front(), A.tolM)) {
        m.back().th += m.front().th;
        m.back().s1 = m.front().s1;
        m.erase(m.begin());
    }
    return m;
}

// `f`: the part of the piece's half bar width it is moved by (card 47D: each piece has its own width).
Support offsetSupport(const Piece& p, double f)
{
    const double d = f * p.hw;
    Support s = p.s;
    if (s.arc) s.r = p.s.r - p.sense * d;
    else s.c = s.c + leftNormal(s.dir) * d;
    return s;
}

// The point of a support nearest p.
Vec2 project(const Support& s, Vec2 p)
{
    if (s.arc) return s.c + unit(p - s.c) * s.r;
    return s.c + s.dir * dot(p - s.c, s.dir);
}

// A point on a piece's support at chord length `ch` from its end (back = true: back from s1) or from its start.
Vec2 alongFrom(const Piece& p, bool back, double ch)
{
    if (!p.s.arc) return back ? p.s1 - p.s.dir * ch : p.s0 + p.s.dir * ch;
    const double d = 2 * std::asin(std::min(1.0, ch / (2 * p.s.r)));
    const double a = back ? angleOf(p.s.c, p.s1) - p.sense * d : angleOf(p.s.c, p.s0) + p.sense * d;
    return polar(p.s.c, p.s.r, a);
}

// Whether direction u from V lies in the face's corner between piece i (arriving) and piece j (leaving): the face is on
// the left, so its corner runs counter-clockwise from the leaving way round to the arriving way back.
bool inCorner(const Piece& pi, const Piece& pj, Vec2 V, Vec2 C)
{
    const double ch = std::max(dist(C, V), 1e-12);
    const Vec2 a = alongFrom(pj, false, ch) - V, b = alongFrom(pi, true, ch) - V, u = C - V;
    const double aa = std::atan2(a.y, a.x);
    const double wb = wrap(std::atan2(b.y, b.x) - aa), wu = wrap(std::atan2(u.y, u.x) - aa);
    return wu > 1e-12 && wu < wb - 1e-12;
}

struct Corner {
    bool cap = false;
    Vec2 p;          // the corner, or the cap's start (on the arriving piece)
    Vec2 q;          // the cap's end (on the leaving piece)
    Vec2 centre;     // the cap's centre
};

Corner cornerOf(const Piece& pi, const Piece& pj, const Support& si, const Support& sj, Vec2 V, bool adjacent, double d, double tol)
{
    Corner k;
    std::vector<Vec2> cand = meet(si, sj, tol);
    double best = 1e300;
    bool found = false;
    for (Vec2 c : cand) {
        if (adjacent && !inCorner(pi, pj, V, c)) continue;
        const double dd = dist(c, V);
        if (dd < best) best = dd, k.p = c, found = true;
    }
    if (found) return k;
    k.cap = true;
    k.centre = V;
    k.p = project(si, V);
    k.q = project(sj, V);
    if (dist(k.p, V) < 1e-12) k.p = V + leftNormal(pi.s.arc ? unit(V - pi.s.c) : pi.s.dir) * d;
    return k;
}

// The parameter of point P along piece p (moved to support s): angle from the piece's start in its sense, or length.
double paramAlong(const Piece& p, const Support& s, Vec2 P)
{
    if (s.arc) return p.sense * (angleOf(s.c, P) - p.th0);
    return dot(P - p.s0, p.s.dir);
}

ProductCurve arcPiece(Vec2 c, double r, Vec2 from, Vec2 to, int sense, bool full = false)
{
    ProductCurve pc;
    pc.isArc = true;
    pc.c = c;
    pc.r = r;
    pc.a0 = angleOf(c, from);
    if (full) {
        pc.full = true;
        pc.sweep = sense * kTau;
        return pc;
    }
    double s = wrap(angleOf(c, to) - pc.a0);
    if (sense < 0) s = s - kTau;
    if (sense < 0 && s <= -kTau + 1e-15) s = 0;
    pc.sweep = s;
    return pc;
}

double loopArea(const BarLoop& l)
{
    double a = 0;
    for (const ProductCurve& c : l.edges) {
        if (!c.isArc) {
            a += cross(c.p0, c.p1) / 2;
            continue;
        }
        const double th0 = c.a0, th1 = c.a0 + c.sweep, r = c.r;
        a += 0.5 * (r * c.c.x * (std::sin(th1) - std::sin(th0)) - r * c.c.y * (std::cos(th1) - std::cos(th0)) + r * r * (th1 - th0));
    }
    return a;
}

// The boundary `ps` moved to its left by the part d of each piece's half bar width. Nothing when it is used up.
std::optional<BarLoop> offsetLoop(const std::vector<Piece>& ps, double origArea, double d, double scale)
{
    const double tol = 1e-9 * scale;
    BarLoop out;
    if (ps.size() == 1 && ps[0].s.arc && std::fabs(std::fabs(ps[0].th) - kTau) < 1e-9) {
        const Support s = offsetSupport(ps[0], d);
        if (!(s.r > 1e-9 * scale)) return std::nullopt;
        out.edges.push_back(arcPiece(s.c, s.r, polar(s.c, s.r, ps[0].th0), {}, ps[0].sense, true));
        out.area = loopArea(out);
        return out;
    }
    std::vector<int> live;
    for (size_t i = 0; i < ps.size(); ++i) {
        const Support s = offsetSupport(ps[i], d);
        if (s.arc && !(s.r > 1e-9 * scale)) continue;
        live.push_back(int(i));
    }
    std::vector<Corner> corners;
    for (int round = 0; round < int(ps.size()) + 2; ++round) {
        if (live.size() < 2) return std::nullopt;
        const size_t m = live.size();
        corners.assign(m, {});
        for (size_t k = 0; k < m; ++k) {  // corner k: between live[k] and live[k+1]
            const Piece& pi = ps[size_t(live[k])];
            const Piece& pj = ps[size_t(live[(k + 1) % m])];
            const bool adjacent = (live[k] + 1) % int(ps.size()) == live[(k + 1) % m];
            const Vec2 V = adjacent ? pi.s1 : (pi.s1 + pj.s0) * 0.5;
            corners[k] = cornerOf(pi, pj, offsetSupport(pi, d), offsetSupport(pj, d), V, adjacent, d * pi.hw, tol);
        }
        std::vector<int> keep;
        for (size_t k = 0; k < m; ++k) {
            const Piece& p = ps[size_t(live[k])];
            const Support s = offsetSupport(p, d);
            const Corner& in = corners[(k + m - 1) % m];
            const Corner& outC = corners[k];
            const Vec2 a = in.cap ? in.q : in.p, b = outC.p;
            bool ok;
            if (s.arc) {
                const double ext = std::fabs(p.th);
                const double ta = wrapAbove(paramAlong(p, s, a), -kPi);
                const double tb = wrapAbove(paramAlong(p, s, b), ext - kPi);
                ok = tb - ta > 1e-10;
            } else
                ok = paramAlong(p, s, b) - paramAlong(p, s, a) > tol;
            if (ok) keep.push_back(live[k]);
        }
        if (keep.size() == live.size()) break;
        if (keep.size() < 2) return std::nullopt;
        live = keep;
    }
    const size_t m = live.size();
    for (size_t k = 0; k < m; ++k) {
        const Piece& p = ps[size_t(live[k])];
        const Support s = offsetSupport(p, d);
        const Corner& in = corners[(k + m - 1) % m];
        const Corner& outC = corners[k];
        if (in.cap) {
            const double rc = dist(in.p, in.centre);
            if (std::fabs(dist(in.q, in.centre) - rc) > tol) {
                // card 47D: the two sides stand off by different widths (a bar that tapers): a straight step between
                ProductCurve st;
                st.isArc = false;
                st.p0 = in.p;
                st.p1 = in.q;
                out.edges.push_back(st);
            } else
                out.edges.push_back(arcPiece(in.centre, rc, in.p, in.q, -1));
        }
        const Vec2 a = in.cap ? in.q : in.p, b = outC.p;
        if (s.arc) out.edges.push_back(arcPiece(s.c, s.r, a, b, p.sense));
        else {
            ProductCurve pc;
            pc.isArc = false;
            pc.p0 = a;
            pc.p1 = b;
            out.edges.push_back(pc);
        }
    }
    // pieces with no length left (a corner on a corner) out
    std::vector<ProductCurve> e;
    for (const ProductCurve& c : out.edges)
        if (c.isArc ? std::fabs(c.sweep) * c.r > tol : dist(c.p0, c.p1) > tol) e.push_back(c);
    out.edges = e;
    if (out.edges.empty()) return std::nullopt;
    out.area = loopArea(out);
    if (out.area * origArea <= 0 || std::fabs(out.area) < 1e-8 * scale * scale) return std::nullopt;
    return out;
}

}  // namespace

namespace {
double distanceToLoopEdges(const BarLoop& l, Vec2 p)
{
    double d = 1e300;
    for (const ProductCurve& c : l.edges) d = std::min(d, distanceToCurve(c, p));
    return d;
}
}  // namespace

std::vector<ProductCurve> skeletonOf(const Evaluation& e)
{
    std::vector<ProductCurve> out;
    for (const ProductResult& p : e.products) {
        if (p.name.rfind("c_", 0) == 0 || p.status != Status::Ok) continue;
        for (const ProductCurve& c : p.curves)
            if (c.key.find("/o") == std::string::npos) out.push_back(c);
    }
    return out;
}

BarRegions trimBars(const std::vector<ProductCurve>& skeleton, double bar, int layers)
{
    if (!(bar > 0)) {
        BarRegions R;
        R.why = "the bar width must be above 0";
        return R;
    }
    return trimBars(skeleton, std::vector<double>(skeleton.size(), bar / 2), layers);
}

BarRegions trimBars(const std::vector<ProductCurve>& skeleton, const std::vector<double>& halfWidths, int layers)
{
    BarRegions R;
    if (halfWidths.size() != skeleton.size()) return R.why = "a bar width for every centre line", R;
    for (double h : halfWidths)
        if (!(h > 0)) return R.why = "the bar width must be above 0", R;
    layers = std::clamp(layers, 1, 6);
    const Arrangement A = arrange(skeleton, halfWidths);
    if (A.edges.empty()) return R.why = "no centre lines to make bars from", R;
    // the faces' boundaries
    std::vector<std::vector<int>> cycles;
    std::vector<char> seen(A.next.size(), 0);
    for (size_t h0 = 0; h0 < A.next.size(); ++h0) {
        if (seen[h0]) continue;
        std::vector<int> cyc;
        int h = int(h0);
        bool ok = true;
        while (!seen[size_t(h)]) {
            seen[size_t(h)] = 1;
            cyc.push_back(h);
            h = A.next[size_t(h)];
            if (h < 0 || cyc.size() > A.next.size()) {
                ok = false;
                break;
            }
        }
        if (ok && h == int(h0)) cycles.push_back(cyc);
    }
    std::vector<double> areas;
    std::vector<std::vector<Piece>> pieces;
    std::vector<BarLoop> sampled;  // for containment
    for (const auto& c : cycles) {
        areas.push_back(cycleArea(A, c));
        pieces.push_back(piecesOf(A, c));
        BarLoop l;
        for (const Piece& p : pieces.back()) {
            if (p.s.arc) {
                ProductCurve pc;
                pc.isArc = true, pc.c = p.s.c, pc.r = p.s.r, pc.a0 = p.th0, pc.sweep = p.th;
                l.edges.push_back(pc);
            } else {
                ProductCurve pc;
                pc.isArc = false, pc.p0 = p.s0, pc.p1 = p.s1;
                l.edges.push_back(pc);
            }
        }
        sampled.push_back(l);
    }
    const double tiny = 1e-10 * A.scale * A.scale;
    // each clockwise boundary (round a piece of the drawing) in the smallest counter-clockwise one holding it, or outside
    auto inside = [&](Vec2 p, size_t loop) {
        const auto pts = loopPoints(sampled[loop], 2);
        bool in = false;
        for (size_t i = 0, j = pts.size() - 1; i < pts.size(); j = i++)
            if ((pts[i].y > p.y) != (pts[j].y > p.y) && p.x < (pts[j].x - pts[i].x) * (p.y - pts[i].y) / (pts[j].y - pts[i].y) + pts[i].x) in = !in;
        return in;
    };
    // Lines that close nothing (an open band of keys) run round no area at all: they are the drawing when nothing else has
    // an outside. Beside a drawing that has, they are loose ends and make no bars. (Both hung on the last digit's sign.)
    const bool closesSomething = std::any_of(areas.begin(), areas.end(), [&](double a) { return a < -tiny; });
    const double outside = closesSomething ? -tiny : tiny;
    std::vector<int> holder(cycles.size(), -1);
    for (size_t i = 0; i < cycles.size(); ++i) {
        if (areas[i] > outside) continue;
        // a point just off the boundary, on its outside (left of a clockwise run is its outside)
        // (on the curve itself, the middle of its first piece: a chord would stand inside an arc)
        const Piece& p0 = pieces[i].front();
        Vec2 at, along;
        if (p0.s.arc) {
            const double th = p0.th0 + p0.th / 2;
            at = polar(p0.s.c, p0.s.r, th);
            along = Vec2{-std::sin(th), std::cos(th)} * double(p0.sense);
        } else {
            at = (p0.s0 + p0.s1) * 0.5;
            along = p0.s.dir;
        }
        const Vec2 probe = at + leftNormal(along) * (1e-7 * A.scale);
        double best = 1e300;
        for (size_t j = 0; j < cycles.size(); ++j)
            if (areas[j] > tiny && areas[j] < best && inside(probe, j)) best = areas[j], holder[i] = int(j);
    }
    for (size_t i = 0; i < cycles.size(); ++i)
        if (areas[i] > tiny) ++R.faces;
    R.openings.assign(size_t(layers), {});
    for (size_t i = 0; i < cycles.size(); ++i) {
        if (areas[i] <= outside && holder[i] < 0) {  // the outside's boundary: the frame's outer edge
            if (auto l = offsetLoop(pieces[i], std::min(areas[i], -tiny), 1.0, A.scale)) {
                // run it counter-clockwise
                BarLoop ccw;
                for (auto it = l->edges.rbegin(); it != l->edges.rend(); ++it) {
                    ProductCurve c = *it;
                    if (c.isArc) {
                        c.a0 += c.sweep;
                        c.sweep = -c.sweep;
                    } else
                        std::swap(c.p0, c.p1);
                    ccw.edges.push_back(c);
                }
                ccw.area = -l->area;
                R.outer.push_back(ccw);
            }
            continue;
        }
        if (std::fabs(areas[i]) <= tiny) continue;
        for (int k = 0; k < layers; ++k) {
            const double d = 1.0 - double(k) / layers;
            auto l = offsetLoop(pieces[i], areas[i], d, A.scale);
            // card 47D: an inward offset lies inside its face; where centre lines almost touch (a boundary grazing a
            // cell) the mitres can turn a sliver inside out instead of using it up: then it is used up
            if (l && areas[i] > 0) {
                const double slack = 1e-7 * A.scale;
                for (const Vec2& p : loopPoints(*l, 8))
                    if (!pointInLoop(sampled[i], p) && distanceToLoopEdges(sampled[i], p) > slack) {
                        l.reset();
                        break;
                    }
            }
            if (l) R.openings[size_t(k)].push_back(*l);
            else if (k == 0 && areas[i] > 0) ++R.vanished;
        }
    }
    if (R.outer.empty()) R.why = "the centre lines leave no outer edge";
    return R;
}

std::vector<Vec2> loopPoints(const BarLoop& loop, double degreesPerStep)
{
    std::vector<Vec2> pts;
    for (const ProductCurve& c : loop.edges) {
        if (!c.isArc) {
            pts.push_back(c.p0);
            continue;
        }
        const int n = std::max(2, int(std::ceil(std::fabs(c.sweep) * 180 / kPi / degreesPerStep)));
        for (int i = 0; i < n; ++i) pts.push_back(polar(c.c, c.r, c.a0 + c.sweep * i / n));
    }
    return pts;
}

bool loopSelfCrosses(const BarLoop& loop)
{
    const auto p = loopPoints(loop, 1);
    const size_t n = p.size();
    if (n < 4) return false;
    double scale = 0;
    for (const Vec2& q : p) scale = std::max(scale, std::max(std::fabs(q.x), std::fabs(q.y)));
    const double eps = 1e-9 * std::max(1.0, scale);
    for (size_t i = 0; i < n; ++i) {
        const Vec2 a = p[i], b = p[(i + 1) % n];
        for (size_t j = i + 2; j < n; ++j) {
            if ((j + 1) % n == i) continue;
            const Vec2 c = p[j], d = p[(j + 1) % n];
            const double d1 = cross(b - a, c - a), d2 = cross(b - a, d - a), d3 = cross(d - c, a - c), d4 = cross(d - c, b - c);
            if (((d1 > eps && d2 < -eps) || (d1 < -eps && d2 > eps)) && ((d3 > eps && d4 < -eps) || (d3 < -eps && d4 > eps))) return true;
        }
    }
    return false;
}

std::unique_ptr<ON_Curve> loopCurve(const Graph& g, const BarLoop& loop)
{
    if (loop.edges.size() == 1 && loop.edges[0].isArc && loop.edges[0].full) return std::make_unique<ON_NurbsCurve>(toNurbs(g, loop.edges[0]));
    auto pc = std::make_unique<ON_PolyCurve>();
    for (const ProductCurve& c : loop.edges) {
        auto* nc = new ON_NurbsCurve(toNurbs(g, c));
        if (pc->Count() > 0) {
            // end to end exactly (the corners are shared points; rounding is below the tolerance)
            const ON_3dPoint e = pc->PointAtEnd();
            nc->SetStartPoint(e);
        }
        pc->Append(nc);
    }
    if (pc->Count() > 1) {
        ON_NurbsCurve* last = ON_NurbsCurve::Cast(pc->SegmentCurve(pc->Count() - 1));
        if (last) last->SetEndPoint(pc->PointAtStart());
    }
    return pc;
}

namespace {

using CurveList = std::vector<const ON_Curve*>;

std::vector<std::unique_ptr<ON_Brep>> regionFaces(const ON_3dVector& up, const CurveList& loops, double tol)
{
    PlanarSurfaces ps = planarSurfaces(loops, up, tol);
    return std::move(ps.breps);
}

bool isCap(const ON_Brep& b, int fi, const ON_3dVector& n)
{
    ON_Plane pl;
    const ON_BrepFace& f = b.m_F[fi];
    const ON_Surface* s = f.SurfaceOf();
    if (!s || !s->IsPlanar(&pl, 1e-7)) return false;
    return std::fabs(ON_DotProduct(pl.zaxis, n)) > 0.999;
}

double faceHeight(const ON_Brep& b, int fi, const ON_Plane& plane)
{
    ON_BoundingBox bb = b.m_F[fi].BoundingBox();
    return ON_DotProduct(bb.Center() - plane.origin, plane.zaxis);
}

}  // namespace

std::unique_ptr<ON_Brep> barsBrep(const Graph& g, const BarRegions& r, double depth, double tol, std::string& why)
{
    if (!r.ok()) {
        why = r.why.empty() ? "no bars" : r.why;
        return nullptr;
    }
    std::vector<std::unique_ptr<ON_Curve>> keep;
    CurveList outer;
    std::vector<CurveList> openings(r.openings.size());
    for (const BarLoop& l : r.outer) {
        keep.push_back(loopCurve(g, l));
        outer.push_back(keep.back().get());
    }
    for (size_t k = 0; k < r.openings.size(); ++k)
        for (const BarLoop& l : r.openings[k]) {
            keep.push_back(loopCurve(g, l));
            openings[k].push_back(keep.back().get());
        }
    return barsBrepFromCurves(g.plane, outer, openings, depth, tol, why);
}

std::unique_ptr<ON_Brep> barsBrepFromCurves(const ON_Plane& plane, const std::vector<const ON_Curve*>& outer,
                                            const std::vector<std::vector<const ON_Curve*>>& openings, double depth, double tol, std::string& why)
{
    if (outer.empty() || openings.empty()) {
        why = "no bars";
        return nullptr;
    }
    const int L = int(openings.size());
    auto layerLoops = [&](int k, bool withOuter) {
        CurveList v;
        if (withOuter) v = outer;
        for (const ON_Curve* l : openings[size_t(k)]) v.push_back(l);
        return v;
    };
    const ON_3dVector n = plane.zaxis;
    auto result = std::make_unique<ON_Brep>();
    if (!(depth > 0)) {
        // flat: the core and the moulding bands, each its own face
        for (auto& f : regionFaces(n, layerLoops(L - 1, true), tol)) result->Append(*f);
        for (int k = 0; k + 1 < L; ++k) {
            CurveList v = layerLoops(k, false);
            for (const ON_Curve* l : openings[size_t(k + 1)]) v.push_back(l);
            for (auto& f : regionFaces(n, v, tol)) result->Append(*f);
        }
        if (result->m_F.Count() == 0) {
            why = "the bars' outlines make no surface";
            return nullptr;
        }
        return result;
    }
    // the core tallest: layer k up to depth (k+1)/L
    std::vector<std::unique_ptr<ON_Brep>> pieces;
    for (int k = 0; k < L; ++k) {
        const double z0 = k == 0 ? 0 : depth * k / L, z1 = depth * (k + 1) / L;
        for (auto& f : regionFaces(n, layerLoops(k, true), tol)) {
            if (z0 > 0) f->Translate(n * z0);
            std::string w;
            auto prism = extrudeSurface(*f, n * (z1 - z0), true, tol, w);
            if (!prism) {
                why = "a layer could not be extruded: " + w;
                return nullptr;
            }
            if (L == 1) {
                result->Append(*prism);
                continue;
            }
            for (int fi = 0; fi < prism->m_F.Count(); ++fi) {
                if (isCap(*prism, fi, n)) {
                    const double h = faceHeight(*prism, fi, plane);
                    const bool bottom = std::fabs(h - z0) < std::fabs(h - z1);
                    if (bottom && k != 0) continue;
                    if (!bottom && k != L - 1) continue;
                }
                pieces.emplace_back(prism->DuplicateFace(fi, false));
            }
        }
        if (k + 1 < L) {  // the band left on top of layer k
            CurveList v = layerLoops(k, false);
            for (const ON_Curve* l : openings[size_t(k + 1)]) v.push_back(l);
            for (auto& f : regionFaces(n, v, tol)) {
                f->Translate(n * z1);
                for (int fi = 0; fi < f->m_F.Count(); ++fi) pieces.emplace_back(f->DuplicateFace(fi, false));
            }
        }
    }
    if (L == 1) {
        if (result->m_F.Count() == 0) {
            why = "the bars' outlines make no surface";
            return nullptr;
        }
        return result;
    }
    std::vector<const ON_Brep*> raw;
    for (const auto& p : pieces)
        if (p) raw.push_back(p.get());
    JoinBrepsResult j = joinBreps(raw, tol);
    if (j.breps.empty()) {
        why = "the stepped layers did not join";
        return nullptr;
    }
    for (auto& b : j.breps) result->Append(*b);
    return result;
}

// ---------------------------------------------------------------- card 47D: regions, cut and split

bool pointInLoop(const BarLoop& loop, Vec2 p)
{
    // a ray in an odd direction, so it does not run along an edge or through a corner by chance; each edge counts the
    // crossings from its start up to (not at) its end, so a corner two edges share counts once
    const Vec2 d{std::cos(0.7311), std::sin(0.7311)};
    int n = 0;
    for (const ProductCurve& c : loop.edges) {
        if (!c.isArc) {
            const Vec2 e = c.p1 - c.p0, w = c.p0 - p;
            const double den = cross(d, e);
            if (std::fabs(den) < 1e-300) continue;
            const double t = cross(w, e) / den, s = cross(w, d) / den;
            if (t > 0 && s >= 0 && s < 1) ++n;
            continue;
        }
        const Vec2 w = p - c.c;
        const double b = dot(w, d), cc = dot(w, w) - c.r * c.r, disc = b * b - cc;
        if (disc <= 0) continue;
        const double sq = std::sqrt(disc);
        for (double t : {-b - sq, -b + sq}) {
            if (t <= 0) continue;
            if (c.full || std::fabs(std::fabs(c.sweep) - kTau) < 1e-12) {
                ++n;
                continue;
            }
            const Vec2 q = p + d * t;
            const double a = angleOf(c.c, q);
            const double rel = c.sweep >= 0 ? wrap(a - c.a0) : wrap(c.a0 - a);
            if (rel < std::fabs(c.sweep)) ++n;
        }
    }
    return n % 2 == 1;
}

double distanceToCurve(const ProductCurve& c, Vec2 p)
{
    if (!c.isArc) {
        const Vec2 e = c.p1 - c.p0;
        const double l2 = dot(e, e);
        const double t = l2 > 0 ? std::clamp(dot(p - c.p0, e) / l2, 0.0, 1.0) : 0.0;
        return dist(p, c.p0 + e * t);
    }
    const double dc = dist(p, c.c);
    if (c.full || std::fabs(std::fabs(c.sweep) - kTau) < 1e-12) return std::fabs(dc - c.r);
    const double a = angleOf(c.c, p);
    const double rel = c.sweep >= 0 ? wrap(a - c.a0) : wrap(c.a0 - a);
    if (rel <= std::fabs(c.sweep)) return std::fabs(dc - c.r);
    return std::min(dist(p, polar(c.c, c.r, c.a0)), dist(p, polar(c.c, c.r, c.a0 + c.sweep)));
}

std::vector<std::pair<ProductCurve, int>> splitCurves(const std::vector<ProductCurve>& curves)
{
    std::vector<std::pair<ProductCurve, int>> out;
    const Arrangement A = arrange(curves);
    for (const Edge& e : A.edges) {
        const Curve& c = A.curves[size_t(e.curve)];
        ProductCurve pc;
        if (c.s.arc) {
            pc.isArc = true;
            pc.c = c.s.c;
            pc.r = c.s.r;
            pc.a0 = c.a0 + e.t0;
            pc.sweep = e.t1 - e.t0;
            pc.full = c.full && std::fabs(pc.sweep - kTau) < 1e-12;
        } else {
            pc.isArc = false;
            pc.p0 = c.at(e.t0);
            pc.p1 = c.at(e.t1);
        }
        if (c.src >= 0 && size_t(c.src) < curves.size()) pc.key = curves[size_t(c.src)].key;
        out.emplace_back(pc, c.src);
    }
    return out;
}

std::vector<RegionFace> splitRegion(const std::vector<BarLoop>& solid, const std::vector<ProductCurve>& cuts,
                                    const std::function<bool(Vec2)>& keep, std::string* why)
{
    std::vector<RegionFace> out;
    std::vector<ProductCurve> curves;
    for (const BarLoop& l : solid)
        for (const ProductCurve& c : l.edges) curves.push_back(c);
    for (const ProductCurve& c : cuts) curves.push_back(c);
    const Arrangement A = arrange(curves);
    if (A.edges.empty()) {
        if (why) *why = "nothing to split";
        return out;
    }
    std::vector<std::vector<int>> cycles;
    std::vector<char> seen(A.next.size(), 0);
    for (size_t h0 = 0; h0 < A.next.size(); ++h0) {
        if (seen[h0]) continue;
        std::vector<int> cyc;
        int h = int(h0);
        bool ok = true;
        while (!seen[size_t(h)]) {
            seen[size_t(h)] = 1;
            cyc.push_back(h);
            h = A.next[size_t(h)];
            if (h < 0 || cyc.size() > A.next.size()) {
                ok = false;
                break;
            }
        }
        if (ok && h == int(h0)) cycles.push_back(cyc);
    }
    std::vector<double> areas;
    std::vector<BarLoop> loops;
    std::vector<std::vector<Piece>> pieces;
    for (const auto& c : cycles) {
        areas.push_back(cycleArea(A, c));
        pieces.push_back(piecesOf(A, c));
        BarLoop l;
        for (const Piece& p : pieces.back()) {
            ProductCurve pc;
            if (p.s.arc) {
                pc.isArc = true, pc.c = p.s.c, pc.r = p.s.r, pc.a0 = p.th0, pc.sweep = p.th;
            } else {
                pc.isArc = false, pc.p0 = p.s0, pc.p1 = p.s1;
            }
            l.edges.push_back(pc);
        }
        l.area = areas.back();
        loops.push_back(l);
    }
    const double tiny = 1e-10 * A.scale * A.scale;
    // a point just to the left of a cycle's longest piece (inside a counter-clockwise one, outside a clockwise one)
    auto probeOf = [&](size_t i) {
        const Piece* best = nullptr;
        double longest = -1;
        for (const Piece& p : pieces[i]) {
            const double len = p.s.arc ? std::fabs(p.th) * p.s.r : dist(p.s0, p.s1);
            if (len > longest) longest = len, best = &p;
        }
        Vec2 at, along;
        if (best->s.arc) {
            const double th = best->th0 + best->th / 2;
            at = polar(best->s.c, best->s.r, th);
            along = Vec2{-std::sin(th), std::cos(th)} * double(best->sense);
        } else {
            at = (best->s0 + best->s1) * 0.5;
            along = best->s.dir;
        }
        const double step = std::min(1e-6 * A.scale, 0.01 * longest);
        return at + leftNormal(along) * step;
    };
    std::vector<int> holder(cycles.size(), -1);
    for (size_t i = 0; i < cycles.size(); ++i) {
        if (areas[i] >= 0) continue;
        const Vec2 probe = probeOf(i);
        double best = 1e300;
        for (size_t j = 0; j < cycles.size(); ++j)
            if (areas[j] > tiny && areas[j] < best && pointInLoop(loops[j], probe)) best = areas[j], holder[i] = int(j);
    }
    auto material = [&](Vec2 p) {
        int n = 0;
        for (const BarLoop& l : solid) n += pointInLoop(l, p) ? 1 : 0;
        return n % 2 == 1 && (!keep || keep(p));
    };
    for (size_t i = 0; i < cycles.size(); ++i) {
        if (!(areas[i] > tiny)) continue;
        if (!material(probeOf(i))) continue;
        RegionFace f;
        f.outer = loops[i];
        for (size_t j = 0; j < cycles.size(); ++j)
            if (holder[j] == int(i)) f.holes.push_back(loops[j]);
        out.push_back(std::move(f));
    }
    return out;
}

std::string barsSvg(const Graph& g, const Evaluation& e0, const BarRegions& r, int size, bool construction)
{
    // construction products (c_...) are drawn as the construction they are (dashed, by their steps), not inked
    Evaluation e = e0;
    e.products.clear();
    for (const ProductResult& p : e0.products)
        if (p.name.rfind("c_", 0) != 0) e.products.push_back(p);
    double x0 = 1e300, y0 = 1e300, x1 = -1e300, y1 = -1e300;
    auto grow = [&](Vec2 p, double rr = 0) {
        x0 = std::min(x0, p.x - rr), y0 = std::min(y0, p.y - rr), x1 = std::max(x1, p.x + rr), y1 = std::max(y1, p.y + rr);
    };
    std::string svg;
    if (construction) {
        // the construction drawing first (the same view as drawingSvg: its extent from the evaluation), the bars over it
        svg = drawingSvg(g, e, size, true);
        for (const auto& [name, ir] : e.items) {
            const auto add = [&](const Value& v) {
                if (v.kind == Value::Kind::Point) grow(v.p);
                if (v.kind == Value::Kind::Circle) grow(v.p, v.r);
            };
            if (ir.entries.size() > 1)
                for (const Value& v : ir.entries) add(v);
            else
                add(ir.value);
        }
        for (const ProductResult& p : e.products)
            for (const ProductCurve& c : p.curves) {
                if (c.isArc) grow(c.c, c.r);
                else grow(c.p0), grow(c.p1);
            }
    } else {
        // the bars alone, filling the view, the centre lines thin over them
        std::ostringstream h;
        h << "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"" << size << "\" height=\"" << size << "\" viewBox=\"0 0 " << size << " " << size
          << "\">\n<rect width=\"100%\" height=\"100%\" fill=\"#fbfaf6\"/>\n</svg>\n";
        svg = h.str();
        for (const BarLoop& l : r.outer)
            for (const Vec2& p : loopPoints(l, 3)) grow(p);
    }
    if (x0 > x1) x0 = y0 = -1, x1 = y1 = 1;
    const double w = std::max(x1 - x0, y1 - y0) * (construction ? 1.12 : 1.06) + 1e-9;
    const double cx = (x0 + x1) / 2, cy = (y0 + y1) / 2, s = size / w;
    auto X = [&](double x) { return size / 2.0 + (x - cx) * s; };
    auto Y = [&](double y) { return size / 2.0 - (y - cy) * s; };
    std::ostringstream o;
    o.setf(std::ios::fixed);
    o.precision(2);
    auto path = [&](const BarLoop& l) {
        bool first = true;
        for (const ProductCurve& c : l.edges) {
            if (!c.isArc) {
                if (first) o << "M " << X(c.p0.x) << " " << Y(c.p0.y) << " ";
                o << "L " << X(c.p1.x) << " " << Y(c.p1.y) << " ";
            } else {
                const Vec2 a = polar(c.c, c.r, c.a0);
                if (first) o << "M " << X(a.x) << " " << Y(a.y) << " ";
                // in halves, so a whole circle draws too
                for (int h = 1; h <= 2; ++h) {
                    const Vec2 b = polar(c.c, c.r, c.a0 + c.sweep * h / 2);
                    o << "A " << c.r * s << " " << c.r * s << " 0 0 " << (c.sweep > 0 ? 0 : 1) << " " << X(b.x) << " " << Y(b.y) << " ";
                }
            }
            first = false;
        }
        o << "Z ";
    };
    const int L = int(r.openings.size());
    for (int k = 0; k < L; ++k) {
        o << "<path fill-rule=\"evenodd\" fill=\"" << (k == L - 1 ? "#3b342b" : k == 0 ? "#b9ab92" : "#7d6f5c") << "\" fill-opacity=\""
          << (construction ? 0.82 : 1.0) << "\" stroke=\"#1d1b18\" stroke-width=\"0.6\" d=\"";
        for (const BarLoop& l : r.outer) path(l);
        for (const BarLoop& l : r.openings[size_t(k)]) path(l);
        o << "\"/>\n";
    }
    if (!construction)
        for (const ProductCurve& c : skeletonOf(e)) {
            if (c.isArc && c.full) {
                o << "<circle cx=\"" << X(c.c.x) << "\" cy=\"" << Y(c.c.y) << "\" r=\"" << c.r * s << "\" fill=\"none\" stroke=\"#c0392b\" stroke-width=\"0.6\" stroke-dasharray=\"5 3\"/>\n";
                continue;
            }
            BarLoop one;
            one.edges.push_back(c);
            const auto pts = loopPoints(one, 2);
            o << "<polyline fill=\"none\" stroke=\"#c0392b\" stroke-width=\"0.6\" stroke-dasharray=\"5 3\" points=\"";
            for (const Vec2& p : pts) o << X(p.x) << "," << Y(p.y) << " ";
            const Vec2 last = c.isArc ? polar(c.c, c.r, c.a0 + c.sweep) : c.p1;
            o << X(last.x) << "," << Y(last.y) << "\"/>\n";
        }
    const size_t end = svg.rfind("</svg>");
    if (end != std::string::npos) svg.insert(end, o.str());
    return svg;
}

}  // namespace dn::tracery
