// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Bounce (docs/commands/analysis_annotation.md).
#include "core/Bounce.h"

#include <algorithm>
#include <cmath>

#include "core/Meshing.h"

namespace dn {

namespace {

// Möller–Trumbore: the distance along the ray to the triangle and the barycentric weights of b and c.
bool rayTriangle(const ON_3dPoint& o, const ON_3dVector& d, const ON_3dPoint& a, const ON_3dPoint& b, const ON_3dPoint& c,
                 double& t, double& u, double& v)
{
    const ON_3dVector e1 = b - a, e2 = c - a;
    const ON_3dVector p = ON_CrossProduct(d, e2);
    const double det = e1 * p;
    if (std::abs(det) < 1e-300) return false;
    const double inv = 1.0 / det;
    const ON_3dVector s = o - a;
    u = (s * p) * inv;
    if (u < -1e-9 || u > 1 + 1e-9) return false;
    const ON_3dVector q = ON_CrossProduct(s, e1);
    v = (d * q) * inv;
    if (v < -1e-9 || u + v > 1 + 1e-9) return false;
    t = (e2 * q) * inv;
    return true;
}

// S(u,v) = o + t d solved by Newton's method from (uv, t); false when it does not settle on the face's domain.
bool refineOnSurface(const ON_Surface& s, const ON_3dPoint& o, const ON_3dVector& d, ON_2dPoint& uv, double& t, double scale)
{
    const ON_Interval du = s.Domain(0), dv = s.Domain(1);
    for (int it = 0; it < 30; ++it) {
        ON_3dPoint p;
        ON_3dVector su, sv;
        if (!s.Ev1Der(uv.x, uv.y, p, su, sv)) return false;
        const ON_3dVector f = p - (o + t * d);
        if (f.Length() < 1e-12 * scale) return true;
        // [su sv -d] x = -f by Cramer's rule.
        const ON_3dVector md = -d;
        const double det = su * ON_CrossProduct(sv, md);
        if (std::abs(det) < 1e-300) return false;
        const double x = (-f) * ON_CrossProduct(sv, md) / det;
        const double y = su * ON_CrossProduct(-f, md) / det;
        const double z = su * ON_CrossProduct(sv, -f) / det;
        uv.x = std::clamp(uv.x + x, du.Min(), du.Max());
        uv.y = std::clamp(uv.y + y, dv.Min(), dv.Max());
        t += z;
    }
    ON_3dPoint p = s.PointAt(uv.x, uv.y);
    return p.DistanceTo(o + t * d) < 1e-7 * scale;
}

}  // namespace

void BounceTargets::add(const ON_Geometry& g)
{
    Item item;
    if (const auto* b = ON_Brep::Cast(&g)) {
        std::vector<MeshSource> sources;
        item.mesh = closedMesh(*b, meshQuality(*b, 2), nullptr, &sources);
        item.brep = std::make_shared<ON_Brep>(*b);
        for (const MeshSource& s : sources) item.face.push_back(s.face), item.uv.push_back(s.uv);
    } else if (const auto* m = ON_Mesh::Cast(&g)) {
        item.mesh = *m;
    } else {
        return;
    }
    if (item.mesh.VertexCount() == 0 || item.mesh.FaceCount() == 0) return;
    m_box.Union(item.mesh.BoundingBox());
    m_items.push_back(std::move(item));
}

bool BounceTargets::hit(const ON_3dPoint& from, const ON_3dVector& dir, double minT, double& tBest, ON_3dPoint& atBest,
                        ON_3dVector& normalBest) const
{
    bool found = false;
    tBest = ON_DBL_MAX;
    const double scale = std::max(1.0, m_box.Diagonal().Length());
    for (const Item& item : m_items) {
        const ON_Mesh& m = item.mesh;
        for (int fi = 0; fi < m.FaceCount(); ++fi) {
            const ON_MeshFace& f = m.m_F[fi];
            const int tris = f.IsQuad() ? 2 : 1;
            for (int k = 0; k < tris; ++k) {
                const int ia = f.vi[0], ib = f.vi[k == 0 ? 1 : 2], ic = f.vi[k == 0 ? 2 : 3];
                const ON_3dPoint a = m.Vertex(ia), b = m.Vertex(ib), c = m.Vertex(ic);
                double t, u, v;
                if (!rayTriangle(from, dir, a, b, c, t, u, v)) continue;
                if (t <= minT || t >= tBest + 1e-9 * scale) continue;
                ON_3dPoint at = from + t * dir;
                ON_3dVector n = ON_CrossProduct(b - a, c - a);
                if (item.brep && size_t(ia) < item.face.size() && size_t(ib) < item.face.size() && size_t(ic) < item.face.size()) {
                    // On the face's surface: start from the corners' parameters (on one face) and settle there.
                    const int face = item.face[size_t(ia)];
                    if (face >= 0 && face < item.brep->m_F.Count()) {
                        const auto w = [&](int i) { return item.face[size_t(i)] == face ? item.uv[size_t(i)] : item.uv[size_t(ia)]; };
                        ON_2dPoint uv = (1 - u - v) * w(ia) + u * w(ib) + v * w(ic);
                        double ts = t;
                        const ON_Surface* s = item.brep->m_F[face].SurfaceOf();
                        if (s && refineOnSurface(*s, from, dir, uv, ts, scale) && ts > minT && std::abs(ts - t) < 0.01 * scale) {
                            t = ts;
                            at = s->PointAt(uv.x, uv.y);
                            const ON_3dVector sn = s->NormalAt(uv.x, uv.y);
                            if (sn.IsValid() && sn.Length() > 0.5) n = sn;
                        }
                    }
                }
                if (!n.Unitize()) continue;
                found = true;
                tBest = t;
                atBest = at;
                normalBest = n;
            }
        }
    }
    return found;
}

BounceResult bounce(const BounceTargets& targets, const ON_3dPoint& start, ON_3dVector dir, int maxBounces, double tail)
{
    BounceResult r;
    r.path.push_back(start);
    if (!dir.Unitize()) return r;
    const double scale = std::max(1.0, targets.box().IsValid() ? targets.box().Diagonal().Length() : 1.0);
    const double minT = 1e-7 * scale;
    ON_3dPoint at = start;
    for (int i = 0; i < maxBounces; ++i) {
        double t;
        ON_3dPoint hitAt;
        ON_3dVector n;
        if (!targets.hit(at, dir, minT, t, hitAt, n)) break;
        r.path.push_back(hitAt);
        r.length += at.DistanceTo(hitAt);
        ++r.hits;
        dir = dir - 2 * (dir * n) * n;
        dir.Unitize();
        at = hitAt;
    }
    r.path.push_back(at + tail * dir);  // `length` stops at the last hit
    return r;
}

}  // namespace dn
