// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "PlaneTools.h"

#include <algorithm>
#include <cmath>

namespace dn {

namespace {

std::unique_ptr<ON_Brep> rectangle(const ON_Plane& plane, const ON_Interval& x, const ON_Interval& y)
{
    auto* s = new ON_PlaneSurface(plane);
    s->SetExtents(0, x, true);
    s->SetExtents(1, y, true);
    auto b = std::make_unique<ON_Brep>();
    ON_Surface* srf = s;
    if (!b->Create(srf)) return nullptr;
    return b;
}

}  // namespace

std::unique_ptr<ON_Brep> cutPlane(const ON_BoundingBox& box, const ON_3dPoint& a, const ON_3dPoint& b, const ON_Plane& cplane,
                                  std::string& why)
{
    const ON_3dVector n = cplane.zaxis;
    ON_3dVector d = b - a;
    d -= (d * n) * n;
    if (!d.Unitize()) {
        why = "Draw the line across the view (it has no length there).";
        return nullptr;
    }
    if (!box.IsValid()) {
        why = "Select the objects to cut first.";
        return nullptr;
    }
    // The extents of the box along the line and along the normal, measured from a.
    ON_Interval x, y;
    ON_3dPoint corners[8];
    box.GetCorners(corners);
    bool first = true;
    for (const ON_3dPoint& c : corners) {
        const double px = (c - a) * d, py = (c - a) * n;
        if (first) x.Set(px, px), y.Set(py, py), first = false;
        else x.Union(ON_Interval(px, px)), y.Union(ON_Interval(py, py));
    }
    const double size = std::max({x.Length(), y.Length(), 1e-6});
    // Flat boxes (a curve on the construction plane) still get a plane some size across them.
    if (y.Length() < 1e-9 * size) y.Set(y.Min() - 0.5 * size, y.Max() + 0.5 * size);
    if (x.Length() < 1e-9 * size) x.Set(x.Min() - 0.5 * size, x.Max() + 0.5 * size);
    const double ex = 0.05 * x.Length(), ey = 0.05 * y.Length();
    x.Set(x.Min() - ex, x.Max() + ex);
    y.Set(y.Min() - ey, y.Max() + ey);
    ON_Plane plane(a, d, n);
    return rectangle(plane, x, y);
}

PlaneFit planeThroughPoints(const std::vector<ON_3dPoint>& pts, const ON_3dVector& up)
{
    PlaneFit r;
    r.count = int(pts.size());
    if (pts.size() < 3) {
        r.why = "At least three points are needed.";
        return r;
    }
    ON_3dPoint c = ON_3dPoint::Origin;
    for (const auto& p : pts) c += p / double(pts.size());
    double xx = 0, yy = 0, zz = 0, xy = 0, yz = 0, xz = 0;
    for (const auto& p : pts) {
        const ON_3dVector v = p - c;
        xx += v.x * v.x, yy += v.y * v.y, zz += v.z * v.z, xy += v.x * v.y, yz += v.y * v.z, xz += v.x * v.z;
    }
    double e[3];
    ON_3dVector E[3];
    if (!ON_Sym3x3EigenSolver(xx, yy, zz, xy, yz, xz, &e[0], E[0], &e[1], E[1], &e[2], E[2])) {
        r.why = "The points' plane could not be found.";
        return r;
    }
    int order[3] = {0, 1, 2};
    std::sort(order, order + 3, [&](int i, int j) { return e[i] < e[j]; });
    ON_3dVector normal = E[order[0]], along = E[order[2]];
    const double spread = std::sqrt(std::max(e[order[2]], 0.0));
    if (spread <= 0 || std::sqrt(std::max(e[order[1]], 0.0)) < 1e-6 * spread) {
        r.why = "The points lie on a line: they fix no plane.";
        return r;
    }
    normal.Unitize();
    along.Unitize();
    if (normal * up < 0) normal = -normal;
    ON_3dVector across = ON_CrossProduct(normal, along);
    across.Unitize();
    ON_Interval x, y;
    bool first = true;
    double sum = 0;
    for (const auto& p : pts) {
        const ON_3dVector v = p - c;
        const double px = v * along, py = v * across, dist = std::abs(v * normal);
        if (first) x.Set(px, px), y.Set(py, py), first = false;
        else x.Union(ON_Interval(px, px)), y.Union(ON_Interval(py, py));
        r.farthest = std::max(r.farthest, dist);
        sum += dist;
    }
    r.average = sum / double(pts.size());
    r.brep = rectangle(ON_Plane(c, along, across), x, y);
    if (!r.brep) r.why = "The plane could not be made.";
    return r;
}

}  // namespace dn
