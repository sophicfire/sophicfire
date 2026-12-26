// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "Fillet.h"

#include <algorithm>
#include <cmath>
#include <tuple>

#include "core/ArcMath.h"
#include "core/CurveMath.h"

namespace dn {

namespace {

// Unit direction from the intersection towards the kept part, and how far that part reaches.
struct Side {
    ON_3dVector u;
    double length = 0;
    bool farIsFrom = false;  // the kept end is the segment's start
};

Side sideOf(const FilletEdge& e, const ON_3dPoint& x)
{
    ON_3dVector d = e.line.Direction();
    d.Unitize();
    double s = (e.keep - x) * d;
    const double from = (e.line.from - x) * d, to = (e.line.to - x) * d;
    if (std::abs(s) <= 1e-12) s = std::abs(from) > std::abs(to) ? from : to;  // picked at the corner
    Side side;
    side.u = s < 0 ? -d : d;
    const double f = (e.line.from - x) * side.u, t = (e.line.to - x) * side.u;
    side.farIsFrom = f > t;
    side.length = std::max(f, t);
    return side;
}

ON_Line trimmed(const ON_Line& l, const Side& s, const ON_3dPoint& p)
{
    return s.farIsFrom ? ON_Line(l.from, p) : ON_Line(p, l.to);
}

// Where the two lines meet, and each one's kept side from there; false with r.error when they cannot.
bool meet(const FilletEdge& a, const FilletEdge& b, double tol, LineFilletResult& r, ON_3dPoint& x, Side& sa, Side& sb)
{
    ON_3dVector da = a.line.Direction(), db = b.line.Direction();
    if (!da.Unitize() || !db.Unitize()) {
        r.error = "A segment has no length.";
        return false;
    }
    ON_3dVector n = ON_CrossProduct(da, db);
    if (n.Length() <= 1e-9) {
        r.error = "The lines are parallel.";
        return false;
    }
    n.Unitize();
    if (std::abs((b.line.from - a.line.from) * n) > tol) {
        r.error = "The lines are not in one plane.";
        return false;
    }
    double s = 0, t = 0;
    if (!ON_Intersect(a.line, b.line, &s, &t)) {
        r.error = "The lines do not meet.";
        return false;
    }
    x = 0.5 * (a.line.PointAt(s) + b.line.PointAt(t));
    sa = sideOf(a, x), sb = sideOf(b, x);
    if (sa.length <= tol || sb.length <= tol) {
        r.error = "Nothing of a line is left on the picked side.";
        return false;
    }
    return true;
}

}  // namespace

LineFilletResult filletLines(const FilletEdge& a, const FilletEdge& b, double radius, double tol)
{
    LineFilletResult r;
    ON_3dPoint x;
    Side sa, sb;
    if (!meet(a, b, tol, r, x, sa, sb)) return r;
    const double theta = std::acos(std::clamp(sa.u * sb.u, -1.0, 1.0));  // angle of the kept corner
    const double half = std::tan(theta / 2);
    r.maxRadius = std::min(sa.length, sb.length) * half;
    const double d = radius / half;  // from the intersection to each tangent point
    if (d >= std::min(sa.length, sb.length) - tol) {
        r.error = "The radius is too large.";
        return r;
    }
    const ON_3dPoint ta = x + d * sa.u, tb = x + d * sb.u;
    r.a = trimmed(a.line, sa, ta);
    r.b = trimmed(b.line, sb, tb);
    if (radius > tol) {
        r.arc = arcStartDirEnd(ta, -sa.u, tb, tol);
        if (!r.arc) r.error = "No arc fits here.";
    }
    return r;
}

LineFilletResult chamferLines(const FilletEdge& a, const FilletEdge& b, double da, double db, double tol)
{
    LineFilletResult r;
    ON_3dPoint x;
    Side sa, sb;
    if (!meet(a, b, tol, r, x, sa, sb)) return r;
    r.maxDistance[0] = sa.length, r.maxDistance[1] = sb.length;
    if (da >= sa.length - tol || db >= sb.length - tol) {
        r.error = "The distance is too large.";
        return r;
    }
    const ON_3dPoint ta = x + da * sa.u, tb = x + db * sb.u;
    r.a = trimmed(a.line, sa, ta);
    r.b = trimmed(b.line, sb, tb);
    if (ta.DistanceTo(tb) > tol) r.chamfer = ON_Line(ta, tb);
    return r;
}

// ---- Any two curves (docs/commands/fillet_chamfer_curves_2.md)

namespace {

// The curve run on past both ends by `L` along its own course: a line straight on, an arc round its
// circle (short of closing), anything else by its end spans' own polynomials.
std::unique_ptr<ON_Curve> extendedBy(const ON_Curve& c, double L)
{
    if (const auto* lc = ON_LineCurve::Cast(&c)) {
        ON_3dVector u = lc->m_line.Direction();
        u.Unitize();
        return std::make_unique<ON_LineCurve>(lc->m_line.from - L * u, lc->m_line.to + L * u);
    }
    if (const auto* ac = ON_ArcCurve::Cast(&c); ac && !ac->IsCircle()) {
        ON_Arc arc = ac->m_arc;
        const double room = 2 * ON_PI - arc.AngleRadians();
        const double e = std::min(L / arc.Radius(), 0.45 * room);
        const ON_Interval ang = arc.DomainRadians();
        arc.SetAngleIntervalRadians(ON_Interval(ang[0] - e, ang[1] + e));
        auto out = std::make_unique<ON_ArcCurve>(arc);
        // The arc curve's direction is the arc's (increasing angle) unless the given one ran the other way.
        if (ac->TangentAt(ac->Domain().Mid()) * out->TangentAt(out->Domain().ParameterAt(0.5)) < 0) out->Reverse();
        return out;
    }
    auto n = std::make_unique<ON_NurbsCurve>();
    if (!c.GetNurbForm(*n)) return nullptr;
    const ON_Interval d = n->Domain();
    const double s0 = std::max(n->DerivativeAt(d[0]).Length(), 1e-12), s1 = std::max(n->DerivativeAt(d[1]).Length(), 1e-12);
    n->Extend(ON_Interval(d[0] - L / s0, d[1] + L / s1));
    return n;
}

// The parameter of `c` nearest `p` (coarse samples, then Newton).
double closestParam(const ON_Curve& c, const ON_3dPoint& p)
{
    const ON_Interval d = c.Domain();
    const int n = 64 * std::max(1, c.SpanCount());
    double best = d.Min(), bestD = 1e300;
    for (int i = 0; i <= n; ++i) {
        const double t = d.ParameterAt(double(i) / n);
        const double dd = c.PointAt(t).DistanceTo(p);
        if (dd < bestD) bestD = dd, best = t;
    }
    double t = best;
    for (int it = 0; it < 30; ++it) {
        ON_3dPoint q;
        ON_3dVector d1, d2;
        if (!c.Ev2Der(t, q, d1, d2)) break;
        const ON_3dVector r = q - p;
        const double f = r * d1, df = d1 * d1 + r * d2;
        if (std::abs(df) < 1e-300) break;
        t = std::clamp(t - f / df, d.Min(), d.Max());
    }
    return c.PointAt(t).DistanceTo(p) <= bestD ? t : best;
}

ON_3dVector unitTangent(const ON_Curve& c, double t)
{
    ON_3dVector v = c.TangentAt(t);
    v.Unitize();
    return v;
}

// One curve's part in the corner: its extension, where it meets the other, which way its kept part runs
// (`side`: +1 towards larger parameters) and where that part ends (the original curve's end on that side).
struct Leg {
    std::unique_ptr<ON_Curve> ext;
    double tX = 0, tFar = 0;
    int side = 1;
};

// The parameter `len` along `c` from `t0` in direction `side` (bisection on the length).
double paramAtLength(const ON_Curve& c, double t0, int side, double len, double tEnd)
{
    double lo = t0, hi = tEnd;
    for (int it = 0; it < 100; ++it) {
        const double m = 0.5 * (lo + hi);
        const double l = arcLength(c, std::min(t0, m), std::max(t0, m));
        (l < len ? lo : hi) = m;
    }
    (void)side;
    return 0.5 * (lo + hi);
}

// The piece of the leg's extension from `t` to its kept end.
std::unique_ptr<ON_Curve> keptPiece(const Leg& g, double t)
{
    std::unique_ptr<ON_Curve> c(g.ext->DuplicateCurve());
    const double a = std::min(t, g.tFar), b = std::max(t, g.tFar);
    if (!(b > a) || !c->Trim(ON_Interval(a, b))) return nullptr;
    return c;
}

// Sets up both legs; false with `error` if the curves cannot make a corner.
bool legs(const ON_Curve& a, const ON_3dPoint& keepA, const ON_Curve& b, const ON_3dPoint& keepB, const ON_3dPoint& near,
          double reach, double tol, Leg& la, Leg& lb, ON_Plane& plane, std::string& error)
{
    if (a.IsClosed() || b.IsClosed()) {
        error = "Closed curves are not done yet.";
        return false;
    }
    // The plane both lie in.
    bool have = false;
    for (const ON_Curve* c : {&a, &b})
        if (!have && !c->IsLinear(tol) && c->IsPlanar(&plane, tol)) have = true;
    if (!have) {
        ON_3dVector n = ON_CrossProduct(a.PointAtEnd() - a.PointAtStart(), b.PointAtEnd() - b.PointAtStart());
        if (!n.Unitize()) {
            error = "The lines are parallel.";
            return false;
        }
        plane = ON_Plane(a.PointAtStart(), n);
    }
    for (const ON_Curve* c : {&a, &b})
        for (int i = 0; i <= 32; ++i)
            if (std::abs(plane.DistanceTo(c->PointAt(c->Domain().ParameterAt(i / 32.0))))> tol) {
                error = "The curves are not in one plane.";
                return false;
            }
    const double L = reach + std::max(arcLength(a, a.Domain().Min(), a.Domain().Max()), arcLength(b, b.Domain().Min(), b.Domain().Max()));
    la.ext = extendedBy(a, L);
    lb.ext = extendedBy(b, L);
    if (!la.ext || !lb.ext) {
        error = "The curves could not be extended.";
        return false;
    }
    double best = 1e300;
    bool met = false;
    for (const auto& h : intersectCurves(*la.ext, *lb.ext, tol)) {
        const double d = h.point.DistanceTo(near);
        if (d < best) best = d, la.tX = h.ta, lb.tX = h.tb, met = true;
    }
    if (!met) {
        error = "The curves do not meet, even extended.";
        return false;
    }
    for (auto [g, c, keep] : {std::tuple<Leg*, const ON_Curve*, ON_3dPoint>{&la, &a, keepA}, {&lb, &b, keepB}}) {
        double tK = closestParam(*g->ext, keep);
        if (std::abs(tK - g->tX) <= 1e-12 * g->ext->Domain().Length()) {
            // Picked right at the meeting: keep the longer part.
            const double t0 = closestParam(*g->ext, c->PointAtStart()), t1 = closestParam(*g->ext, c->PointAtEnd());
            tK = std::abs(t0 - g->tX) > std::abs(t1 - g->tX) ? t0 : t1;
        }
        g->side = tK > g->tX ? 1 : -1;
        const double t0 = closestParam(*g->ext, c->PointAtStart()), t1 = closestParam(*g->ext, c->PointAtEnd());
        g->tFar = g->side > 0 ? std::max(t0, t1) : std::min(t0, t1);
        if ((g->tFar - g->tX) * g->side <= 0 || g->ext->PointAt(g->tFar).DistanceTo(g->ext->PointAt(g->tX)) <= tol) {
            error = "Nothing of a curve is left on the picked side.";
            return false;
        }
    }
    return true;
}

}  // namespace

CurveCorner filletCurves(const ON_Curve& a, const ON_3dPoint& keepA, const ON_Curve& b, const ON_3dPoint& keepB,
                         const ON_3dPoint& near, double radius, double tol)
{
    CurveCorner r;
    Leg la, lb;
    ON_Plane plane;
    if (!legs(a, keepA, b, keepB, near, 4 * radius, tol, la, lb, plane, r.error)) return r;
    const ON_3dVector z = plane.zaxis;
    double ta = la.tX, tb = lb.tX;
    if (radius > tol) {
        // Directions of the kept parts at the meeting, and which side of each the corner is on.
        const ON_3dVector dA = la.side * unitTangent(*la.ext, la.tX), dB = lb.side * unitTangent(*lb.ext, lb.tX);
        const double theta = std::acos(std::clamp(dA * dB, -1.0, 1.0));
        if (theta < 1e-6 || theta > ON_PI - 1e-6) {
            r.error = "The curves meet smoothly there; there is no corner to fillet.";
            return r;
        }
        const double sA = ON_CrossProduct(z, unitTangent(*la.ext, la.tX)) * dB > 0 ? 1 : -1;
        const double sB = ON_CrossProduct(z, unitTangent(*lb.ext, lb.tX)) * dA > 0 ? 1 : -1;
        auto centre = [&](const Leg& g, double s, double t) {
            return g.ext->PointAt(t) + s * radius * ON_CrossProduct(z, unitTangent(*g.ext, t));
        };
        // Start where the corner of two straight lines would put the tangent points; then Newton for the
        // centre lying R from both (the two offsets meeting).
        const double d0 = radius / std::tan(theta / 2);
        ta = la.tX + la.side * d0 / std::max(la.ext->DerivativeAt(la.tX).Length(), 1e-300);
        tb = lb.tX + lb.side * d0 / std::max(lb.ext->DerivativeAt(lb.tX).Length(), 1e-300);
        const ON_Interval da = la.ext->Domain(), db = lb.ext->Domain();
        ta = std::clamp(ta, da.Min(), da.Max()), tb = std::clamp(tb, db.Min(), db.Max());
        double err = 1e300;
        for (int it = 0; it < 80; ++it) {
            const ON_3dVector F = centre(la, sA, ta) - centre(lb, sB, tb);
            err = F.Length();
            if (err < 1e-12 * (1 + radius)) break;
            const double ha = 1e-7 * da.Length(), hb = 1e-7 * db.Length();
            const ON_3dVector JA = (centre(la, sA, ta + ha) - centre(la, sA, ta - ha)) / (2 * ha);
            const ON_3dVector JB = -(centre(lb, sB, tb + hb) - centre(lb, sB, tb - hb)) / (2 * hb);
            const double a11 = JA * JA, a12 = JA * JB, a22 = JB * JB, b1 = -(JA * F), b2 = -(JB * F);
            const double det = a11 * a22 - a12 * a12;
            if (std::abs(det) < 1e-300) break;
            double xa = (b1 * a22 - a12 * b2) / det, xb = (a11 * b2 - a12 * b1) / det;
            // Do not jump more than a tenth of the domain at once.
            const double lim = 0.1;
            const double fa = std::abs(xa) / (lim * da.Length()), fb = std::abs(xb) / (lim * db.Length());
            const double f = std::max({1.0, fa, fb});
            ta = std::clamp(ta + xa / f, da.Min(), da.Max());
            tb = std::clamp(tb + xb / f, db.Min(), db.Max());
        }
        if (err > 0.01 * tol || (ta - la.tX) * la.side <= 0 || (tb - lb.tX) * lb.side <= 0) {
            r.error = "No fillet of this radius fits between the curves here.";
            return r;
        }
        if ((ta - la.tFar) * la.side >= 0 || (tb - lb.tFar) * lb.side >= 0) {
            r.error = "The radius is too large.";
            return r;
        }
        const ON_3dPoint Pa = la.ext->PointAt(ta), Pb = lb.ext->PointAt(tb), c = centre(la, sA, ta);
        const auto arc = arcStartDirEnd(Pa, -la.side * unitTangent(*la.ext, ta), Pb, tol);
        if (!arc || arc->Center().DistanceTo(c) > tol) {
            r.error = "No arc fits here.";
            return r;
        }
        r.link = std::make_unique<ON_ArcCurve>(*arc);
    }
    r.a = keptPiece(la, ta);
    r.b = keptPiece(lb, tb);
    if (!r.a || !r.b) r.error = "The curves could not be trimmed.";
    return r;
}

CurveCorner chamferCurves(const ON_Curve& a, const ON_3dPoint& keepA, const ON_Curve& b, const ON_3dPoint& keepB,
                          const ON_3dPoint& near, double da, double db, double tol)
{
    CurveCorner r;
    Leg la, lb;
    ON_Plane plane;
    if (!legs(a, keepA, b, keepB, near, 2 * std::max(da, db), tol, la, lb, plane, r.error)) return r;
    const Leg* g[2] = {&la, &lb};
    const double want[2] = {da, db};
    double t[2];
    for (int k = 0; k < 2; ++k) {
        r.maxDistance[k] = arcLength(*g[k]->ext, std::min(g[k]->tX, g[k]->tFar), std::max(g[k]->tX, g[k]->tFar));
        t[k] = g[k]->tX;
    }
    if (da >= r.maxDistance[0] - tol || db >= r.maxDistance[1] - tol) {
        r.error = "The distance is too large.";
        return r;
    }
    for (int k = 0; k < 2; ++k)
        if (want[k] > tol) t[k] = paramAtLength(*g[k]->ext, g[k]->tX, g[k]->side, want[k], g[k]->tFar);
    const ON_3dPoint Pa = la.ext->PointAt(t[0]), Pb = lb.ext->PointAt(t[1]);
    if (Pa.DistanceTo(Pb) > tol) r.link = std::make_unique<ON_LineCurve>(Pa, Pb);
    r.a = keptPiece(la, t[0]);
    r.b = keptPiece(lb, t[1]);
    if (!r.a || !r.b) r.error = "The curves could not be trimmed.";
    return r;
}

}  // namespace dn
