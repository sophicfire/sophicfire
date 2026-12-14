// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Paraboloid, PlanarBoolean, SrfSeam, SplitRefitSurface, SetSurfaceTangent and UnrollSrfUV
// (docs/commands/surface_solid_more.md).
#include "SurfaceSolidMore.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <optional>

#include "core/CurveBoolean.h"
#include "core/Measure.h"
#include "core/SurfaceTools.h"
#include "core/ThroughPoints.h"
#include "core/Unroll.h"

namespace dn {

namespace {

std::string lengthNum(double v)
{
    char s[32];
    std::snprintf(s, sizeof s, "%.4g", v);
    return s;
}

// A one-face brep's surface in NURBS form, or null.
std::unique_ptr<ON_NurbsSurface> nurbsOf(const ON_Brep& b)
{
    if (b.m_F.Count() != 1) return nullptr;
    const ON_Surface* s = b.m_F[0].SurfaceOf();
    if (!s) return nullptr;
    auto n = std::make_unique<ON_NurbsSurface>();
    if (!s->GetNurbForm(*n)) return nullptr;
    return n;
}

// A one-face brep on this surface, facing the way `like`'s face did.
std::unique_ptr<ON_Brep> brepOn(const ON_NurbsSurface& s, const ON_Brep& like)
{
    auto out = std::make_unique<ON_Brep>();
    ON_Surface* copy = s.Duplicate();
    if (!out->Create(copy)) {
        delete copy;
        return nullptr;
    }
    if (like.m_F.Count() && out->m_F.Count()) out->m_F[0].m_bRev = like.m_F[0].m_bRev;
    if (!out->IsValid()) return nullptr;
    return out;
}

// Points along a curve: each span cut into `per` pieces (corners of polylines kept).
std::vector<ON_3dPoint> samplesOf(const ON_Curve& c, int per)
{
    std::vector<ON_3dPoint> out;
    const int spans = std::max(1, c.SpanCount());
    std::vector<double> knots(size_t(spans) + 1);
    if (!c.GetSpanVector(knots.data())) {
        const ON_Interval d = c.Domain();
        knots = {d.Min(), d.Max()};
    }
    for (size_t k = 0; k + 1 < knots.size(); ++k)
        for (int i = 0; i < per; ++i) out.push_back(c.PointAt(knots[k] + (knots[k + 1] - knots[k]) * i / per));
    out.push_back(c.PointAtEnd());
    return out;
}

// Even-odd: whether a point is inside polygons (loops of a region).
bool insideLoops(const std::vector<std::vector<ON_2dPoint>>& loops, const ON_2dPoint& p)
{
    bool in = false;
    for (const auto& L : loops)
        for (size_t i = 0, n = L.size(); i < n; ++i) {
            const ON_2dPoint& a = L[i];
            const ON_2dPoint& b = L[(i + 1) % n];
            if ((a.y > p.y) != (b.y > p.y)) {
                const double x = a.x + (p.y - a.y) * (b.x - a.x) / (b.y - a.y);
                if (x > p.x) in = !in;
            }
        }
    return in;
}

// A point well inside a region given as loops (even-odd): across the widest gap of the scan line through the middle
// of the tallest band between its corners.
std::optional<ON_2dPoint> pointInside(const std::vector<std::vector<ON_2dPoint>>& loops)
{
    std::vector<double> ys;
    for (const auto& L : loops)
        for (const auto& p : L) ys.push_back(p.y);
    std::sort(ys.begin(), ys.end());
    std::vector<std::pair<double, double>> bands;  // (height, middle)
    for (size_t i = 0; i + 1 < ys.size(); ++i)
        if (ys[i + 1] - ys[i] > 1e-9) bands.push_back({ys[i + 1] - ys[i], 0.5 * (ys[i] + ys[i + 1])});
    std::sort(bands.begin(), bands.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
    std::optional<ON_2dPoint> best;
    double bestWidth = 0;
    for (size_t k = 0; k < std::min<size_t>(bands.size(), 8); ++k) {
        const double y = bands[k].second;
        std::vector<double> xs;
        for (const auto& L : loops)
            for (size_t i = 0, n = L.size(); i < n; ++i) {
                const ON_2dPoint& a = L[i];
                const ON_2dPoint& b = L[(i + 1) % n];
                if ((a.y > y) != (b.y > y)) xs.push_back(a.x + (y - a.y) * (b.x - a.x) / (b.y - a.y));
            }
        std::sort(xs.begin(), xs.end());
        for (size_t i = 0; i + 1 < xs.size(); i += 2)
            if (xs[i + 1] - xs[i] > bestWidth) bestWidth = xs[i + 1] - xs[i], best = ON_2dPoint(0.5 * (xs[i] + xs[i + 1]), y);
    }
    return best;
}

// A curve's length: five-point Gauss on each span cut in 16.
double arcLength(const ON_Curve& c)
{
    static const double x[5] = {-0.9061798459386640, -0.5384693101056831, 0, 0.5384693101056831, 0.9061798459386640};
    static const double w[5] = {0.2369268850561891, 0.4786286704993665, 0.5688888888888889, 0.4786286704993665, 0.2369268850561891};
    const int spans = std::max(1, c.SpanCount());
    std::vector<double> knots(size_t(spans) + 1);
    if (!c.GetSpanVector(knots.data())) knots = {c.Domain().Min(), c.Domain().Max()};
    double len = 0;
    for (size_t k = 0; k + 1 < knots.size(); ++k)
        for (int part = 0; part < 16; ++part) {
            const double a = knots[k] + (knots[k + 1] - knots[k]) * part / 16, b = knots[k] + (knots[k + 1] - knots[k]) * (part + 1) / 16;
            for (int i = 0; i < 5; ++i) len += 0.5 * (b - a) * w[i] * c.DerivativeAt(0.5 * (a + b) + 0.5 * (b - a) * x[i]).Length();
        }
    return len;
}

}  // namespace

// --- Paraboloid ------------------------------------------------------------------------------------------------------

double ParaboloidShape::radius() const { return std::sqrt(std::max(0.0, 4 * focal * depth)); }

bool paraboloidFromFocus(const ON_3dPoint& focus, const ON_3dVector& dir, const ON_3dPoint& rim, ParaboloidShape& out)
{
    ON_3dVector d = dir;
    if (!d.Unitize()) return false;
    const ON_3dVector v = rim - focus;
    const double a = v * d;
    const double across = (v - a * d).Length();
    if (across <= ON_ZERO_TOLERANCE * (1 + v.Length())) return false;
    const double L = v.Length();
    const double f = 0.5 * (L - a);  // the rim is as far from the focus as from the directrix, 2f below the vertex
    if (f <= ON_ZERO_TOLERANCE) return false;
    out.axis = d;
    out.focal = f;
    out.vertex = focus - f * d;
    out.depth = a + f;
    return out.depth > ON_ZERO_TOLERANCE;
}

std::unique_ptr<ON_NurbsCurve> paraboloidProfile(const ParaboloidShape& s, const ON_3dVector& side)
{
    ON_3dVector x = side - (side * s.axis) * s.axis;
    if (!x.Unitize()) {
        x.PerpendicularTo(s.axis);
        x.Unitize();
    }
    const double R = s.radius();
    auto c = std::make_unique<ON_NurbsCurve>(3, false, 3, 3);
    c->MakeClampedUniformKnotVector();
    // A parabola is a quadratic polynomial curve: the middle point halfway out at the vertex' height.
    c->SetCV(0, s.vertex);
    c->SetCV(1, s.vertex + 0.5 * R * x);
    c->SetCV(2, s.vertex + R * x + s.depth * s.axis);
    return c;
}

std::unique_ptr<ON_Brep> paraboloidBrep(const ParaboloidShape& s, bool solid, double tol, std::string& why)
{
    if (s.focal <= tol * 1e-3 || s.depth <= tol || s.radius() <= tol) {
        why = "The paraboloid would be flat.";
        return nullptr;
    }
    ON_3dVector side;
    side.PerpendicularTo(s.axis);
    auto profile = paraboloidProfile(s, side);
    auto b = revolveCurve(*profile, ON_Line(s.vertex, s.vertex + s.axis), 2 * ON_PI, tol, why);
    if (!b) {
        if (why.empty()) why = "The paraboloid could not be made.";
        return nullptr;
    }
    if (!solid) return b;
    CapResult capped = capPlanarHoles(*b, tol);
    if (!capped.brep || !capped.brep->IsValid()) {
        why = "The paraboloid's end could not be capped.";
        return nullptr;
    }
    return std::move(capped.brep);
}

// --- PlanarBoolean ---------------------------------------------------------------------------------------------------

bool flatRegionOfBrep(const ON_Brep& b, FlatRegion& out, ON_Plane* plane)
{
    if (b.m_F.Count() != 1) return false;
    const ON_BrepFace& f = b.m_F[0];
    ON_Plane pl;
    if (!f.IsPlanar(&pl, 1e-6 * (1 + b.BoundingBox().Diagonal().Length()))) return false;
    if (plane) *plane = pl;
    out.loops.clear();
    std::vector<std::shared_ptr<const ON_Curve>> holes;
    for (int li = 0; li < f.LoopCount(); ++li) {
        const ON_BrepLoop* L = f.Loop(li);
        if (!L) continue;
        ON_Curve* c = b.Loop3dCurve(*L);
        if (!c) continue;
        std::shared_ptr<const ON_Curve> sc(c);
        if (L->m_type == ON_BrepLoop::outer) out.loops.insert(out.loops.begin(), sc);
        else holes.push_back(sc);
    }
    for (auto& h : holes) out.loops.push_back(h);
    return !out.loops.empty();
}

PlanarBooleanResult planarBoolean(const std::vector<FlatRegion>& regions, PlanarOp op, const ON_3dVector& up, double tol)
{
    PlanarBooleanResult r;
    if (regions.size() < 2 || regions[0].loops.empty()) {
        r.why = "Select at least two flat regions.";
        return r;
    }
    ON_Plane plane;
    if (!regions[0].loops[0]->IsPlanar(&plane, tol)) {
        r.why = "The first region is not flat.";
        return r;
    }
    std::vector<const ON_Curve*> all;
    for (const auto& reg : regions)
        for (const auto& c : reg.loops) {
            all.push_back(c.get());
            for (const ON_3dPoint& p : samplesOf(*c, 16)) r.offPlane = std::max(r.offPlane, std::abs(plane.DistanceTo(p)));
        }
    if (r.offPlane > tol) {
        r.why = "The regions are not in one plane: one is off it by " + lengthNum(r.offPlane) + ".";
        return r;
    }
    const CurveRegions cr(all, tol);
    if (!cr.error().empty()) {
        r.why = cr.error();
        return r;
    }
    const ON_Plane& P = cr.plane();
    auto flat = [&](const ON_3dPoint& p) {
        double x = 0, y = 0;
        P.ClosestPointTo(p, &x, &y);
        return ON_2dPoint(x, y);
    };
    std::vector<std::vector<std::vector<ON_2dPoint>>> inputs;
    for (const auto& reg : regions) {
        std::vector<std::vector<ON_2dPoint>> loops;
        for (const auto& c : reg.loops) {
            std::vector<ON_2dPoint> L;
            for (const ON_3dPoint& p : samplesOf(*c, 32)) L.push_back(flat(p));
            loops.push_back(std::move(L));
        }
        inputs.push_back(std::move(loops));
    }
    std::vector<int> picked;
    for (int k = 0; k < cr.count(); ++k) {
        std::vector<std::vector<ON_2dPoint>> loops;
        for (const auto& L : cr.loops(k)) {
            std::vector<ON_2dPoint> l2;
            for (const ON_3dPoint& p : L) l2.push_back(flat(p));
            loops.push_back(std::move(l2));
        }
        const auto at = pointInside(loops);
        if (!at) continue;
        int in = 0;
        for (const auto& reg : inputs) in += insideLoops(reg, *at) ? 1 : 0;
        const bool inFirst = insideLoops(inputs[0], *at);
        bool take = false;
        switch (op) {
        case PlanarOp::Union: take = in > 0; break;
        case PlanarOp::Intersection: take = in == int(inputs.size()); break;
        case PlanarOp::Difference: take = inFirst && in == 1; break;
        }
        if (take) picked.push_back(k);
    }
    if (picked.empty()) {
        r.why = op == PlanarOp::Intersection ? "The regions do not overlap." : "Nothing is left.";
        return r;
    }
    auto outlines = cr.outlines(picked, true);
    std::vector<const ON_Curve*> raw;
    for (const auto& c : outlines) raw.push_back(c.get());
    ON_3dVector n = P.Normal();
    if (n * up < 0) n = -n;
    PlanarSurfaces ps = planarSurfaces(raw, n, tol);
    for (auto& b : ps.breps) {
        r.area += brepAreaProperties(*b).size;
        r.breps.push_back(std::move(b));
    }
    if (r.breps.empty()) r.why = "The result's outline could not be filled.";
    return r;
}

// --- SrfSeam ---------------------------------------------------------------------------------------------------------

int closedDirection(const ON_Brep& b)
{
    if (b.m_F.Count() != 1) return -1;
    const ON_Surface* s = b.m_F[0].SurfaceOf();
    if (!s) return -1;
    const bool u = s->IsClosed(0), v = s->IsClosed(1);
    return u && v ? 2 : u ? 0 : v ? 1 : -1;
}

bool nurbsParamsAt(const ON_Brep& b, const ON_3dPoint& p, double& u, double& v)
{
    auto n = nurbsOf(b);
    if (!n) return false;
    nearestOnSurface(*n, p, u, v);
    return true;
}

std::unique_ptr<ON_Brep> moveSurfaceSeam(const ON_Brep& b, int dir, const ON_3dPoint& through, std::string& why)
{
    const int closed = closedDirection(b);
    if (closed < 0) {
        why = "That is not a closed surface.";
        return nullptr;
    }
    if (!b.FaceIsSurface(0)) {
        why = "The surface is trimmed: SrfSeam takes an untrimmed closed surface.";
        return nullptr;
    }
    if (dir < 0) dir = closed == 1 ? 1 : 0;
    if (closed != 2 && dir != closed) {
        why = std::string("The surface is not closed in ") + (dir ? "v." : "u.");
        return nullptr;
    }
    auto n = nurbsOf(b);
    if (!n) {
        why = "The surface could not be read.";
        return nullptr;
    }
    double uv[2] = {0, 0};
    nearestOnSurface(*n, through, uv[0], uv[1]);
    const ON_Interval d = n->Domain(dir);
    double t = uv[dir];
    if (t <= d.Min() + 1e-12 * d.Length() || t >= d.Max() - 1e-12 * d.Length()) t = d.Min();
    if (t != d.Min() && !n->ChangeSurfaceSeam(dir, t)) {
        why = "The seam could not be moved there.";
        return nullptr;
    }
    auto out = brepOn(*n, b);
    if (!out) why = "The surface with its seam moved is not valid.";
    return out;
}

std::unique_ptr<ON_Curve> seamCurve(const ON_Brep& b, int dir)
{
    if (b.m_F.Count() != 1) return nullptr;
    const ON_Surface* s = b.m_F[0].SurfaceOf();
    if (!s) return nullptr;
    // The isocurve at the start of dir runs along the other direction.
    return std::unique_ptr<ON_Curve>(s->IsoCurve(1 - dir, s->Domain(dir).Min()));
}

// --- SplitRefitSurface -----------------------------------------------------------------------------------------------

namespace {

// A curve's points per control point: rows of basis values and their derivatives up to `der` at t (side -1: from
// below). basis[k][i]: the k-th derivative of the i-th basis function.
std::vector<std::vector<double>> basisAt(int order, int count, const double* knots, double t, int der, int side)
{
    ON_NurbsCurve unit(count, false, order, count);
    for (int i = 0; i < order + count - 2; ++i) unit.SetKnot(i, knots[i]);
    for (int i = 0; i < count; ++i) {
        double* cv = unit.CV(i);
        for (int k = 0; k < count; ++k) cv[k] = k == i ? 1 : 0;
    }
    std::vector<double> v(size_t(count) * size_t(der + 1));
    unit.Evaluate(t, der, count, v.data(), side);
    std::vector<std::vector<double>> out(size_t(der + 1), std::vector<double>(size_t(count)));
    for (int k = 0; k <= der; ++k)
        for (int i = 0; i < count; ++i) out[size_t(k)][size_t(i)] = v[size_t(k) * size_t(count) + size_t(i)];
    return out;
}

// Solves A x = b (n x n, dense) by Gaussian elimination with pivoting; b holds `cols` right-hand sides.
bool solveDense(std::vector<std::vector<double>> A, std::vector<std::vector<double>>& B)
{
    const size_t n = A.size();
    for (size_t c = 0; c < n; ++c) {
        size_t piv = c;
        for (size_t r = c + 1; r < n; ++r)
            if (std::abs(A[r][c]) > std::abs(A[piv][c])) piv = r;
        if (std::abs(A[piv][c]) < 1e-300) return false;
        std::swap(A[c], A[piv]);
        std::swap(B[c], B[piv]);
        for (size_t r = 0; r < n; ++r) {
            if (r == c) continue;
            const double f = A[r][c] / A[c][c];
            if (f == 0) continue;
            for (size_t k = c; k < n; ++k) A[r][k] -= f * A[c][k];
            for (size_t k = 0; k < B[r].size(); ++k) B[r][k] -= f * B[c][k];
        }
    }
    for (size_t r = 0; r < n; ++r)
        for (double& x : B[r]) x /= A[r][r];
    return true;
}

// Surfaces end to end along `dir` (same degree, same knots the other way, each one's first row at the last one's last).
std::unique_ptr<ON_NurbsSurface> joinAlong(const std::vector<const ON_NurbsSurface*>& parts, int dir)
{
    const ON_NurbsSurface& f = *parts.front();
    const int order = f.Order(dir), other = 1 - dir;
    const int deg = order - 1;
    int count = 0;
    for (size_t k = 0; k < parts.size(); ++k) count += parts[k]->CVCount(dir) - (k ? 1 : 0);
    const int m = f.CVCount(other);
    const bool rational = std::any_of(parts.begin(), parts.end(), [](auto* p) { return p->IsRational(); });
    auto out = std::make_unique<ON_NurbsSurface>(3, rational, dir == 0 ? order : f.Order(0), dir == 1 ? order : f.Order(1),
                                                 dir == 0 ? count : m, dir == 1 ? count : m);
    for (int i = 0; i < f.KnotCount(other); ++i) out->SetKnot(other, i, f.Knot(other, i));
    int ki = 0, ci = 0;
    for (size_t k = 0; k < parts.size(); ++k) {
        const ON_NurbsSurface& p = *parts[k];
        for (int i = k ? deg : 0; i < p.KnotCount(dir); ++i) out->SetKnot(dir, ki++, p.Knot(dir, i));
        for (int i = k ? 1 : 0; i < p.CVCount(dir); ++i, ++ci)
            for (int j = 0; j < m; ++j) {
                ON_4dPoint cv;
                if (dir == 0) p.GetCV(i, j, cv);
                else p.GetCV(j, i, cv);
                if (dir == 0) out->SetCV(ci, j, cv);
                else out->SetCV(j, ci, cv);
            }
    }
    return out;
}

}  // namespace

SplitRefitResult splitRefitSurface(const ON_Brep& b, double a, double b2, const SplitRefitOptions& o, double tol)
{
    SplitRefitResult r;
    if (b.m_F.Count() != 1) {
        r.why = "Select a single surface.";
        return r;
    }
    if (!b.FaceIsSurface(0)) {
        r.why = "The surface is trimmed: SplitRefitSurface takes an untrimmed surface.";
        return r;
    }
    auto n = nurbsOf(b);
    if (!n) {
        r.why = "The surface could not be read.";
        return r;
    }
    const int dir = o.dir, other = 1 - dir;
    n->ClampEnd(dir, 2);
    if (a > b2) std::swap(a, b2);
    const ON_Interval dom = n->Domain(dir);
    const double eps = 1e-9 * dom.Length();
    a = std::max(a, dom.Min()), b2 = std::min(b2, dom.Max());
    if (b2 - a <= 1e-6 * dom.Length()) {
        r.why = "The two isocurves are at the same place.";
        return r;
    }
    const int k = std::clamp(o.continuity, 0, 2);
    const bool before = a > dom.Min() + eps, after = b2 < dom.Max() - eps;
    const int deg = std::max(o.degree, n->Degree(dir));
    const int need = std::max(deg + 1, (before ? k + 1 : 1) + (after ? k + 1 : 1));
    if (o.pointCount < need) {
        r.why = "The section needs at least " + std::to_string(need) + " points for that degree and continuity.";
        return r;
    }
    if (n->Degree(dir) < deg) n->IncreaseDegree(dir, deg);

    // The three pieces: before, the section, after.
    ON_Surface *west = nullptr, *east = nullptr, *mid = nullptr, *last = nullptr;
    std::unique_ptr<ON_Surface> A, M, B;
    if (before) {
        if (!n->Split(dir, a, west, east)) {
            r.why = "The surface could not be split there.";
            return r;
        }
        A.reset(west), M.reset(east);
    } else {
        M.reset(n->Duplicate());
    }
    if (after) {
        if (!M->Split(dir, b2, mid, last)) {
            r.why = "The surface could not be split there.";
            return r;
        }
        M.reset(mid), B.reset(last);
    }
    auto* ms = ON_NurbsSurface::Cast(M.get());
    if (!ms) {
        r.why = "The surface could not be split there.";
        return r;
    }
    const bool rational = ms->IsRational();
    const int dim = rational ? 4 : 3;
    const int m = ms->CVCount(other);
    const int order = deg + 1, count = o.pointCount;

    // The section's knots: uniform, clamped, over [a, b2].
    std::vector<double> knots(size_t(order + count - 2));
    {
        ON_NurbsCurve tmp(1, false, order, count);
        tmp.MakeClampedUniformKnotVector(1.0);
        const double span = tmp.Knot(order + count - 3) - tmp.Knot(0);
        for (size_t i = 0; i < knots.size(); ++i) knots[i] = a + (tmp.Knot(int(i)) - tmp.Knot(0)) / span * (b2 - a);
    }
    const int der = k;
    const auto startB = basisAt(order, count, knots.data(), a, der, 1);
    const auto endB = basisAt(order, count, knots.data(), b2, der, -1);
    const int nS = std::max(40, 6 * count);
    std::vector<double> ts(static_cast<size_t>(nS));
    std::vector<std::vector<double>> sampleB(static_cast<size_t>(nS));
    for (int s = 0; s < nS; ++s) {
        ts[size_t(s)] = a + (b2 - a) * (s + 0.5) / nS;
        sampleB[size_t(s)] = basisAt(order, count, knots.data(), ts[size_t(s)], 0, 1)[0];
    }
    const int fixedStart = before ? k + 1 : 1, fixedEnd = after ? k + 1 : 1;
    const int freeCount = count - fixedStart - fixedEnd;

    ON_NurbsSurface out(3, rational, dir == 0 ? order : ms->Order(0), dir == 1 ? order : ms->Order(1), dir == 0 ? count : m,
                        dir == 1 ? count : m);
    for (int i = 0; i < int(knots.size()); ++i) out.SetKnot(dir, i, knots[size_t(i)]);
    for (int i = 0; i < ms->KnotCount(other); ++i) out.SetKnot(other, i, ms->Knot(other, i));

    for (int j = 0; j < m; ++j) {
        // The section's column (or row) j as a curve in homogeneous coordinates.
        ON_NurbsCurve col(dim, false, ms->Order(dir), ms->CVCount(dir));
        for (int i = 0; i < ms->KnotCount(dir); ++i) col.SetKnot(i, ms->Knot(dir, i));
        for (int i = 0; i < ms->CVCount(dir); ++i) {
            const double* cv = dir == 0 ? ms->CV(i, j) : ms->CV(j, i);
            for (int c = 0; c < dim; ++c) col.CV(i)[c] = cv[c];
        }
        std::vector<std::vector<double>> P(size_t(count), std::vector<double>(size_t(dim), 0));
        std::vector<double> ev(size_t(dim) * size_t(der + 1));
        // The ends: position, then each derivative in turn fixes the next point in.
        col.Evaluate(a, der, dim, ev.data(), 1);
        for (int d = 0; d < fixedStart; ++d) {
            std::vector<double> t(ev.begin() + d * dim, ev.begin() + (d + 1) * dim);
            for (int i = 0; i < d; ++i)
                for (int c = 0; c < dim; ++c) t[size_t(c)] -= startB[size_t(d)][size_t(i)] * P[size_t(i)][size_t(c)];
            for (int c = 0; c < dim; ++c) P[size_t(d)][size_t(c)] = t[size_t(c)] / startB[size_t(d)][size_t(d)];
        }
        col.Evaluate(b2, der, dim, ev.data(), -1);
        for (int d = 0; d < fixedEnd; ++d) {
            const int idx = count - 1 - d;
            std::vector<double> t(ev.begin() + d * dim, ev.begin() + (d + 1) * dim);
            for (int i = count - 1; i > idx; --i)
                for (int c = 0; c < dim; ++c) t[size_t(c)] -= endB[size_t(d)][size_t(i)] * P[size_t(i)][size_t(c)];
            for (int c = 0; c < dim; ++c) P[size_t(idx)][size_t(c)] = t[size_t(c)] / endB[size_t(d)][size_t(idx)];
        }
        // The points between: least squares to the old section's samples.
        if (freeCount > 0) {
            std::vector<std::vector<double>> AtA(size_t(freeCount), std::vector<double>(size_t(freeCount), 0));
            std::vector<std::vector<double>> Atb(size_t(freeCount), std::vector<double>(size_t(dim), 0));
            std::vector<double> pt(static_cast<size_t>(dim));
            for (int s = 0; s < nS; ++s) {
                col.Evaluate(ts[size_t(s)], 0, dim, pt.data());
                const auto& N = sampleB[size_t(s)];
                for (int i = 0; i < count; ++i)
                    if (i < fixedStart || i >= count - fixedEnd)
                        for (int c = 0; c < dim; ++c) pt[size_t(c)] -= N[size_t(i)] * P[size_t(i)][size_t(c)];
                for (int p = 0; p < freeCount; ++p) {
                    const double np = N[size_t(fixedStart + p)];
                    if (np == 0) continue;
                    for (int q = 0; q < freeCount; ++q) AtA[size_t(p)][size_t(q)] += np * N[size_t(fixedStart + q)];
                    for (int c = 0; c < dim; ++c) Atb[size_t(p)][size_t(c)] += np * pt[size_t(c)];
                }
            }
            for (int p = 0; p < freeCount; ++p) AtA[size_t(p)][size_t(p)] += 1e-12;
            if (!solveDense(AtA, Atb)) {
                r.why = "The section could not be fitted.";
                return r;
            }
            for (int p = 0; p < freeCount; ++p) P[size_t(fixedStart + p)] = Atb[size_t(p)];
        }
        for (int i = 0; i < count; ++i) {
            double* cv = dir == 0 ? out.CV(i, j) : out.CV(j, i);
            for (int c = 0; c < dim; ++c) cv[c] = P[size_t(i)][size_t(c)];
        }
    }
    // How far the new section is from the old one.
    for (int i = 0; i <= 20; ++i)
        for (int j = 0; j <= 20; ++j) {
            const double s = a + (b2 - a) * i / 20.0;
            const ON_Interval od = ms->Domain(other);
            const double t = od.ParameterAt(j / 20.0);
            const ON_3dPoint p0 = dir == 0 ? ms->PointAt(s, t) : ms->PointAt(t, s);
            const ON_3dPoint p1 = dir == 0 ? out.PointAt(s, t) : out.PointAt(t, s);
            r.deviation = std::max(r.deviation, p0.DistanceTo(p1));
        }
    std::vector<const ON_NurbsSurface*> parts;
    auto* as = ON_NurbsSurface::Cast(A.get());
    auto* bs = ON_NurbsSurface::Cast(B.get());
    if (as) parts.push_back(as);
    parts.push_back(&out);
    if (bs) parts.push_back(bs);
    auto joined = joinAlong(parts, dir);
    if (!joined || !joined->IsValid()) {
        r.why = "The pieces could not be joined again.";
        return r;
    }
    r.cvU = joined->CVCount(0), r.cvV = joined->CVCount(1);
    r.brep = brepOn(*joined, b);
    if (!r.brep) r.why = "The rebuilt surface is not valid.";
    (void)tol;
    return r;
}

// --- SetSurfaceTangent -----------------------------------------------------------------------------------------------

bool edgeSide(const ON_Brep& b, int edge, SurfaceSide& side)
{
    if (b.m_F.Count() != 1 || edge < 0 || edge >= b.m_E.Count() || !b.FaceIsSurface(0)) return false;
    const ON_BrepEdge& e = b.m_E[edge];
    for (int ti = 0; ti < e.TrimCount(); ++ti) {
        const ON_BrepTrim* t = e.Trim(ti);
        if (!t) continue;
        switch (t->m_iso) {
        case ON_Surface::W_iso: side = {0, false}; return true;
        case ON_Surface::E_iso: side = {0, true}; return true;
        case ON_Surface::S_iso: side = {1, false}; return true;
        case ON_Surface::N_iso: side = {1, true}; return true;
        default: break;
        }
    }
    return false;
}

ON_3dVector outwardTangent(const ON_Brep& b, const SurfaceSide& side)
{
    const ON_Surface* s = b.m_F.Count() == 1 ? b.m_F[0].SurfaceOf() : nullptr;
    if (!s) return ON_3dVector::ZeroVector;
    const ON_Interval du = s->Domain(0), dv = s->Domain(1);
    double uv[2] = {du.Mid(), dv.Mid()};
    uv[side.dir] = side.end ? s->Domain(side.dir).Max() : s->Domain(side.dir).Min();
    ON_3dPoint p;
    ON_3dVector su, sv;
    s->Ev1Der(uv[0], uv[1], p, su, sv);
    ON_3dVector t = side.dir == 0 ? su : sv;
    if (!side.end) t = -t;
    t.Unitize();
    return t;
}

ON_3dVector tangentTurned(const ON_Brep& b, const SurfaceSide& side, double angle)
{
    const ON_Surface* s = b.m_F.Count() == 1 ? b.m_F[0].SurfaceOf() : nullptr;
    if (!s) return ON_3dVector::ZeroVector;
    double uv[2] = {s->Domain(0).Mid(), s->Domain(1).Mid()};
    uv[side.dir] = side.end ? s->Domain(side.dir).Max() : s->Domain(side.dir).Min();
    ON_3dVector n = s->NormalAt(uv[0], uv[1]);
    if (b.m_F[0].m_bRev) n = -n;
    const ON_3dVector t = outwardTangent(b, side);
    ON_3dVector axis = ON_CrossProduct(t, n);
    if (!axis.Unitize()) return t;
    // Turning t about axis = t x n by a positive angle swings it towards the normal's side.
    ON_3dVector out = t * std::cos(angle) + ON_CrossProduct(axis, t) * std::sin(angle);
    out.Unitize();
    return out;
}

TangentResult setSurfaceTangent(const ON_Brep& b, const SurfaceSide& side, const ON_3dVector& outward, double tol)
{
    TangentResult r;
    ON_3dVector d = outward;
    if (!d.Unitize()) {
        r.why = "The direction has no length.";
        return r;
    }
    auto n = nurbsOf(b);
    if (!n || !b.FaceIsSurface(0)) {
        r.why = "Select an untrimmed edge of a surface.";
        return r;
    }
    const int dir = side.dir, other = 1 - dir;
    n->ClampEnd(dir, 2);
    if (n->CVCount(dir) < 4) {
        // Too few points across: the second row would be the far side. Raise the degree so the far side stays.
        n->IncreaseDegree(dir, std::max(3, n->Degree(dir) + 4 - n->CVCount(dir)));
        r.raised = true;
    }
    const int cnt = n->CVCount(dir);
    const int i0 = side.end ? cnt - 1 : 0, i1 = side.end ? cnt - 2 : 1;
    int moved = 0;
    for (int j = 0; j < n->CVCount(other); ++j) {
        ON_3dPoint p0, p1;
        if (dir == 0) n->GetCV(i0, j, p0), n->GetCV(i1, j, p1);
        else n->GetCV(j, i0, p0), n->GetCV(j, i1, p1);
        const double dist = p0.DistanceTo(p1);
        if (dist <= tol * 1e-3) continue;
        const ON_3dPoint q = p0 - dist * d;
        const double w = dir == 0 ? n->Weight(i1, j) : n->Weight(j, i1);
        const ON_4dPoint h(q.x * w, q.y * w, q.z * w, w);
        if (dir == 0) n->SetCV(i1, j, h);
        else n->SetCV(j, i1, h);
        ++moved;
    }
    if (!moved) {
        r.why = "The edge's control points have no row beside them to move.";
        return r;
    }
    r.brep = brepOn(*n, b);
    if (!r.brep) r.why = "The surface with that tangent is not valid.";
    return r;
}

// --- UnrollSrfUV -----------------------------------------------------------------------------------------------------

void averageIsoLengths(const ON_Surface& s, double& lu, double& lv)
{
    lu = lv = 0;
    const int n = 9;
    for (int dir = 0; dir < 2; ++dir) {
        const ON_Interval d = s.Domain(1 - dir);
        double sum = 0;
        int got = 0;
        for (int k = 0; k < n; ++k) {
            std::unique_ptr<ON_Curve> c(s.IsoCurve(dir, d.ParameterAt(k / double(n - 1))));
            if (c) sum += arcLength(*c), ++got;
        }
        (dir == 0 ? lu : lv) = got ? sum / got : 0;
    }
}

ON_3dPoint unrolledPoint(const UnrollUVResult& r, double u, double v)
{
    return r.corner + ON_3dVector(r.du.NormalizedParameterAt(u) * r.lengthU, r.dv.NormalizedParameterAt(v) * r.lengthV, 0);
}

UnrollUVResult unrollSurfaceUV(const ON_Brep& b, const ON_3dPoint& corner, double tol)
{
    UnrollUVResult r;
    if (b.m_F.Count() != 1) {
        r.why = "Select a single surface.";
        return r;
    }
    const ON_BrepFace& f = b.m_F[0];
    const ON_Surface* s = f.SurfaceOf();
    if (!s) {
        r.why = "The surface could not be read.";
        return r;
    }
    averageIsoLengths(*s, r.lengthU, r.lengthV);
    if (r.lengthU <= tol || r.lengthV <= tol) {
        r.why = "The surface has no length one way.";
        return r;
    }
    r.du = s->Domain(0), r.dv = s->Domain(1);
    r.corner = corner;
    const int g = 6;
    std::vector<double> us, vs;
    for (int i = 0; i <= g; ++i) us.push_back(r.du.ParameterAt(i / double(g))), vs.push_back(r.dv.ParameterAt(i / double(g)));
    std::vector<std::vector<ON_3dPoint>> Q(us.size(), std::vector<ON_3dPoint>(vs.size()));
    for (size_t i = 0; i < us.size(); ++i)
        for (size_t j = 0; j < vs.size(); ++j) Q[i][j] = unrolledPoint(r, us[i], vs[j]);
    r.brep = flatFaceThrough(f, us, vs, Q, tol);
    if (!r.brep) r.why = "The flat surface could not take the face's trims.";
    return r;
}

std::unique_ptr<ON_Curve> unrolledCurve(const UnrollUVResult& r, const ON_Surface& s, const ON_Curve& c, double tol)
{
    std::vector<ON_3dPoint> pts;
    const ON_Interval d = c.Domain();
    const int n = std::max(32, 8 * c.SpanCount());
    double u = r.du.Mid(), v = r.dv.Mid();
    for (int i = 0; i <= n; ++i) {
        const ON_3dPoint p = c.PointAt(d.ParameterAt(i / double(n)));
        if (nearestOnSurface(s, p, u, v) > 100 * tol + 0.01 * (r.lengthU + r.lengthV)) return nullptr;  // not on it
        pts.push_back(unrolledPoint(r, u, v));
    }
    const bool closed = c.IsClosed();
    if (closed) pts.pop_back();
    // Straight after laying out (a ruling of a cylinder): a line.
    bool straight = !closed;
    const ON_Line line(pts.front(), pts.back());
    for (const ON_3dPoint& p : pts)
        if (straight && line.DistanceTo(p) > tol) straight = false;
    if (straight && line.Length() > tol) return std::make_unique<ON_LineCurve>(line);
    auto out = curveFromPoints(pts, 3, true, closed);
    return out;
}

}  // namespace dn
