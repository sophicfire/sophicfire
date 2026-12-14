// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "PointsFromObjects.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

#include "core/ControlPoints.h"
#include "core/CurveMath.h"
#include "core/PointDeviation.h"
#include "core/SplitIso.h"
#include "core/SurfaceTools.h"

namespace dn {


std::vector<ON_3dPoint> extractablePoints(const ON_Geometry& g)
{
    if (const auto* m = ON_Mesh::Cast(&g)) {
        std::vector<ON_3dPoint> out;
        const ON_MeshTopology& top = m->Topology();
        out.reserve(top.m_topv.Count());
        for (int i = 0; i < top.m_topv.Count(); ++i)
            if (top.m_topv[i].m_v_count > 0) out.push_back(m->Vertex(top.m_topv[i].m_vi[0]));
        return out;
    }
    if (const auto* pc = ON_PointCloud::Cast(&g)) {
        std::vector<ON_3dPoint> out;
        out.reserve(pc->m_P.Count());
        for (int i = 0; i < pc->m_P.Count(); ++i) out.push_back(pc->m_P[i]);
        return out;
    }
    return controlPoints(g);
}

ON_3dPoint curveEndPoint(const ON_Curve& c, bool end) { return end ? c.PointAtEnd() : c.PointAtStart(); }

namespace {

ON_3dPoint closestOnSegment(const ON_3dPoint& p, const ON_3dPoint& a, const ON_3dPoint& b)
{
    const ON_3dVector ab = b - a;
    const double len2 = ab * ab;
    if (!(len2 > 0)) return a;
    return a + ab * std::clamp(((p - a) * ab) / len2, 0.0, 1.0);
}

}  // namespace

ON_3dPoint closestOnTriangle(const ON_3dPoint& p, const ON_3dPoint& a, const ON_3dPoint& b, const ON_3dPoint& c)
{
    const ON_3dVector ab = b - a, ac = c - a, ap = p - a;
    // Card 54-FIX: a triangle of (nearly) no area: its corners in a line, or two of them at one place. The regions below
    // divide by its squared area (|ab|^2 |ac|^2 - (ab.ac)^2), which is then all rounding, and gave points off the
    // triangle, nearer p than any point of it (TriangleTree::nearest came out too short). The nearest point of its three
    // sides instead (for corners in a line: of its longest side; for one place: that point).
    const double ab2 = ab * ab, ac2 = ac * ac, abac = ab * ac;
    if (!(ab2 * ac2 - abac * abac > 1e-10 * ab2 * ac2)) {
        const ON_3dPoint q1 = closestOnSegment(p, a, b), q2 = closestOnSegment(p, b, c), q3 = closestOnSegment(p, c, a);
        const double d1 = p.DistanceTo(q1), d2 = p.DistanceTo(q2), d3 = p.DistanceTo(q3);
        return d1 <= d2 && d1 <= d3 ? q1 : d2 <= d3 ? q2 : q3;
    }
    // By the region of the triangle's plane p falls in (vertex, edge or inside).
    const double d1 = ab * ap, d2 = ac * ap;
    if (d1 <= 0 && d2 <= 0) return a;
    const ON_3dVector bp = p - b;
    const double d3 = ab * bp, d4 = ac * bp;
    if (d3 >= 0 && d4 <= d3) return b;
    const double vc = d1 * d4 - d3 * d2;
    if (vc <= 0 && d1 >= 0 && d3 <= 0) return a + ab * (d1 / (d1 - d3));
    const ON_3dVector cp = p - c;
    const double d5 = ab * cp, d6 = ac * cp;
    if (d6 >= 0 && d5 <= d6) return c;
    const double vb = d5 * d2 - d1 * d6;
    if (vb <= 0 && d2 >= 0 && d6 <= 0) return a + ac * (d2 / (d2 - d6));
    const double va = d3 * d6 - d5 * d4;
    if (va <= 0 && (d4 - d3) >= 0 && (d5 - d6) >= 0) return b + (c - b) * ((d4 - d3) / ((d4 - d3) + (d5 - d6)));
    const double sum = va + vb + vc;
    if (!(sum > 0)) return a;  // a degenerate triangle
    return a + ab * (vb / sum) + ac * (vc / sum);
}

bool closestPointOn(const ON_Geometry& g, const ON_3dPoint& p, ON_3dPoint& nearest)
{
    if (const auto* pt = ON_Point::Cast(&g)) {
        nearest = pt->point;
        return true;
    }
    if (const auto* pc = ON_PointCloud::Cast(&g)) {
        double best = std::numeric_limits<double>::infinity();
        for (int i = 0; i < pc->m_P.Count(); ++i) {
            const double d = p.DistanceTo(pc->m_P[i]);
            if (d < best) {
                best = d;
                nearest = pc->m_P[i];
            }
        }
        return best < std::numeric_limits<double>::infinity();
    }
    if (const auto* m = ON_Mesh::Cast(&g)) {
        double best = std::numeric_limits<double>::infinity();
        auto consider = [&](int i, int j, int k) {
            const ON_3dPoint q = closestOnTriangle(p, m->Vertex(i), m->Vertex(j), m->Vertex(k));
            const double d = p.DistanceTo(q);
            if (d < best) {
                best = d;
                nearest = q;
            }
        };
        for (int f = 0; f < m->m_F.Count(); ++f) {
            const ON_MeshFace& F = m->m_F[f];
            consider(F.vi[0], F.vi[1], F.vi[2]);
            if (F.IsQuad()) consider(F.vi[0], F.vi[2], F.vi[3]);
        }
        return best < std::numeric_limits<double>::infinity();
    }
    if (const auto* s = ON_Surface::Cast(&g)) {
        double u = 0, v = 0;
        nearestOnSurface(*s, p, u, v);
        nearest = s->PointAt(u, v);
        return true;
    }
    if (const auto* b = ON_Brep::Cast(&g)) {
        // Each face: its surface's nearest point when the face is not trimmed (or the point lies inside its trims),
        // otherwise the nearest point of its edges.
        double best = std::numeric_limits<double>::infinity();
        auto consider = [&](const ON_3dPoint& q) {
            const double d = p.DistanceTo(q);
            if (d < best) {
                best = d;
                nearest = q;
            }
        };
        for (int fi = 0; fi < b->m_F.Count(); ++fi) {
            const ON_BrepFace& f = b->m_F[fi];
            const ON_Surface* s = f.SurfaceOf();
            if (!s) continue;
            double u = 0, v = 0;
            nearestOnSurface(*s, p, u, v);
            if (b->FaceIsSurface(fi) || insideTrims(f, u, v)) {
                consider(s->PointAt(u, v));
                continue;
            }
            for (int li = 0; li < f.LoopCount(); ++li) {
                const ON_BrepLoop* loop = f.Loop(li);
                for (int ti = 0; loop && ti < loop->TrimCount(); ++ti) {
                    const ON_BrepEdge* e = loop->Trim(ti) ? loop->Trim(ti)->Edge() : nullptr;
                    if (e) consider(e->PointAt(closestParameter(*e, p)));
                }
            }
        }
        return best < std::numeric_limits<double>::infinity();
    }
    return nearestPointOn(g, p, nearest);  // curves
}

}  // namespace dn
