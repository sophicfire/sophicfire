// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "FaceEdit.h"

#include <algorithm>
#include <cmath>
#include <deque>
#include <set>

#include "core/Cutting.h"
#include "core/MergeFaces.h"
#include "core/SurfaceIntersect.h"
#include "core/SurfaceTools.h"

namespace dn {

namespace {

bool frontPlane(const ON_BrepFace& f, double tol, ON_Plane& pl)
{
    if (!f.SurfaceOf() || !f.SurfaceOf()->IsPlanar(&pl, tol)) return false;
    if (f.m_bRev) pl.Flip();
    return true;
}

// The brep's faces in groups that touch across joined edges (an edge with two trims).
std::vector<std::vector<int>> pieces(const ON_Brep& b)
{
    const int nf = b.m_F.Count();
    std::vector<int> group(size_t(nf), -1);
    std::vector<std::vector<int>> out;
    for (int s = 0; s < nf; ++s) {
        if (group[size_t(s)] >= 0) continue;
        out.emplace_back();
        std::deque<int> todo{s};
        group[size_t(s)] = int(out.size()) - 1;
        while (!todo.empty()) {
            const int f = todo.front();
            todo.pop_front();
            out.back().push_back(f);
            for (int li = 0; li < b.m_F[f].LoopCount(); ++li)
                for (int ti = 0; ti < b.m_F[f].Loop(li)->TrimCount(); ++ti) {
                    const ON_BrepEdge* e = b.m_F[f].Loop(li)->Trim(ti)->Edge();
                    if (!e) continue;
                    for (int k = 0; k < e->TrimCount(); ++k) {
                        const int g = e->Trim(k)->FaceIndexOf();
                        if (g >= 0 && group[size_t(g)] < 0) {
                            group[size_t(g)] = group[size_t(s)];
                            todo.push_back(g);
                        }
                    }
                }
        }
    }
    return out;
}

// Only these faces of b (the rest deleted, with what only they used).
std::unique_ptr<ON_Brep> onlyFaces(const ON_Brep& b, const std::vector<int>& keep)
{
    auto r = std::make_unique<ON_Brep>(b);
    const std::set<int> k(keep.begin(), keep.end());
    for (int i = r->m_F.Count() - 1; i >= 0; --i)
        if (!k.count(i)) r->DeleteFace(r->m_F[i], true);
    r->Compact();
    r->SetTrimTypeFlags(false)  /* recomputed: trims that lost their mate are boundary now */;
    return r;
}

}  // namespace

FaceEditResult deleteFaces(const ON_Brep& b, const std::vector<int>& faces)
{
    FaceEditResult r;
    std::set<int> gone;
    for (int f : faces)
        if (f >= 0 && f < b.m_F.Count()) gone.insert(f);
    if (gone.empty()) {
        r.why = "No faces picked.";
        return r;
    }
    if (int(gone.size()) >= b.m_F.Count()) {
        r.why = "That would delete every face; use Delete to remove the whole object.";
        return r;
    }
    std::vector<int> keep;
    for (int i = 0; i < b.m_F.Count(); ++i)
        if (!gone.count(i)) keep.push_back(i);
    auto out = onlyFaces(b, keep);
    if (!out->IsValid()) {
        r.why = "The faces could not be deleted.";
        return r;
    }
    r.breps.push_back(std::move(out));
    return r;
}

FaceEditResult unjoinEdges(const ON_Brep& b, const std::vector<int>& edges, double tol)
{
    FaceEditResult r;
    auto w = std::make_unique<ON_Brep>(b);
    int done = 0;
    for (int ei : std::set<int>(edges.begin(), edges.end())) {
        if (ei < 0 || ei >= w->m_E.Count()) continue;
        // Every trim after the first gets an edge of its own (same curve, same end points).
        while (w->m_E[ei].m_ti.Count() > 1) {
            const int ti = w->m_E[ei].m_ti[w->m_E[ei].m_ti.Count() - 1];
            const ON_BrepEdge& e = w->m_E[ei];
            const int c3 = w->AddEdgeCurve(e.EdgeCurveOf()->DuplicateCurve());
            const int v0 = e.m_vi[0], v1 = e.m_vi[1];
            const double etol = e.m_tolerance;
            const ON_Interval dom = e.ProxyCurveDomain();
            ON_BrepEdge& ne = w->NewEdge(w->m_V[v0], w->m_V[v1], c3);
            ne.SetProxyCurveDomain(dom);
            ne.m_tolerance = etol;
            ON_BrepEdge& old = w->m_E[ei];
            old.m_ti.Remove(old.m_ti.Count() - 1);
            ne.m_ti.Append(ti);
            w->m_T[ti].m_ei = ne.m_edge_index;
            ++done;
        }
    }
    if (!done) {
        r.why = "Those edges are not joined to anything.";
        return r;
    }
    w->SetTrimTypeFlags(false)  /* recomputed: trims that lost their mate are boundary now */;
    if (!w->IsValid()) {
        r.why = "The edges could not be unjoined.";
        return r;
    }
    const auto groups = pieces(*w);
    if (groups.size() == 1) {
        r.breps.push_back(std::move(w));
        return r;
    }
    for (const auto& g : groups) r.breps.push_back(onlyFaces(*w, g));
    (void)tol;
    return r;
}

FaceEditResult mergeTwoFaces(const ON_Brep& b, int faceA, int faceB, double tol)
{
    FaceEditResult r;
    if (faceA == faceB || faceA < 0 || faceB < 0 || faceA >= b.m_F.Count() || faceB >= b.m_F.Count()) {
        r.why = "Pick two different faces.";
        return r;
    }
    ON_Plane pa, pb;
    if (!frontPlane(b.m_F[faceA], tol, pa) || !frontPlane(b.m_F[faceB], tol, pb) || pa.zaxis * pb.zaxis < 1 - 1e-9 ||
        std::abs(pa.DistanceTo(pb.origin)) > tol) {
        r.why = "The two faces do not lie in one plane.";
        return r;
    }
    bool touch = false;
    for (int ei = 0; ei < b.m_E.Count() && !touch; ++ei) {
        const ON_BrepEdge& e = b.m_E[ei];
        if (e.TrimCount() != 2) continue;
        const int f = e.Trim(0)->FaceIndexOf(), g = e.Trim(1)->FaceIndexOf();
        touch = (f == faceA && g == faceB) || (f == faceB && g == faceA);
    }
    if (!touch) {
        r.why = "The two faces are not next to each other.";
        return r;
    }
    MergeFacesResult m = mergeCoplanarFaces(b, tol, faceA, faceB);
    if (!m.brep) {
        r.why = "The faces could not be merged.";
        return r;
    }
    r.breps.push_back(std::move(m.brep));
    return r;
}

FaceEditResult splitPlanarFace(const ON_Brep& b, int face, const ON_3dPoint& p0, const ON_3dPoint& p1, double tol)
{
    FaceEditResult r;
    if (face < 0 || face >= b.m_F.Count()) {
        r.why = "Click a face.";
        return r;
    }
    ON_Plane pl;
    if (!frontPlane(b.m_F[face], tol, pl)) {
        r.why = "Only planar faces can be split this way this time (Split cuts curved ones).";
        return r;
    }
    const ON_3dPoint a = pl.ClosestPointTo(p0), c = pl.ClosestPointTo(p1);
    ON_3dVector d = c - a;
    if (!(d.Length() > tol) || !d.Unitize()) {
        r.why = "The two points must be apart (seen square to the face).";
        return r;
    }
    // A thin blade standing on the line, carried well past the face, cutting only this face.
    const ON_BoundingBox fb = b.m_F[face].BoundingBox();
    const double reach = fb.Diagonal().Length() + a.DistanceTo(fb.Center()) + 1;
    const double h = 0.01 * fb.Diagonal().Length() + 10 * tol;
    ON_LineCurve line(a - reach * d - h * pl.zaxis, a + reach * d - h * pl.zaxis);
    std::string why;
    auto blade = extrudeCurve(line, 2 * h * pl.zaxis, false, tol, why);
    if (!blade) {
        r.why = "The cut could not be made.";
        return r;
    }
    BrepCuts all = cutsBetween(b, *blade, tol);
    std::vector<FaceCut> mine;
    for (auto& fc : all.cuts)
        if (fc.faceA == face && fc.curve && fc.uvA) mine.push_back(std::move(fc));
    if (mine.empty()) {
        r.why = "The line does not cross the face.";
        return r;
    }
    BrepPieces bp = splitAlong(b, mine, tol);
    if (!bp.whole || bp.whole->m_F.Count() <= b.m_F.Count()) {
        r.why = bp.warning.empty() ? "The line does not cross the face." : bp.warning;
        return r;
    }
    if (b.IsSolid() && !bp.whole->IsSolid()) {
        r.why = "The face could not be split cleanly.";
        return r;
    }
    r.breps.push_back(std::move(bp.whole));
    return r;
}

}  // namespace dn
