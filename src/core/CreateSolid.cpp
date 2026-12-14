// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "CreateSolid.h"

#include <algorithm>
#include <cmath>
#include <numeric>

#include "core/CurveMath.h"
#include "core/SplitBrep.h"
#include "core/SurfaceIntersect.h"
#include "core/SurfaceTools.h"

namespace dn {

namespace {

ON_3dVector unit(ON_3dVector v)
{
    v.Unitize();
    return v;
}

struct UnionFind {
    std::vector<int> p;
    explicit UnionFind(size_t n) : p(n) { std::iota(p.begin(), p.end(), 0); }
    int find(int x) { return p[size_t(x)] == x ? x : p[size_t(x)] = find(p[size_t(x)]); }
    void join(int a, int b) { p[size_t(find(a))] = find(b); }
};

// One stretch of a piece's boundary: part of a trim's edge between two vertices of the whole set.
struct Stretch {
    int piece = -1;                 // index into the pieces
    const ON_BrepTrim* trim = nullptr;
    double t0 = 0, t1 = 0;  // its part of the trim's edge
    ON_3dPoint a, b, mid;
};

// Curves on the same face that cross each other, divided where they cross (splitFaces takes curves that run from
// edge to edge or end where another ends, not ones crossing inside the face). New pieces are kept in `owned`.
void splitCrossings(std::vector<FaceCurve>& fcs, const ON_Brep& b, std::vector<std::unique_ptr<ON_Curve>>& owned, double tol)
{
    std::vector<std::vector<double>> at(fcs.size());  // per curve: parameters on its space curve
    for (size_t i = 0; i < fcs.size(); ++i)
        for (size_t j = i + 1; j < fcs.size(); ++j) {
            if (fcs[i].face != fcs[j].face) continue;
            for (const CurveHit& h : intersectCurves(*fcs[i].curve, *fcs[j].curve, tol)) {
                auto inside = [&](const ON_Curve& c, double t, const ON_3dPoint& p) {
                    return p.DistanceTo(c.PointAtStart()) > 10 * tol && p.DistanceTo(c.PointAtEnd()) > 10 * tol && c.Domain().Includes(t, true);
                };
                if (inside(*fcs[i].curve, h.ta, h.point)) at[i].push_back(h.ta);
                if (inside(*fcs[j].curve, h.tb, h.point)) at[j].push_back(h.tb);
            }
        }
    std::vector<FaceCurve> next;
    for (size_t i = 0; i < fcs.size(); ++i) {
        if (at[i].empty()) {
            next.push_back(fcs[i]);
            continue;
        }
        const ON_Surface* srf = b.m_F[fcs[i].face].SurfaceOf();
        std::vector<double> ts = at[i], us;
        std::sort(ts.begin(), ts.end());
        for (double t : ts) {  // the same places on the (u, v) curve
            double u = 0, v = 0;
            nearestOnSurface(*srf, fcs[i].curve->PointAt(t), u, v);
            us.push_back(closestParameter(*fcs[i].uv, ON_3dPoint(u, v, 0)));
        }
        const ON_Interval cd = fcs[i].curve->Domain(), ud = fcs[i].uv->Domain();
        ts.insert(ts.begin(), cd.Min());
        ts.push_back(cd.Max());
        us.insert(us.begin(), ud.Min());
        us.push_back(ud.Max());
        for (size_t k = 0; k + 1 < ts.size(); ++k) {
            std::unique_ptr<ON_Curve> c(fcs[i].curve->DuplicateCurve()), uv(fcs[i].uv->DuplicateCurve());
            if (!(ts[k + 1] > ts[k]) || !(std::abs(us[k + 1] - us[k]) > 0)) continue;
            if (!c->Trim(ON_Interval(ts[k], ts[k + 1])) || !uv->Trim(ON_Interval(std::min(us[k], us[k + 1]), std::max(us[k], us[k + 1])))) continue;
            if (us[k + 1] < us[k]) uv->Reverse();
            next.push_back({fcs[i].face, uv.get(), c.get()});
            owned.push_back(std::move(c));
            owned.push_back(std::move(uv));
        }
    }
    fcs = std::move(next);
}

}  // namespace

CreateSolidResult createSolids(const std::vector<const ON_Brep*>& inputs, double tol)
{
    CreateSolidResult out;
    // 1. Each input cut where it meets every other one.
    const size_t n = inputs.size();
    std::vector<BrepCuts> pairCuts;  // owned curves, kept while the splits use them
    std::vector<std::vector<FaceCurve>> curves(n);
    for (size_t i = 0; i < n; ++i)
        for (size_t j = i + 1; j < n; ++j) {
            pairCuts.push_back(cutsBetween(*inputs[i], *inputs[j], tol));
            for (const FaceCut& c : pairCuts.back().cuts) {
                curves[i].push_back({c.faceA, c.uvA.get(), c.curve.get()});
                curves[j].push_back({c.faceB, c.uvB.get(), c.curve.get()});
            }
        }
    std::vector<std::unique_ptr<ON_Curve>> owned;
    for (size_t i = 0; i < n; ++i) splitCrossings(curves[i], *inputs[i], owned, tol);
    std::vector<std::unique_ptr<ON_Brep>> split(n);
    for (size_t i = 0; i < n; ++i) {
        if (curves[i].empty()) {
            split[i] = std::make_unique<ON_Brep>(*inputs[i]);
            continue;
        }
        SplitResult s = splitFaces(*inputs[i], curves[i], tol);
        if (!s.brep) {
            out.why = "The surfaces could not be cut where they meet.";
            return out;
        }
        split[i] = std::move(s.brep);
    }
    // 2. The pieces, and their boundaries in stretches between vertices (an edge another piece's corner lies on is
    // divided there, so stretches along the same place match).
    std::vector<const ON_BrepFace*> pieces;
    for (const auto& b : split)
        for (int f = 0; f < b->m_F.Count(); ++f) pieces.push_back(&b->m_F[f]);
    const size_t np = pieces.size();
    if (np == 0) {
        out.why = "Nothing to make a solid of.";
        return out;
    }
    std::vector<ON_3dPoint> vertices;
    for (const auto& b : split)
        for (int v = 0; v < b->m_V.Count(); ++v) vertices.push_back(b->m_V[v].point);
    std::vector<Stretch> stretches;
    for (size_t k = 0; k < np; ++k) {
        const ON_BrepFace& f = *pieces[k];
        for (int li = 0; li < f.LoopCount(); ++li) {
            const ON_BrepLoop* loop = f.Loop(li);
            for (int ti = 0; ti < loop->TrimCount(); ++ti) {
                const ON_BrepTrim* tr = loop->Trim(ti);
                const ON_BrepEdge* e = tr->Edge();
                if (!e) continue;  // a singular trim (a pole) has no edge
                const ON_Interval dom = e->Domain();
                std::vector<double> ts{dom.Min(), dom.Max()};
                for (const ON_3dPoint& v : vertices) {
                    const double t = closestParameter(*e, v);
                    if (t > dom.Min() + 1e-9 * dom.Length() && t < dom.Max() - 1e-9 * dom.Length() && e->PointAt(t).DistanceTo(v) <= tol &&
                        v.DistanceTo(e->PointAtStart()) > 10 * tol && v.DistanceTo(e->PointAtEnd()) > 10 * tol)
                        ts.push_back(t);
                }
                std::sort(ts.begin(), ts.end());
                for (size_t s = 0; s + 1 < ts.size(); ++s) {
                    const ON_3dPoint a = e->PointAt(ts[s]), z = e->PointAt(ts[s + 1]), m = e->PointAt(0.5 * (ts[s] + ts[s + 1]));
                    if (a.DistanceTo(z) <= 10 * tol && a.DistanceTo(m) <= 10 * tol) continue;  // a closed edge is not short
                    stretches.push_back({int(k), tr, ts[s], ts[s + 1], a, z, m});
                }
            }
        }
    }
    // 3. Stretches along the same place, grouped.
    const double near = 10 * tol;
    // p on y's part of its edge (the middles are compared this way: two edges along the same place may be
    // parametrized differently, and two halves of a circle have the same ends).
    auto onPart = [&](const Stretch& y, const ON_3dPoint& p) {
        const ON_BrepEdge* e = y.trim->Edge();
        const double t = closestParameter(*e, p);
        const double slack = 1e-9 * e->Domain().Length();
        return t >= y.t0 - slack && t <= y.t1 + slack && e->PointAt(t).DistanceTo(p) <= near;
    };
    std::vector<int> group(stretches.size(), -1);
    std::vector<std::vector<size_t>> groups;
    for (size_t s = 0; s < stretches.size(); ++s) {
        if (group[s] >= 0) continue;
        group[s] = int(groups.size());
        groups.push_back({s});
        const Stretch& x = stretches[s];
        for (size_t o = s + 1; o < stretches.size(); ++o) {
            if (group[o] >= 0) continue;
            const Stretch& y = stretches[o];
            const bool ends = (x.a.DistanceTo(y.a) <= near && x.b.DistanceTo(y.b) <= near) || (x.a.DistanceTo(y.b) <= near && x.b.DistanceTo(y.a) <= near);
            if (ends && onPart(y, x.mid) && onPart(x, y.mid)) {
                group[o] = group[s];
                groups.back().push_back(o);
            }
        }
    }
    // 4. Round each group's edge, the pieces in turn; between two neighbours lies one space. Node 2k: the space
    // behind piece k (its normal points out of it); 2k + 1: the space in front.
    UnionFind uf(2 * np);
    for (const auto& g : groups) {
        const Stretch& first = stretches[g[0]];
        const ON_BrepEdge* e0 = first.trim->Edge();
        const ON_3dPoint m = first.mid;
        const ON_3dVector t = unit(e0->TangentAt(closestParameter(*e0, m)));
        struct Around {
            double angle;
            int piece;
            ON_3dVector d, n;  // into the piece, square to the edge; the piece's normal
        };
        std::vector<Around> around;
        ON_3dVector e1;
        e1.PerpendicularTo(t);
        e1 = unit(e1);
        const ON_3dVector e2 = ON_CrossProduct(t, e1);
        for (size_t s : g) {
            const Stretch& st = stretches[s];
            const ON_BrepFace& f = *pieces[size_t(st.piece)];
            const ON_BrepEdge* e = st.trim->Edge();
            ON_3dVector along = unit(e->TangentAt(closestParameter(*e, m)));
            if (st.trim->m_bRev3d) along = -along;  // the trim's way along the edge
            double u = 0, v = 0;
            nearestOnSurface(*f.SurfaceOf(), m, u, v);
            const ON_3dVector N = unit(f.SurfaceOf()->NormalAt(u, v));
            ON_3dVector d = ON_CrossProduct(N, along);  // the piece lies left of its trims (seen along N)
            d -= (d * t) * t;
            d = unit(d);
            around.push_back({std::atan2(d * e2, d * e1), st.piece, d, f.m_bRev ? -N : N});
        }
        std::sort(around.begin(), around.end(), [](const Around& x, const Around& y) { return x.angle < y.angle; });
        const size_t c = around.size();
        for (size_t k = 0; k < c; ++k) {
            const Around& p = around[k];
            const Around& q = around[(k + 1) % c];
            // The space turning from p to q (anticlockwise round t): p's side towards it, and q's.
            const bool pFront = p.n * ON_CrossProduct(t, p.d) > 0;
            const bool qFront = q.n * ON_CrossProduct(t, q.d) < 0;
            uf.join(2 * p.piece + (pFront ? 1 : 0), 2 * q.piece + (qFront ? 1 : 0));
        }
    }
    // 5. Each space: its pieces' sides (a piece with both sides in it sticks into it and is left out). Spaces with a
    // positive volume are inside; the one outside everything has its sides facing in.
    std::vector<double> vol(np);
    for (size_t k = 0; k < np; ++k) {
        std::unique_ptr<ON_Brep> one(pieces[k]->Brep()->DuplicateFace(pieces[k]->m_face_index, false));
        vol[k] = one ? meshVolume(*one) : 0;
        if (!std::isfinite(vol[k])) vol[k] = 0;
    }
    std::vector<std::vector<int>> spaces(2 * np);
    for (int node = 0; node < int(2 * np); ++node) spaces[size_t(uf.find(node))].push_back(node);
    double biggest = 0;
    for (double v : vol) biggest = std::max(biggest, std::abs(v));
    for (const auto& nodes : spaces) {
        if (nodes.empty()) continue;
        std::vector<int> sides;
        double volume = 0;
        for (int node : nodes) {
            const int k = node / 2;
            if (std::find(nodes.begin(), nodes.end(), node ^ 1) != nodes.end()) continue;
            sides.push_back(node);
            volume += node % 2 ? -vol[size_t(k)] : vol[size_t(k)];
        }
            if (sides.empty() || !(volume > std::max(1e-9 * biggest, tol * tol * tol))) continue;
        std::vector<std::unique_ptr<ON_Brep>> faces;
        std::vector<const ON_Brep*> ptrs;
        for (int node : sides) {
            const ON_BrepFace* f = pieces[size_t(node / 2)];
            std::unique_ptr<ON_Brep> one(f->Brep()->DuplicateFace(f->m_face_index, false));
            if (!one) continue;
            if (node % 2) one->Flip();
            ptrs.push_back(one.get());
            faces.push_back(std::move(one));
        }
        std::unique_ptr<ON_Brep> solid;
        if (ptrs.size() == 1) {
            if (ptrs[0]->IsSolid()) solid = std::make_unique<ON_Brep>(*ptrs[0]);
        } else {
            JoinBrepsResult j = joinBreps(ptrs, tol);
            if (j.breps.size() == 1 && j.used[0].size() == ptrs.size()) solid = std::move(j.breps[0]);
        }
            if (!solid || !solid->IsSolid()) continue;
        if (solid->SolidOrientation() == -1) solid->Flip();
        out.solids.push_back(std::move(solid));
    }
    if (out.solids.empty()) out.why = "The surfaces do not close off a space.";
    return out;
}

}  // namespace dn
