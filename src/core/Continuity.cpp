// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "Continuity.h"

#include <algorithm>
#include <cmath>

#include "core/CurveMath.h"

namespace dn {

namespace {

double angleBetween(const ON_3dVector& a, const ON_3dVector& b)
{
    const double la = a.Length(), lb = b.Length();
    if (la <= 0 || lb <= 0) return 0;
    const double c = std::clamp(ON_DotProduct(a, b) / (la * lb), -1.0, 1.0);
    return std::acos(c);
}

// |ka - kb| relative to the larger; curvatures below `flat` (1 / a very large radius) count as none.
double curvatureDifference(const ON_3dVector& ka, const ON_3dVector& kb, double flat)
{
    const double la = ka.Length(), lb = kb.Length();
    const bool fa = la <= flat, fb = lb <= flat;
    if (fa && fb) return 0;
    if (fa || fb) return 1;
    return (ka - kb).Length() / std::max(la, lb);
}

}  // namespace

int continuityLevel(double distance, double angle, double curvature, const ContinuityLimits& lim)
{
    if (distance > lim.distance) return -1;
    if (angle > lim.angle) return 0;
    if (curvature > lim.curvature) return 1;
    return 2;
}

// ---------------------------------------------------------------- GCon

bool nearerIsEnd(const ON_Curve& c, double t)
{
    const ON_Interval d = c.Domain();
    t = std::clamp(t, d[0], d[1]);
    return arcLength(c, t, d[1]) < arcLength(c, d[0], t);
}

static ContinuityEnd curveEnd(const ON_Curve& c, bool atEnd)
{
    ContinuityEnd e;
    const ON_Interval d = c.Domain();
    const double t = atEnd ? d[1] : d[0];
    ON_3dVector v[3];
    // From inside the curve: at a kink of a polycurve the derivatives of the piece that ends there.
    if (!c.Evaluate(t, 2, 3, &v[0].x, atEnd ? -1 : 1, nullptr)) {
        e.point = c.PointAt(t);
        return e;
    }
    e.point = ON_3dPoint(v[0]);
    ON_3dVector T, K;
    ON_EvCurvature(v[1], v[2], T, K);
    e.out = atEnd ? -T : T;
    e.curvature = K;
    const double len = std::max(arcLength(c, d[0], d[1]), 1e-12);
    e.straight = K.Length() * len <= 1e-8;
    if (e.straight) e.curvature = ON_3dVector::ZeroVector;
    return e;
}

CurveEndComparison compareCurveEnds(const ON_Curve& a, bool aEnd, const ON_Curve& b, bool bEnd, const ContinuityLimits& lim)
{
    CurveEndComparison r;
    r.a = curveEnd(a, aEnd);
    r.b = curveEnd(b, bEnd);
    r.distance = r.a.point.DistanceTo(r.b.point);
    // a runs into the meeting point (against its `out`), b runs on out of it.
    r.angle = angleBetween(-r.a.out, r.b.out);
    r.curvature = curvatureDifference(r.a.curvature, r.b.curvature, 0);
    if (r.a.straight && r.b.straight) r.curvature = 0;
    else if (r.a.straight || r.b.straight) r.curvature = 1;
    r.radiusA = r.a.straight ? 0 : 1 / r.a.curvature.Length();
    r.radiusB = r.b.straight ? 0 : 1 / r.b.curvature.Length();
    r.level = continuityLevel(r.distance, r.angle, r.curvature, lim);
    return r;
}

// ---------------------------------------------------------------- EdgeContinuity

namespace {

// One side of an edge: a trim and the surface of its face.
struct Side {
    const ON_BrepTrim* trim = nullptr;
    const ON_Surface* srf = nullptr;
    bool rev = false;  // the face's normal is the surface's turned over

    ON_Interval domain() const { return trim->Domain(); }

    struct At {
        bool ok = false;
        ON_3dPoint p;
        ON_3dVector dp, ddp;      // along the trim
        ON_3dVector normal;       // the face's, unit
        ON_3dVector inward;       // unit, across the edge into the face
        ON_3dVector curvature;    // normal curvature vector across the edge
    };

    At at(double t) const
    {
        At r;
        ON_3dVector tv[3];
        if (!trim->Evaluate(t, 2, 3, &tv[0].x, 0, nullptr)) return r;
        ON_3dPoint P;
        ON_3dVector Su, Sv, Suu, Suv, Svv;
        if (!srf->Ev2Der(tv[0].x, tv[0].y, P, Su, Sv, Suu, Suv, Svv)) return r;
        const double du = tv[1].x, dv = tv[1].y, ddu = tv[2].x, ddv = tv[2].y;
        r.p = P;
        r.dp = Su * du + Sv * dv;
        r.ddp = Suu * (du * du) + Suv * (2 * du * dv) + Svv * (dv * dv) + Su * ddu + Sv * ddv;
        ON_3dVector N = ON_CrossProduct(Su, Sv);
        const double scale = Su.Length() * Sv.Length();
        if (scale <= 0 || N.Length() <= 1e-10 * scale || r.dp.Length() <= 0) return r;  // a pole
        N.Unitize();
        r.normal = rev ? -N : N;
        // The face lies to the left of its trims in (u, v).
        ON_3dVector D = Su * -dv + Sv * du;
        ON_3dVector T = r.dp;
        T.Unitize();
        D -= ON_DotProduct(D, T) * T;
        if (D.Length() <= 0) return r;
        D.Unitize();
        r.inward = D;
        // (a, b): D in (u, v), by least squares on Su, Sv.
        const double g11 = Su * Su, g12 = Su * Sv, g22 = Sv * Sv, det = g11 * g22 - g12 * g12;
        if (std::fabs(det) <= 0) return r;
        const double r1 = D * Su, r2 = D * Sv;
        const double a = (g22 * r1 - g12 * r2) / det, b = (g11 * r2 - g12 * r1) / det;
        const ON_3dVector Dd = Su * a + Sv * b;
        const ON_3dVector Sdd = Suu * (a * a) + Suv * (2 * a * b) + Svv * (b * b);
        r.curvature = (ON_DotProduct(Sdd, N) / (Dd * Dd)) * N;
        r.ok = true;
        return r;
    }

    // The trim parameter whose point is nearest `p`, starting from `t`.
    double nearest(const ON_3dPoint& p, double t) const
    {
        const ON_Interval d = domain();
        for (int i = 0; i < 30; ++i) {
            const At s = at(t);
            if (s.dp.Length() <= 0) break;
            const ON_3dVector w = s.p - p;
            const double f = w * s.dp, df = s.dp * s.dp + w * s.ddp;
            if (df <= 0) break;
            const double nt = std::clamp(t - f / df, d[0], d[1]);
            if (std::fabs(nt - t) <= 1e-14 * std::max(1.0, d.Length())) {
                t = nt;
                break;
            }
            t = nt;
        }
        return t;
    }
};

Side sideOf(const ON_Brep& b, int ti)
{
    Side s;
    if (ti < 0 || ti >= b.m_T.Count()) return s;
    const ON_BrepTrim& tr = b.m_T[ti];
    const ON_BrepFace* f = tr.Face();
    if (!f || !tr.Edge()) return s;
    s.trim = &tr;
    s.srf = f->SurfaceOf();
    s.rev = f->m_bRev;
    if (!s.srf) s.trim = nullptr;
    return s;
}

double edgeLength(const ON_BrepTrim& tr)
{
    const ON_BrepEdge* e = tr.Edge();
    return e ? arcLength(*e, e->Domain()[0], e->Domain()[1]) : 0;
}

}  // namespace

EdgeComparison compareEdges(const ON_Brep& a, int ta, const ON_Brep& b, int tb, int density, const ContinuityLimits& lim)
{
    EdgeComparison r;
    Side s0 = sideOf(a, ta), s1 = sideOf(b, tb);
    if (!s0.trim || !s1.trim) return r;
    double l0 = edgeLength(*s0.trim), l1 = edgeLength(*s1.trim);
    const bool sameEdge = &a == &b && s0.trim->m_ei == s1.trim->m_ei;
    bool swapped = false;
    if (!sameEdge && l1 < l0) {
        std::swap(s0, s1);
        std::swap(l0, l1);
        swapped = true;
    }
    r.length = l0;
    const double flat = 1e-8 / std::max(l0, 1e-12);
    density = std::clamp(density, 2, 1000);
    const ON_Interval d0 = s0.domain();
    const ON_BrepEdge& e1 = *s1.trim->Edge();
    const ON_Interval de1 = e1.Domain(), d1 = s1.domain();
    int tried = 0;
    for (int i = 0; i < density; ++i) {
        const double t0 = d0.ParameterAt(double(i) / (density - 1));
        const Side::At p0 = s0.at(t0);
        if (!p0.ok) {
            ++r.skipped;
            continue;
        }
        ++tried;
        // The other side: from the nearest point of its edge, mapped onto its trim, then made exact on the face.
        double s = de1.NormalizedParameterAt(closestParameter(e1, p0.p));
        if (s1.trim->m_bRev3d) s = 1 - s;
        const double t1 = s1.nearest(p0.p, d1.ParameterAt(s));
        const Side::At p1 = s1.at(t1);
        if (!p1.ok) {
            ++r.skipped;
            --tried;
            continue;
        }
        // Past the other edge's end: not where they overlap.
        if (t1 <= d1[0] || t1 >= d1[1]) {
            ON_3dVector along = p1.dp;
            along.Unitize();
            if (std::fabs((p0.p - p1.p) * along) > std::max(lim.distance, 1e-9 * l1)) continue;
        }
        EdgeSample e;
        e.a = swapped ? p1.p : p0.p;
        e.b = swapped ? p0.p : p1.p;
        e.normal = swapped ? p1.normal : p0.normal;
        e.distance = p0.p.DistanceTo(p1.p);
        e.angle = angleBetween(p0.inward, -p1.inward);
        e.curvature = curvatureDifference(p0.curvature, p1.curvature, flat);
        const Side::At& sa = swapped ? p1 : p0;
        const Side::At& sb = swapped ? p0 : p1;
        e.normalA = sa.normal, e.normalB = sb.normal;
        e.inwardA = sa.inward, e.inwardB = sb.inward;
        e.curvatureA = sa.curvature, e.curvatureB = sb.curvature;
        r.maxDistance = std::max(r.maxDistance, e.distance);
        r.maxAngle = std::max(r.maxAngle, e.angle);
        r.maxCurvature = std::max(r.maxCurvature, e.curvature);
        r.samples.push_back(e);
    }
    if (r.samples.empty()) return r;
    r.overlap = tried ? double(r.samples.size()) / tried : 0;
    r.level = continuityLevel(r.maxDistance, r.maxAngle, r.maxCurvature, lim);
    r.ok = true;
    return r;
}

}  // namespace dn
