// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "EdgeRepair.h"

#include <algorithm>
#include <cmath>
#include <set>

#include "core/Check.h"
#include "core/CurveMath.h"
#include "core/SplitBrep.h"
#include "core/SurfaceIntersect.h"
#include "core/SurfaceTools.h"

namespace dn {

namespace {

// Whether the surface is affine in its parameters (a plane, a parallelogram patch): then a (u, v) curve goes onto it
// exactly by the same map. `xf` takes (u, v, 0) to the point.
bool affineMap(const ON_Surface& s, ON_Xform& xf)
{
    const ON_Interval du = s.Domain(0), dv = s.Domain(1);
    const double u0 = du.Min(), v0 = dv.Min(), lu = du.Length(), lv = dv.Length();
    if (!(lu > 0) || !(lv > 0)) return false;
    const ON_3dPoint o = s.PointAt(u0, v0);
    const ON_3dVector U = (s.PointAt(u0 + lu, v0) - o) / lu, V = (s.PointAt(u0, v0 + lv) - o) / lv;
    const double size = 1 + o.DistanceTo(s.PointAt(u0 + lu, v0 + lv));
    for (int i = 0; i <= 4; ++i)
        for (int j = 0; j <= 4; ++j) {
            const double u = u0 + lu * i / 4, v = v0 + lv * j / 4;
            if (s.PointAt(u, v).DistanceTo(o + (u - u0) * U + (v - v0) * V) > 1e-12 * size) return false;
        }
    xf = ON_Xform::IdentityTransformation;
    // p = o + (u - u0) U + (v - v0) V
    const ON_3dPoint t = o - u0 * U - v0 * V;
    for (int r = 0; r < 3; ++r) {
        xf.m_xform[r][0] = U[r];
        xf.m_xform[r][1] = V[r];
        xf.m_xform[r][2] = 0;
        xf.m_xform[r][3] = t[r];
    }
    return true;
}

// The trim's (u, v) curve as a curve in space on `s`, running the same way.
std::unique_ptr<ON_Curve> lift(const ON_Surface& s, const ON_Curve& uv, double tol)
{
    ON_Xform xf;
    if (affineMap(s, xf)) {
        auto n = std::make_unique<ON_NurbsCurve>();
        if (uv.GetNurbForm(*n) && n->ChangeDimension(3) && n->Transform(xf)) return n;
    }
    // Along an iso curve of the surface: that piece of it, exactly.
    const ON_3dPoint a = uv.PointAtStart(), b = uv.PointAtEnd();
    if (uv.IsLinear(1e-12)) {
        const double su = s.Domain(0).Length(), sv = s.Domain(1).Length();
        for (int dir = 0; dir < 2; ++dir) {
            // dir 0: u fixed (an iso curve running in v); dir 1: v fixed.
            const double fixedA = dir == 0 ? a.x : a.y, fixedB = dir == 0 ? b.x : b.y;
            const double runA = dir == 0 ? a.y : a.x, runB = dir == 0 ? b.y : b.x;
            if (std::abs(fixedA - fixedB) > 1e-12 * (dir == 0 ? su : sv) || std::abs(runA - runB) <= 0) continue;
            std::unique_ptr<ON_Curve> iso(s.IsoCurve(dir == 0 ? 1 : 0, fixedA));
            if (!iso) break;
            const bool rev = runB < runA;
            if (!iso->Trim(ON_Interval(std::min(runA, runB), std::max(runA, runB)))) break;
            if (rev) iso->Reverse();
            return iso;
        }
    }
    // Else fitted through points of it, doubling them until the fit is within a tenth of tol between them.
    const bool closed = uv.IsClosed();
    const ON_Interval d = uv.Domain();
    std::unique_ptr<ON_Curve> best;
    for (int n = 16; n <= 1024; n *= 2) {
        std::vector<ON_3dPoint> pts;
        for (int i = 0; i < (closed ? n : n + 1); ++i) {
            const ON_3dPoint q = uv.PointAt(d.ParameterAt(double(i) / n));
            pts.push_back(s.PointAt(q.x, q.y));
        }
        best = curveThrough(pts, closed);
        if (!best) return nullptr;
        double worst = 0;
        for (int i = 0; i < n; ++i) {
            const ON_3dPoint q = uv.PointAt(d.ParameterAt((i + 0.5) / n));
            const ON_3dPoint p = s.PointAt(q.x, q.y);
            worst = std::max(worst, best->PointAt(closestParameter(*best, p)).DistanceTo(p));
        }
        if (worst <= 0.1 * tol) break;
    }
    return best;
}

// Tolerances measured (openNURBS leaves edges' and vertices' to the caller): an edge's is how far its trims lie from
// it on their faces, a vertex's how far its edges' ends and its trims' ends lie from it; trims' as openNURBS sets them.
void setTolerances(ON_Brep& b)
{
    for (int i = 0; i < b.m_T.Count(); ++i) b.m_T[i].m_tolerance[0] = b.m_T[i].m_tolerance[1] = ON_UNSET_VALUE;
    b.SetTolerancesBoxesAndFlags(false, false, false, true, false, false, false, true);
    for (int ei = 0; ei < b.m_E.Count(); ++ei) {
        ON_BrepEdge& e = b.m_E[ei];
        double worst = 0;
        for (int k = 0; k < e.m_ti.Count(); ++k) {
            const ON_BrepTrim& t = b.m_T[e.m_ti[k]];
            const ON_BrepFace* f = t.Face();
            if (!f || !f->SurfaceOf()) continue;
            const ON_Interval d = t.Domain();
            for (int j = 0; j <= 16; ++j) {
                const ON_3dPoint uv = t.PointAt(d.ParameterAt(j / 16.0));
                const ON_3dPoint p = f->SurfaceOf()->PointAt(uv.x, uv.y);
                worst = std::max(worst, e.PointAt(closestParameter(e, p)).DistanceTo(p));
            }
        }
        e.m_tolerance = worst > ON_ZERO_TOLERANCE ? 1.001 * worst : 0.0;
    }
    for (int vi = 0; vi < b.m_V.Count(); ++vi) {
        ON_BrepVertex& v = b.m_V[vi];
        double worst = 0;
        for (int k = 0; k < v.m_ei.Count(); ++k) {
            const ON_BrepEdge& e = b.m_E[v.m_ei[k]];
            for (int end = 0; end < 2; ++end) {
                if (e.m_vi[end] != vi) continue;
                worst = std::max(worst, v.point.DistanceTo(end ? e.PointAtEnd() : e.PointAtStart()));
                for (int j = 0; j < e.m_ti.Count(); ++j) {
                    const ON_BrepTrim& t = b.m_T[e.m_ti[j]];
                    const ON_BrepFace* f = t.Face();
                    if (!f || !f->SurfaceOf()) continue;
                    const int tend = t.m_bRev3d ? 1 - end : end;
                    const ON_3dPoint uv = tend ? t.PointAtEnd() : t.PointAtStart();
                    worst = std::max(worst, v.point.DistanceTo(f->SurfaceOf()->PointAt(uv.x, uv.y)));
                }
            }
        }
        v.m_tolerance = worst > ON_ZERO_TOLERANCE ? 1.001 * worst : 0.0;
    }
}

}  // namespace

RebuildEdgesResult rebuildEdges(const ON_Brep& in, double tol)
{
    RebuildEdgesResult r;
    if (in.m_E.Count() == 0) return r;
    auto b = std::make_unique<ON_Brep>(in);
    for (int ei = 0; ei < b->m_E.Count(); ++ei) {
        ON_BrepEdge& e = b->m_E[ei];
        if (e.m_edge_index < 0) continue;
        std::unique_ptr<ON_Curve> c;
        for (int k = 0; k < e.m_ti.Count() && !c; ++k) {
            const ON_BrepTrim& t = b->m_T[e.m_ti[k]];
            const ON_BrepFace* f = t.Face();
            if (!f || !f->SurfaceOf() || !t.TrimCurveOf()) continue;
            std::unique_ptr<ON_Curve> uv(t.DuplicateCurve());
            if (!uv) continue;
            c = lift(*f->SurfaceOf(), *uv, tol);
            if (c && t.m_bRev3d) c->Reverse();
        }
        if (!c) continue;
        const int c3 = b->AddEdgeCurve(c.release());
        e.m_c3i = c3;
        e.SetProxyCurve(b->m_C3[c3]);
        ++r.edges;
    }
    // Each corner where its edges now end (their ends, averaged).
    for (int vi = 0; vi < b->m_V.Count(); ++vi) {
        ON_BrepVertex& v = b->m_V[vi];
        if (v.m_vertex_index < 0 || v.m_ei.Count() == 0) continue;
        ON_3dVector sum(0, 0, 0);
        int n = 0;
        for (int k = 0; k < v.m_ei.Count(); ++k) {
            const ON_BrepEdge& e = b->m_E[v.m_ei[k]];
            for (int end = 0; end < 2; ++end)
                if (e.m_vi[end] == vi) sum += ON_3dVector(end ? e.PointAtEnd() : e.PointAtStart()), ++n;
        }
        if (n) v.point = ON_3dPoint(sum / n);
    }
    b->Compact();
    setTolerances(*b);
    r.brep = std::move(b);
    return r;
}

ExtractBadResult extractBadFaces(const ON_Brep& b, double tol)
{
    ExtractBadResult r;
    std::vector<int> bad;
    for (int fi = 0; fi < b.m_F.Count(); ++fi) {
        std::unique_ptr<ON_Brep> f(b.DuplicateFace(fi, false));
        if (f && checkGeometry(*f, tol).valid) continue;
        bad.push_back(fi);
        if (f) r.bad.push_back(std::move(f));
    }
    if (bad.empty() || int(bad.size()) == b.m_F.Count()) {
        if (int(bad.size()) == b.m_F.Count() && b.m_F.Count() > 1) return r;  // every face: all of them, nothing left
        if (b.m_F.Count() == 1) r.bad.clear();  // one face: nothing to take out of it
        return r;
    }
    auto rest = std::make_unique<ON_Brep>(b);
    for (int fi : bad) rest->DeleteFace(rest->m_F[fi], true);
    rest->Compact();
    if (rest->m_F.Count() > 0) r.rest = std::move(rest);
    return r;
}

std::unique_ptr<ON_Brep> splitEdgeAt(const ON_Brep& b, int edge, const ON_3dPoint& at, double tol, std::string& why)
{
    if (edge < 0 || edge >= b.m_E.Count()) return nullptr;
    const ON_BrepEdge& e = b.m_E[edge];
    const ON_3dPoint p = e.PointAt(closestParameter(e, at));
    if (p.DistanceTo(e.PointAtStart()) <= tol || p.DistanceTo(e.PointAtEnd()) <= tol) {
        why = "That is an end of the edge: pick a point along it.";
        return nullptr;
    }
    SplitResult r = splitFaces(b, {}, tol, {{edge, p}});
    if (!r.brep || !r.brep->IsValid() || r.brep->m_E.Count() <= b.m_E.Count()) {
        why = "The edge could not be split there.";
        return nullptr;
    }
    return std::move(r.brep);
}

int mergeEdge(ON_Brep& b, int& edge, double angleTol)
{
    int merged = 0;
    int ei = edge;
    for (bool again = true; again;) {
        again = false;
        for (int end = 0; end < 2 && !again; ++end) {
            const ON_BrepEdge* e = b.Edge(ei);
            if (!e || e->m_vi[0] == e->m_vi[1]) break;
            const int next = b.NextEdge(ei, end);
            if (next < 0 || next == ei) continue;
            if (ON_BrepEdge* m = b.CombineContiguousEdges(ei, next, angleTol)) {
                ei = m->m_edge_index;
                ++merged;
                again = true;
            }
        }
    }
    if (merged) {
        // The merged edge's index after Compact: count the live edges before it.
        int live = 0;
        for (int i = 0; i < ei; ++i) live += b.m_E[i].m_edge_index >= 0;
        b.Compact();
        ei = live;
    }
    edge = ei;
    return merged ? merged + 1 : 0;
}

std::pair<int, int> mergeAllEdges(ON_Brep& b, double angleTol)
{
    int from = 0, into = 0;
    for (int i = 0; i < b.m_E.Count(); ++i) {
        if (b.m_E[i].m_edge_index < 0) continue;
        int ei = i, merged = 0;
        for (bool again = true; again;) {
            again = false;
            for (int end = 0; end < 2 && !again; ++end) {
                const ON_BrepEdge* e = b.Edge(ei);
                if (!e || e->m_vi[0] == e->m_vi[1]) break;
                const int next = b.NextEdge(ei, end);
                if (next < 0 || next == ei) continue;
                if (ON_BrepEdge* m = b.CombineContiguousEdges(ei, next, angleTol)) ei = m->m_edge_index, again = true, ++merged;
            }
        }
        if (merged) from += merged + 1, ++into;
    }
    if (into) {
        b.Compact();
        b.SetTrimIsoFlags();  // batch 33C: a combined trim may run along the surface's side now (it was left as before)
    }
    return {from, into};
}

EdgeGap measureEdges(const ON_Curve& a, const ON_Curve& b)
{
    EdgeGap g;
    const ON_3dPoint a0 = a.PointAtStart(), a1 = a.PointAtEnd(), b0 = b.PointAtStart(), b1 = b.PointAtEnd();
    const double fwd = std::max(a0.DistanceTo(b0), a1.DistanceTo(b1)), rev = std::max(a0.DistanceTo(b1), a1.DistanceTo(b0));
    g.reversed = rev < fwd;
    const double ends = std::min(fwd, rev);
    // The farthest a point of one lies from the other, both ways.
    auto off = [](const ON_Curve& from, const ON_Curve& to) {
        double worst = 0;
        const ON_Interval d = from.Domain();
        for (int k = 0; k <= 32; ++k) {
            const ON_3dPoint p = from.PointAt(d.ParameterAt(k / 32.0));
            worst = std::max(worst, to.PointAt(closestParameter(to, p)).DistanceTo(p));
        }
        return worst;
    };
    const double la = arcLength(a, a.Domain().Min(), a.Domain().Max()), lb = arcLength(b, b.Domain().Min(), b.Domain().Max());
    const double limit = 0.1 * std::min(la, lb);
    const double ab = off(a, b), ba = off(b, a);
    g.gap = std::max({ends, ab, ba});
    if (g.gap <= limit) g.kind = EdgeGap::Kind::Joinable;
    else if ((la <= lb ? ab : ba) <= limit) g.kind = EdgeGap::Kind::NotEndToEnd;  // the shorter lies along the longer
    else g.kind = EdgeGap::Kind::TooFar;
    return g;
}

std::unique_ptr<ON_Brep> joinEdges(const ON_Brep& a, int ea, const ON_Brep* other, int eb, std::string& why)
{
    auto c = std::make_unique<ON_Brep>(a);
    if (other) {
        eb += c->m_E.Count();
        c->Append(*other);
    }
    if (ea < 0 || eb < 0 || ea >= c->m_E.Count() || eb >= c->m_E.Count() || ea == eb) return nullptr;
    if (c->m_E[ea].m_ti.Count() != 1 || c->m_E[eb].m_ti.Count() != 1) {
        why = "Both edges must be naked (on one face only).";
        return nullptr;
    }
    const EdgeGap g = measureEdges(c->m_E[ea], c->m_E[eb]);
    if (g.reversed && !c->m_E[eb].Reverse()) return nullptr;
    // Their corners made one: start with start, end with end.
    for (int end = 0; end < 2; ++end) {
        const int va = c->m_E[ea].m_vi[end], vb = c->m_E[eb].m_vi[end];
        if (va == vb || va < 0 || vb < 0) continue;
        if (!c->CombineCoincidentVertices(c->m_V[va], c->m_V[vb])) {
            why = "The edges' corners could not be made one.";
            return nullptr;
        }
    }
    if (!c->CombineCoincidentEdges(c->m_E[ea], c->m_E[eb])) {
        why = "The edges could not be made one.";
        return nullptr;
    }
    c->Compact();
    orientFaces(*c);
    // Tolerances worked out again: the joined edge and its corners record how far apart they are.
    setTolerances(*c);
    finishSolid(*c);
    if (!c->IsValid()) {
        why = "The joined edge would not be valid.";
        return nullptr;
    }
    return c;
}

// ---------------------------------------------------------------- RefitTrim, ReplaceEdge (edge_trim_repair.md)

double edgeOffFaces(const ON_Brep& b, int edge)
{
    if (edge < 0 || edge >= b.m_E.Count()) return 0;
    const ON_BrepEdge& e = b.m_E[edge];
    double worst = 0;
    for (int k = 0; k < e.m_ti.Count(); ++k) {
        const ON_BrepTrim& t = b.m_T[e.m_ti[k]];
        const ON_BrepFace* f = t.Face();
        if (!f || !f->SurfaceOf()) continue;
        const ON_Interval d = t.Domain();
        for (int j = 0; j <= 32; ++j) {
            const ON_3dPoint uv = t.PointAt(d.ParameterAt(j / 32.0));
            const ON_3dPoint p = f->SurfaceOf()->PointAt(uv.x, uv.y);
            worst = std::max(worst, e.PointAt(closestParameter(e, p)).DistanceTo(p));
        }
    }
    return worst;
}

namespace {

// A (u, v) curve's ends put exactly at a and z (its first and last control points: the curve is clamped).
void pinEnds(ON_NurbsCurve& c, const ON_3dPoint& a, const ON_3dPoint& z)
{
    for (int end = 0; end < 2; ++end) {
        const int i = end ? c.CVCount() - 1 : 0;
        const ON_3dPoint& q = end ? z : a;
        const double w = c.IsRational() ? c.Weight(i) : 1.0;
        c.SetCV(i, ON_4dPoint(q.x * w, q.y * w, 0, w));
    }
}

// The curve (running the trim's way) pulled into the surface's (u, v): a 2D curve from a to z. `off`: how far the curve
// lay from the surface at most. On a plane exactly (the curve's own shape: an arc stays an arc), else fitted.
std::unique_ptr<ON_NurbsCurve> pullToUv(const ON_Surface& s, const ON_Curve& c, const ON_3dPoint& a, const ON_3dPoint& z,
                                        double tol, double& off)
{
    off = 0;
    ON_Xform xf;
    if (affineMap(s, xf)) {
        ON_3dVector U(xf.m_xform[0][0], xf.m_xform[1][0], xf.m_xform[2][0]), V(xf.m_xform[0][1], xf.m_xform[1][1], xf.m_xform[2][1]);
        ON_3dVector N = ON_CrossProduct(U, V);
        if (N.Unitize()) {
            for (int r = 0; r < 3; ++r) xf.m_xform[r][2] = N[r];
            const ON_Xform inv = xf.Inverse();
            auto n = std::make_unique<ON_NurbsCurve>();
            if (c.GetNurbForm(*n) && n->Transform(inv)) {
                const ON_Interval d = n->Domain();
                for (int j = 0; j <= 64; ++j) off = std::max(off, std::abs(n->PointAt(d.ParameterAt(j / 64.0)).z));
                for (int i = 0; i < n->CVCount(); ++i) {
                    ON_4dPoint h;
                    n->GetCV(i, h);
                    h.z = 0;
                    n->SetCV(i, h);
                }
                pinEnds(*n, a, z);
                if (n->ChangeDimension(2)) return n;
            }
        }
    }
    // Else: points of the curve pulled onto the surface one after another (each from the last one's place), fitted,
    // doubling them until the fit lies within a tenth of tol of the pulled curve.
    const ON_Interval d = c.Domain();
    std::unique_ptr<ON_NurbsCurve> best;
    for (int n = 16; n <= 1024; n *= 2) {
        std::vector<ON_3dPoint> uvs;
        double u = a.x, v = a.y;
        off = 0;
        for (int i = 0; i <= n; ++i) {
            const ON_3dPoint p = c.PointAt(d.ParameterAt(double(i) / n));
            if (i == 0) u = a.x, v = a.y;
            off = std::max(off, nearestOnSurfaceNear(s, p, u, v));
            uvs.emplace_back(u, v, 0);
        }
        uvs.front() = ON_3dPoint(a.x, a.y, 0);
        uvs.back() = ON_3dPoint(z.x, z.y, 0);
        std::unique_ptr<ON_Curve> fit = curveThrough(uvs, false);
        if (!fit) return nullptr;
        best = std::make_unique<ON_NurbsCurve>();
        if (!fit->GetNurbForm(*best)) return nullptr;
        // How far the fitted curve on the surface strays from the pulled one.
        double worst = 0;
        const ON_Interval fd = best->Domain();
        double su = a.x, sv = a.y;
        for (int i = 0; i < 2 * n; ++i) {
            const ON_3dPoint q = best->PointAt(fd.ParameterAt((i + 0.5) / (2 * n)));
            const ON_3dPoint onS = s.PointAt(q.x, q.y);
            const ON_3dPoint p = c.PointAt(closestParameter(c, onS));
            su = q.x, sv = q.y;
            nearestOnSurfaceNear(s, p, su, sv);
            worst = std::max(worst, onS.DistanceTo(s.PointAt(su, sv)));
        }
        if (worst <= 0.1 * tol) break;
    }
    if (best && !best->ChangeDimension(2)) return nullptr;
    return best;
}

// The edge's trims made from `path` (running the edge's way), each pinned at its old ends, and the edge's curve from
// the first trim. `off`: how far the path lay from the faces at most; refused (false) past `reach`.
bool remakeEdge(ON_Brep& c, int ei, const ON_Curve& path, double tol, double reach, bool growPlanes, double& off,
                std::string& why)
{
    ON_BrepEdge& e = c.m_E[ei];
    if (e.m_ti.Count() == 0) {
        why = "The edge is on no face.";
        return false;
    }
    std::vector<std::pair<int, std::unique_ptr<ON_NurbsCurve>>> trims;
    off = 0;
    for (int k = 0; k < e.m_ti.Count(); ++k) {
        const int ti = e.m_ti[k];
        const ON_BrepTrim& t = c.m_T[ti];
        const ON_BrepFace* f = t.Face();
        if (!f || !f->SurfaceOf()) {
            why = "The edge's face has no surface.";
            return false;
        }
        std::unique_ptr<ON_Curve> run(path.DuplicateCurve());
        if (t.m_bRev3d) run->Reverse();
        double o = 0;
        auto uv = pullToUv(*f->SurfaceOf(), *run, t.PointAtStart(), t.PointAtEnd(), tol, o);
        off = std::max(off, o);
        if (!uv) {
            why = "The edge could not be put on its face.";
            return false;
        }
        if (o > reach) {
            why = "too far";
            return false;
        }
        // Inside the surface: a plane grows to take it, anything else refuses.
        ON_BoundingBox box = uv->BoundingBox();
        const ON_Surface* s = f->SurfaceOf();
        for (int dir = 0; dir < 2; ++dir) {
            const ON_Interval dom = s->Domain(dir);
            const double lo = box.m_min[dir], hi = box.m_max[dir], eps = 1e-9 * (1 + dom.Length());
            if (lo >= dom.Min() - eps && hi <= dom.Max() + eps) continue;
            // A flat surface (a plane, a parallelogram patch) grows the same way: the part already there stays put.
            ON_Surface* grow = growPlanes && c.SurfaceUseCount(f->m_si) == 1 ? c.m_S[f->m_si] : nullptr;
            ON_Xform flat;
            const ON_3dPoint keep0 = s->PointAt(s->Domain(0).Min(), s->Domain(1).Min()), keep1 = s->PointAt(s->Domain(0).Max(), s->Domain(1).Max());
            const ON_Interval d0 = s->Domain(0), d1 = s->Domain(1);
            if (!grow || !affineMap(*grow, flat) ||
                !grow->Extend(dir, ON_Interval(std::min(lo, dom.Min()), std::max(hi, dom.Max()))) ||
                grow->PointAt(d0.Min(), d1.Min()).DistanceTo(keep0) > 1e-9 * (1 + keep0.DistanceTo(keep1)) ||
                grow->PointAt(d0.Max(), d1.Max()).DistanceTo(keep1) > 1e-9 * (1 + keep0.DistanceTo(keep1))) {
                why = "The new edge would run off the face's surface.";
                return false;
            }
        }
        trims.emplace_back(ti, std::move(uv));
    }
    for (auto& [ti, uv] : trims) {
        ON_BrepTrim& t = c.m_T[ti];
        const int c2 = c.AddTrimCurve(uv.release());
        t.ChangeTrimCurve(c2);
        t.m_pline.Destroy();
        c.SetTrimIsoFlags(t);
    }
    {
        const ON_BrepTrim& t = c.m_T[trims.front().first];
        std::unique_ptr<ON_Curve> uv(t.DuplicateCurve());
        std::unique_ptr<ON_Curve> edge = uv ? lift(*t.Face()->SurfaceOf(), *uv, tol) : nullptr;
        if (!edge) {
            why = "The edge could not be made from its trim.";
            return false;
        }
        if (t.m_bRev3d) edge->Reverse();
        const int c3 = c.AddEdgeCurve(edge.release());
        e.ChangeEdgeCurve(c3);
    }
    c.Compact();
    c.SetTrimBoundingBoxes();
    setTolerances(c);
    return true;
}

}  // namespace

EdgeRefit refitTrim(const ON_Brep& b, int edge, double tol, std::string& why)
{
    EdgeRefit r;
    if (edge < 0 || edge >= b.m_E.Count()) return r;
    r.before = edgeOffFaces(b, edge);
    auto c = std::make_unique<ON_Brep>(b);
    std::unique_ptr<ON_Curve> path(b.m_E[edge].DuplicateCurve());
    if (!path) return r;
    double off = 0;
    if (!remakeEdge(*c, edge, *path, tol, ON_DBL_MAX, false, off, why)) return r;
    if (!c->IsValid()) {
        why = "The refitted face would not be valid.";
        return r;
    }
    r.after = edgeOffFaces(*c, edge);
    r.brep = std::move(c);
    return r;
}

EdgeRefit replaceEdge(const ON_Brep& b, int edge, const ON_Curve& curve, double tol, double reach, std::string& why)
{
    EdgeRefit r;
    if (edge < 0 || edge >= b.m_E.Count()) return r;
    const ON_BrepEdge& e = b.m_E[edge];
    std::unique_ptr<ON_Curve> path(curve.DuplicateCurve());
    const ON_3dPoint e0 = e.PointAtStart(), e1 = e.PointAtEnd();
    const double fwd = std::max(path->PointAtStart().DistanceTo(e0), path->PointAtEnd().DistanceTo(e1));
    const double rev = std::max(path->PointAtStart().DistanceTo(e1), path->PointAtEnd().DistanceTo(e0));
    if (rev < fwd) path->Reverse();
    if (std::min(fwd, rev) > reach) {
        char buf[64];
        std::snprintf(buf, sizeof buf, "%.3g", std::min(fwd, rev));
        why = std::string("The curve's ends are ") + buf + " from the edge's ends: they must meet them.";
        return r;
    }
    r.before = edgeOffFaces(b, edge);
    auto c = std::make_unique<ON_Brep>(b);
    double off = 0;
    const bool ok = remakeEdge(*c, edge, *path, tol, reach, true, off, why);
    r.distance = off;
    if (!ok) {
        if (why == "too far") {
            char buf[96];
            std::snprintf(buf, sizeof buf, "The curve is %.3g from the face: too far (more than %.3g).", off, reach);
            why = buf;
        }
        return r;
    }
    if (!c->IsValid()) {
        why = "The face with the new edge would not be valid.";
        return r;
    }
    r.after = edgeOffFaces(*c, edge);
    r.brep = std::move(c);
    return r;
}

// ---------------------------------------------------------------- RemoveAllNakedMicroEdges

namespace {

double edgeLength(const ON_BrepEdge& e) { return arcLength(e, e.Domain().Min(), e.Domain().Max()); }

ON_3dPoint edgeMid(const ON_BrepEdge& e) { return e.PointAt(e.Domain().Mid()); }

// The edge's direction leaving vertex vi (into the edge).
ON_3dVector leaving(const ON_BrepEdge& e, int vi)
{
    const bool atStart = e.m_vi[0] == vi;
    ON_3dVector t = e.TangentAt(atStart ? e.Domain().Min() : e.Domain().Max());
    return atStart ? t : -t;
}

// The naked edge of b nearest (by its middle) to p, within `near`; -1 when none.
int nakedEdgeAt(const ON_Brep& b, const ON_3dPoint& p, double near)
{
    int best = -1;
    double d = near;
    for (int i = 0; i < b.m_E.Count(); ++i) {
        if (b.m_E[i].m_edge_index < 0 || b.m_E[i].m_ti.Count() != 1) continue;
        const double di = edgeMid(b.m_E[i]).DistanceTo(p);
        if (di <= d) d = di, best = i;
    }
    return best;
}

// Micro edges of one brep made one with a neighbour. Returns the changed brep (null: unchanged) and the middles of the
// edges that took one in.
std::unique_ptr<ON_Brep> mergeMicro(const ON_Brep& b, double length, int& removed, int& kept, std::vector<ON_3dPoint>& grown)
{
    auto c = std::make_unique<ON_Brep>(b);
    std::set<int> stuck;
    std::vector<int> into;
    for (bool again = true; again;) {
        again = false;
        for (int ei = 0; ei < c->m_E.Count() && !again; ++ei) {
            const ON_BrepEdge& e = c->m_E[ei];
            if (e.m_edge_index < 0 || e.m_ti.Count() != 1 || stuck.count(ei) || !(edgeLength(e) < length)) continue;
            // Its naked neighbours at either end, the smoothest continuation first.
            std::vector<std::pair<double, int>> next;
            for (int end = 0; end < 2; ++end) {
                const int vi = e.m_vi[end];
                if (vi < 0) continue;
                const ON_BrepVertex& v = c->m_V[vi];
                const ON_3dVector out = -leaving(e, vi);  // along e, arriving at v
                for (int k = 0; k < v.m_ei.Count(); ++k) {
                    const int ni = v.m_ei[k];
                    if (ni == ei || c->m_E[ni].m_edge_index < 0 || c->m_E[ni].m_ti.Count() != 1) continue;
                    {
                        ON_3dVector x = out, y = leaving(c->m_E[ni], vi);
                        const double cosine = x.Unitize() && y.Unitize() ? std::clamp(x * y, -1.0, 1.0) : -1.0;
                        next.emplace_back(std::acos(cosine), ni);
                    }
                }
            }
            std::sort(next.begin(), next.end());
            bool done = false;
            for (const auto& [angle, ni] : next) {
                (void)angle;
                if (ON_BrepEdge* m = c->CombineContiguousEdges(ei, ni, ON_PI)) {
                    into.erase(std::remove_if(into.begin(), into.end(), [&](int i) { return i == ei || i == ni; }), into.end());
                    into.push_back(m->m_edge_index);
                    ++removed;
                    done = again = true;
                    break;
                }
            }
            if (!done) stuck.insert(ei);
        }
    }
    for (int ei = 0; ei < c->m_E.Count(); ++ei) {
        const ON_BrepEdge& e = c->m_E[ei];
        if (e.m_edge_index >= 0 && e.m_ti.Count() == 1 && edgeLength(e) < length) ++kept;
    }
    if (into.empty()) return nullptr;
    for (int i : into) grown.push_back(edgeMid(c->m_E[i]));
    c->Compact();
    setTolerances(*c);
    return c;
}

}  // namespace

MicroEdgesResult removeNakedMicroEdges(const std::vector<const ON_Brep*>& in, double length, double tol)
{
    MicroEdgesResult r;
    const size_t n = in.size();
    r.out.resize(n);
    r.absorbedInto.assign(n, -1);
    std::vector<std::vector<ON_3dPoint>> grown(n);
    for (size_t i = 0; i < n; ++i)
        if (in[i]) r.out[i] = mergeMicro(*in[i], length, r.removed, r.kept, grown[i]);
    auto current = [&](size_t i) -> const ON_Brep* { return r.out[i] ? r.out[i].get() : in[i]; };
    const double near = std::max(tol, 1e-9);
    // The grown edges joined to a naked edge lying within `length`: in the same brep first, then another.
    for (size_t i = 0; i < n; ++i) {
        for (size_t g = 0; g < grown[i].size(); ++g) {
            if (r.absorbedInto[i] >= 0) break;
            const ON_Brep* a = current(i);
            const int ea = nakedEdgeAt(*a, grown[i][g], near);
            if (ea < 0) continue;
            bool joined = false;
            for (size_t j = 0; j < n && !joined; ++j) {
                if (!in[j] || r.absorbedInto[j] >= 0) continue;
                const ON_Brep* b = current(j);
                for (int eb = 0; eb < b->m_E.Count() && !joined; ++eb) {
                    if (b->m_E[eb].m_ti.Count() != 1 || (j == i && eb == ea)) continue;
                    const EdgeGap gap = measureEdges(a->m_E[ea], b->m_E[eb]);
                    if (gap.kind != EdgeGap::Kind::Joinable || gap.gap > length) continue;
                    std::string why;
                    std::unique_ptr<ON_Brep> made = joinEdges(*a, ea, j == i ? nullptr : b, eb, why);
                    if (!made) continue;
                    r.out[i] = std::move(made);
                    if (j != i) {
                        r.absorbedInto[j] = int(i);
                        r.out[j].reset();
                    }
                    ++r.joined;
                    joined = true;
                }
            }
        }
    }
    return r;
}

}  // namespace dn
