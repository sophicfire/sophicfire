// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "PointDeviation.h"

#include <limits>

#include "core/CurveMath.h"
#include "core/SplitIso.h"
#include "core/SurfaceTools.h"

namespace dn {

namespace {

void consider(const ON_3dPoint& p, const ON_3dPoint& q, double& best, ON_3dPoint& nearest)
{
    const double d = p.DistanceTo(q);
    if (d < best) best = d, nearest = q;
}

}  // namespace

bool nearestPointOn(const ON_Geometry& g, const ON_3dPoint& p, ON_3dPoint& nearest)
{
    double best = std::numeric_limits<double>::infinity();
    if (const auto* c = ON_Curve::Cast(&g)) {
        nearest = c->PointAt(closestParameter(*c, p));
        return true;
    }
    const auto* b = ON_Brep::Cast(&g);
    if (!b) return false;
    for (int fi = 0; fi < b->m_F.Count(); ++fi) {
        const ON_BrepFace& f = b->m_F[fi];
        const ON_Surface* s = f.SurfaceOf();
        if (!s) continue;
        double u = 0, v = 0;
        nearestOnSurface(*s, p, u, v);
        if (insideTrims(f, u, v)) {
            consider(p, s->PointAt(u, v), best, nearest);
            continue;
        }
        // Off the face: the nearest point is on its edges.
        for (int li = 0; li < f.LoopCount(); ++li) {
            const ON_BrepLoop* loop = f.Loop(li);
            for (int ti = 0; loop && ti < loop->TrimCount(); ++ti) {
                const ON_BrepEdge* e = loop->Trim(ti) ? loop->Trim(ti)->Edge() : nullptr;
                if (e) consider(p, e->PointAt(closestParameter(*e, p)), best, nearest);
            }
        }
    }
    return best < std::numeric_limits<double>::infinity();
}

std::vector<PointDistance> pointDistances(const std::vector<const ON_Geometry*>& targets, const std::vector<ON_3dPoint>& points)
{
    std::vector<PointDistance> out;
    out.reserve(points.size());
    for (const ON_3dPoint& p : points) {
        PointDistance d;
        d.point = p;
        d.distance = std::numeric_limits<double>::infinity();
        for (const ON_Geometry* g : targets) {
            ON_3dPoint q;
            if (!g || !nearestPointOn(*g, p, q)) continue;
            const double dist = p.DistanceTo(q);
            if (dist < d.distance) d.distance = dist, d.nearest = q, d.found = true;
        }
        out.push_back(d);
    }
    return out;
}

PointGrade gradeOf(double distance, double good, double bad, double ignore)
{
    if (ignore > 0 && distance > ignore) return PointGrade::Ignored;
    if (distance <= good) return PointGrade::Good;
    if (distance <= bad) return PointGrade::Close;
    return PointGrade::Bad;
}

}  // namespace dn
