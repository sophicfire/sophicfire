// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "FilletDrag.h"

#include <algorithm>
#include <cmath>
#include <set>
#include <tuple>

#include "core/CurveMath.h"

namespace dn {

namespace {

// A face's outward normal, its surface's derivatives and the trim's direction in uv at the trim's point matching the
// edge's parameter `te`. False when the surface cannot be evaluated there.
struct FaceAt {
    ON_3dVector normal;  // outward (the face's m_bRev taken into account)
    ON_3dVector inward;  // along the face, away from the edge, into the face
};

bool faceAt(const ON_Brep& b, const ON_BrepEdge& e, int ti, double te, FaceAt& out)
{
    const ON_BrepTrim& t = b.m_T[ti];
    const ON_BrepFace* f = t.Face();
    if (!f) return false;
    // The trim's parameter at the same place along it as `te` along the edge (they run the same way unless m_bRev3d).
    double s = e.Domain().NormalizedParameterAt(te);
    if (t.m_bRev3d) s = 1 - s;
    const double tt = t.Domain().ParameterAt(s);
    ON_3dPoint uv;
    ON_3dVector duv;
    if (!t.Ev1Der(tt, uv, duv)) return false;
    ON_3dPoint p;
    ON_3dVector su, sv;
    if (!f->Ev1Der(uv.x, uv.y, p, su, sv)) return false;
    ON_3dVector n = ON_CrossProduct(su, sv);
    if (!n.Unitize()) return false;
    // The face lies to the left of its trims in uv (outer loops anticlockwise, inner ones clockwise).
    ON_3dVector in = -duv.y * su + duv.x * sv;
    if (!in.Unitize()) return false;
    out.normal = f->m_bRev ? -n : n;
    out.inward = in;
    return true;
}

ON_3dVector edgeTangentAt(const ON_BrepEdge& e, int end)
{
    const double t = end == 0 ? e.Domain()[0] : e.Domain()[1];
    ON_3dVector d = e.TangentAt(t);
    d.Unitize();
    return d;
}

}  // namespace

EdgeHandle edgeHandle(const ON_Brep& b, int edge) { return edgeHandleAt(b, edge, 0.5); }

EdgeHandle edgeHandleAt(const ON_Brep& b, int edge, double t)
{
    EdgeHandle h;
    if (edge < 0 || edge >= b.m_E.Count()) return h;
    const ON_BrepEdge& e = b.m_E[edge];
    if (e.m_ti.Count() != 2) return h;
    // Just inside the ends: a face's derivatives at its corner can be degenerate.
    const double te = e.Domain().ParameterAt(std::clamp(t, 1e-4, 1 - 1e-4));
    FaceAt a, c;
    if (!faceAt(b, e, e.m_ti[0], te, a) || !faceAt(b, e, e.m_ti[1], te, c)) return h;
    h.base = e.PointAt(te);
    // Outer (convex) edge: the first face turns away from the second's outside.
    h.convex = a.inward * c.normal < 0;
    ON_3dVector d = a.normal + c.normal;
    if (!d.Unitize()) {
        // Faces facing opposite ways (a thin edge): along the first face, into it.
        d = h.convex ? a.inward : -a.inward;
        d.Unitize();
    } else if (h.convex) {
        d = -d;
    }
    h.dir = d;
    return h;
}

bool edgeFaceDirections(const ON_Brep& b, int edge, double t, ON_3dPoint& at, ON_3dVector inward[2])
{
    if (edge < 0 || edge >= b.m_E.Count()) return false;
    const ON_BrepEdge& e = b.m_E[edge];
    if (e.m_ti.Count() != 2) return false;
    const double te = e.Domain().ParameterAt(std::clamp(t, 1e-4, 1 - 1e-4));
    FaceAt f[2];
    for (int k = 0; k < 2; ++k)
        if (!faceAt(b, e, e.m_ti[k], te, f[k])) return false;
    const ON_3dVector edgeDir = e.TangentAt(te);
    for (int k = 0; k < 2; ++k) {
        // Along the face, square to the edge.
        ON_3dVector d = f[k].inward - (f[k].inward * edgeDir) * edgeDir;
        if (!d.Unitize()) d = f[k].inward;
        inward[k] = d;
    }
    at = e.PointAt(te);
    return true;
}

int firstChamferFace(const ON_Brep& b, int edge)
{
    if (edge < 0 || edge >= b.m_E.Count() || b.m_E[edge].m_ti.Count() != 2) return -1;
    const ON_BrepEdge& e = b.m_E[edge];
    const double te = e.Domain().Mid();
    FaceAt f[2];
    for (int k = 0; k < 2; ++k)
        if (!faceAt(b, e, e.m_ti[k], te, f[k])) return b.m_T[e.m_ti[0]].FaceIndexOf();
    // The face whose outward normal points more up (then more along Y, then X).
    auto key = [](const ON_3dVector& n) { return std::make_tuple(std::round(n.z * 1e6), std::round(n.y * 1e6), std::round(n.x * 1e6)); };
    const int k = key(f[1].normal) > key(f[0].normal) ? 1 : 0;
    return b.m_T[e.m_ti[k]].FaceIndexOf();
}

int edgeFaceSlot(const ON_Brep& b, int edge, int face)
{
    if (edge < 0 || edge >= b.m_E.Count()) return -1;
    const ON_BrepEdge& e = b.m_E[edge];
    for (int k = 0; k < e.m_ti.Count() && k < 2; ++k)
        if (b.m_T[e.m_ti[k]].FaceIndexOf() == face) return k;
    return -1;
}

double alongHandle(const EdgeHandle& h, const ON_Line& ray)
{
    // The closest points of two lines: base + s dir and ray.from + t ray.dir.
    ON_3dVector r = ray.Direction();
    if (!r.Unitize()) return 0;
    const ON_3dVector w = h.base - ray.from;
    const double b = h.dir * r, d = h.dir * w, e = r * w;
    const double den = 1 - b * b;
    if (den < 1e-9) return -d;  // looking along the arrow: where the ray starts, along it
    return (b * e - d) / den;
}

double snapSize(double size, double step, double least)
{
    if (step > 0) size = std::round(size / step) * step;
    return std::max(size, step > 0 ? std::max(step, least) : least);
}

double distanceToEdge(const ON_Brep& b, int edge, const ON_3dPoint& p)
{
    if (edge < 0 || edge >= b.m_E.Count()) return 0;
    const ON_BrepEdge& e = b.m_E[edge];
    return p.DistanceTo(e.PointAt(closestParameter(e, p)));
}

std::vector<int> tangentEdgeChain(const ON_Brep& b, int edge, double degrees)
{
    std::vector<int> chain;
    if (edge < 0 || edge >= b.m_E.Count()) return chain;
    chain.push_back(edge);
    std::set<int> in{edge};
    const double cosTol = std::cos(degrees * ON_PI / 180);
    // Walk from each end of the first edge.
    for (int startEnd = 0; startEnd < 2; ++startEnd) {
        int cur = edge, end = startEnd;
        for (int guard = 0; guard < b.m_E.Count(); ++guard) {
            const ON_BrepEdge& e = b.m_E[cur];
            const int v = e.m_vi[end];
            if (v < 0) break;
            // Out of `cur` at that end.
            const ON_3dVector out = end == 1 ? edgeTangentAt(e, 1) : -edgeTangentAt(e, 0);
            int next = -1, nextEnd = 0;
            double best = cosTol;
            for (int k = 0; k < b.m_V[v].m_ei.Count(); ++k) {
                const int ei = b.m_V[v].m_ei[k];
                if (ei == cur) continue;
                const ON_BrepEdge& c = b.m_E[ei];
                if (c.m_ti.Count() != 2) continue;
                const int at = c.m_vi[0] == v ? 0 : 1;  // the end of `c` at v
                const ON_3dVector into = at == 0 ? edgeTangentAt(c, 0) : -edgeTangentAt(c, 1);
                if (const double cosA = out * into; cosA > best) {
                    best = cosA;
                    next = ei;
                    nextEnd = 1 - at;  // walk on from its other end
                }
            }
            if (next < 0 || in.count(next)) break;
            in.insert(next);
            chain.push_back(next);
            cur = next;
            end = nextEnd;
        }
    }
    return chain;
}

std::vector<PreviewMarks> edgePartMarks(const Document& doc)
{
    std::vector<PreviewMarks> out;
    const auto parts = doc.edgeParts();
    if (parts.empty()) return out;
    PreviewMarks m;
    m.color = ON_Color(31, 111, 235);
    for (const auto& [id, ei] : parts)
        if (const Object* o = doc.find(id))
            if (const ON_Brep* b = ON_Brep::Cast(o->geometry.get()))
                if (ON_Curve* c = b->m_E[ei].DuplicateCurve()) m.curves.push_back(std::shared_ptr<const ON_Curve>(c));
    out.push_back(std::move(m));
    return out;
}

}  // namespace dn
