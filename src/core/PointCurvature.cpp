// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "PointCurvature.h"

#include <algorithm>
#include <cmath>
#include <memory>

#include "core/CurveMath.h"

namespace dn {

CurveBend curveBendAt(const ON_Curve& c, double t, double tol)
{
    // The piece of a polycurve under the point.
    if (const auto* pc = ON_PolyCurve::Cast(&c)) {
        const int i = std::clamp(pc->SegmentIndex(t), 0, pc->Count() - 1);
        if (const ON_Curve* seg = pc->SegmentCurve(i)) {
            const ON_3dPoint p = c.PointAt(t);
            return curveBendAt(*seg, closestParameter(*seg, p), tol);
        }
    }
    CurveBend r;
    const ON_Interval d = c.Domain();
    t = std::clamp(t, d[0], d[1]);
    ON_3dVector v[3];
    if (!c.Evaluate(t, 2, 3, &v[0].x, t >= d[1] ? -1 : 1, nullptr)) return r;
    r.point = ON_3dPoint(v[0]);
    ON_3dVector T, K;
    ON_EvCurvature(v[1], v[2], T, K);
    r.tangent = T;
    r.ok = true;
    ON_Arc arc;
    if (!ON_LineCurve::Cast(&c) && !ON_PolylineCurve::Cast(&c) && c.IsArc(nullptr, &arc, tol)) {
        r.isArc = true;
        r.radius = arc.Radius();
        r.center = arc.Center();
        r.curvature = 1 / r.radius;
        return r;
    }
    const double len = std::max(arcLength(c, d[0], d[1]), 1e-12);
    if (K.Length() * len <= 1e-8) {
        r.straight = true;
        return r;
    }
    r.curvature = K.Length();
    r.radius = 1 / r.curvature;
    r.center = r.point + K * (r.radius * r.radius);  // K points at the centre, |K| = 1 / radius
    return r;
}

SurfaceBend surfaceBendAt(const ON_Surface& s, double u, double v, bool reversed, double size)
{
    SurfaceBend r;
    ON_3dPoint P;
    ON_3dVector Su, Sv, Suu, Suv, Svv;
    if (!s.Ev2Der(u, v, P, Su, Sv, Suu, Suv, Svv)) return r;
    r.point = P;
    ON_3dVector N = ON_CrossProduct(Su, Sv);
    const double scale = Su.Length() * Sv.Length();
    if (scale <= 0 || N.Length() <= 1e-10 * scale) {
        r.degenerate = true;
        return r;
    }
    N.Unitize();
    double gauss = 0, mean = 0, k1 = 0, k2 = 0;
    ON_3dVector K1, K2;
    if (!ON_EvPrincipalCurvatures(Su, Sv, Suu, Suv, Svv, N, &gauss, &mean, &k1, &k2, K1, K2)) {
        r.degenerate = true;
        return r;
    }
    // k1, k2 are signed against N (positive: bending towards N).
    const double sign = reversed ? -1 : 1;
    r.normal = N * sign;
    r.gauss = gauss;
    r.mean = mean * sign;
    if (std::fabs(k2) > std::fabs(k1)) {
        std::swap(k1, k2);
        std::swap(K1, K2);
    }
    const double flat = 1e-8 / std::max(size, 1e-12);
    auto side = [&](double k, const ON_3dVector& dir, ON_3dVector& outDir, double& outK, bool& outFlat, ON_3dPoint& centre) {
        outDir = dir;
        outDir.Unitize();
        outK = std::fabs(k);
        outFlat = outK <= flat;
        if (!outFlat) centre = P + N * (1 / k);  // towards N when it bends towards N
    };
    side(k1, K1, r.most, r.kMost, r.flatMost, r.centerMost);
    side(k2, K2, r.least, r.kLeast, r.flatLeast, r.centerLeast);
    if (r.flatMost) r.kMost = 0;
    if (r.flatLeast) r.kLeast = 0;
    if (r.flatMost || r.flatLeast) r.gauss = 0;
    if (r.flatMost && r.flatLeast) r.mean = 0;
    r.ok = true;
    return r;
}

}  // namespace dn
