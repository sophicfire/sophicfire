// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "Contour.h"

#include <algorithm>
#include <array>
#include <cmath>

#include "core/ClippingSection.h"
#include "core/CurveMath.h"
#include "core/SurfaceIntersect.h"

namespace dn {

namespace {

ON_BoundingBox extent(const std::vector<const ON_Geometry*>& objects)
{
    ON_BoundingBox box;
    for (const ON_Geometry* g : objects)
        if (g) box.Union(g->BoundingBox());
    return box;
}

}  // namespace

PlaneCut cutWithPlane(const std::vector<const ON_Geometry*>& objects, const ON_Plane& plane, double tol)
{
    PlaneCut out;
    const ON_BoundingBox box = extent(objects);
    if (!box.IsValid()) return out;
    // A square of the plane reaching past every object.
    double r = box.Diagonal().Length() + 1;
    double cx = 0, cy = 0;
    plane.ClosestPointTo(box.Center(), &cx, &cy);
    ON_PlaneSurface* ps = new ON_PlaneSurface(plane);
    ps->SetExtents(0, ON_Interval(cx - r, cx + r), true);
    ps->SetExtents(1, ON_Interval(cy - r, cy + r), true);
    ON_Brep sheet;
    ON_Surface* srf = ps;
    if (!sheet.Create(srf)) {
        delete srf;
        return out;
    }
    for (const ON_Geometry* g : objects) {
        if (const auto* b = ON_Brep::Cast(g)) {
            SurfaceHits hits = intersectBreps(sheet, *b, tol);
            for (auto& c : hits.curves)
                if (c && arcLength(*c, c->Domain().Min(), c->Domain().Max()) > tol) out.curves.push_back(std::move(c));
        } else if (const auto* c = ON_Curve::Cast(g)) {
            for (const ON_3dPoint& p : intersectCurveBrep(*c, sheet, tol)) out.points.push_back(p);
        } else if (const auto* m = ON_Mesh::Cast(g)) {
            // Card 58E: a mesh (a terrain is one): its triangles cut, chained into polylines (open at a terrain's edge).
            std::vector<ON_3dPoint> vs(size_t(m->VertexCount()));
            for (int i = 0; i < m->VertexCount(); ++i) vs[size_t(i)] = m->Vertex(i);
            std::vector<std::array<int, 4>> fs(size_t(m->FaceCount()));
            for (int i = 0; i < m->FaceCount(); ++i) {
                const ON_MeshFace& f = m->m_F[i];
                fs[size_t(i)] = {f.vi[0], f.vi[1], f.vi[2], f.vi[3]};
            }
            // Chained by a join far finer than the tolerance (as the clipping section does): where the plane passes
            // within the tolerance of a vertex, ends of different crossings lie that close and were mixed up.
            const double join = 1e-7 * std::max(m->BoundingBox().Diagonal().Length(), 1e-9);
            for (const auto& loop : meshSectionLoops(vs, fs, plane, join)) {
                if (loop.size() < 2) continue;
                ON_Polyline pl;
                for (const ON_3dPoint& q : loop)
                    if (pl.Count() == 0 || q.DistanceTo(pl[pl.Count() - 1]) > tol) pl.Append(q);
                if (pl.Count() >= 2 && pl.Length() > tol) out.curves.push_back(std::make_unique<ON_PolylineCurve>(pl));
            }
        }
    }
    return out;
}

std::vector<double> contourOffsets(const std::vector<const ON_Geometry*>& objects, const ON_3dPoint& start,
                                   const ON_3dVector& dir, double spacing, double tol, std::string& why)
{
    if (!(spacing > tol)) {
        why = "The spacing must be more than zero.";
        return {};
    }
    const ON_BoundingBox box = extent(objects);
    if (!box.IsValid()) return {};
    double lo = 1e300, hi = -1e300;
    ON_3dPoint corners[8];
    box.GetCorners(corners);
    for (const ON_3dPoint& c : corners) {
        const double d = (c - start) * dir;
        lo = std::min(lo, d);
        hi = std::max(hi, d);
    }
    const long k0 = long(std::ceil((lo - tol) / spacing)), k1 = long(std::floor((hi + tol) / spacing));
    if (k1 - k0 + 1 > 1000) {
        why = "That spacing would make more than 1000 contours; use a larger one.";
        return {};
    }
    std::vector<double> out;
    for (long k = k0; k <= k1; ++k) out.push_back(double(k) * spacing);
    return out;
}

}  // namespace dn
