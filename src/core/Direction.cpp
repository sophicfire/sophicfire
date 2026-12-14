// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "Direction.h"

#include <algorithm>

#include "core/CurveMath.h"

namespace dn {

namespace {

// The face's trim loops in (u, v), as polygons (16 points per trim).
std::vector<std::vector<ON_2dPoint>> loops(const ON_BrepFace& f)
{
    std::vector<std::vector<ON_2dPoint>> out;
    for (int li = 0; li < f.LoopCount(); ++li) {
        const ON_BrepLoop* l = f.Loop(li);
        if (!l) continue;
        std::vector<ON_2dPoint> poly;
        for (int ti = 0; ti < l->TrimCount(); ++ti) {
            const ON_BrepTrim* t = l->Trim(ti);
            if (!t) continue;
            const ON_Interval d = t->Domain();
            for (int i = 0; i < 16; ++i) {
                const ON_3dPoint p = t->PointAt(d.ParameterAt(i / 16.0));
                poly.push_back(ON_2dPoint(p.x, p.y));
            }
        }
        if (poly.size() >= 3) out.push_back(std::move(poly));
    }
    return out;
}

bool inside(const std::vector<std::vector<ON_2dPoint>>& polys, double u, double v)
{
    bool in = false;
    for (const auto& poly : polys)
        for (size_t i = 0, j = poly.size() - 1; i < poly.size(); j = i++)
            if ((poly[i].y > v) != (poly[j].y > v) &&
                u < (poly[j].x - poly[i].x) * (v - poly[i].y) / (poly[j].y - poly[i].y) + poly[i].x)
                in = !in;
    return in;
}

}  // namespace

std::vector<DirMark> directionMarks(const ON_Geometry& g)
{
    std::vector<DirMark> out;
    if (const auto* c = ON_Curve::Cast(&g)) {
        const ON_Interval d = c->Domain();
        const double len = arcLength(*c, d.Min(), d.Max());
        if (!(len > 0)) return out;
        std::vector<double> at;
        for (int k = 0; k < 8; ++k) at.push_back(len * (k + 0.5) / 8);
        for (double t : parametersAtLengths(*c, at)) out.push_back({c->PointAt(t), c->TangentAt(t)});
        out.push_back({c->PointAtStart(), c->TangentAt(d.Min()), 1, true});
        return out;
    }
    if (const auto* m = ON_Mesh::Cast(&g)) {
        // A mesh: an arrow along each face's normal from its middle (at most 200: every so many faces on a big one).
        const int faces = m->FaceCount();
        const int every = std::max(1, (faces + 199) / 200);
        for (int fi = 0; fi < faces; fi += every) {
            const ON_MeshFace& f = m->m_F[fi];
            const int corners = f.IsQuad() ? 4 : 3;
            ON_3dVector mid(0, 0, 0);
            for (int k = 0; k < corners; ++k) mid += ON_3dVector(m->Vertex(f.vi[k]));
            ON_3dVector n = ON_CrossProduct(m->Vertex(f.vi[2]) - m->Vertex(f.vi[0]), m->Vertex(f.vi[3]) - m->Vertex(f.vi[1]));
            if (!n.Unitize()) continue;
            out.push_back({ON_3dPoint(mid / corners), n});
        }
        return out;
    }
    const auto* b = ON_Brep::Cast(&g);
    if (!b) return out;
    for (int fi = 0; fi < b->m_F.Count(); ++fi) {
        const ON_BrepFace& f = b->m_F[fi];
        const ON_Surface* s = f.SurfaceOf();
        if (!s) continue;
        // The grid covers the face itself: its outer trim's extent when trimmed, else the whole surface.
        ON_Interval du = s->Domain(0), dv = s->Domain(1);
        const bool trimmed = !b->FaceIsSurface(fi);
        const auto polys = trimmed ? loops(f) : std::vector<std::vector<ON_2dPoint>>{};
        if (trimmed && !polys.empty()) {
            double u0 = 1e300, u1 = -1e300, v0 = 1e300, v1 = -1e300;
            for (const auto& q : polys.front()) {
                u0 = std::min(u0, q.x), u1 = std::max(u1, q.x);
                v0 = std::min(v0, q.y), v1 = std::max(v1, q.y);
            }
            du = ON_Interval(u0, u1);
            dv = ON_Interval(v0, v1);
        }
        bool first = true;
        for (int i = 0; i < 5; ++i)
            for (int j = 0; j < 5; ++j) {
                const double u = du.ParameterAt((i + 0.5) / 5), v = dv.ParameterAt((j + 0.5) / 5);
                if (trimmed && !inside(polys, u, v)) continue;
                ON_3dVector n = s->NormalAt(u, v);
                if (f.m_bRev) n = -n;  // the face shows its surface's back
                const ON_3dPoint p = s->PointAt(u, v);
                out.push_back({p, n});
                if (first) {  // which way u and v run on this face
                    ON_3dPoint q;
                    ON_3dVector su, sv;
                    if (s->Ev1Der(u, v, q, su, sv)) {
                        out.push_back({p, su, 0.6f});
                        out.push_back({p, sv, 0.6f});
                    }
                    first = false;
                }
            }
    }
    return out;
}

std::unique_ptr<ON_Geometry> flipped(const ON_Geometry& g, std::string& why)
{
    if (const auto* m = ON_Mesh::Cast(&g)) {
        // Every face the other way round, its normals too (a closed mesh then faces in: you asked for it).
        auto r = std::make_unique<ON_Mesh>(*m);
        r->Flip();
        return r;
    }
    if (const auto* c = ON_Curve::Cast(&g)) {
        std::unique_ptr<ON_Curve> r(c->DuplicateCurve());
        if (!r || !r->Reverse()) {
            why = "That curve could not be reversed.";
            return nullptr;
        }
        return r;
    }
    if (const auto* cp = ON_ClippingPlaneSurface::Cast(&g)) {
        // Card 44G: a clipping plane turned round: its normal (the side it cuts away) the other way, so it keeps the
        // other side; its rectangle stays where it was (turned half round its own middle).
        auto r = std::make_unique<ON_ClippingPlaneSurface>(*cp);
        const ON_3dPoint mid = cp->m_plane.PointAt(cp->Extents(0).Mid(), cp->Extents(1).Mid());
        ON_Xform xf;
        xf.Rotation(ON_PI, cp->m_plane.xaxis, mid);
        if (!r->Transform(xf)) {
            why = "That clipping plane could not be turned round.";
            return nullptr;
        }
        return r;
    }
    if (const auto* b = ON_Brep::Cast(&g)) {
        if (b->IsSolid()) {
            why = "Solids keep their normals pointing out; they are not flipped.";
            return nullptr;
        }
        auto r = std::make_unique<ON_Brep>(*b);
        r->Flip();
        return r;
    }
    why = "Only curves and surfaces have a direction.";
    return nullptr;
}

}  // namespace dn
