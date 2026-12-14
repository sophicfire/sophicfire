// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "OffsetSrf.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>

#include "core/FaceOps.h"
#include "core/ShellCurved.h"
#include "core/SurfaceTools.h"

namespace dn {

namespace {

constexpr int kDegree = 3;

// The unit normal, nudged inwards where it is not defined (poles, apexes).
ON_3dVector normalAt(const ON_Surface& s, double u, double v)
{
    ON_3dVector n = s.NormalAt(u, v);
    if (n.Length() > 0.5) return n;
    const ON_Interval du = s.Domain(0), dv = s.Domain(1);
    for (double f : {1e-7, 1e-5, 1e-3}) {
        n = s.NormalAt(u + f * (du.Mid() - u), v + f * (dv.Mid() - v));
        if (n.Length() > 0.5) return n;
    }
    return ON_3dVector::ZeroVector;
}

ON_3dPoint offsetPoint(const ON_Surface& s, double u, double v, double d) { return s.PointAt(u, v) + d * normalAt(s, u, v); }

// ---- interpolation with clamped cubic B-splines

// Full clamped knot vector (end knots repeated degree + 1 times) over the break points.
std::vector<double> fullKnots(const std::vector<double>& breaks)
{
    std::vector<double> k(size_t(kDegree), breaks.front());
    k.insert(k.end(), breaks.begin(), breaks.end());
    k.insert(k.end(), size_t(kDegree), breaks.back());
    return k;  // size = breaks + 2 * degree; control points = size - degree - 1
}

std::vector<double> greville(const std::vector<double>& k)
{
    const size_t n = k.size() - kDegree - 1;
    std::vector<double> g(n);
    for (size_t i = 0; i < n; ++i) g[i] = (k[i + 1] + k[i + 2] + k[i + 3]) / 3.0;
    return g;
}

// All basis functions at t (Cox - de Boor).
std::vector<double> basis(const std::vector<double>& k, double t)
{
    const size_t n = k.size() - kDegree - 1;
    std::vector<double> N(k.size() - 1, 0.0);
    // The span holding t (the last span takes the end).
    size_t span = kDegree;
    while (span + 1 < n && t >= k[span + 1]) ++span;
    N[span] = 1.0;
    for (int p = 1; p <= kDegree; ++p)
        for (size_t i = 0; i + p < k.size() - 1; ++i) {
            double a = 0, b = 0;
            if (k[i + p] > k[i]) a = (t - k[i]) / (k[i + p] - k[i]) * N[i];
            if (k[i + p + 1] > k[i + 1]) b = (k[i + p + 1] - t) / (k[i + p + 1] - k[i + 1]) * N[i + 1];
            N[i] = a + b;
        }
    N.resize(n);
    return N;
}

// Solves A x = rhs for several right-hand sides. A is a B-spline collocation matrix: banded and totally
// positive, so elimination without pivoting is stable and only the band needs work. False if singular.
bool solve(std::vector<std::vector<double>> A, std::vector<std::vector<ON_3dPoint>>& rhs)
{
    const size_t n = A.size();
    size_t bw = 0;  // half bandwidth
    for (size_t r = 0; r < n; ++r)
        for (size_t c = 0; c < n; ++c)
            if (A[r][c] != 0) bw = std::max(bw, r > c ? r - c : c - r);
    for (size_t c = 0; c < n; ++c) {
        if (std::abs(A[c][c]) < 1e-14) return false;
        const size_t last = std::min(n - 1, c + bw);
        for (size_t r = c + 1; r <= last; ++r) {
            const double f = A[r][c] / A[c][c];
            if (f == 0) continue;
            for (size_t j = c; j <= last; ++j) A[r][j] -= f * A[c][j];
            for (auto& col : rhs) col[r] = ON_3dPoint(ON_3dVector(col[r]) - f * ON_3dVector(col[c]));
        }
    }
    for (auto& col : rhs)
        for (size_t c = n; c-- > 0;) {
            ON_3dVector acc = ON_3dVector(col[c]);
            for (size_t j = c + 1; j <= std::min(n - 1, c + bw); ++j) acc -= A[c][j] * ON_3dVector(col[j]);
            col[c] = ON_3dPoint(acc / A[c][c]);
        }
    return true;
}

std::vector<std::vector<double>> collocation(const std::vector<double>& k, const std::vector<double>& g)
{
    std::vector<std::vector<double>> A;
    for (double t : g) A.push_back(basis(k, t));
    return A;
}

void setKnots(ON_NurbsSurface& s, int dir, const std::vector<double>& k)
{
    // openNURBS keeps all knots but the very first and very last.
    for (int i = 0; i < s.KnotCount(dir); ++i) s.SetKnot(dir, i, k[size_t(i + 1)]);
}

void setKnots(ON_NurbsCurve& c, const std::vector<double>& k)
{
    for (int i = 0; i < c.KnotCount(); ++i) c.SetKnot(i, k[size_t(i + 1)]);
}

std::vector<double> splitEach(const std::vector<double>& breaks, int parts)
{
    std::vector<double> out;
    for (size_t i = 0; i + 1 < breaks.size(); ++i)
        for (int k = 0; k < parts; ++k) out.push_back(breaks[i] + (breaks[i + 1] - breaks[i]) * k / parts);
    out.push_back(breaks.back());
    return out;
}

std::vector<double> spans(const ON_Surface& s, int dir)
{
    std::vector<double> b(size_t(s.SpanCount(dir) + 1));
    s.GetSpanVector(dir, b.data());
    return b;
}

// A cubic surface through these grid points at the Greville parameters of its knots.
std::unique_ptr<ON_NurbsSurface> interpolate(const std::vector<double>& ku, const std::vector<double>& kv,
                                             const std::vector<std::vector<ON_3dPoint>>& P)
{
    const auto gu = greville(ku), gv = greville(kv);
    const size_t nu = gu.size(), nv = gv.size();
    // Along u for each row of fixed v, then along v.
    std::vector<std::vector<ON_3dPoint>> cols(nv, std::vector<ON_3dPoint>(nu));
    for (size_t j = 0; j < nv; ++j)
        for (size_t i = 0; i < nu; ++i) cols[j][i] = P[i][j];
    if (!solve(collocation(ku, gu), cols)) return nullptr;
    std::vector<std::vector<ON_3dPoint>> rows(nu, std::vector<ON_3dPoint>(nv));
    for (size_t i = 0; i < nu; ++i)
        for (size_t j = 0; j < nv; ++j) rows[i][j] = cols[j][i];
    if (!solve(collocation(kv, gv), rows)) return nullptr;
    auto s = std::make_unique<ON_NurbsSurface>(3, false, kDegree + 1, kDegree + 1, int(nu), int(nv));
    setKnots(*s, 0, ku);
    setKnots(*s, 1, kv);
    for (size_t i = 0; i < nu; ++i)
        for (size_t j = 0; j < nv; ++j) s->SetCV(int(i), int(j), rows[i][j]);
    return s;
}

// The exact offset of a plane, sphere or cylinder (a transform of the surface), checked point by point.
// Null when the surface is none of these; `folded` when moving inwards goes past the centre or axis.
// A surface of revolution whose profile is straight (a cone, a cylinder seen as a cone) or an arc (a torus-like
// ring): moved along its normal it is the same revolution of the profile moved in its own plane (a straight one
// shifted, an arc grown or shrunk about its centre), on the same parameters (markup 20261112-000706: a cone's inside
// was fitted to 35 x 5 points where a cone is 9 x 2).
std::unique_ptr<ON_Surface> revOffset(const ON_RevSurface& rs, double d, double tol, bool& folded)
{
    const ON_Curve* c = rs.m_curve;
    if (!c || !(rs.m_angle.Length() > 0)) return nullptr;
    const ON_Interval cd = c->Domain();
    const double tm = cd.Mid();
    // The surface's normal where the profile is turned by the first angle, turned back onto the profile itself.
    const double su = rs.m_bTransposed ? tm : rs.m_t[0], sv = rs.m_bTransposed ? rs.m_t[0] : tm;
    ON_3dVector n = normalAt(rs, su, sv);
    if (n.Length() < 0.5) return nullptr;
    ON_Xform back;
    back.Rotation(-rs.m_angle[0], rs.m_axis.Direction(), rs.m_axis.from);
    n = back * n;
    std::unique_ptr<ON_Curve> moved(c->DuplicateCurve());
    ON_Arc arc;
    if (c->IsLinear(1e-3 * tol)) {
        if (!moved->Translate(d * n)) return nullptr;
    } else if (c->IsArc(nullptr, &arc, 1e-3 * tol)) {
        const double sign = (c->PointAt(tm) - arc.Center()) * n > 0 ? 1.0 : -1.0;
        const double r = arc.Radius() + sign * d;
        if (r <= tol) return folded = true, nullptr;
        if (!moved->Transform(ON_Xform::ScaleTransformation(arc.Center(), r / arc.Radius()))) return nullptr;
    } else {
        return nullptr;
    }
    auto out = std::make_unique<ON_RevSurface>(rs);
    delete out->m_curve;
    out->m_curve = moved.release();
    out->m_bbox.Destroy();
    return out;
}

std::unique_ptr<ON_Surface> exactOffset(const ON_Surface& s, double d, double tol, bool& folded)
{
    folded = false;
    const ON_Interval du = s.Domain(0), dv = s.Domain(1);
    const double um = du.Mid(), vm = dv.Mid();
    const ON_3dPoint pm = s.PointAt(um, vm);
    const ON_3dVector nm = normalAt(s, um, vm);
    ON_Xform xf;
    bool moved = true;  // xf set (plane, sphere, cylinder)
    ON_Plane pl;
    ON_Sphere sph;
    ON_Cylinder cyl;
    if (s.IsPlanar(&pl, tol)) {
        xf = ON_Xform::TranslationTransformation(d * nm);
    } else if (s.IsSphere(&sph, tol)) {
        const double sign = (pm - sph.Center()) * nm > 0 ? 1.0 : -1.0;
        const double r = sph.Radius() + sign * d;
        if (r <= tol) return folded = true, nullptr;
        xf = ON_Xform::ScaleTransformation(sph.Center(), r / sph.Radius());
    } else if (s.IsCylinder(&cyl, tol)) {
        const ON_Plane& cp = cyl.circle.plane;
        ON_3dVector out = pm - cp.origin;
        out -= (out * cp.zaxis) * cp.zaxis;
        const double sign = out * nm > 0 ? 1.0 : -1.0;
        const double r = cyl.circle.Radius() + sign * d;
        if (r <= tol) return folded = true, nullptr;
        const double k = r / cyl.circle.Radius();
        xf = ON_Xform::ScaleTransformation(cp, k, k, 1.0);
    } else {
        moved = false;
    }
    std::unique_ptr<ON_Surface> r;
    if (moved) {
        r.reset(s.DuplicateSurface());
        if (!r || !r->Transform(xf)) return nullptr;
    } else if (const auto* rs = ON_RevSurface::Cast(&s)) {
        r = revOffset(*rs, d, tol, folded);
        if (!r) return nullptr;
    } else {
        return nullptr;
    }
    for (int i = 0; i <= 6; ++i)
        for (int j = 0; j <= 6; ++j) {
            const double u = du.ParameterAt(i / 6.0), v = dv.ParameterAt(j / 6.0);
            if (normalAt(s, u, v).Length() < 0.5) continue;  // a pole: no normal to compare with
            if (r->PointAt(u, v).DistanceTo(offsetPoint(s, u, v, d)) > 1e-3 * tol) return nullptr;
        }
    return r;
}

// A cubic curve through the points of `f(t)` over [a, b], refined until within tol / 2 between them;
// all curves made with the same `breaks` share their knots.
template <class F> std::unique_ptr<ON_NurbsCurve> fitCurve(const F& f, const std::vector<double>& breaks)
{
    const auto k = fullKnots(breaks);
    const auto g = greville(k);
    std::vector<std::vector<ON_3dPoint>> rhs(1);
    for (double t : g) rhs[0].push_back(f(t));
    if (!solve(collocation(k, g), rhs)) return nullptr;
    auto c = std::make_unique<ON_NurbsCurve>(3, false, kDegree + 1, int(g.size()));
    setKnots(*c, k);
    for (size_t i = 0; i < g.size(); ++i) c->SetCV(int(i), rhs[0][i]);
    return c;
}

// Break points along a trim fine enough that curves fitted on both surfaces stay within tol / 2.
std::vector<double> trimBreaks(const ON_BrepTrim& t, const std::vector<const ON_Surface*>& surfaces, double tol)
{
    const ON_Interval d = t.Domain();
    std::vector<double> breaks = splitEach({d.Min(), d.Max()}, 4 * std::max(1, t.SpanCount()));
    for (int round = 0; round < 8; ++round) {
        bool ok = true;
        for (const ON_Surface* s : surfaces) {
            auto on = [&](double k) {
                const ON_3dPoint q = t.PointAt(k);
                return s->PointAt(q.x, q.y);
            };
            auto c = fitCurve(on, breaks);
            if (!c) return {};
            for (size_t i = 0; i + 1 < breaks.size() && ok; ++i)
                for (double f : {0.25, 0.5, 0.75}) {
                    const double k = breaks[i] + f * (breaks[i + 1] - breaks[i]);
                    if (c->PointAt(k).DistanceTo(on(k)) > 0.5 * tol) {
                        ok = false;
                        break;
                    }
                }
            if (!ok) break;
        }
        if (ok) return breaks;
        breaks = splitEach(breaks, 2);
    }
    return breaks;
}

// The single-face brep `b` with its surface replaced by `s` (same parameters): trims kept, edges
// remade on the new surface.
std::unique_ptr<ON_Brep> withSurface(const ON_Brep& b, std::unique_ptr<ON_Surface> s, double tol,
                                     const std::function<ON_2dPoint(double, double)>& map = {})
{
    auto r = std::make_unique<ON_Brep>(b);
    ON_BrepFace& f = r->m_F[0];
    const int si = f.m_si;
    delete r->m_S[si];
    r->m_S[si] = s.release();
    f.SetProxySurface(r->m_S[si]);
    const ON_Surface* ns = r->m_S[si];
    if (map) {
        // Each trim as a new curve in the new parameters, fine enough that the point on the surface stays put.
        for (int ti = 0; ti < r->m_T.Count(); ++ti) {
            ON_BrepTrim& t = r->m_T[ti];
            auto on = [&](double k) {
                const ON_3dPoint q = t.PointAt(k);
                const ON_2dPoint m = map(q.x, q.y);
                return ON_3dPoint(m.x, m.y, 0);
            };
            const ON_Interval d = t.Domain();
            std::vector<double> breaks = splitEach({d.Min(), d.Max()}, 4 * std::max(1, t.SpanCount()));
            std::unique_ptr<ON_NurbsCurve> c;
            for (int round = 0; round < 8; ++round) {
                c = fitCurve(on, breaks);
                if (!c) return nullptr;
                bool ok = true;
                for (size_t i = 0; i + 1 < breaks.size() && ok; ++i)
                    for (double g : {0.25, 0.5, 0.75}) {
                        const double k = breaks[i] + g * (breaks[i + 1] - breaks[i]);
                        const ON_3dPoint a = c->PointAt(k), e = on(k);
                        if (ns->PointAt(a.x, a.y).DistanceTo(ns->PointAt(e.x, e.y)) > 0.5 * tol) {
                            ok = false;
                            break;
                        }
                    }
                if (ok) break;
                breaks = splitEach(breaks, 2);
            }
            if (!c->ChangeDimension(2)) return nullptr;
            const int c2 = r->AddTrimCurve(c.release());
            t.m_c2i = c2;
            t.SetProxyCurve(r->m_C2[c2]);
        }
        r->SetTrimBoundingBoxes(false);
    }
    for (int ei = 0; ei < r->m_E.Count(); ++ei) {
        ON_BrepEdge& e = r->m_E[ei];
        if (e.m_ti.Count() < 1) continue;
        const ON_BrepTrim& t = r->m_T[e.m_ti[0]];
        const auto breaks = trimBreaks(t, {ns}, tol);
        if (breaks.empty()) return nullptr;
        auto c = fitCurve([&](double k) { const ON_3dPoint q = t.PointAt(k); return ns->PointAt(q.x, q.y); }, breaks);
        if (!c) return nullptr;
        if (t.m_bRev3d) c->Reverse();
        const int c3i = e.m_c3i;
        delete r->m_C3[c3i];
        r->m_C3[c3i] = c.release();
        e.SetProxyCurve(r->m_C3[c3i]);
        e.m_tolerance = tol;
    }
    for (int ti = 0; ti < r->m_T.Count(); ++ti) {
        const ON_BrepTrim& t = r->m_T[ti];
        const ON_3dPoint q0 = t.PointAtStart(), q1 = t.PointAtEnd();
        if (t.m_vi[0] >= 0) r->m_V[t.m_vi[0]].point = ns->PointAt(q0.x, q0.y);
        if (t.m_vi[1] >= 0) r->m_V[t.m_vi[1]].point = ns->PointAt(q1.x, q1.y);
    }
    for (int vi = 0; vi < r->m_V.Count(); ++vi) r->m_V[vi].m_tolerance = tol;
    r->DestroyMesh(ON::any_mesh);
    r->DestroyRuntimeCache();
    return r;
}

std::unique_ptr<ON_Brep> brepFrom(std::unique_ptr<ON_Surface> s, bool reversed)
{
    std::unique_ptr<ON_Brep> b(ON_Brep::New());
    ON_Surface* raw = s.release();
    if (!b->Create(raw)) {
        delete raw;
        return nullptr;
    }
    if (reversed) b->Flip();
    return b;
}

}  // namespace

namespace {
// The fit of an offset of a surface closed on itself (a fillet swept round a circle) closes only to within the fit:
// its first and last rows of points put on their average, so it closes exactly as the surface does and its seam's two
// edges join (markup 20261111-234600: a cone with its foot rounded could not be shelled).
void closeLike(ON_NurbsSurface& n, const ON_Surface& s)
{
    for (int dir = 0; dir < 2; ++dir) {
        if (!s.IsClosed(dir) || n.CVCount(dir) < 2) continue;
        const int a = n.CVCount(dir), b = n.CVCount(1 - dir);
        for (int k = 0; k < b; ++k) {
            ON_3dPoint p, q;
            dir == 0 ? (n.GetCV(0, k, p), n.GetCV(a - 1, k, q)) : (n.GetCV(k, 0, p), n.GetCV(k, a - 1, q));
            const ON_3dPoint m = 0.5 * (p + q);
            if (dir == 0) n.SetCV(0, k, m), n.SetCV(a - 1, k, m);
            else n.SetCV(k, 0, m), n.SetCV(k, a - 1, m);
        }
    }
}
}  // namespace

namespace {

// The fitted offset: the surface moved d(u, v) along its normal, interpolated at Greville points in its own
// parameters and refined where it misses (offsetSurface's general case; VariableOffsetSrf's every case).
std::unique_ptr<ON_Surface> fitOffset(const ON_Surface& s, const std::function<double(double, double)>& dist, double tol,
                                      std::string& why, double* worst = nullptr, ON_3dPoint* worstAt = nullptr);

// Card 34D (docs/commands/ai_freeform.md, gap 6): what the last offset said about its fit (looser than asked, or where it
// missed). One per thread: the commands read it right after the call.
thread_local std::string t_fitNote;

std::string shortNumber(double v)
{
    char b[40];
    std::snprintf(b, sizeof b, "%.3g", v);
    return b;
}

// The fitted offset within `tol`; when that cannot be reached (a surface of many spans offset in a model with a very
// small tolerance: the 33E canopy, 18 m in mm at 0.001), within the loosest of 10, 100, 1000 x tol that is no more than
// 0.2 % of the distance (said in the note); else why, with where it misses most.
std::unique_ptr<ON_Surface> fitOffsetLoosening(const ON_Surface& s, const std::function<double(double, double)>& dist, double d,
                                               double tol, std::string& why)
{
    double worst = 0;
    ON_3dPoint at = ON_3dPoint::UnsetPoint;
    auto r = fitOffset(s, dist, tol, why, &worst, &at);
    if (r || why.find("fold") != std::string::npos) return r;
    const double cap = std::max(10 * tol, 0.002 * std::abs(d));
    for (double f : {10.0, 100.0, 1000.0}) {
        const double t = f * tol;
        if (t > cap) break;
        std::string w;
        double wst = 0;
        ON_3dPoint a = ON_3dPoint::UnsetPoint;
        if (auto q = fitOffset(s, dist, t, w, &wst, &a)) {
            t_fitNote = "the offset is fitted within " + shortNumber(0.5 * t) + " (the model's tolerance " + shortNumber(tol) +
                        " could not be reached on this surface; Rebuild it lighter to offset it more closely)";
            return q;
        }
        if (w.find("fold") != std::string::npos) {
            why = w;
            return nullptr;
        }
        worst = wst, at = a;
    }
    why = "The offset could not be fitted within the tolerance (" + shortNumber(tol) + ", nor " + shortNumber(0.5 * cap) +
          "): it misses by up to " + shortNumber(worst) +
          (at.IsValid() ? " near " + shortNumber(at.x) + "," + shortNumber(at.y) + "," + shortNumber(at.z) : std::string()) +
          ". Rebuild the surface with fewer control points (Rebuild, or intent op=rebuild max_deviation=) and offset again.";
    return nullptr;
}

}  // namespace

std::string lastOffsetFitNote() { return t_fitNote; }

std::unique_ptr<ON_Surface> offsetSurface(const ON_Surface& s, double d, double tol, std::string& why)
{
    t_fitNote.clear();
    if (std::abs(d) <= tol) {
        why = "The distance must not be zero.";
        return nullptr;
    }
    bool folded = false;
    if (auto r = exactOffset(s, d, tol, folded)) return r;
    if (folded) {
        why = "The distance is larger than the surface's bend radius there; it would fold over.";
        return nullptr;
    }
    return fitOffsetLoosening(s, [d](double, double) { return d; }, d, tol, why);
}

std::unique_ptr<ON_Surface> offsetSurfaceVarying(const ON_Surface& s, const std::function<double(double, double)>& dist,
                                                 double tol, std::string& why)
{
    return fitOffset(s, dist, tol, why);
}

namespace {

std::unique_ptr<ON_Surface> fitOffset(const ON_Surface& s, const std::function<double(double, double)>& dist, double tol,
                                      std::string& why, double* worst, ON_3dPoint* worstAt)
{
    // Fit in the surface's own parameters; check between the fitted points how far the result is from
    // the true offset across it (along the normal: a slip along the surface is no error), and split only
    // the spans in u and in v where it is too far.
    std::vector<double> bu = splitEach(spans(s, 0), 2), bv = splitEach(spans(s, 1), 2);
    for (int round = 0; round < 8; ++round) {
        const auto ku = fullKnots(bu), kv = fullKnots(bv);
        const auto gu = greville(ku), gv = greville(kv);
        std::vector<std::vector<ON_3dPoint>> P(gu.size(), std::vector<ON_3dPoint>(gv.size()));
        for (size_t i = 0; i < gu.size(); ++i)
            for (size_t j = 0; j < gv.size(); ++j) P[i][j] = offsetPoint(s, gu[i], gv[j], dist(gu[i], gv[j]));
        auto r = interpolate(ku, kv, P);
        if (!r) break;
        closeLike(*r, s);
        std::vector<bool> splitU(bu.size() - 1, false), splitV(bv.size() - 1, false);
        bool close = true, flipped = false;
        // How far the fit is from the true offset at (u, v): across the surface, plus a share of the slip along it
        // (big slips mean a bad fit).
        auto error = [&](double u, double v) {
            const ON_3dVector n0 = normalAt(s, u, v);
            const ON_3dPoint want = s.PointAt(u, v) + dist(u, v) * n0;
            const ON_3dVector off = r->PointAt(u, v) - want;
            const ON_3dVector n1 = normalAt(*r, u, v);
            if (n0.Length() > 0.5 && n1.Length() > 0.5 && n0 * n1 < 0) flipped = true;
            const double e = std::abs(off * n0) + 0.05 * (off - (off * n0) * n0).Length();
            if (worst && e > *worst) {
                *worst = e;
                if (worstAt) *worstAt = want;
            }
            return e;
        };
        if (worst) *worst = 0;
        // Each cell checked along each way on its own (halfway along one, on the other's span lines), and split only
        // the way that is off: a fillet's arcs need more pieces across, not round its whole length (markup
        // 20261112-000706: its inside took 11 x 1315 points, the lines drawn at them filling the face black). Card 39C2:
        // four points along each side and nine inside (were two and four): the misses between the old ones reached
        // 0.00504 for a tolerance of 0.01 (over the half asked) on a bumpy surface, measured on a 60 x 60 grid.
        for (size_t i = 0; i + 1 < bu.size(); ++i)
            for (size_t j = 0; j + 1 < bv.size(); ++j) {
                const double u0 = bu[i], u1 = bu[i + 1], v0 = bv[j], v1 = bv[j + 1];
                bool offU = false, offV = false;
                for (double fu : {0.125, 0.375, 0.625, 0.875})
                    for (double v : {v0, v1}) offU = offU || error(u0 + fu * (u1 - u0), v) > 0.5 * tol;
                for (double fv : {0.125, 0.375, 0.625, 0.875})
                    for (double u : {u0, u1}) offV = offV || error(u, v0 + fv * (v1 - v0)) > 0.5 * tol;
                bool inside = false;
                if (!offU && !offV)
                    for (double fu : {0.25, 0.5, 0.75})
                        for (double fv : {0.25, 0.5, 0.75}) inside = inside || error(u0 + fu * (u1 - u0), v0 + fv * (v1 - v0)) > 0.5 * tol;
                if (inside) offU = offV = true;  // off only inside the cell: both ways, as before
                if (offU) close = false, splitU[i] = true;
                if (offV) close = false, splitV[j] = true;
            }
        if (flipped) {
            why = "The distance is larger than the surface's bend radius there; it would fold over.";
            return nullptr;
        }
        if (close) return r;
        if (bu.size() * bv.size() > 40000) break;
        auto refine = [](const std::vector<double>& b, const std::vector<bool>& mark) {
            std::vector<double> out;
            for (size_t i = 0; i + 1 < b.size(); ++i) {
                out.push_back(b[i]);
                if (mark[i]) out.push_back(0.5 * (b[i] + b[i + 1]));
            }
            out.push_back(b.back());
            return out;
        };
        bu = refine(bu, splitU);
        bv = refine(bv, splitV);
    }
    why = "The offset could not be fitted within the tolerance.";
    return nullptr;
}

}  // namespace

namespace {
std::unique_ptr<ON_Brep> offsetPolysurface(const ON_Brep& b, double d, double tol, std::string& why);
}

std::unique_ptr<ON_Brep> offsetFace(const ON_Brep& b, double d, double tol, std::string& why)
{
    if (b.m_F.Count() > 1) return offsetPolysurface(b, d, tol, why);  // card 58H
    if (b.m_F.Count() != 1) {
        why = "There is no surface to offset.";
        return nullptr;
    }
    const ON_BrepFace& f = b.m_F[0];
    const ON_Surface* s = f.SurfaceOf();
    if (!s) return nullptr;
    auto o = offsetSurface(*s, f.m_bRev ? -d : d, tol, why);
    if (!o) return nullptr;
    if (b.FaceIsSurface(0)) return brepFrom(std::move(o), f.m_bRev);
    auto r = withSurface(b, std::move(o), tol);
    if (!r || !r->IsValid()) {
        why = "The trimmed offset could not be made.";
        return nullptr;
    }
    return r;
}

std::unique_ptr<ON_Brep> offsetFaceVarying(const ON_Brep& b, const std::function<double(double, double)>& dist, double tol,
                                           std::string& why)
{
    if (b.m_F.Count() != 1) {
        why = "A varying offset works on single surfaces; explode the polysurface first.";
        return nullptr;
    }
    const ON_BrepFace& f = b.m_F[0];
    const ON_Surface* s = f.SurfaceOf();
    if (!s) return nullptr;
    const bool rev = f.m_bRev;
    auto o = offsetSurfaceVarying(*s, [&](double u, double v) { return rev ? -dist(u, v) : dist(u, v); }, tol, why);
    if (!o) return nullptr;
    if (b.FaceIsSurface(0)) return brepFrom(std::move(o), rev);
    auto r = withSurface(b, std::move(o), tol);
    if (!r || !r->IsValid()) {
        why = "The trimmed offset could not be made.";
        return nullptr;
    }
    return r;
}

std::unique_ptr<ON_Brep> offsetFaceLoose(const ON_Brep& b, double d, double tol, std::string& why)
{
    if (b.m_F.Count() != 1) {
        why = "A loose offset works on single surfaces; explode the polysurface first.";
        return nullptr;
    }
    const ON_BrepFace& f = b.m_F[0];
    const ON_Surface* s = f.SurfaceOf();
    if (!s) return nullptr;
    const double dd = f.m_bRev ? -d : d;
    auto n = std::make_unique<ON_NurbsSurface>();
    if (!s->GetNurbForm(*n)) {
        why = "The surface has no NURBS form.";
        return nullptr;
    }
    // Card 77I (batch58_plan 58K/58L, wd-5's fin ring): each control point moved along the normal at its Greville point.
    // A ruled band's lines stay lines, so a band twisting tighter than the thickness (a saddle folds an exact offset where
    // its bend radius is under the distance) still thickens evenly.
    const ON_NurbsSurface orig(*n);
    // Card 77L (wd-5 as a solid): a periodic direction's first and last control points are the same points again, with
    // Greville points outside the domain: taken round into it, so both copies move alike. They moved apart, the offset of
    // a closed band was open at its seam by a few hundredths, and the side walls did not join.
    auto greville = [&](int dir, int i) {
        double t = orig.GrevilleAbcissa(dir, i);
        const ON_Interval dom = orig.Domain(dir);
        if (!orig.IsPeriodic(dir) && !orig.IsClosed(dir)) return t;
        const double eps = 1e-9 * dom.Length();
        while (t < dom.Min() - eps) t += dom.Length();
        while (t >= dom.Max() - eps) t -= dom.Length();
        return t;
    };
    for (int i = 0; i < orig.CVCount(0); ++i)
        for (int j = 0; j < orig.CVCount(1); ++j) {
            ON_3dPoint p;
            orig.GetCV(i, j, p);
            // A direction of degree 1 (a ruled band's lines): the normal at the line's middle for both its ends, so each
            // line moves rigidly (moved along their own normals, which turn across a twisted band, the ends shear and
            // the band turns over).
            const double u = orig.Degree(0) == 1 && orig.Degree(1) > 1 ? orig.Domain(0).Mid() : greville(0, i);
            const double v = orig.Degree(1) == 1 && orig.Degree(0) > 1 ? orig.Domain(1).Mid() : greville(1, j);
            const ON_3dVector nn = normalAt(orig, u, v);
            if (nn.Length() < 0.5) {
                why = "The surface has no normal at one of its control points (a pole): it cannot be offset loosely.";
                return nullptr;
            }
            n->SetCV(i, j, p + dd * nn);
        }
    // Turned over anywhere (its normal against the surface's), it folds after all.
    const ON_Interval du = orig.Domain(0), dv = orig.Domain(1);
    for (int i = 0; i <= 24; ++i)
        for (int j = 0; j <= 24; ++j) {
            const double u = du.ParameterAt(i / 24.0), v = dv.ParameterAt(j / 24.0);
            const ON_3dVector a = normalAt(orig, u, v), c = normalAt(*n, u, v);
            if (a.Length() > 0.5 && c.Length() > 0.5 && a * c < 0) {
                why = "Even the loose offset turns over there; give a smaller distance.";
                return nullptr;
            }
        }
    if (b.FaceIsSurface(0)) return brepFrom(std::move(n), f.m_bRev);
    auto r = withSurface(b, std::move(n), tol);
    if (!r || !r->IsValid()) {
        why = "The trimmed offset could not be made.";
        return nullptr;
    }
    return r;
}

namespace {
thread_local bool g_looseSolid = false;  // card 77I: offsetSolidLoose's offsets
}

std::unique_ptr<ON_Brep> offsetSolidLoose(const ON_Brep& b, double d1, double d2, double tol, std::string& why)
{
    if (b.m_F.Count() != 1) {
        why = "A loose offset works on single surfaces; explode the polysurface first.";
        return nullptr;
    }
    g_looseSolid = true;
    auto r = offsetSolid(b, d1, d2, tol, why);
    g_looseSolid = false;
    return r;
}

std::unique_ptr<ON_Brep> offsetSolid(const ON_Brep& b, double d1, double d2, double tol, std::string& why)
{
    if (b.m_F.Count() > 1) {
        // Card 58H: a closed polysurface gives two shells, one inside the other; an open one is left to Thicken or
        // Shell, which make its side walls.
        if (!b.IsSolid()) {
            why = "Solid=Yes on an open polysurface is not done; use Thicken (or Shell on a closed solid) instead.";
            return nullptr;
        }
        if (d2 - d1 <= tol) {
            why = "The distance must not be zero.";
            return nullptr;
        }
        auto at = [&](double d) -> std::unique_ptr<ON_Brep> {
            if (std::abs(d) <= tol) return std::make_unique<ON_Brep>(b);
            return offsetPolysurface(b, d, tol, why);
        };
        auto lower = at(d1), upper = at(d2);
        if (!lower || !upper) return nullptr;
        if (!lower->IsSolid() || !upper->IsSolid()) {
            why = "The offset did not close up, so no solid could be made from it.";
            return nullptr;
        }
        lower->Flip();
        auto r = std::move(upper);
        r->Append(*lower);
        if (!r->IsValid()) {
            why = "The two offsets could not be made one solid.";
            return nullptr;
        }
        return r;
    }
    if (b.m_F.Count() != 1) {
        why = "There is no surface to offset.";
        return nullptr;
    }
    if (d2 - d1 <= tol) {
        why = "The distance must not be zero.";
        return nullptr;
    }
    const ON_BrepFace& f = b.m_F[0];
    ON_Plane pl;
    if (f.IsPlanar(&pl, tol)) {
        // Flat: the face moved to d1, swept straight to d2 (exact).
        ON_3dVector n = f.NormalAt(f.Domain(0).Mid(), f.Domain(1).Mid());
        if (f.m_bRev) n = -n;
        ON_Brep start(b);
        start.Translate(d1 * n);
        auto r = extrudeBrep(start, (d2 - d1) * n, tol);
        if (!r) why = "The solid could not be made.";
        return r;
    }
    auto at = [&](double d) -> std::unique_ptr<ON_Brep> {
        if (std::abs(d) <= tol) return std::make_unique<ON_Brep>(b);
        return g_looseSolid ? offsetFaceLoose(b, d, tol, why) : offsetFace(b, d, tol, why);
    };
    auto lower = at(d1), upper = at(d2);
    if (!lower || !upper) return nullptr;
    lower->Flip();  // faces away from the solid
    std::vector<std::unique_ptr<ON_Brep>> walls;
    // Walls along the open edges: ruled between the same points of the trim on both surfaces.
    const ON_Surface* s1 = lower->m_F[0].SurfaceOf();
    const ON_Surface* s2 = upper->m_F[0].SurfaceOf();
    for (int ei = 0; ei < b.m_E.Count(); ++ei) {
        const ON_BrepEdge& e = b.m_E[ei];
        if (e.m_ti.Count() != 1) continue;
        const int ti = e.m_ti[0];
        const ON_BrepTrim& t = b.m_T[ti];
        // Card 39C2 (thin shells' rims): each wall's two long sides are the faces' own edges, so the wall meets them
        // exactly (fitted on their own, wall and face edge lay up to the tolerance apart along a thin shell's rim). An
        // iso trim gives the surface's iso-curve; another the face's edge as made (the same trim in both faces).
        auto edgeOf = [&](const ON_Brep& side, const ON_Surface* s) -> std::unique_ptr<ON_NurbsCurve> {
            std::unique_ptr<ON_Curve> c;
            if (t.m_iso != ON_Surface::not_iso) {
                const ON_3dPoint a = t.PointAtStart(), z = t.PointAtEnd();
                const bool alongV = std::abs(z.x - a.x) < std::abs(z.y - a.y);  // u fixed: the curve runs in v
                c.reset(s->IsoCurve(alongV ? 1 : 0, alongV ? a.x : a.y));
                const double lo = alongV ? std::min(a.y, z.y) : std::min(a.x, z.x), hi = alongV ? std::max(a.y, z.y) : std::max(a.x, z.x);
                if (c && !(c->Domain().Min() == lo && c->Domain().Max() == hi) && !c->Trim(ON_Interval(lo, hi))) c.reset();
            } else if (ti < side.m_T.Count() && side.m_T[ti].m_ei >= 0 && side.m_T[ti].m_ei < side.m_E.Count()) {
                const ON_BrepEdge& se = side.m_E[side.m_T[ti].m_ei];
                if (se.EdgeCurveOf()) c.reset(se.EdgeCurveOf()->DuplicateCurve());
            }
            if (!c) return nullptr;
            // Running the trim's way: its start at the trim's start.
            const ON_3dPoint q = t.PointAtStart();
            const ON_3dPoint at = s->PointAt(q.x, q.y);
            if (c->PointAtEnd().DistanceTo(at) < c->PointAtStart().DistanceTo(at)) c->Reverse();
            auto n = std::make_unique<ON_NurbsCurve>();
            if (!c->GetNurbForm(*n)) return nullptr;
            return n;
        };
        auto c1 = edgeOf(*lower, s1), c2 = edgeOf(*upper, s2);
        if (!c1 || !c2) {
            const auto breaks = trimBreaks(t, {s1, s2}, tol);
            auto on = [&](const ON_Surface* s) {
                return [&t, s](double k) { const ON_3dPoint q = t.PointAt(k); return s->PointAt(q.x, q.y); };
            };
            c1 = fitCurve(on(s1), breaks), c2 = fitCurve(on(s2), breaks);
        }
        if (!c1 || !c2) {
            why = "The side walls could not be made.";
            return nullptr;
        }
        auto* wall = new ON_NurbsSurface();
        if (!wall->CreateRuledSurface(*c1, *c2)) {
            delete wall;
            why = "The side walls could not be made.";
            return nullptr;
        }
        if (auto w = brepFrom(std::unique_ptr<ON_Surface>(wall), false)) walls.push_back(std::move(w));
    }
    std::unique_ptr<ON_Brep> r;
    if (walls.empty()) {
        // A closed surface: two shells, one inside the other.
        r = std::move(lower);
        r->Append(*upper);
    } else {
        std::vector<const ON_Brep*> parts{lower.get(), upper.get()};
        for (const auto& w : walls) parts.push_back(w.get());
        JoinBrepsResult j = joinBreps(parts, tol);
        if (j.breps.size() != 1 || j.used[0].size() != parts.size()) {
            why = "The offset and the side walls could not be joined into a solid.";
            return nullptr;
        }
        r = std::move(j.breps[0]);
    }
    if (!r->IsSolid() || !r->IsValid()) {
        why = "The offset and the side walls could not be joined into a solid.";
        return nullptr;
    }
    if (meshVolume(*r) < 0) r->Flip();
    r->SetSolidOrientationForExperts(1);
    return r;
}

namespace {

// The edge of `b` nearest to `p` (by its midpoint and ends), or -1.
int nearestEdgeTo(const ON_Brep& b, const ON_3dPoint& p, double& dist)
{
    int best = -1;
    dist = ON_DBL_MAX;
    for (int ei = 0; ei < b.m_E.Count(); ++ei) {
        const ON_BrepEdge& e = b.m_E[ei];
        const ON_Interval dom = e.Domain();
        double dd = ON_DBL_MAX;
        for (int k = 0; k <= 32; ++k) dd = std::min(dd, e.PointAt(dom.ParameterAt(k / 32.0)).DistanceTo(p));
        if (dd < dist) dist = dd, best = ei;
    }
    return best;
}

// The face's normal (its surface's, turned when the face is reversed).
ON_3dVector faceNormal(const ON_BrepFace& f, double u, double v)
{
    ON_3dVector n = f.SurfaceOf()->NormalAt(u, v);
    return f.m_bRev ? -n : n;
}

// The direction on face `f`, square to the trim at parameter `k`, pointing into the face.
ON_3dVector intoFace(const ON_BrepTrim& t, double k)
{
    ON_3dPoint uv;
    ON_3dVector du;
    t.Ev1Der(k, uv, du);
    const ON_Surface* f = t.Face()->SurfaceOf();
    ON_3dPoint p;
    ON_3dVector su, sv;
    f->Ev1Der(uv.x, uv.y, p, su, sv);
    ON_3dVector in = -du.y * su + du.x * sv;  // left of the trim in (u, v): inside, for outer and inner loops alike
    in.Unitize();
    return in;
}

// Card 58H (batch58_scores item 12): offset a polysurface face by face. Faces meeting smoothly meet again; at a
// crease that opens up (outward at a convex edge) a ruled strip fills the gap, and the corner holes where three such
// strips meet are capped flat. A crease that closes up (the offsets would cross) is reported, as are gaps left over.
std::unique_ptr<ON_Brep> offsetPolysurface(const ON_Brep& b, double d, double tol, std::string& why)
{
    const int nf = b.m_F.Count();
    if (b.IsSolid()) {
        // A closed solid: every face moved, its neighbours extended or cut back to meet it (sharp corners), with OCCT;
        // without it, moved in as Shell moves a sealed hollow's inner skin.
        const int orient = b.SolidOrientation() < 0 ? -1 : 1;
        const double out = d * orient;  // along the outward normal
        if (faceOpsAvailable()) {
            std::vector<int> all(static_cast<size_t>(nf));
            for (int i = 0; i < nf; ++i) all[size_t(i)] = i;
            MoveFacesResult m = offsetFacesBy(b, all, out, tol);
            if (m.brep && m.brep->IsValid()) {
                if (orient < 0) m.brep->Flip();
                return std::move(m.brep);
            }
        }
        if (out < 0) {
            MoveFacesResult m = shellSolid(b, {}, -out, tol);  // flat solids its own way, the rest as shellCurved
            if (m.brep) {
                ON_SimpleArray<ON_Brep*> parts;
                m.brep->GetConnectedComponents(parts, false);
                ON_Brep* inner = nullptr;
                for (int k = 0; k < parts.Count(); ++k)
                    if (parts[k] && (!inner || parts[k]->BoundingBox().Diagonal().Length() < inner->BoundingBox().Diagonal().Length()))
                        inner = parts[k];
                std::unique_ptr<ON_Brep> r;
                if (parts.Count() == 2 && inner && inner->IsSolid()) {
                    r.reset(inner);
                    if (meshVolume(*r) < 0) r->Flip();
                    r->SetSolidOrientationForExperts(1);
                    if (orient < 0) r->Flip();
                }
                for (int k = 0; k < parts.Count(); ++k)
                    if (parts[k] != r.get()) delete parts[k];
                if (r) return r;
            }
        }
    }
    std::vector<std::unique_ptr<ON_Brep>> moved(static_cast<size_t>(nf));
    for (int fi = 0; fi < nf; ++fi) {
        std::unique_ptr<ON_Brep> one(b.DuplicateFace(fi, false));
        if (!one) {
            why = "Face " + std::to_string(fi) + " could not be copied.";
            return nullptr;
        }
        std::string w;
        moved[size_t(fi)] = offsetFace(*one, d, tol, w);
        if (!moved[size_t(fi)]) {
            why = "Face " + std::to_string(fi) + " could not be offset" + (w.empty() ? std::string(".") : ": " + w);
            return nullptr;
        }
    }
    std::vector<std::unique_ptr<ON_Brep>> strips;
    int closing = 0;
    const double gap = std::max(10 * tol, 1e-3 * std::abs(d));
    for (int ei = 0; ei < b.m_E.Count(); ++ei) {
        const ON_BrepEdge& e = b.m_E[ei];
        if (e.m_ti.Count() != 2) continue;
        const ON_BrepTrim& ta = b.m_T[e.m_ti[0]];
        const ON_BrepTrim& tb = b.m_T[e.m_ti[1]];
        const ON_BrepFace* fa = ta.Face();
        const ON_BrepFace* fbp = tb.Face();
        if (!fa || !fbp || fa == fbp) continue;  // a seam
        // At a few points along the edge: does the crease open up?
        bool opens = false, crosses = false;
        for (double s : {0.25, 0.5, 0.75}) {
            // The trims' parameters at this point of the edge (a trim may run against the edge).
            const double ka = ta.Domain().ParameterAt(ta.m_bRev3d ? 1 - s : s);
            const double kb = tb.Domain().ParameterAt(tb.m_bRev3d ? 1 - s : s);
            const ON_3dPoint uva = ta.PointAt(ka), uvb = tb.PointAt(kb);
            const ON_3dVector na = faceNormal(*fa, uva.x, uva.y), nb = faceNormal(*fbp, uvb.x, uvb.y);
            if ((na - nb).Length() * std::abs(d) <= gap) continue;  // smooth here
            const ON_3dVector inA = intoFace(ta, ka);
            // Face A below face B's tangent plane: a convex crease (seen from the normals' side).
            const bool convex = inA * nb < 0;
            if (convex == (d > 0)) opens = true;
            else crosses = true;
        }
        if (crosses && !opens) {
            ++closing;
            continue;
        }
        if (!opens) continue;
        // The strip: ruled between the two moved faces' edges that came from this one.
        const ON_3dPoint mid = e.PointAt(e.Domain().Mid());
        const double ka = ta.Domain().Mid(), kb = tb.Domain().Mid();
        const ON_3dPoint uva = ta.PointAt(ka), uvb = tb.PointAt(kb);
        const ON_3dPoint pa = mid + d * faceNormal(*fa, uva.x, uva.y), pb = mid + d * faceNormal(*fbp, uvb.x, uvb.y);
        const ON_Brep& ma = *moved[size_t(fa->m_face_index)];
        const ON_Brep& mb = *moved[size_t(fbp->m_face_index)];
        double da = 0, db = 0;
        const int ea = nearestEdgeTo(ma, pa, da), eb = nearestEdgeTo(mb, pb, db);
        if (ea < 0 || eb < 0 || da > 0.1 * std::abs(d) + 10 * tol || db > 0.1 * std::abs(d) + 10 * tol) continue;
        std::unique_ptr<ON_Curve> ca(ma.m_E[ea].DuplicateCurve()), cb(mb.m_E[eb].DuplicateCurve());
        if (!ca || !cb) continue;
        if (ca->PointAtStart().DistanceTo(cb->PointAtStart()) > ca->PointAtStart().DistanceTo(cb->PointAtEnd())) cb->Reverse();
        // Card 77I (OffsetSrf on polysurfaces, weight): a moved face's edge comes back fitted (a cylinder's rim as 137
        // control points); an edge that is a circle, an arc or a line is made exactly that again, so the strip between
        // two rims is a light ruled surface (9 x 2 for a circle), not a heavy fit.
        auto exact = [tol](std::unique_ptr<ON_Curve>& c) {
            ON_Arc arc;
            if (c->IsLinear(tol)) c = std::make_unique<ON_LineCurve>(c->PointAtStart(), c->PointAtEnd());
            else if (c->IsClosed() && c->IsArc(nullptr, &arc, tol)) {
                // Starting where the fitted curve starts, turning the same way.
                ON_Circle circ = arc;
                double t = 0;
                circ.ClosestPointTo(c->PointAtStart(), &t);
                circ.plane.Rotate(t, circ.plane.zaxis);
                circ.Create(circ.plane, circ.Radius());
                const ON_3dVector along = c->TangentAt(c->Domain().ParameterAt(0.01));
                auto made = std::make_unique<ON_ArcCurve>(circ);
                if (along * made->TangentAt(made->Domain().ParameterAt(0.01)) < 0) made->Reverse();
                c = std::move(made);
            } else if (!c->IsClosed() && c->IsArc(nullptr, &arc, tol)) {
                ON_Arc a2;
                if (a2.Create(c->PointAtStart(), c->PointAt(c->Domain().Mid()), c->PointAtEnd())) c = std::make_unique<ON_ArcCurve>(a2);
            }
        };
        if (ca->SpanCount() > 8 || cb->SpanCount() > 8) {
            exact(ca);
            exact(cb);
        }
        ON_NurbsCurve na, nb;
        if (!ca->GetNurbForm(na) || !cb->GetNurbForm(nb)) continue;
        auto* wall = new ON_NurbsSurface();
        if (!wall->CreateRuledSurface(na, nb)) {
            delete wall;
            continue;
        }
        if (auto w = brepFrom(std::unique_ptr<ON_Surface>(wall), false)) strips.push_back(std::move(w));
    }
    if (closing > 0) {
        why = std::to_string(closing) + (closing == 1 ? " crease closes up" : " creases close up") +
              " when offset this way (the faces' offsets would cross there); offset the other way, or explode and "
              "offset the faces one by one.";
        return nullptr;
    }
    std::vector<const ON_Brep*> parts;
    for (const auto& m : moved) parts.push_back(m.get());
    for (const auto& s : strips) parts.push_back(s.get());
    JoinBrepsResult j = joinBreps(parts, std::max(tol, 1e-6));
    std::unique_ptr<ON_Brep> r;
    if (j.breps.size() == 1 && j.used[0].size() == parts.size()) r = std::move(j.breps[0]);
    else {
        // Not all joined: everything in one polysurface anyway (its gaps reported below).
        r = std::make_unique<ON_Brep>();
        std::vector<bool> in(parts.size(), false);
        for (size_t k = 0; k < j.breps.size(); ++k) {
            r->Append(*j.breps[k]);
            for (int u : j.used[k]) in[size_t(u)] = true;
        }
        for (size_t k = 0; k < parts.size(); ++k)
            if (!in[k]) r->Append(*parts[k]);
    }
    auto nakedLoops = [](const ON_Brep& x) {
        int n = 0;
        for (int ei = 0; ei < x.m_E.Count(); ++ei)
            if (x.m_E[ei].m_ti.Count() == 1) ++n;
        return n;
    };
    const int before = nakedLoops(b);
    if (!strips.empty() && nakedLoops(*r) > before) {
        // Corner holes where strips meet: capped flat. Only small caps (a corner's size) are kept, so an open
        // polysurface's own openings stay open.
        CapResult c = capPlanarHoles(*r, std::max(tol, 1e-6), false);
        if (c.brep && c.brep->m_F.Count() > r->m_F.Count()) {
            const int had = r->m_F.Count();
            bool removed = false;
            for (int fi = c.brep->m_F.Count() - 1; fi >= had; --fi)
                if (c.brep->m_F[fi].BoundingBox().Diagonal().Length() > 4 * std::abs(d) + 10 * tol) {
                    c.brep->DeleteFace(c.brep->m_F[fi], false);
                    removed = true;
                }
            if (removed) c.brep->Compact();
            if (c.brep->IsValid()) r = std::move(c.brep);
        }
    }
    const int gaps = nakedLoops(*r) - before;
    if (!r->IsValid()) {
        why = "The offset faces could not be put together.";
        return nullptr;
    }
    if (b.IsSolid() && r->IsSolid()) {
        if (meshVolume(*r) < 0) r->Flip();
        r->SetSolidOrientationForExperts(1);
    }
    if (gaps > 0) why = std::to_string(gaps) + " open edge(s) left where the offset faces do not meet.";
    return r;
}

}  // namespace

std::unique_ptr<ON_Brep> replaceSurface(const ON_Brep& b, std::unique_ptr<ON_Surface> s, double tol)
{
    if (b.m_F.Count() != 1 || !s) return nullptr;
    return withSurface(b, std::move(s), tol);
}

std::unique_ptr<ON_Brep> replaceSurfaceRemapped(const ON_Brep& b, std::unique_ptr<ON_Surface> s,
                                                const std::function<ON_2dPoint(double, double)>& map, double tol)
{
    if (b.m_F.Count() != 1 || !s || !map) return nullptr;
    auto r = withSurface(b, std::move(s), tol, map);
    if (r) r->Compact();  // the old trim curves
    return r;
}

}  // namespace dn
