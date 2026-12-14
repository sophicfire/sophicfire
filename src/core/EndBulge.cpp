// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "EndBulge.h"

#include <cmath>
#include <vector>

namespace dn {

namespace {

ON_3dPoint cvAt(const ON_NurbsCurve& n, int i)
{
    ON_3dPoint p;
    n.GetCV(i, p);
    return p;
}

// A control point moved, its weight kept.
void putCv(ON_NurbsCurve& n, int i, const ON_3dPoint& p)
{
    const double w = n.Weight(i);
    n.SetCV(i, ON_4dPoint(p.x * w, p.y * w, p.z * w, w));
}

ON_3dVector secondAtStart(const ON_NurbsCurve& n)
{
    ON_3dPoint p;
    ON_3dVector d1, d2;
    n.Ev2Der(n.Domain().Min(), p, d1, d2, 1);
    return d2;
}

// At the start of each curve (a curve, or a surface's columns of control points across one of its sides): the second
// point moved by `ratio` along the first two's line; with keepCurvature the third moved so the bending at the start
// stays as it was. For that the second derivative there must become ratio^2 times what it was, give or take any amount
// of the first derivative (that part changes only how the speed changes, not the bending). One amount for all the
// columns (on a surface, each column's own direction is not the surface's: different amounts would change its bending);
// chosen to move the third points least (else a big ratio throws them far along the tangent, and the shape kinks). The
// curves are NURBS, clamped at their starts.
bool bulgeStarts(std::vector<ON_NurbsCurve*>& cs, double ratio, bool keepCurvature, bool& kept)
{
    kept = false;
    for (ON_NurbsCurve* n : cs)
        if (n->Degree() < 2 || n->CVCount() < 3) return false;
    std::vector<ON_3dVector> before;
    for (ON_NurbsCurve* n : cs) {
        before.push_back(secondAtStart(*n));
        const ON_3dPoint p0 = cvAt(*n, 0), p1 = cvAt(*n, 1);
        putCv(*n, 1, p0 + ratio * (p1 - p0));
    }
    // The third point may move only when it is not the far end, nor what fixes the far end's tangent.
    if (!keepCurvature) return true;
    for (ON_NurbsCurve* n : cs)
        if (n->CVCount() < 4) return true;
    // Each: the move wanted without the free part (e), the first derivative (t), and how the second derivative follows
    // the third point (a number times its move: the weights stay).
    std::vector<ON_3dVector> e, t;
    std::vector<double> a;
    double num = 0, den = 0;
    for (size_t k = 0; k < cs.size(); ++k) {
        ON_NurbsCurve& n = *cs[k];
        const ON_3dVector now = secondAtStart(n);
        const ON_3dPoint p2 = cvAt(n, 2);
        putCv(n, 2, p2 + ON_3dVector(1, 0, 0));
        const double ak = (secondAtStart(n) - now).x;
        putCv(n, 2, p2);
        if (!(std::abs(ak) > 1e-14)) return true;
        ON_3dPoint q;
        ON_3dVector d1, d2;
        n.Ev2Der(n.Domain().Min(), q, d1, d2, 1);
        e.push_back(ratio * ratio * before[k] - now), t.push_back(d1), a.push_back(ak);
        num += (e.back() * d1) / (ak * ak), den += (d1 * d1) / (ak * ak);
    }
    const double lambda = den > 0 ? -num / den : 0;
    for (size_t k = 0; k < cs.size(); ++k) putCv(*cs[k], 2, cvAt(*cs[k], 2) + (e[k] + lambda * t[k]) / a[k]);
    kept = true;
    return true;
}

// A curve's NURBS form, clamped at both ends; empty when it has no ends.
bool nurbsWithEnds(const ON_Curve& c, ON_NurbsCurve& n, std::string& why)
{
    if (!c.GetNurbForm(n)) {
        why = "That curve could not be read.";
        return false;
    }
    if (n.IsPeriodic()) {
        why = "A closed smooth curve has no end to adjust.";
        return false;
    }
    n.ClampEnd(2);
    if (n.Degree() < 2) {
        why = "A degree 1 curve has no bulge to adjust.";
        return false;
    }
    if (n.CVCount() < 3) {
        why = "That curve has too few control points to adjust its bulge.";
        return false;
    }
    return true;
}

// The surface's side an edge runs along: its face, and the side (W, S, E, N as ON_Surface::ISO), or -1.
struct Side {
    int face = -1;
    ON_Surface::ISO iso = ON_Surface::not_iso;
};
Side sideOf(const ON_Brep& b, int edge)
{
    Side s;
    if (edge < 0 || edge >= b.m_E.Count()) return s;
    for (int i = 0; i < b.m_E[edge].m_ti.Count(); ++i) {
        const ON_BrepTrim& t = b.m_T[b.m_E[edge].m_ti[i]];
        if (t.m_iso == ON_Surface::W_iso || t.m_iso == ON_Surface::E_iso || t.m_iso == ON_Surface::S_iso || t.m_iso == ON_Surface::N_iso) {
            s.face = t.FaceIndexOf();
            s.iso = t.m_iso;
            return s;
        }
    }
    return s;
}

// The rows of a surface's control points across a side, as curves starting at that side, one per point along it.
// dirAcross: the parameter that runs away from the side; fromMax: the side is at its end.
struct Rows {
    int across = 0;
    bool fromMax = false;
};
Rows rowsOf(ON_Surface::ISO iso)
{
    Rows r;
    r.across = (iso == ON_Surface::W_iso || iso == ON_Surface::E_iso) ? 0 : 1;
    r.fromMax = iso == ON_Surface::E_iso || iso == ON_Surface::N_iso;
    return r;
}

ON_NurbsCurve columnOf(const ON_NurbsSurface& s, const Rows& r, int k)
{
    const int dir = r.across, n = s.CVCount(dir);
    ON_NurbsCurve c(3, s.IsRational(), s.Order(dir), n);
    for (int i = 0; i < s.KnotCount(dir); ++i) c.m_knot[i] = s.m_knot[dir][i];
    for (int i = 0; i < n; ++i) {
        ON_4dPoint cv;
        s.GetCV(dir == 0 ? i : k, dir == 0 ? k : i, cv);
        c.SetCV(i, cv);
    }
    if (r.fromMax) c.Reverse();
    return c;
}

void putColumn(ON_NurbsSurface& s, const Rows& r, int k, ON_NurbsCurve c)
{
    if (r.fromMax) c.Reverse();
    const int dir = r.across;
    for (int i = 0; i < s.CVCount(dir); ++i) {
        ON_4dPoint cv;
        c.GetCV(i, cv);
        s.SetCV(dir == 0 ? i : k, dir == 0 ? k : i, cv);
    }
}

bool surfaceFor(const ON_Brep& b, int edge, Side& side, ON_NurbsSurface& ns, std::string& why)
{
    side = sideOf(b, edge);
    if (side.face < 0) {
        why = "That edge is a trim, not the surface's own edge: EndBulge changes the surface along its own edges.";
        return false;
    }
    if (!b.FaceIsSurface(side.face)) {
        why = "That face is trimmed: EndBulge changes a face that is its whole surface.";
        return false;
    }
    const ON_Surface* s = b.m_F[side.face].SurfaceOf();
    if (!s || s->GetNurbForm(ns) != 1) {
        why = "That surface could not be adjusted (its NURBS form has other parameters).";
        return false;
    }
    const Rows r = rowsOf(side.iso);
    ns.ClampEnd(r.across, 2);
    if (ns.Degree(r.across) < 2) {
        why = "The surface is degree 1 across that edge: it has no bulge to adjust.";
        return false;
    }
    if (ns.CVCount(r.across) < 3) {
        why = "The surface has too few control points across that edge to adjust its bulge.";
        return false;
    }
    return true;
}

}  // namespace

BulgeResult bulgeCurveEnd(const ON_Curve& c, bool atEnd, double ratio, bool keepCurvature)
{
    BulgeResult r;
    if (!(ratio > 0)) {
        r.why = "The bulge point must stay on the curve's side of the end.";
        return r;
    }
    auto n = std::make_unique<ON_NurbsCurve>();
    if (!nurbsWithEnds(c, *n, r.why)) return r;
    if (atEnd) n->Reverse();
    std::vector<ON_NurbsCurve*> one{n.get()};
    bulgeStarts(one, ratio, keepCurvature, r.curvatureKept);
    if (atEnd) n->Reverse();
    n->SetDomain(c.Domain()[0], c.Domain()[1]);
    r.geometry = std::move(n);
    return r;
}

BulgeResult bulgeSurfaceEdge(const ON_Brep& b, int edge, double ratio, bool keepCurvature)
{
    BulgeResult r;
    if (!(ratio > 0)) {
        r.why = "The bulge point must stay on the surface's side of the edge.";
        return r;
    }
    Side side;
    ON_NurbsSurface ns;
    if (!surfaceFor(b, edge, side, ns, r.why)) return r;
    const Rows rows = rowsOf(side.iso);
    const int along = 1 - rows.across;
    std::vector<ON_NurbsCurve> cols;
    for (int k = 0; k < ns.CVCount(along); ++k) cols.push_back(columnOf(ns, rows, k));
    std::vector<ON_NurbsCurve*> ptrs;
    for (auto& c : cols) ptrs.push_back(&c);
    bulgeStarts(ptrs, ratio, keepCurvature, r.curvatureKept);
    for (int k = 0; k < ns.CVCount(along); ++k) putColumn(ns, rows, k, cols[size_t(k)]);
    // The other edges of the face follow the surface; one joined to another face would be pulled away from it.
    const ON_BrepFace& f = b.m_F[side.face];
    for (int li = 0; li < f.LoopCount(); ++li)
        for (int ti = 0; ti < f.Loop(li)->TrimCount(); ++ti) {
            const ON_BrepTrim* t = f.Loop(li)->Trim(ti);
            if (!t || t->m_ei < 0 || t->m_ei == edge) continue;
            const ON_BrepEdge& e = b.m_E[t->m_ei];
            bool otherFace = false;
            for (int k = 0; k < e.m_ti.Count(); ++k) otherFace = otherFace || b.m_T[e.m_ti[k]].FaceIndexOf() != side.face;
            if (otherFace && t->m_iso != (side.iso == ON_Surface::W_iso   ? ON_Surface::E_iso
                                                                   : side.iso == ON_Surface::E_iso ? ON_Surface::W_iso
                                                                   : side.iso == ON_Surface::S_iso ? ON_Surface::N_iso
                                                                                                   : ON_Surface::S_iso)) {
                r.why = "The edges beside it are joined to other faces: changing it would pull them apart.";
                return r;
            }
        }
    auto out = std::make_unique<ON_Brep>(b);
    // The face's surface replaced (the same parameters), each of its edges' curves made again from it.
    const int si = out->m_F[side.face].m_si;
    delete out->m_S[si];
    out->m_S[si] = new ON_NurbsSurface(ns);
    for (int fi = 0; fi < out->m_F.Count(); ++fi)
        if (out->m_F[fi].m_si == si) out->m_F[fi].SetProxySurface(out->m_S[si]);
    const ON_Surface* s = out->m_S[si];
    for (int li = 0; li < f.LoopCount(); ++li)
        for (int ti = 0; ti < f.Loop(li)->TrimCount(); ++ti) {
            const ON_BrepTrim& t = out->m_T[f.Loop(li)->Trim(ti)->m_trim_index];
            if (t.m_ei < 0 || t.m_ei == edge) continue;
            ON_BrepEdge& e = out->m_E[t.m_ei];
            const ON_2dPoint a = t.PointAtStart();
            std::unique_ptr<ON_Curve> iso;
            if (t.m_iso == ON_Surface::W_iso || t.m_iso == ON_Surface::E_iso) iso.reset(s->IsoCurve(1, a.x));
            else if (t.m_iso == ON_Surface::S_iso || t.m_iso == ON_Surface::N_iso) iso.reset(s->IsoCurve(0, a.y));
            if (!iso) continue;
            const ON_Curve* old = e.EdgeCurveOf();
            if (!old) continue;
            if (iso->PointAtStart().DistanceTo(old->PointAtStart()) > iso->PointAtEnd().DistanceTo(old->PointAtStart())) iso->Reverse();
            iso->SetDomain(old->Domain()[0], old->Domain()[1]);
            const int ci = e.m_c3i;
            delete out->m_C3[ci];
            out->m_C3[ci] = iso.release();
            e.SetProxyCurve(out->m_C3[ci], e.ProxyCurveDomain());
        }
    out->DestroyMesh(ON::any_mesh);
    if (!out->IsValid()) {
        r.why = "The adjusted surface did not make a valid object.";
        return r;
    }
    r.geometry = std::move(out);
    return r;
}

bool bulgeHandle(const ON_Curve& c, bool atEnd, ON_3dPoint& end, ON_3dPoint& second, std::string& why)
{
    ON_NurbsCurve n;
    if (!nurbsWithEnds(c, n, why)) return false;
    if (atEnd) n.Reverse();
    end = cvAt(n, 0), second = cvAt(n, 1);
    return true;
}

bool bulgeHandle(const ON_Brep& b, int edge, ON_3dPoint& end, ON_3dPoint& second, std::string& why)
{
    Side side;
    ON_NurbsSurface ns;
    if (!surfaceFor(b, edge, side, ns, why)) return false;
    const Rows rows = rowsOf(side.iso);
    const ON_NurbsCurve col = columnOf(ns, rows, ns.CVCount(1 - rows.across) / 2);
    end = cvAt(col, 0), second = cvAt(col, 1);
    return true;
}

}  // namespace dn
