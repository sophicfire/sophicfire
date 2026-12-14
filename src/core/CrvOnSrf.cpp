// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "CrvOnSrf.h"

#include <algorithm>
#include <cmath>
#include <limits>

#include "core/CurveFit.h"
#include "core/CurveMath.h"
#include "core/CurveTools.h"
#include "core/SplitIso.h"
#include "core/SurfaceTools.h"
#include "core/ThroughPoints.h"

namespace dn {

namespace {

constexpr double kTwoPi = 2 * ON_PI;

// (u, v) brought into the domain: round a closed direction, clamped in an open one.
void wrapUv(const ON_Surface& s, double& u, double& v)
{
    for (int d = 0; d < 2; ++d) {
        double& x = d == 0 ? u : v;
        const ON_Interval I = s.Domain(d);
        if (s.IsClosed(d) && I.Length() > 0) {
            x = I.Min() + std::fmod(x - I.Min(), I.Length());
            if (x < I.Min()) x += I.Length();
        } else {
            x = std::clamp(x, I.Min(), I.Max());
        }
    }
}

ON_3dPoint pointAt(const ON_Surface& s, ON_2dPoint uv)
{
    wrapUv(s, uv.x, uv.y);
    return s.PointAt(uv.x, uv.y);
}

// Whether (u, v) lies on an edge of the domain in a direction that is not closed.
bool onOpenEdge(const ON_Surface& s, double u, double v)
{
    for (int d = 0; d < 2; ++d) {
        if (s.IsClosed(d)) continue;
        const ON_Interval I = s.Domain(d);
        const double x = d == 0 ? u : v, eps = 1e-7 * I.Length();
        if (x <= I.Min() + eps || x >= I.Max() - eps) return true;
    }
    return false;
}

// The nearby nearest point from (u, v), also trying across the seam of a closed direction (the plain search is clamped
// to the domain, so it stops at the seam).
double nearestWrapped(const ON_Surface& s, const ON_3dPoint& p, double& u, double& v)
{
    wrapUv(s, u, v);
    double bu = u, bv = v;
    double best = nearestOnSurfaceNear(s, p, bu, bv);
    for (int d = 0; d < 2; ++d) {
        if (!s.IsClosed(d)) continue;
        const ON_Interval I = s.Domain(d);
        const double x = d == 0 ? bu : bv, eps = 1e-6 * I.Length();
        if (x > I.Min() + eps && x < I.Max() - eps) continue;
        double tu = bu, tv = bv;
        (d == 0 ? tu : tv) = x < I.Mid() ? I.Max() : I.Min();
        const double other = nearestOnSurfaceNear(s, p, tu, tv);
        if (other < best - 1e-12) best = other, bu = tu, bv = tv;
    }
    u = bu, v = bv;
    return best;
}

// The parameter of `c` in [lo, hi] nearest q, by Newton steps from `seed` (the best of that, the seed and the ends).
double localClosest(const ON_Curve& c, const ON_3dPoint& q, double seed, double lo, double hi)
{
    double t = seed;
    for (int it = 0; it < 30; ++it) {
        ON_3dPoint P;
        ON_3dVector d1, d2;
        if (!c.Ev2Der(t, P, d1, d2)) break;
        const ON_3dVector r = P - q;
        double f2 = d1 * d1 + r * d2;
        if (f2 <= 0) f2 = d1 * d1;
        if (f2 <= 1e-300) break;
        const double nt = std::clamp(t - (r * d1) / f2, lo, hi);
        const bool still = std::abs(nt - t) <= 1e-14 * (1 + std::abs(hi - lo));
        t = nt;
        if (still) break;
    }
    double best = t, bestD = c.PointAt(t).DistanceTo(q);
    for (double x : {seed, lo, hi})
        if (const double d = c.PointAt(x).DistanceTo(q); d < bestD) best = x, bestD = d;
    return best;
}

struct Run {
    double a, b;  // b may lie past the end of a closed curve's domain (the run goes on across its seam)
    int label;
};

// The stretches of `c` with the same label (from `label(t)`, sampled at n places evenly along it, with each change
// found by halving), those labelled < 0 left out. On a closed curve, a run across its seam is one.
std::vector<Run> runsOf(const ON_Curve& c, const std::function<int(double)>& label, int n)
{
    const ON_Interval dom = c.Domain();
    const double L = arcLength(c, dom.Min(), dom.Max());
    std::vector<double> ts;
    if (L > 0) {
        std::vector<double> lengths;
        for (int i = 0; i <= n; ++i) lengths.push_back(L * i / n);
        ts = parametersAtLengths(c, lengths);
    } else {
        for (int i = 0; i <= n; ++i) ts.push_back(dom.ParameterAt(double(i) / n));
    }
    ts.front() = dom.Min(), ts.back() = dom.Max();
    std::vector<Run> runs;
    double start = ts[0];
    int cur = label(ts[0]);
    for (size_t i = 1; i < ts.size(); ++i) {
        const int next = label(ts[i]);
        if (next == cur) continue;
        double lo = ts[i - 1], hi = ts[i];
        for (int it = 0; it < 48; ++it) {
            const double mid = 0.5 * (lo + hi);
            (label(mid) == cur ? lo : hi) = mid;
        }
        // Each run ends and starts on its own side of the change (an offset there still reaches its distance).
        if (cur >= 0) runs.push_back({start, lo, cur});
        start = hi, cur = next;
    }
    if (cur >= 0) runs.push_back({start, dom.Max(), cur});
    if (c.IsClosed() && runs.size() >= 2 && runs.front().label == runs.back().label && runs.front().a == dom.Min() &&
        runs.back().b == dom.Max()) {
        runs.back().b = runs.front().b + dom.Length();
        runs.erase(runs.begin());
    }
    return runs;
}

// The parameter on the curve itself (runs across a closed curve's seam go past its domain).
double onCurve(const ON_Curve& c, double t)
{
    const ON_Interval dom = c.Domain();
    return t > dom.Max() ? t - dom.Length() : t;
}

// Where `c` turns a corner, within (a, b) (going on across a closed curve's seam when b lies past its end).
std::vector<double> kinksIn(const ON_Curve& c, double a, double b)
{
    const ON_Interval dom = c.Domain();
    std::vector<double> all;
    double t0 = dom.Min();
    for (int guard = 0; guard < 10000; ++guard) {
        double t = 0;
        if (!c.GetNextDiscontinuity(ON::continuity::G1_continuous, t0, dom.Max(), &t)) break;
        if (!(t > t0)) break;
        if (t < dom.Max()) all.push_back(t);
        t0 = t;
    }
    std::vector<double> out;
    const double eps = 1e-9 * dom.Length();
    for (double t : all) {
        if (t > a + eps && t < b - eps) out.push_back(t);
        if (t + dom.Length() > a + eps && t + dom.Length() < b - eps) out.push_back(t + dom.Length());
    }
    if (c.IsClosed() && b > dom.Max()) {  // the seam itself, when the curve turns there
        ON_3dVector t1 = c.TangentAt(dom.Max()), t2 = c.TangentAt(dom.Min());
        if (t1 * t2 < std::cos(1e-3) && dom.Max() > a + eps) out.push_back(dom.Max());
    }
    std::sort(out.begin(), out.end());
    return out;
}

bool smoothSeam(const ON_Curve& c)
{
    const ON_Interval dom = c.Domain();
    return c.TangentAt(dom.Max()) * c.TangentAt(dom.Min()) >= std::cos(1e-3);
}

// Each run fitted on its surface (split where the curve has corners), the pieces that meet joined.
std::vector<std::unique_ptr<ON_Curve>> fitRuns(const ON_Curve& c, const std::vector<Run>& runs,
                                               const std::function<const ON_Surface&(int)>& surfaceOf,
                                               const std::function<UvPath(int)>& pathOf, double tol)
{
    const ON_Interval dom = c.Domain();
    std::vector<std::unique_ptr<ON_Curve>> pieces;
    for (const Run& r : runs) {
        if (!(r.b > r.a)) continue;
        const ON_Surface& s = surfaceOf(r.label);
        const UvPath path = pathOf(r.label);
        const bool whole = c.IsClosed() && r.a == dom.Min() && r.b == dom.Max();
        std::vector<double> cuts{r.a};
        for (double k : kinksIn(c, r.a, r.b)) cuts.push_back(k);
        cuts.push_back(r.b);
        if (whole && cuts.size() == 2 && smoothSeam(c)) {
            if (auto f = fitCurveOnSurface(s, path, {r.a, r.b}, true, tol)) pieces.push_back(std::move(f));
            continue;
        }
        for (size_t i = 0; i + 1 < cuts.size(); ++i) {
            const double lo = cuts[i], hi = cuts[i + 1];
            if (arcLength(c, onCurve(c, lo), onCurve(c, lo) + (hi - lo)) < 0.1 * tol && hi <= dom.Max()) continue;
            if (auto f = fitCurveOnSurface(s, path, {lo, hi}, false, tol))
                if (f->PointAtStart().DistanceTo(f->PointAtEnd()) > 0.1 * tol || f->IsClosed()) pieces.push_back(std::move(f));
        }
    }
    if (pieces.size() < 2) return pieces;
    return joinAll(std::move(pieces), 10 * tol);
}

// The nearest point of a triangle to p.
ON_3dPoint nearestOnTriangle(const ON_3dPoint& p, const ON_3dPoint& a, const ON_3dPoint& b, const ON_3dPoint& c)
{
    const ON_3dVector ab = b - a, ac = c - a, ap = p - a;
    const double d1 = ab * ap, d2 = ac * ap;
    if (d1 <= 0 && d2 <= 0) return a;
    const ON_3dVector bp = p - b;
    const double d3 = ab * bp, d4 = ac * bp;
    if (d3 >= 0 && d4 <= d3) return b;
    const double vc = d1 * d4 - d3 * d2;
    if (vc <= 0 && d1 >= 0 && d3 <= 0) return a + (d1 / (d1 - d3)) * ab;
    const ON_3dVector cp = p - c;
    const double d5 = ab * cp, d6 = ac * cp;
    if (d6 >= 0 && d5 <= d6) return c;
    const double vb = d5 * d2 - d1 * d6;
    if (vb <= 0 && d2 >= 0 && d6 <= 0) return a + (d2 / (d2 - d6)) * ac;
    const double va = d3 * d6 - d5 * d4;
    if (va <= 0 && (d4 - d3) >= 0 && (d5 - d6) >= 0) return b + ((d4 - d3) / ((d4 - d3) + (d5 - d6))) * (c - b);
    const double den = 1 / (va + vb + vc);
    return a + ab * (vb * den) + ac * (vc * den);
}

// A walk across a surface that keeps as straight as it can: each step goes on along the last one, is put back on the
// surface, and the direction is turned into the new tangent plane.
struct Walker {
    const ON_Surface& s;
    double u, v;
    ON_3dPoint p;
    ON_3dVector dir;
    Walker(const ON_Surface& srf, double u0, double v0, ON_3dVector d) : s(srf), u(u0), v(v0), p(srf.PointAt(u0, v0))
    {
        const ON_3dVector n = s.NormalAt(u, v);
        dir = d - (d * n) * n;
        if (!dir.Unitize()) dir = ON_3dVector::ZeroVector;
    }
    // One step of about `len`; how far it went on the surface, or -1 when it ran off an edge (or got stuck).
    double step(double len)
    {
        if (dir.IsZero()) return -1;
        const ON_3dPoint q = p + len * dir;
        double nu = u, nv = v;
        nearestWrapped(s, q, nu, nv);
        const ON_3dPoint np = s.PointAt(nu, nv);
        if (onOpenEdge(s, nu, nv) && np.DistanceTo(q) > 0.25 * len) return -1;
        const double seg = np.DistanceTo(p);
        if (seg <= 1e-14) return -1;
        ON_3dVector nd = np - p;
        const ON_3dVector nn = s.NormalAt(nu, nv);
        nd = nd - (nd * nn) * nn;
        if (!nd.Unitize()) return -1;
        dir = nd, p = np, u = nu, v = nv;
        return seg;
    }
};

// Scales and a way of laying a surface's (u, v) out in space for interpolating in it: round a circle in a closed
// direction (so a curve may go round it and come back), each direction scaled by how fast the surface moves along it.
struct UvSpace {
    const ON_Surface& s;
    ON_Interval du, dv;
    int round = -1;  // the closed direction laid round a circle, if any
    double su = 1, sv = 1, R = 1;
    explicit UvSpace(const ON_Surface& srf) : s(srf), du(srf.Domain(0)), dv(srf.Domain(1))
    {
        double a = 0, b = 0;
        int n = 0;
        for (int i = 0; i < 5; ++i)
            for (int j = 0; j < 5; ++j) {
                ON_3dPoint P;
                ON_3dVector Su, Sv;
                if (!s.Ev1Der(du.ParameterAt((i + 0.5) / 5), dv.ParameterAt((j + 0.5) / 5), P, Su, Sv)) continue;
                a += Su.Length(), b += Sv.Length(), ++n;
            }
        if (n && a > 0) su = a / n;
        if (n && b > 0) sv = b / n;
        if (s.IsClosed(0)) round = 0, R = su * du.Length() / kTwoPi;
        else if (s.IsClosed(1)) round = 1, R = sv * dv.Length() / kTwoPi;
    }
    ON_3dPoint to(const ON_2dPoint& uv) const
    {
        if (round == 0) {
            const double th = kTwoPi * (uv.x - du.Min()) / du.Length();
            return ON_3dPoint(R * std::cos(th), R * std::sin(th), sv * (uv.y - dv.Min()));
        }
        if (round == 1) {
            const double th = kTwoPi * (uv.y - dv.Min()) / dv.Length();
            return ON_3dPoint(R * std::cos(th), R * std::sin(th), su * (uv.x - du.Min()));
        }
        return ON_3dPoint(su * (uv.x - du.Min()), sv * (uv.y - dv.Min()), 0);
    }
    ON_2dPoint from(const ON_3dPoint& e) const
    {
        if (round >= 0) {
            double th = std::atan2(e.y, e.x);
            if (th < 0) th += kTwoPi;
            if (round == 0) return ON_2dPoint(du.Min() + th / kTwoPi * du.Length(), std::clamp(dv.Min() + e.z / sv, dv.Min(), dv.Max()));
            return ON_2dPoint(std::clamp(du.Min() + e.z / su, du.Min(), du.Max()), dv.Min() + th / kTwoPi * dv.Length());
        }
        return ON_2dPoint(std::clamp(du.Min() + e.x / su, du.Min(), du.Max()), std::clamp(dv.Min() + e.y / sv, dv.Min(), dv.Max()));
    }
};

// The curve through the picked places laid out in UvSpace, and the parameters where it passes them.
std::unique_ptr<ON_NurbsCurve> uvGuide(const UvSpace& sp, const std::vector<ON_2dPoint>& uv, bool closed,
                                       std::vector<double>& breaks)
{
    std::vector<ON_3dPoint> pts;
    for (const ON_2dPoint& q : uv) {
        const ON_3dPoint e = sp.to(q);
        if (pts.empty() || e.DistanceTo(pts.back()) > 1e-9 * (1 + sp.R + sp.su + sp.sv)) pts.push_back(e);
    }
    if (closed && pts.size() > 1 && pts.back().DistanceTo(pts.front()) <= 1e-9 * (1 + sp.R + sp.su + sp.sv)) pts.pop_back();
    if (pts.size() < (closed ? 3u : 2u)) return nullptr;
    auto g = curveFromPoints(pts, 3, true, closed);
    if (!g) return nullptr;
    std::vector<double> T{0};
    for (size_t i = 1; i < pts.size(); ++i) T.push_back(T.back() + pts[i].DistanceTo(pts[i - 1]));
    if (closed) T.push_back(T.back() + pts.front().DistanceTo(pts.back()));
    const ON_Interval dom = g->Domain();
    breaks.clear();
    for (double x : T) breaks.push_back(dom.ParameterAt(x / T.back()));
    breaks.front() = dom.Min(), breaks.back() = dom.Max();
    return g;
}

bool solve2(const ON_3dVector& Su, const ON_3dVector& Sv, const ON_3dVector& r, double& x, double& y)
{
    const double a = Su * Su, b = Su * Sv, c = Sv * Sv, det = a * c - b * b;
    if (std::abs(det) <= 1e-300) return false;
    const double r1 = Su * r, r2 = Sv * r;
    x = (c * r1 - b * r2) / det, y = (a * r2 - b * r1) / det;
    return true;
}

}  // namespace

std::unique_ptr<ON_NurbsCurve> fitCurveOnSurface(const ON_Surface& s, const UvPath& path,
                                                 const std::vector<double>& breaks, bool closed, double tol)
{
    if (breaks.size() < 2) return nullptr;
    std::unique_ptr<ON_NurbsCurve> best;
    for (int k = 4; k <= 1024; k *= 2) {
        std::vector<double> ts;
        for (size_t i = 0; i + 1 < breaks.size(); ++i)
            for (int j = 0; j < k; ++j) ts.push_back(breaks[i] + (breaks[i + 1] - breaks[i]) * j / k);
        ts.push_back(breaks.back());
        if (best && ts.size() > 700) break;  // as fine as it gets (the interpolation is solved whole)
        std::vector<ON_3dPoint> pts;
        std::vector<double> kept;
        for (double t : ts) {
            ON_2dPoint uv;
            if (!path(t, uv)) return nullptr;
            const ON_3dPoint P = pointAt(s, uv);
            if (!pts.empty() && P.DistanceTo(pts.back()) <= 1e-10 * (1 + ON_3dVector(P).Length())) continue;
            pts.push_back(P), kept.push_back(t);
        }
        if (closed && pts.size() > 1 && pts.back().DistanceTo(pts.front()) <= 1e-10 * (1 + ON_3dVector(pts.front()).Length()))
            pts.pop_back(), kept.pop_back();
        if (pts.size() < (closed ? 3u : 2u)) return nullptr;
        auto c = curveFromPoints(pts, 3, true, closed);
        if (!c) return best;
        // The interpolation's parameters are the running distances between the points.
        std::vector<double> T{0};
        for (size_t i = 1; i < pts.size(); ++i) T.push_back(T.back() + pts[i].DistanceTo(pts[i - 1]));
        if (closed) T.push_back(T.back() + pts.front().DistanceTo(pts.back()));
        const ON_Interval dom = c->Domain();
        auto param = [&](double x) { return dom.ParameterAt(x / T.back()); };
        double dev = 0;
        const size_t pairs = closed ? pts.size() : pts.size() - 1;
        for (size_t i = 0; i < pairs; ++i) {
            const double ta = kept[i], tb = i + 1 < kept.size() ? kept[i + 1] : breaks.back();
            ON_2dPoint uv;
            if (!path(0.5 * (ta + tb), uv)) return nullptr;
            const ON_3dPoint q = pointAt(s, uv);
            const double lo = param(T[i]), hi = param(T[i + 1]), mid = 0.5 * (lo + hi);
            dev = std::max(dev, c->PointAt(localClosest(*c, q, mid, lo, hi)).DistanceTo(q));
            double u = uv.x, v = uv.y;
            dev = std::max(dev, nearestWrapped(s, c->PointAt(mid), u, v));
        }
        best = std::move(c);
        if (dev <= 0.5 * tol) {
            // Fewer control points where they are not needed: the same as a line or an arc (within half the
            // tolerance), or a refit within a quarter of it; kept when it still lies within half of it from the surface.
            std::unique_ptr<ON_NurbsCurve> light;
            ON_Arc arc;
            if (!closed && best->IsLinear(0.5 * tol)) {
                light = std::make_unique<ON_NurbsCurve>();
                ON_LineCurve(best->PointAtStart(), best->PointAtEnd()).GetNurbForm(*light);
            } else if (best->IsArc(nullptr, &arc, 0.5 * tol)) {
                light = std::make_unique<ON_NurbsCurve>();
                if (!ON_ArcCurve(arc).GetNurbForm(*light)) light.reset();
            } else {
                FitResult fit = refitToTolerance(*best, 0.25 * tol, 3, tol);
                if (auto* n = fit.curve ? ON_NurbsCurve::Cast(fit.curve.get()) : nullptr) {
                    fit.curve.release();
                    light.reset(n);
                }
            }
            if (light && light->CVCount() < best->CVCount() && light->IsClosed() == best->IsClosed() &&
                light->PointAtStart().DistanceTo(best->PointAtStart()) <= 0.25 * tol) {
                double off = 0;
                const ON_Interval ld = light->Domain();
                const int n = std::max(64, 8 * light->CVCount());
                for (int i = 0; i <= n && off <= 0.5 * tol; ++i) {
                    const ON_3dPoint q = light->PointAt(ld.ParameterAt(double(i) / n));
                    size_t j = 0;  // the nearest of the fitted points gives the start on the surface
                    for (size_t k = 1; k < pts.size(); ++k)
                        if (pts[k].DistanceTo(q) < pts[j].DistanceTo(q)) j = k;
                    ON_2dPoint uv;
                    if (!path(kept[j], uv)) break;
                    double u = uv.x, v = uv.y;
                    off = std::max(off, nearestWrapped(s, q, u, v));
                }
                if (off <= 0.5 * tol) best = std::move(light);
            }
            break;
        }
    }
    return best;
}

double curveOffSurface(const ON_Curve& c, const ON_Surface& s)
{
    double worst = 0;
    const ON_Interval dom = c.Domain();
    for (int i = 0; i <= 64; ++i) {
        double u = 0, v = 0;
        worst = std::max(worst, nearestOnSurface(s, c.PointAt(dom.ParameterAt(i / 64.0)), u, v));
    }
    return worst;
}

BrepNearest nearestOnBrep(const ON_Brep& b, const ON_3dPoint& p, double tol)
{
    // Card 77L: the faces whose boxes are nearest first, and no face whose box (or whose surface's nearest place) is further
    // than the best found: on a body with a groove of many spans every place asked each face's trims, and a grooved
    // streamlined body took minutes. Then, in the faces' order, as before: the answer is the same.
    std::vector<std::pair<double, int>> byBox;
    for (int f = 0; f < b.m_F.Count(); ++f) {
        const ON_BoundingBox bb = b.m_F[f].BoundingBox();
        byBox.push_back({bb.IsValid() ? bb.MinimumDistanceTo(p) : 0.0, f});
    }
    std::sort(byBox.begin(), byBox.end());
    std::vector<BrepNearest> found;
    double reach = ON_DBL_MAX;  // the nearest inside its trims so far, and what may count next to it
    for (const auto& [boxAway, f] : byBox) {
        if (boxAway > reach) break;
        const ON_BrepFace& F = b.m_F[f];
        BrepNearest n;
        n.face = f;
        n.distance = nearestOnSurface(F, p, n.u, n.v);
        if (n.distance > reach || !insideTrims(F, n.u, n.v)) continue;  // the nearest place of the surface is trimmed away
        found.push_back(n);
        reach = std::min(reach, n.distance + 11 * tol);
    }
    std::sort(found.begin(), found.end(), [](const BrepNearest& x, const BrepNearest& y) { return x.face < y.face; });
    std::vector<BrepNearest> all;
    BrepNearest best;
    for (BrepNearest& n : found) {
        const ON_BrepFace& F = b.m_F[n.face];
        n.point = F.PointAt(n.u, n.v);
        if (n.distance > tol && onOpenEdge(F, n.u, n.v)) {
            ON_3dVector N = F.NormalAt(n.u, n.v);
            const ON_3dVector r = p - n.point;
            n.edge = n.beyond = (r - (r * N) * N).Length() > tol;
        }
        all.push_back(n);
        if (n.distance < best.distance - 0.01 * tol) best = n;  // a tie (on an edge two faces share) keeps the first
    }
    if (best.beyond)  // past an edge another face shares: on the polysurface after all
        for (const BrepNearest& n : all)
            if (n.face != best.face && n.point.DistanceTo(best.point) <= 10 * tol) best.beyond = false;
    return best;
}

MeshNearest nearestOnMesh(const ON_Mesh& m, const ON_3dPoint& p)
{
    MeshNearest best;
    for (int f = 0; f < m.FaceCount(); ++f) {
        const ON_MeshFace& F = m.m_F[f];
        for (int k = 0; k < (F.IsQuad() ? 2 : 1); ++k) {
            const ON_3dPoint a = m.Vertex(F.vi[0]), b = m.Vertex(F.vi[k == 0 ? 1 : 2]), c = m.Vertex(F.vi[k == 0 ? 2 : 3]);
            const ON_3dPoint q = nearestOnTriangle(p, a, b, c);
            const double d = q.DistanceTo(p);
            if (d < best.distance) best.distance = d, best.point = q, best.face = f;
        }
    }
    return best;
}

std::vector<std::unique_ptr<ON_Curve>> pullCurve(const ON_Curve& c, const ON_Brep& b, double tol)
{
    auto label = [&](double t) {
        // Stretches running along an edge two faces share are pieces of their own (the pulled curve turns a corner
        // where it reaches or leaves the edge).
        const BrepNearest n = nearestOnBrep(b, c.PointAt(t), tol);
        return n.beyond ? -1 : n.edge ? n.face + b.m_F.Count() : n.face;
    };
    const auto runs = runsOf(c, label, 200);
    const int F = b.m_F.Count();
    auto surfaceOf = [&](int f) -> const ON_Surface& { return b.m_F[f % F]; };
    auto pathOf = [&](int label) -> UvPath {
        const int f = label % F;
        return [&c, &b, f](double t, ON_2dPoint& uv) {
            double u = 0, v = 0;
            nearestOnSurface(b.m_F[f], c.PointAt(onCurve(c, t)), u, v);
            uv.Set(u, v);
            return true;
        };
    };
    return fitRuns(c, runs, surfaceOf, pathOf, tol);
}

std::unique_ptr<ON_Curve> pullCurveToMesh(const ON_Curve& c, const ON_Mesh& m, double tol)
{
    if (m.FaceCount() == 0) return nullptr;
    const ON_Interval dom = c.Domain();
    const double L = arcLength(c, dom.Min(), dom.Max());
    std::vector<double> lengths;
    const int n = 200;
    for (int i = 0; i <= n; ++i) lengths.push_back(L * i / n);
    std::vector<double> ts = L > 0 ? parametersAtLengths(c, lengths) : std::vector<double>{dom.Min(), dom.Max()};
    ts.front() = dom.Min(), ts.back() = dom.Max();
    auto at = [&](double t) { return nearestOnMesh(m, c.PointAt(t)); };
    std::vector<ON_3dPoint> pts{at(ts.front()).point};
    // A point where the nearest face changes: halved down to where it changes, the nearest point there lies on the edge.
    std::function<void(double, int, double, int, int)> crossings = [&](double t0, int f0, double t1, int f1, int depth) {
        if (f0 == f1) return;
        const double tm = 0.5 * (t0 + t1);
        if (depth > 44 || t1 - t0 <= 1e-13 * dom.Length()) {
            pts.push_back(at(tm).point);
            return;
        }
        const int fm = at(tm).face;
        crossings(t0, f0, tm, fm, depth + 1);
        crossings(tm, fm, t1, f1, depth + 1);
    };
    int prev = at(ts.front()).face;
    for (size_t i = 1; i < ts.size(); ++i) {
        const int f = at(ts[i]).face;
        crossings(ts[i - 1], prev, ts[i], f, 0);
        prev = f;
    }
    const ON_3dPoint last = at(ts.back()).point;
    ON_3dPointArray out;
    for (const ON_3dPoint& p : pts)
        if (out.Count() == 0 || p.DistanceTo(*out.Last()) > 0.1 * tol) out.Append(p);
    if (out.Count() > 1 && last.DistanceTo(*out.Last()) <= 0.1 * tol) *out.Last() = last;
    else out.Append(last);
    if (c.IsClosed() && out.Count() > 2) {
        if (out.Last()->DistanceTo(out[0]) <= 0.1 * tol) *out.Last() = out[0];
        else out.Append(out[0]);
    }
    if (out.Count() < 2) return nullptr;
    return std::make_unique<ON_PolylineCurve>(out);
}

std::unique_ptr<ON_Curve> pullControlPoints(const ON_Curve& c, const ON_Brep* b, const ON_Mesh* m)
{
    auto n = std::make_unique<ON_NurbsCurve>();
    if (!c.GetNurbForm(*n) || (!b && !m)) return nullptr;
    for (int i = 0; i < n->CVCount(); ++i) {
        ON_3dPoint p;
        n->GetCV(i, p);
        const ON_3dPoint q = b ? nearestOnBrep(*b, p, ON_ZERO_TOLERANCE).point : nearestOnMesh(*m, p).point;
        if (!q.IsValid()) return nullptr;
        if (n->IsRational()) {
            const double w = n->Weight(i);
            n->SetCV(i, ON_4dPoint(q.x * w, q.y * w, q.z * w, w));
        } else {
            n->SetCV(i, q);
        }
    }
    return n;
}

std::unique_ptr<ON_NurbsCurve> interpCurveOnSurface(const ON_Surface& s, const std::vector<ON_2dPoint>& uv, bool closed,
                                                    double tol)
{
    const UvSpace sp(s);
    std::vector<double> breaks;
    const std::shared_ptr<ON_NurbsCurve> g = uvGuide(sp, uv, closed, breaks);
    if (!g) return nullptr;
    const UvPath path = [g, &sp](double t, ON_2dPoint& q) {
        q = sp.from(g->PointAt(t));
        return true;
    };
    return fitCurveOnSurface(s, path, breaks, closed, tol);
}

std::vector<ON_3dPoint> interpPreviewOnSurface(const ON_Surface& s, const std::vector<ON_2dPoint>& uv, bool closed, int n)
{
    const UvSpace sp(s);
    std::vector<double> breaks;
    const auto g = uvGuide(sp, uv, closed, breaks);
    std::vector<ON_3dPoint> out;
    if (!g) {
        for (const ON_2dPoint& q : uv) out.push_back(pointAt(s, q));
        return out;
    }
    for (int i = 0; i <= n; ++i) out.push_back(pointAt(s, sp.from(g->PointAt(g->Domain().ParameterAt(double(i) / n)))));
    return out;
}

bool walkOnSurface(const ON_Surface& s, double& u, double& v, ON_3dVector dir, double distance)
{
    if (!(distance > 0)) return distance == 0;
    Walker w(s, u, v, dir);
    const double h = distance / 200;
    double walked = 0;
    for (int it = 0; it < 4000 && distance - walked > 1e-10 * distance; ++it) {
        const double seg = w.step(std::min(h, distance - walked));
        if (seg < 0) return false;
        walked += seg;
    }
    u = w.u, v = w.v;
    return true;
}

namespace {

bool offsetPlace(const ON_Curve& c, const ON_Surface& s, double t, double distance, ON_2dPoint& uv)
{
    double u = 0, v = 0;
    const ON_3dPoint p = c.PointAt(t);
    nearestOnSurface(s, p, u, v);
    const ON_3dVector n = s.NormalAt(u, v), T = c.TangentAt(t);
    ON_3dVector side = ON_CrossProduct(n, T);
    if (!side.Unitize()) return false;
    if (distance < 0) side = -side;
    if (!walkOnSurface(s, u, v, side, std::abs(distance))) return false;
    uv.Set(u, v);
    return true;
}

}  // namespace

OffsetOnSurface offsetCurveOnSurface(const ON_Curve& c, const ON_Surface& s, double distance, double tol)
{
    OffsetOnSurface out;
    auto label = [&](double t) {
        ON_2dPoint uv;
        return offsetPlace(c, s, t, distance, uv) ? 0 : -1;
    };
    const auto runs = runsOf(c, label, 100);
    if (runs.empty()) {
        out.why = "The offset runs off the surface everywhere: nothing made.";
        return out;
    }
    const ON_Interval dom = c.Domain();
    double covered = 0;
    for (const Run& r : runs) covered += r.b - r.a;
    out.clipped = covered < dom.Length() * (1 - 1e-9);
    auto surfaceOf = [&](int) -> const ON_Surface& { return s; };
    auto pathOf = [&](int) -> UvPath {
        return [&c, &s, distance](double t, ON_2dPoint& uv) { return offsetPlace(c, s, onCurve(c, t), distance, uv); };
    };
    out.curves = fitRuns(c, runs, surfaceOf, pathOf, tol);
    if (out.curves.empty()) out.why = "The offset could not be fitted on the surface.";
    return out;
}

double offsetDistanceThrough(const ON_Curve& c, const ON_Surface& s, const ON_3dPoint& P)
{
    const double t = closestParameter(c, P);
    const ON_3dPoint p = c.PointAt(t);
    double u = 0, v = 0;
    nearestOnSurface(s, p, u, v);
    const ON_3dVector n = s.NormalAt(u, v), T = c.TangentAt(t);
    ON_3dVector side = ON_CrossProduct(n, T);
    if (!side.Unitize()) return ON_DBL_QNAN;
    const double straight = p.DistanceTo(P);
    if (straight <= 1e-12) return 0;
    const double sign = (P - p) * side >= 0 ? 1 : -1;
    Walker w(s, u, v, sign * side);
    const double h = straight / 400;
    double walked = 0, best = straight, bestWalk = 0, along = (P - p) * w.dir;
    for (int it = 0; it < 20000; ++it) {
        const double seg = w.step(h);
        if (seg < 0) break;
        walked += seg;
        const double d = w.p.DistanceTo(P);
        if (d < best) best = d, bestWalk = walked, along = (P - w.p) * w.dir;
        else if (d > best + 2 * h) break;
    }
    return sign * (bestWalk + along);
}

bool offsetSideAt(const ON_Curve& c, const ON_Surface& s, ON_3dPoint& at, ON_3dVector& dir)
{
    const double t = middleParameter(c);
    at = c.PointAt(t);
    double u = 0, v = 0;
    nearestOnSurface(s, at, u, v);
    dir = ON_CrossProduct(s.NormalAt(u, v), c.TangentAt(t));
    return dir.Unitize();
}

std::unique_ptr<ON_Curve> extendCurveOnSurface(const ON_Curve& c, const ON_Surface& s, bool atStart, double tol,
                                               std::string& why)
{
    const ON_Interval dom = c.Domain();
    const double te = atStart ? dom.Min() : dom.Max();
    ON_3dPoint p;
    ON_3dVector d1, d2;
    if (!c.Ev2Der(te, p, d1, d2, atStart ? 1 : -1)) {
        why = "The curve cannot be evaluated at that end.";
        return nullptr;
    }
    double u = 0, v = 0;
    if (nearestOnSurface(s, p, u, v) > tol) {
        why = "The curve does not lie on the surface (farther than the tolerance): use Pull first.";
        return nullptr;
    }
    ON_3dPoint S;
    ON_3dVector Su, Sv, Suu, Suv, Svv;
    if (!s.Ev2Der(u, v, S, Su, Sv, Suu, Suv, Svv)) {
        why = "The surface cannot be evaluated there.";
        return nullptr;
    }
    const double speed = d1.Length();
    if (!(speed > 0)) {
        why = "The curve has no direction at that end.";
        return nullptr;
    }
    // Per unit of length along the curve: the (u, v) direction, and its bending (from the curvature, the part of the
    // second derivative across the curve; the part along it only changes the speed).
    const ON_3dVector a = d1 / speed;
    const ON_3dVector k = (d2 - (d2 * a) * a) / (speed * speed);
    double up = 0, vp = 0, upp = 0, vpp = 0;
    if (!solve2(Su, Sv, a, up, vp) || !solve2(Su, Sv, k - (Suu * (up * up) + 2 * up * vp * Suv + Svv * (vp * vp)), upp, vpp)) {
        why = "The surface is degenerate where the curve ends.";
        return nullptr;
    }
    if (atStart) up = -up, vp = -vp;
    auto uvAt = [=](double x) { return ON_2dPoint(u + x * up + 0.5 * x * x * upp, v + x * vp + 0.5 * x * x * vpp); };
    auto inside = [&](double x) {
        const ON_2dPoint q = uvAt(x);
        for (int d = 0; d < 2; ++d) {
            if (s.IsClosed(d)) continue;
            const ON_Interval I = s.Domain(d);
            const double e = 1e-9 * I.Length(), y = d == 0 ? q.x : q.y;
            if (y < I.Min() - e || y > I.Max() + e) return false;
        }
        return true;
    };
    ON_BoundingBox box = s.BoundingBox();
    const double size = std::max(box.Diagonal().Length(), 1e-9);
    const double ds = size / 400;
    double lo = 0, hi = -1;
    for (double x = ds; x <= 8 * size; x += ds) {
        if (!inside(x)) {
            hi = x;
            break;
        }
        lo = x;
    }
    if (hi < 0) {
        why = "Going on that way, the curve never reaches an edge of the surface.";
        return nullptr;
    }
    for (int it = 0; it < 60; ++it) {
        const double mid = 0.5 * (lo + hi);
        (inside(mid) ? lo : hi) = mid;
    }
    const double end = lo;
    if (end <= tol) {
        why = "That end of the curve is at the edge of the surface already.";
        return nullptr;
    }
    const UvPath path = [&](double x, ON_2dPoint& q) {
        q = uvAt(x);
        wrapUv(s, q.x, q.y);
        return true;
    };
    auto ext = fitCurveOnSurface(s, path, {0, end}, false, tol);
    if (!ext) {
        why = "The extension could not be fitted on the surface.";
        return nullptr;
    }
    ext->SetCV(0, p);  // starts exactly where the curve ends
    if (atStart) ext->Reverse();
    ON_PolyCurve joined;
    std::unique_ptr<ON_Curve> mine(c.DuplicateCurve());
    if (atStart) {
        joined.Append(ext.release());
        joined.Append(mine.release());
    } else {
        joined.Append(mine.release());
        joined.Append(ext.release());
    }
    if (joined.IsLinear(0.1 * tol)) return std::make_unique<ON_LineCurve>(joined.PointAtStart(), joined.PointAtEnd());
    auto nurbs = std::make_unique<ON_NurbsCurve>();
    if (!joined.GetNurbForm(*nurbs)) {
        why = "The extended curve could not be joined.";
        return nullptr;
    }
    return nurbs;
}

}  // namespace dn
