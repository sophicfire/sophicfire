// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 47D: pattern fields and cutting them, in the plane (core/TraceryField.h). Our own code.
#include "core/TraceryField.h"

#include <algorithm>
#include <cmath>
#include <functional>

#include "core/GeometryEval.h"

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
Vec2 polar(Vec2 c, double r, double a) { return {c.x + r * std::cos(a), c.y + r * std::sin(a)}; }
double angleOf(Vec2 c, Vec2 p) { return std::atan2(p.y - c.y, p.x - c.x); }
double wrap(double a)
{
    a = std::fmod(a, kTau);
    if (a < 0) a += kTau;
    if (a >= kTau) a -= kTau;
    return a;
}

bool isFull(const ProductCurve& c) { return c.isArc && (c.full || std::fabs(std::fabs(c.sweep) - kTau) < 1e-12); }

Vec2 midOf(const ProductCurve& c)
{
    if (!c.isArc) return (c.p0 + c.p1) * 0.5;
    return polar(c.c, c.r, c.a0 + c.sweep / 2);
}

double lengthOf(const ProductCurve& c) { return c.isArc ? std::fabs(c.sweep) * c.r : dist(c.p0, c.p1); }

// ---------------------------------------------------------------- supports (the circle or line a curve lies on)

struct Sup {
    bool arc = true;
    Vec2 c;
    double r = 0;
    Vec2 dir;
    double off = 0;  // line: its signed distance from the origin, across dir
};

Sup supOf(const ProductCurve& c)
{
    Sup s;
    s.arc = c.isArc;
    if (c.isArc) {
        s.c = c.c;
        s.r = c.r;
        return s;
    }
    s.dir = unit(c.p1 - c.p0);
    s.off = cross(s.dir, c.p0);
    return s;
}

bool sameSup(const Sup& a, const Sup& b, double tol)
{
    if (a.arc != b.arc) return false;
    if (a.arc) return dist(a.c, b.c) < tol && std::fabs(a.r - b.r) < tol;
    if (std::fabs(cross(a.dir, b.dir)) > 1e-9) return false;
    const double sb = dot(a.dir, b.dir) > 0 ? b.off : -b.off;
    return std::fabs(a.off - sb) < tol;
}

double scaleOf(const std::vector<ProductCurve>& cs)
{
    Box2 b;
    for (const ProductCurve& c : cs) b.grow(c);
    return b.valid() ? std::max(1e-9, std::hypot(b.width(), b.height())) : 1.0;
}

// Intervals on a support: along a line (t past the base point, along dir), or angles round a circle (start, length).
struct Span {
    double a = 0, b = 0;
};

// The spans of a curve on its group's support.
Span spanOn(const ProductCurve& c, const Sup& g)
{
    if (!c.isArc) {
        double t0 = dot(c.p0, g.dir), t1 = dot(c.p1, g.dir);
        if (t0 > t1) std::swap(t0, t1);
        return {t0, t1};
    }
    if (isFull(c)) return {0, kTau};
    const double s = c.sweep < 0 ? c.a0 + c.sweep : c.a0;
    const double a = wrap(s);
    return {a, a + std::fabs(c.sweep)};
}

// Spans merged (round a circle when `circle`: a span may run past 2π and wrap). Touching spans join.
std::vector<Span> unite(std::vector<Span> v, bool circle, double eps)
{
    std::sort(v.begin(), v.end(), [](const Span& x, const Span& y) { return x.a < y.a; });
    std::vector<Span> m;
    for (const Span& s : v) {
        if (!m.empty() && s.a <= m.back().b + eps) m.back().b = std::max(m.back().b, s.b);
        else m.push_back(s);
    }
    if (circle && !m.empty()) {
        // the last may run past 2π into the first ones
        bool again = true;
        while (again && m.size() > 1) {
            again = false;
            if (m.back().b - kTau >= m.front().a - eps) {
                m.back().b = std::max(m.back().b, m.front().b + kTau);
                m.erase(m.begin());
                again = true;
            }
        }
        for (const Span& s : m)
            if (s.b - s.a >= kTau - eps) return {{0, kTau}};
    }
    return m;
}

// `from` less `minus` (both united).
std::vector<Span> less(const std::vector<Span>& from, const std::vector<Span>& minus, bool circle, double eps)
{
    std::vector<Span> cur = from;
    for (const Span& m0 : minus) {
        std::vector<Span> shifts = {m0};
        if (circle) shifts = {{m0.a - kTau, m0.b - kTau}, m0, {m0.a + kTau, m0.b + kTau}};
        for (const Span& m : shifts) {
            std::vector<Span> next;
            for (const Span& s : cur) {
                if (m.b <= s.a + eps || m.a >= s.b - eps) {
                    next.push_back(s);
                    continue;
                }
                if (m.a > s.a + eps) next.push_back({s.a, m.a});
                if (m.b < s.b - eps) next.push_back({m.b, s.b});
            }
            cur = next;
        }
    }
    return cur;
}

ProductCurve curveFrom(const Sup& g, Vec2 base, const Span& s, const ProductCurve& like)
{
    ProductCurve c = like;
    if (g.arc) {
        c.isArc = true;
        c.c = g.c;
        c.r = g.r;
        if (s.b - s.a >= kTau - 1e-12) {
            c.full = true;
            c.a0 = 0;
            c.sweep = kTau;
        } else {
            c.full = false;
            c.a0 = s.a;
            c.sweep = s.b - s.a;
        }
        return c;
    }
    c.isArc = false;
    c.full = false;
    c.p0 = base + g.dir * s.a;
    c.p1 = base + g.dir * s.b;
    return c;
}

}  // namespace

// ---------------------------------------------------------------- affine

Affine2 Affine2::then(const Affine2& n) const
{
    Affine2 r;
    r.a = n.a * a + n.b * c;
    r.b = n.a * b + n.b * d;
    r.c = n.c * a + n.d * c;
    r.d = n.c * b + n.d * d;
    r.tx = n.a * tx + n.b * ty + n.tx;
    r.ty = n.c * tx + n.d * ty + n.ty;
    return r;
}

Affine2 Affine2::rotation(double t, Vec2 about)
{
    Affine2 r;
    r.a = std::cos(t), r.b = -std::sin(t), r.c = std::sin(t), r.d = std::cos(t);
    r.tx = about.x - (r.a * about.x + r.b * about.y);
    r.ty = about.y - (r.c * about.x + r.d * about.y);
    return r;
}

Affine2 Affine2::translation(double x, double y)
{
    Affine2 r;
    r.tx = x, r.ty = y;
    return r;
}

Affine2 Affine2::mirrorX()
{
    Affine2 r;
    r.a = -1;
    return r;
}

Affine2 Affine2::mirrorY()
{
    Affine2 r;
    r.d = -1;
    return r;
}

ProductCurve transformCurve(const ProductCurve& c, const Affine2& t)
{
    ProductCurve o = c;
    if (!c.isArc) {
        o.p0 = t.apply(c.p0);
        o.p1 = t.apply(c.p1);
        return o;
    }
    const double s = std::sqrt(std::fabs(t.det()));
    o.c = t.apply(c.c);
    o.r = c.r * s;
    o.a0 = angleOf(o.c, t.apply(polar(c.c, c.r, c.a0)));
    o.sweep = t.det() < 0 ? -c.sweep : c.sweep;
    return o;
}

// ---------------------------------------------------------------- groups

const std::vector<std::string>& symmetryNames()
{
    static const std::vector<std::string> v = {"rotation", "wallpaper", "roll", "unroll"};
    return v;
}

const std::vector<std::string>& groupNames()
{
    static const std::vector<std::string> v = {"p1", "p2", "pm", "pg", "pmm", "p4", "p4m", "p3", "p6", "p6m"};
    return v;
}

int groupOrder(const std::string& g)
{
    if (g == "p1") return 1;
    if (g == "p2" || g == "pm" || g == "pg") return 2;
    if (g == "pmm" || g == "p4") return 4;
    if (g == "p4m") return 8;
    if (g == "p3") return 3;
    if (g == "p6") return 6;
    if (g == "p6m") return 12;
    return 0;
}

bool groupHexagonal(const std::string& g) { return g == "p3" || g == "p6" || g == "p6m"; }
bool groupSquare(const std::string& g) { return g == "p4" || g == "p4m"; }

std::vector<Affine2> groupOps(const std::string& g, double, double dy)
{
    std::vector<Affine2> v;
    auto turns = [&](int n, bool mirror) {
        for (int k = 0; k < n; ++k) v.push_back(Affine2::rotation(kTau * k / n));
        if (mirror)
            for (int k = 0; k < n; ++k) v.push_back(Affine2::mirrorX().then(Affine2::rotation(kTau * k / n)));
    };
    if (g == "p1") turns(1, false);
    else if (g == "p2") turns(2, false);
    else if (g == "pm") turns(1, true);
    else if (g == "pg") v = {Affine2{}, Affine2::mirrorX().then(Affine2::translation(0, dy / 2))};
    else if (g == "pmm") turns(2, true);
    else if (g == "p4") turns(4, false);
    else if (g == "p4m") turns(4, true);
    else if (g == "p3") turns(3, false);
    else if (g == "p6") turns(6, false);
    else if (g == "p6m") turns(6, true);
    return v;
}

// ---------------------------------------------------------------- boxes

void Box2::grow(Vec2 p)
{
    x0 = std::min(x0, p.x), y0 = std::min(y0, p.y), x1 = std::max(x1, p.x), y1 = std::max(y1, p.y);
}

void Box2::grow(const ProductCurve& c)
{
    if (!c.isArc) {
        grow(c.p0), grow(c.p1);
        return;
    }
    if (isFull(c)) {
        grow(Vec2{c.c.x - c.r, c.c.y - c.r}), grow(Vec2{c.c.x + c.r, c.c.y + c.r});
        return;
    }
    grow(polar(c.c, c.r, c.a0));
    grow(polar(c.c, c.r, c.a0 + c.sweep));
    const double s = c.sweep < 0 ? c.a0 + c.sweep : c.a0, w = std::fabs(c.sweep);
    for (int k = 0; k < 4; ++k) {
        const double a = k * kPi / 2;
        if (wrap(a - s) <= w) grow(polar(c.c, c.r, a));
    }
}

Box2 boxOf(const std::vector<ProductCurve>& curves)
{
    Box2 b;
    for (const ProductCurve& c : curves) b.grow(c);
    return b;
}

// ---------------------------------------------------------------- merging

std::vector<ProductCurve> mergeCurves(const std::vector<ProductCurve>& curves, std::vector<int>* unit)
{
    const double tol = 1e-9 * scaleOf(curves);
    std::vector<Sup> groups;
    std::vector<std::vector<size_t>> members;
    for (size_t i = 0; i < curves.size(); ++i) {
        const ProductCurve& c = curves[i];
        if (c.isArc ? !(c.r > 0) || !(std::fabs(c.sweep) > 1e-12) : !(dist(c.p0, c.p1) > tol)) continue;
        const Sup s = supOf(c);
        size_t g = groups.size();
        for (size_t k = 0; k < groups.size(); ++k)
            if (sameSup(groups[k], s, tol)) {
                g = k;
                break;
            }
        if (g == groups.size()) {
            groups.push_back(s);
            members.emplace_back();
        }
        members[g].push_back(i);
    }
    std::vector<ProductCurve> out;
    std::vector<int> outUnit;
    for (size_t k = 0; k < groups.size(); ++k) {
        const auto& m = members[k];
        const int u = unit && m.front() < unit->size() ? (*unit)[m.front()] : -1;
        if (m.size() == 1) {
            out.push_back(curves[m.front()]);
            outUnit.push_back(u);
            continue;
        }
        const Sup& g = groups[k];
        std::vector<Span> spans;
        for (size_t i : m) spans.push_back(spanOn(curves[i], g));
        const double eps = g.arc ? tol / g.r : tol;
        const std::vector<Span> united = unite(spans, g.arc, eps);
        const Vec2 base = g.arc ? Vec2{} : Vec2{-g.dir.y, g.dir.x} * g.off;
        for (const Span& s : united) {
            out.push_back(curveFrom(g, base, s, curves[m.front()]));
            outUnit.push_back(u);
        }
    }
    if (unit) *unit = outUnit;
    return out;
}

std::vector<ProductCurve> subtractCurves(const std::vector<ProductCurve>& curves, const std::vector<ProductCurve>& blockers)
{
    std::vector<ProductCurve> all = curves;
    all.insert(all.end(), blockers.begin(), blockers.end());
    const double tol = 1e-9 * scaleOf(all);
    std::vector<ProductCurve> out;
    for (const ProductCurve& c : curves) {
        const Sup s = supOf(c);
        std::vector<Span> minus;
        for (const ProductCurve& b : blockers)
            if (sameSup(s, supOf(b), tol)) minus.push_back(spanOn(b, s));
        if (minus.empty()) {
            out.push_back(c);
            continue;
        }
        const double eps = s.arc ? tol / s.r : tol;
        minus = unite(minus, s.arc, eps);
        const std::vector<Span> left = less({spanOn(c, s)}, minus, s.arc, eps);
        const Vec2 base = s.arc ? Vec2{} : Vec2{-s.dir.y, s.dir.x} * s.off;
        for (const Span& sp : left)
            if ((sp.b - sp.a) * (s.arc ? s.r : 1) > tol) out.push_back(curveFrom(s, base, sp, c));
    }
    return out;
}

bool sameCurves(const std::vector<ProductCurve>& a, const std::vector<ProductCurve>& b, double tol, const Box2* within)
{
    for (const ProductCurve& c : a) {
        if (within) {
            Box2 bb;
            bb.grow(c);
            if (bb.x0 < within->x0 || bb.y0 < within->y0 || bb.x1 > within->x1 || bb.y1 > within->y1) continue;
        }
        for (int k = 0; k <= 4; ++k) {
            const Vec2 p = c.isArc ? polar(c.c, c.r, c.a0 + c.sweep * k / 4) : c.p0 + (c.p1 - c.p0) * (k / 4.0);
            double best = 1e300;
            for (const ProductCurve& d : b) best = std::min(best, distanceToCurve(d, p));
            if (best > tol) return false;
        }
    }
    return true;
}

// ---------------------------------------------------------------- fields

Field makeField(const std::vector<ProductCurve>& cell, const FieldSpec& s, std::optional<Vec2> xCover)
{
    Field f;
    f.cell = boxOf(cell);
    if (cell.empty() || !f.cell.valid()) {
        f.why = "the cell has no centre lines";
        return f;
    }
    const double w = f.cell.width(), h = f.cell.height(), big = std::max(w, h);
    std::vector<std::pair<Affine2, int>> copies;  // transform, unit
    const std::string sym = s.symmetry;
    if (sym == "rotation" || sym == "unroll") {
        const int n = std::max(1, s.count);
        const double step = s.spacing > 0 ? s.spacing : big;
        f.dx = f.dy = step;
        int unit = 0;
        auto ring = [&](int m, double r, int unitFirst, bool oneUnit) {
            for (int j = 0; j < m; ++j) {
                const Affine2 place = Affine2::translation(0, r).then(Affine2::rotation(kTau * j / m));
                const int u = oneUnit ? unitFirst : unitFirst + j;
                copies.push_back({place, u});
                if (s.mirror) copies.push_back({Affine2::mirrorX().then(place), u});
            }
        };
        if (s.centre) ring(n, 0, unit++, true);
        for (int k = 1; k <= std::max(0, s.rings); ++k) {
            ring(n * k, k * step, unit, false);
            unit += n * k;
        }
        f.units = unit;
        f.symmetries.push_back(Affine2::rotation(kTau / n));
        if (s.mirror) f.symmetries.push_back(Affine2::mirrorX());
        if (copies.empty()) {
            f.why = "no copies: no rings and no centre";
            return f;
        }
    } else if (sym == "wallpaper" || sym == "roll") {
        const std::string g = s.group;
        if (groupOrder(g) == 0) {
            f.why = "no plane group " + g;
            return f;
        }
        double dx = s.dx > 0 ? s.dx : w, dy = s.dy > 0 ? s.dy : h;
        if (groupSquare(g) || groupHexagonal(g)) dx = dy = s.dx > 0 ? s.dx : big;
        if (!(dx > 0) || !(dy > 0)) {
            f.why = "the lattice needs a spacing above 0";
            return f;
        }
        f.dx = dx, f.dy = dy;
        f.e1 = {dx, 0};
        f.e2 = groupHexagonal(g) ? Vec2{dx / 2, dx * std::sqrt(3.0) / 2} : Vec2{0, dy};
        const std::vector<Affine2> ops = groupOps(g, dx, dy);
        const int rows = std::max(1, s.ny);
        int unit = 0;
        for (int j = 0; j < rows; ++j) {
            int i0 = 0, i1 = std::max(1, s.nx) - 1;
            if (groupHexagonal(g) && !xCover) i0 -= j / 2, i1 -= j / 2;
            std::optional<Vec2> cover = xCover;
            if (sym == "roll" && !cover) cover = Vec2{-dx, std::max(1, s.count) * dx + dx};
            if (cover) {
                i0 = int(std::floor((cover->x - j * f.e2.x) / dx)) - 0;
                i1 = int(std::ceil((cover->y - j * f.e2.x) / dx));
            }
            for (int i = i0; i <= i1; ++i) {
                const Affine2 t = Affine2::translation(i * f.e1.x + j * f.e2.x, i * f.e1.y + j * f.e2.y);
                for (const Affine2& op : ops) copies.push_back({op.then(t), unit});
                ++unit;
            }
        }
        f.units = unit;
        f.symmetries.push_back(Affine2::translation(f.e1.x, f.e1.y));
        f.symmetries.push_back(Affine2::translation(f.e2.x, f.e2.y));
        for (size_t k = 1; k < ops.size(); ++k) f.symmetries.push_back(ops[k]);
    } else {
        f.why = "no symmetry " + sym + " (rotation, wallpaper, roll or unroll)";
        return f;
    }
    const Affine2 turn = Affine2::rotation(s.angle * kPi / 180);
    for (size_t k = 0; k < copies.size(); ++k) {
        const Affine2 t = std::fabs(s.angle) > 0 ? copies[k].first.then(turn) : copies[k].first;
        f.copies.push_back(t);
        for (const ProductCurve& c : cell) {
            ProductCurve tc = transformCurve(c, t);
            tc.key = c.key + "@" + std::to_string(k);
            f.raw.push_back(tc);
            f.rawUnit.push_back(copies[k].second);
        }
    }
    std::vector<int> u = f.rawUnit;
    f.curves = mergeCurves(f.raw, &u);
    if (f.curves.empty()) f.why = "the field has no centre lines";
    return f;
}

// ---------------------------------------------------------------- boundaries

Boundary rectangleBoundary(double x0, double y0, double x1, double y1)
{
    Boundary b;
    BarLoop l;
    const Vec2 p[4] = {{x0, y0}, {x1, y0}, {x1, y1}, {x0, y1}};
    for (int i = 0; i < 4; ++i) {
        ProductCurve c;
        c.isArc = false;
        c.p0 = p[i];
        c.p1 = p[(i + 1) % 4];
        c.key = "frame";
        l.edges.push_back(c);
    }
    b.loops.push_back(l);
    for (const Vec2& q : p) b.box.grow(q);
    return b;
}

Boundary circleBoundary(Vec2 c, double r)
{
    Boundary b;
    BarLoop l;
    ProductCurve pc;
    pc.isArc = true;
    pc.full = true;
    pc.c = c;
    pc.r = r;
    pc.a0 = 0;
    pc.sweep = kTau;
    pc.key = "frame";
    l.edges.push_back(pc);
    b.loops.push_back(l);
    b.box.grow(pc);
    return b;
}

Boundary annulusBoundary(Vec2 c, double r0, double r1)
{
    Boundary b = circleBoundary(c, r1);
    Boundary h = circleBoundary(c, r0);
    b.loops.push_back(h.loops[0]);
    return b;
}

bool insideBoundary(const Boundary& b, Vec2 p)
{
    int n = 0;
    for (const BarLoop& l : b.loops) n += pointInLoop(l, p) ? 1 : 0;
    return n % 2 == 1;
}

double distanceToBoundary(const Boundary& b, Vec2 p)
{
    double d = 1e300;
    for (const BarLoop& l : b.loops)
        for (const ProductCurve& c : l.edges) d = std::min(d, distanceToCurve(c, p));
    return d;
}

std::vector<ProductCurve> boundaryCurves(const Boundary& b)
{
    std::vector<ProductCurve> out;
    for (const BarLoop& l : b.loops)
        for (const ProductCurve& c : l.edges) out.push_back(c);
    return out;
}

namespace {

// A plane point of a 3D point.
Vec2 inPlane(const ON_Plane& pl, const ON_3dPoint& p, double* z = nullptr)
{
    const ON_3dVector d = p - pl.origin;
    if (z) *z = d * pl.zaxis;
    return {d * pl.xaxis, d * pl.yaxis};
}

void addPiece(const ON_Curve& c, const ON_Plane& pl, double tol, BarLoop& loop, int& approximated, double& offPlane)
{
    if (const auto* poly = ON_PolyCurve::Cast(&c)) {
        for (int i = 0; i < poly->Count(); ++i)
            if (const ON_Curve* s = poly->SegmentCurve(i)) addPiece(*s, pl, tol, loop, approximated, offPlane);
        return;
    }
    auto line = [&](const ON_3dPoint& a, const ON_3dPoint& b) {
        double za = 0, zb = 0;
        ProductCurve pc;
        pc.isArc = false;
        pc.p0 = inPlane(pl, a, &za);
        pc.p1 = inPlane(pl, b, &zb);
        offPlane = std::max({offPlane, std::fabs(za), std::fabs(zb)});
        pc.key = "frame";
        if (dist(pc.p0, pc.p1) > tol * 1e-3) loop.edges.push_back(pc);
    };
    ON_Polyline pts;
    if (c.IsPolyline(&pts) >= 2) {
        for (int i = 0; i + 1 < pts.Count(); ++i) line(pts[i], pts[i + 1]);
        return;
    }
    if (c.IsLinear(tol)) {
        line(c.PointAtStart(), c.PointAtEnd());
        return;
    }
    ON_Arc arc;
    if (c.IsArc(nullptr, &arc, tol)) {
        double z = 0;
        ProductCurve pc;
        pc.isArc = true;
        pc.c = inPlane(pl, arc.Center(), &z);
        offPlane = std::max(offPlane, std::fabs(z));
        pc.r = arc.Radius();
        const double sense = arc.plane.zaxis * pl.zaxis >= 0 ? 1 : -1;
        if (c.IsClosed()) {
            pc.full = true;
            pc.a0 = angleOf(pc.c, inPlane(pl, c.PointAtStart()));
            pc.sweep = sense * kTau;
        } else {
            pc.a0 = angleOf(pc.c, inPlane(pl, c.PointAtStart()));
            pc.sweep = sense * arc.AngleRadians();
        }
        pc.key = "frame";
        loop.edges.push_back(pc);
        return;
    }
    // split where it kinks, then each span again; a smooth free curve followed by short lines
    const ON_Interval dom = c.Domain();
    double t = dom.Min();
    std::vector<double> cuts = {t};
    for (int guard = 0; guard < 200; ++guard) {
        double tn = 0;
        if (!c.GetNextDiscontinuity(ON::continuity::G1_continuous, t, dom.Max(), &tn)) break;
        if (tn <= t) break;
        cuts.push_back(tn);
        t = tn;
    }
    if (cuts.back() < dom.Max()) cuts.push_back(dom.Max());
    if (cuts.size() > 2) {
        for (size_t i = 0; i + 1 < cuts.size(); ++i) {
            std::unique_ptr<ON_Curve> span(c.DuplicateCurve());
            if (!span || !span->Trim(ON_Interval(cuts[i], cuts[i + 1]))) continue;
            addPiece(*span, pl, tol, loop, approximated, offPlane);
        }
        return;
    }
    double length = 0;
    length = geval::curveLength(c);
    const int n = std::clamp(int(std::ceil(length / std::max(tol * 40, length / 2000))), 24, 2000);
    ON_3dPoint prev = c.PointAtStart();
    for (int i = 1; i <= n; ++i) {
        const ON_3dPoint q = c.PointAt(dom.ParameterAt(double(i) / n));
        line(prev, q);
        prev = q;
    }
    ++approximated;
}

}  // namespace

std::vector<ProductCurve> curvePieces(const ON_Curve& c, const ON_Plane& plane, double tol, int* approximated, double* offPlane)
{
    BarLoop loop;
    int approx = 0;
    double off = 0;
    addPiece(c, plane, tol, loop, approx, off);
    if (approximated) *approximated = approx;
    if (offPlane) *offPlane = off;
    for (ProductCurve& e : loop.edges) e.key.clear();
    return loop.edges;
}

std::optional<Boundary> boundaryFromCurve(const ON_Curve& c, const ON_Plane& plane, double tol, std::string& why)
{
    if (!c.IsClosed()) {
        why = "the boundary must be a closed curve";
        return std::nullopt;
    }
    Boundary b;
    BarLoop loop;
    double off = 0;
    addPiece(c, plane, tol, loop, b.approximated, off);
    if (loop.edges.empty()) {
        why = "the boundary has no length";
        return std::nullopt;
    }
    double size = 0;
    for (const ProductCurve& e : loop.edges) {
        b.box.grow(e);
    }
    size = std::hypot(b.box.width(), b.box.height());
    if (off > std::max(tol * 10, 1e-6 * size)) {
        why = "the boundary does not lie in the pattern's plane";
        return std::nullopt;
    }
    // the pieces end to end exactly
    for (size_t i = 0; i < loop.edges.size(); ++i) {
        ProductCurve& a = loop.edges[i];
        const ProductCurve& n = loop.edges[(i + 1) % loop.edges.size()];
        if (!a.isArc && !(isFull(a))) {
            const Vec2 s = n.isArc ? polar(n.c, n.r, n.a0) : n.p0;
            if (dist(a.p1, s) < tol) a.p1 = s;
        }
    }
    b.loops.push_back(loop);
    return b;
}

std::vector<ProductCurve> clipCurves(const std::vector<ProductCurve>& curves, const Boundary& b)
{
    const std::vector<ProductCurve> bc = boundaryCurves(b);
    const std::vector<ProductCurve> cs = subtractCurves(curves, bc);
    std::vector<ProductCurve> all = cs;
    all.insert(all.end(), bc.begin(), bc.end());
    std::vector<ProductCurve> kept;
    std::vector<int> units;
    for (const auto& [pc, src] : splitCurves(all)) {
        if (src < 0 || size_t(src) >= cs.size()) continue;
        if (!insideBoundary(b, midOf(pc))) continue;
        kept.push_back(pc);
    }
    return mergeCurves(kept);
}

// ---------------------------------------------------------------- cutting

const std::vector<std::string>& cutModeNames()
{
    static const std::vector<std::string> v = {"none", "cut", "frame", "whole", "fade"};
    return v;
}

std::vector<BarLoop> CutResult::outerLoops() const
{
    if (!flush) return regions.outer;
    std::vector<BarLoop> v;
    for (const RegionFace& f : faces) v.push_back(f.outer);
    return v;
}

std::vector<std::vector<BarLoop>> CutResult::openingLoops() const
{
    if (!flush) return regions.openings;
    std::vector<std::vector<BarLoop>> v(1);
    for (const RegionFace& f : faces)
        for (const BarLoop& h : f.holes) v[0].push_back(h);
    return v;
}

int CutResult::pieces() const { return flush ? int(faces.size()) : int(regions.outer.size()); }

CutResult cutField(const Field& f, const Boundary* b, const CutSpec& c, double bar, int layers)
{
    CutResult r;
    if (!(bar > 0)) {
        r.why = "the bar width must be above 0";
        return r;
    }
    const std::string mode = c.mode;
    const bool needsBoundary = mode == "cut" || mode == "frame" || mode == "whole" || (mode == "fade" && c.fadeFrom != "point");
    if (needsBoundary && (!b || !b->ok())) {
        r.why = "the " + mode + " mode needs a closed boundary curve";
        return r;
    }
    auto full = [&](const std::vector<ProductCurve>& s, double hw) {
        r.skeleton = s;
        r.halfWidths.assign(s.size(), hw);
    };
    if (mode == "none" || mode.empty()) {
        full(f.curves, bar / 2);
        r.regions = trimBars(r.skeleton, r.halfWidths, layers);
    } else if (mode == "frame") {
        const double fw = c.frame > 0 ? c.frame : bar;
        const std::vector<ProductCurve> bc = boundaryCurves(*b);
        const std::vector<ProductCurve> inner = clipCurves(f.curves, *b);
        r.skeleton = bc;
        r.halfWidths.assign(bc.size(), fw / 2);
        for (const ProductCurve& x : inner) r.skeleton.push_back(x), r.halfWidths.push_back(bar / 2);
        r.regions = trimBars(r.skeleton, r.halfWidths, layers);
    } else if (mode == "whole") {
        r.units = f.units;
        std::vector<char> ok(size_t(std::max(0, f.units)), 1);
        for (size_t i = 0; i < f.raw.size(); ++i) {
            const int u = f.rawUnit[i];
            if (u < 0 || size_t(u) >= ok.size() || !ok[size_t(u)]) continue;
            const ProductCurve& pc = f.raw[i];
            const int n = pc.isArc ? std::max(8, int(std::fabs(pc.sweep) / (kPi / 36))) : 4;
            for (int k = 0; k <= n && ok[size_t(u)]; ++k) {
                const Vec2 p = pc.isArc ? polar(pc.c, pc.r, pc.a0 + pc.sweep * k / n) : pc.p0 + (pc.p1 - pc.p0) * (double(k) / n);
                if (!insideBoundary(*b, p) || distanceToBoundary(*b, p) < bar / 2) ok[size_t(u)] = 0;
            }
        }
        std::vector<ProductCurve> kept;
        r.keptUnits = 0;
        for (size_t u = 0; u < ok.size(); ++u) r.keptUnits += ok[u] ? 1 : 0;
        for (size_t i = 0; i < f.raw.size(); ++i)
            if (f.rawUnit[i] >= 0 && size_t(f.rawUnit[i]) < ok.size() && ok[size_t(f.rawUnit[i])]) kept.push_back(f.raw[i]);
        if (kept.empty()) {
            r.why = "no cell lies wholly inside the boundary";
            return r;
        }
        full(mergeCurves(kept), bar / 2);
        r.regions = trimBars(r.skeleton, r.halfWidths, layers);
    } else if (mode == "cut") {
        // the bars of the field round the boundary (a margin beyond it, so its own edge is far off), then cut by it
        const double m = 2 * bar + 1e-6 * std::hypot(b->box.width(), b->box.height());
        const Boundary near = rectangleBoundary(b->box.x0 - m, b->box.y0 - m, b->box.x1 + m, b->box.y1 + m);
        const std::vector<ProductCurve> around = clipCurves(f.curves, near);
        if (around.empty()) {
            r.why = "the field does not reach the boundary";
            return r;
        }
        const BarRegions bars = trimBars(around, bar, 1);
        if (!bars.ok()) {
            r.why = bars.why;
            return r;
        }
        std::vector<BarLoop> solid = bars.outer;
        for (const BarLoop& l : bars.openings[0]) solid.push_back(l);
        r.faces = splitRegion(solid, boundaryCurves(*b), [&](Vec2 p) { return insideBoundary(*b, p); });
        r.flush = true;
        full(clipCurves(f.curves, *b), bar / 2);
        if (r.faces.empty()) r.why = "nothing of the bars lies inside the boundary";
        return r;
    } else if (mode == "fade") {
        std::vector<ProductCurve> base = b && b->ok() ? clipCurves(f.curves, *b) : f.curves;
        double D = c.fadeDistance;
        if (!(D > 0)) {
            const Box2 bb = b && b->ok() ? b->box : boxOf(base);
            D = std::min(bb.width(), bb.height()) / 6;
        }
        r.fadeDistance = D;
        const bool fromPoint = c.fadeFrom == "point";
        auto factor = [&](Vec2 p) {
            const double d = fromPoint ? dist(p, c.fadePoint) : distanceToBoundary(*b, p);
            const double t = std::clamp(d / D, 0.0, 1.0);
            return t * t * (3 - 2 * t);
        };
        for (const auto& [pc, src] : splitCurves(base)) {
            (void)src;
            // long pieces in parts, so the width can step down along them
            const double L = lengthOf(pc);
            const int parts = std::clamp(int(std::ceil(L / (D / 5))), 1, 64);
            for (int k = 0; k < parts; ++k) {
                ProductCurve q = pc;
                if (pc.isArc) {
                    q.full = false;
                    q.a0 = pc.a0 + pc.sweep * k / parts;
                    q.sweep = pc.sweep / parts;
                } else {
                    q.p0 = pc.p0 + (pc.p1 - pc.p0) * (double(k) / parts);
                    q.p1 = pc.p0 + (pc.p1 - pc.p0) * (double(k + 1) / parts);
                }
                const double fct = factor(midOf(q));
                if (fct < c.fadeMin) {
                    ++r.dropped;
                    continue;
                }
                r.skeleton.push_back(q);
                r.halfWidths.push_back(bar / 2 * fct);
            }
        }
        if (r.skeleton.empty()) {
            r.why = "every bar fades away: make the fade distance shorter";
            return r;
        }
        r.regions = trimBars(r.skeleton, r.halfWidths, 1);
        // scraps the fade cut loose (a bit of a bar with nothing round it) are left out: a small piece by itself is not a
        // pattern and would fall off a jewel or a panel
        if (r.regions.outer.size() > 1) {
            double big = 0;
            for (const BarLoop& l : r.regions.outer) big = std::max(big, std::fabs(l.area));
            std::vector<BarLoop> keep, gone;
            for (const BarLoop& l : r.regions.outer) (std::fabs(l.area) >= 0.05 * big ? keep : gone).push_back(l);
            if (!gone.empty()) {
                for (auto& layer : r.regions.openings) {
                    std::vector<BarLoop> left;
                    for (const BarLoop& o : layer) {
                        const Vec2 p = loopPoints(o, 30).front();
                        bool inGone = false;
                        for (const BarLoop& g : gone) inGone = inGone || pointInLoop(g, p);
                        if (!inGone) left.push_back(o);
                    }
                    layer = left;
                }
                r.scraps = int(gone.size());
                r.regions.outer = keep;
            }
        }
    } else {
        r.why = "no cut mode " + mode + " (none, cut, frame, whole or fade)";
        return r;
    }
    if (!r.regions.ok() && r.why.empty()) r.why = r.regions.why.empty() ? "no bars" : r.regions.why;
    return r;
}

// ---------------------------------------------------------------- log-polar

Vec2 rollPoint(Vec2 s, double L, double inner, double y0)
{
    const double th = kTau * s.x / L, rho = inner * std::exp(kTau * (s.y - y0) / L);
    return {rho * std::cos(th), rho * std::sin(th)};
}

Vec2 unrollPoint(Vec2 p, double L, double inner, double y0, double from)
{
    double th = std::atan2(p.y, p.x);
    while (th < from) th += kTau;
    while (th >= from + kTau) th -= kTau;
    const double rho = std::max(1e-300, std::hypot(p.x, p.y));
    return {L * th / kTau, y0 + L / kTau * std::log(rho / inner)};
}

Vec2 loopCentre(const BarLoop& l)
{
    const std::vector<Vec2> pts = loopPoints(l, 3);
    double a = 0, cx = 0, cy = 0;
    for (size_t i = 0, j = pts.size() - 1; i < pts.size(); j = i++) {
        const double k = cross(pts[j], pts[i]);
        a += k;
        cx += (pts[j].x + pts[i].x) * k;
        cy += (pts[j].y + pts[i].y) * k;
    }
    if (std::fabs(a) < 1e-300) return pts.empty() ? Vec2{} : pts[0];
    return {cx / (3 * a), cy / (3 * a)};
}

}  // namespace dn::tracery
