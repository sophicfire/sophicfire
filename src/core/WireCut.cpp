// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "WireCut.h"

#include <algorithm>
#include <cmath>

#include "core/Boolean.h"
#include "core/CurveBoolean.h"
#include "core/ExtrudeSrf.h"
#include "core/Offset.h"
#include "core/SurfaceTools.h"

namespace dn {

namespace {

ON_3dVector unit(ON_3dVector v)
{
    v.Unitize();
    return v;
}

// Where p lands on the plane, moved along dir.
ON_3dPoint along(const ON_Plane& pl, const ON_3dVector& dir, const ON_3dPoint& p)
{
    const double s = ((p - pl.origin) * pl.zaxis) / (dir * pl.zaxis);
    return p - s * dir;
}

}  // namespace

WireCutSetup wireCutSetup(const ON_Curve& c, const ON_3dVector& dirIn, const std::vector<const ON_Brep*>& solids,
                          const ON_Plane& cplane, double tol)
{
    WireCutSetup s;
    if (!offsetPlane(c, cplane, tol, s.plane)) {
        s.why = "The cutting curve must lie in a plane.";
        return s;
    }
    s.dir = dirIn.IsZero() ? s.plane.zaxis : unit(dirIn);
    if (std::abs(s.dir * s.plane.zaxis) < 1e-3) {
        s.why = "The cut cannot run along the curve's plane.";
        return s;
    }
    // How far the solids reach along the direction, and their shadow on the plane.
    ON_BoundingBox box;
    for (const ON_Brep* b : solids) box.Union(b->BoundingBox());
    box.Union(c.BoundingBox());
    if (!box.IsValid()) {
        s.why = "Nothing to cut.";
        return s;
    }
    const double margin = 0.1 * box.Diagonal().Length() + 10 * tol;
    ON_3dPointArray corners;
    box.GetCorners(corners);
    double lo = 1e300, hi = -1e300;
    ON_BoundingBox shadow;  // in plane coordinates
    for (int ci = 0; ci < corners.Count(); ++ci) {
        const ON_3dPoint p = corners[ci];
        const double d = wireCutDepth(s, p);
        lo = std::min(lo, d);
        hi = std::max(hi, d);
        double u = 0, v = 0;
        s.plane.ClosestPointTo(along(s.plane, s.dir, p), &u, &v);
        shadow.Set(ON_3dPoint(u, v, 0), true);
    }
    s.nearEnd = lo - margin;
    s.farEnd = hi + margin;
    if (c.IsClosed()) {
        s.sides.emplace_back(c.DuplicateCurve());
        return s;
    }
    // An open curve: carried on straight past the shadow at both ends, then the shadow (grown) cut in two by it.
    shadow.m_min -= ON_3dVector(margin, margin, 0);
    shadow.m_max += ON_3dVector(margin, margin, 0);
    const double far = 2 * shadow.Diagonal().Length();
    ON_PolyCurve longer;
    const ON_3dPoint a = c.PointAtStart(), z = c.PointAtEnd();
    const ON_3dVector ta = unit(c.TangentAt(c.Domain().Min())), tz = unit(c.TangentAt(c.Domain().Max()));
    longer.Append(new ON_LineCurve(a - far * ta, a));
    longer.Append(c.DuplicateCurve());
    longer.Append(new ON_LineCurve(z, z + far * tz));
    ON_Polyline rect;
    for (auto [u, v] : {std::pair{shadow.m_min.x, shadow.m_min.y}, {shadow.m_max.x, shadow.m_min.y}, {shadow.m_max.x, shadow.m_max.y},
                        {shadow.m_min.x, shadow.m_max.y}, {shadow.m_min.x, shadow.m_min.y}})
        rect.Append(s.plane.PointAt(u, v));
    ON_PolylineCurve frame(rect);
    CurveRegions regions({&frame, &longer}, tol);
    if (!regions.error().empty() || regions.count() < 2) {
        s.why = "The cutting curve does not divide the solids.";
        return s;
    }
    for (int r = 0; r < regions.count(); ++r)
        for (auto& o : regions.outlines({r}, false)) s.sides.push_back(std::move(o));
    return s;
}

double wireCutDepth(const WireCutSetup& s, const ON_3dPoint& p) { return ((p - s.plane.origin) * s.plane.zaxis) / (s.dir * s.plane.zaxis); }

const ON_Curve* wireCutRegion(const WireCutSetup& s, const ON_3dPoint& p)
{
    if (s.sides.size() == 1) return s.sides[0].get();
    const ON_3dPoint q = along(s.plane, s.dir, p);
    // The smallest outline holding q.
    const ON_Curve* best = nullptr;
    double bestArea = 1e300;
    for (const auto& o : s.sides) {
        ON_Polyline pts;
        const int n = 256;
        for (int i = 0; i <= n; ++i) pts.Append(o->PointAt(o->Domain().ParameterAt(double(i) / n)));
        // Winding in the plane.
        double area = 0, wind = 0;
        double qu = 0, qv = 0;
        s.plane.ClosestPointTo(q, &qu, &qv);
        for (int i = 0; i < n; ++i) {
            double au, av, bu, bv;
            s.plane.ClosestPointTo(pts[i], &au, &av);
            s.plane.ClosestPointTo(pts[i + 1], &bu, &bv);
            area += au * bv - bu * av;
            wind += std::atan2((au - qu) * (bv - qv) - (av - qv) * (bu - qu), (au - qu) * (bu - qu) + (av - qv) * (bv - qv));
        }
        if (std::abs(wind) > ON_PI && std::abs(area) < bestArea) {
            bestArea = std::abs(area);
            best = o.get();
        }
    }
    return best;
}

std::unique_ptr<ON_Brep> wireCutter(const WireCutSetup& s, const ON_Curve& region, double from, double to, double tol, std::string& why)
{
    if (std::abs(to - from) <= tol) {
        why = "The cut must have some depth.";
        return nullptr;
    }
    auto faces = planarSurfaces({&region}, s.plane.zaxis, tol);
    if (faces.breps.size() != 1) {
        why = "The cutting outline could not be filled.";
        return nullptr;
    }
    ON_Brep base(*faces.breps[0]);
    base.Translate(std::min(from, to) * s.dir);
    auto b = extrudeSurface(base, std::abs(to - from) * s.dir, true, tol, why);
    if (!b || !b->IsSolid()) {
        if (why.empty()) why = "The cutter could not be made.";
        return nullptr;
    }
    if (b->SolidOrientation() == -1) b->Flip();
    return b;
}

WireCutResult wireCut(const ON_Brep& solid, const ON_Brep& cutter, bool keepAll, double tol)
{
    WireCutResult r;
    if (!solid.IsSolid()) {
        r.why = "Only closed solids are cut.";
        return r;
    }
    BooleanResult b = keepAll ? booleanSplit(solid, cutter, tol) : booleanSolids(solid, cutter, BooleanOp::Difference, tol);
    if (!b.meet && !keepAll && b.error.empty() && b.breps.empty()) {  // the cutter holds all of it
        r.cut = true;
        return r;
    }
    if (!b.meet) return r;
    if (!b.error.empty()) {
        r.why = b.error;
        return r;
    }
    if (keepAll && b.breps.size() < 2) return r;
    r.cut = true;
    r.breps = std::move(b.breps);
    return r;
}

}  // namespace dn
