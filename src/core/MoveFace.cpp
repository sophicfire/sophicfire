// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "MoveFace.h"

#include <algorithm>
#include <mutex>

#include <algorithm>
#include <cmath>
#include <set>

#include "core/Boolean.h"
#include "core/CurveMath.h"
#include "core/CurveTools.h"
#include "core/ExtrudeSrf.h"
#include "core/ShellCurved.h"
#include "core/MergeFaces.h"
#include "core/Offset.h"
#include "core/SurfaceTools.h"
namespace dn {

namespace {

// A polygon's area times its normal (Newell's way): which way it winds, and how big it is.
ON_3dVector areaNormal(const std::vector<ON_3dPoint>& p)
{
    ON_3dVector n(0, 0, 0);
    for (size_t i = 0, j = p.size() - 1; i < p.size(); j = i++) n += ON_CrossProduct(p[j] - ON_3dPoint::Origin, p[i] - ON_3dPoint::Origin);
    return 0.5 * n;
}

// What MoveFace and Shell need of a planar solid: each face's plane (normal out), the three faces at each corner.
struct PlanarSolid {
    std::vector<ON_Plane> planes;
    std::vector<std::vector<int>> at;
};

bool analyse(const ON_Brep& b, double tol, PlanarSolid& s, std::string& why)
{
    if (!b.IsSolid()) {
        why = "This works on closed solids.";
        return false;
    }
    const int nf = b.m_F.Count();
    s.planes.assign(size_t(nf), ON_Plane());
    for (int i = 0; i < nf; ++i) {
        const ON_BrepFace& f = b.m_F[i];
        ON_Plane pl;
        if (!f.SurfaceOf() || !f.SurfaceOf()->IsPlanar(&pl, tol)) {
            why = "This time it works on solids bounded by planes only (no curved faces).";
            return false;
        }
        if (f.m_bRev) pl.Flip();
        s.planes[size_t(i)] = pl;
    }
    for (int i = 0; i < b.m_E.Count(); ++i)
        if (b.m_E[i].m_edge_index >= 0 && !b.m_E[i].IsLinear(tol)) {
            why = "This time it works on solids with straight edges only.";
            return false;
        }
    const int nv = b.m_V.Count();
    s.at.assign(size_t(nv), {});
    for (int v = 0; v < nv; ++v) {
        std::set<int> fs;
        for (int k = 0; k < b.m_V[v].m_ei.Count(); ++k) {
            const ON_BrepEdge& e = b.m_E[b.m_V[v].m_ei[k]];
            for (int t = 0; t < e.TrimCount(); ++t)
                if (const ON_BrepTrim* tr = e.Trim(t)) fs.insert(tr->FaceIndexOf());
        }
        if (fs.size() != 3) {
            why = "This time it works where three faces meet at every corner (here " + std::to_string(fs.size()) + " meet at one).";
            return false;
        }
        s.at[size_t(v)].assign(fs.begin(), fs.end());
    }
    return true;
}

// The corners where their three planes (one per face) meet; false when three no longer meet in a point.
// A corner where two of its faces lie in one plane (the two parts of a split face, moved together) and the third
// stands across them: on the line between the two parts, carried with them, where it meets the third face.
bool onSeamEnd(const ON_Brep& b, int v, const std::vector<int>& f, const std::vector<ON_Plane>& planes,
               const std::vector<ON_Plane>& moved, double tol, ON_3dPoint& out)
{
    for (int i = 0; i < 3; ++i) {
        const int a = f[size_t(i)], c = f[size_t((i + 1) % 3)], other = f[size_t((i + 2) % 3)];
        const ON_Plane &pa = moved[size_t(a)], &pc = moved[size_t(c)];
        // a and c in one plane, still (both moved alike, or neither).
        if (planes[size_t(a)].zaxis * planes[size_t(c)].zaxis < 1 - 1e-9) continue;
        if (std::abs(pa.DistanceTo(pc.origin)) > tol) continue;
        // The seam edge between a and c at this corner: its direction.
        const ON_BrepVertex& vx = b.m_V[v];
        for (int k = 0; k < vx.m_ei.Count(); ++k) {
            const ON_BrepEdge& e = b.m_E[vx.m_ei[k]];
            bool onA = false, onC = false;
            for (int t = 0; t < e.TrimCount(); ++t) {
                onA = onA || e.Trim(t)->FaceIndexOf() == a;
                onC = onC || e.Trim(t)->FaceIndexOf() == c;
            }
            if (!onA || !onC) continue;
            const ON_3dPoint here = vx.point, there = b.m_V[e.m_vi[0] == v ? e.m_vi[1] : e.m_vi[0]].point;
            // The seam carried onto the moved plane, then met by the third face.
            const ON_3dPoint start = here - pa.DistanceTo(here) * pa.zaxis;
            const ON_Line seam(start, start + (there - here));
            double t = 0;
            if (!ON_Intersect(seam, moved[size_t(other)], &t)) return false;
            out = seam.PointAt(t);
            return true;
        }
    }
    return false;
}

bool corners(const PlanarSolid& s, const std::vector<ON_Plane>& planes, std::vector<ON_3dPoint>& pos)
{
    pos.assign(s.at.size(), ON_3dPoint::UnsetPoint);
    for (size_t v = 0; v < s.at.size(); ++v) {
        const auto& f = s.at[v];
        if (!ON_Intersect(planes[size_t(f[0])], planes[size_t(f[1])], planes[size_t(f[2])], pos[v])) return false;
    }
    return true;
}

// No edge shrunk to nothing or turned round between the corners `from` and `to`.
bool edgesKept(const ON_Brep& b, const std::vector<ON_3dPoint>& from, const std::vector<ON_3dPoint>& to, double tol)
{
    for (int i = 0; i < b.m_E.Count(); ++i) {
        const ON_BrepEdge& e = b.m_E[i];
        if (e.m_edge_index < 0) continue;
        const ON_3dVector before = from[size_t(e.m_vi[1])] - from[size_t(e.m_vi[0])];
        const ON_3dVector after = to[size_t(e.m_vi[1])] - to[size_t(e.m_vi[0])];
        if (after.Length() <= tol || before * after <= 0) return false;
    }
    return true;
}

// A face's loops at the corners `pos`, as closed polylines (outer first).
std::vector<std::unique_ptr<ON_Curve>> loopsAt(const ON_Brep& b, int face, const std::vector<ON_3dPoint>& pos)
{
    std::vector<std::unique_ptr<ON_Curve>> out;
    const ON_BrepFace& f = b.m_F[face];
    for (int li = 0; li < f.LoopCount(); ++li) {
        const ON_BrepLoop* loop = f.Loop(li);
        ON_Polyline pl;
        for (int ti = 0; ti < loop->TrimCount(); ++ti)
            if (loop->Trim(ti)->m_vi[0] >= 0) pl.Append(pos[size_t(loop->Trim(ti)->m_vi[0])]);
        if (pl.Count() < 3) continue;
        pl.Append(pl[0]);
        out.push_back(std::make_unique<ON_PolylineCurve>(pl));
    }
    return out;
}

// A face's loops (at `pos`) still winding the way they did (at `from`), with some area.
bool loopsKept(const ON_Brep& b, int face, const std::vector<ON_3dPoint>& from, const std::vector<ON_3dPoint>& pos, double tol)
{
    const ON_BrepFace& f = b.m_F[face];
    for (int li = 0; li < f.LoopCount(); ++li) {
        const ON_BrepLoop* loop = f.Loop(li);
        std::vector<ON_3dPoint> a, c;
        for (int ti = 0; ti < loop->TrimCount(); ++ti)
            if (loop->Trim(ti)->m_vi[0] >= 0) {
                a.push_back(from[size_t(loop->Trim(ti)->m_vi[0])]);
                c.push_back(pos[size_t(loop->Trim(ti)->m_vi[0])]);
            }
        if (c.size() < 3) continue;
        const ON_3dVector a0 = areaNormal(a), a1 = areaNormal(c);
        if (a1.Length() <= tol * tol || a0 * a1 <= 0) return false;
    }
    return true;
}

// Planar faces from loops (outer and holes), facing `up`; null unless exactly one comes out.
std::unique_ptr<ON_Brep> planarFace(std::vector<std::unique_ptr<ON_Curve>> loops, const ON_3dVector& up, double tol)
{
    std::vector<const ON_Curve*> raw;
    for (const auto& c : loops) raw.push_back(c.get());
    PlanarSurfaces ps = planarSurfaces(raw, up, tol);
    if (ps.breps.size() != 1) return nullptr;
    return std::move(ps.breps[0]);
}

}  // namespace

namespace {
std::mutex& offsetLock()
{
    static std::mutex m;
    return m;
}
FaceOffsetting& offsetter()
{
    static FaceOffsetting f;
    return f;
}
}  // namespace

void setFaceOffsetting(FaceOffsetting f)
{
    std::lock_guard<std::mutex> g(offsetLock());
    offsetter() = std::move(f);
}

bool faceOffsettingAvailable()
{
    std::lock_guard<std::mutex> g(offsetLock());
    return bool(offsetter());
}

ON_3dVector outwardNormal(const ON_Brep& b, int face)
{
    if (face < 0 || face >= b.m_F.Count()) return ON_3dVector::ZAxis;
    const ON_BrepFace& f = b.m_F[face];
    ON_Plane pl;
    if (f.SurfaceOf() && f.SurfaceOf()->IsPlanar(&pl, 1e-6)) {
        if (f.m_bRev) pl.Flip();
        return pl.zaxis;
    }
    // The middle of the face's outer loop in its (u, v), pulled onto the face.
    ON_2dPoint mid(0, 0);
    int n = 0;
    if (const ON_BrepLoop* lp = f.OuterLoop())
        for (int t = 0; t < lp->TrimCount(); ++t)
            if (const ON_BrepTrim* tr = lp->Trim(t))
                for (int k = 0; k < 8; ++k) mid += ON_2dVector(tr->PointAt(tr->Domain().ParameterAt(k / 8.0))), ++n;
    double u = f.Domain(0).Mid(), v = f.Domain(1).Mid();
    if (n) u = mid.x / n, v = mid.y / n;
    ON_3dVector nrm = f.NormalAt(u, v);  // the surface's: the face's reversal applied below
    if (f.m_bRev) nrm = -nrm;
    if (!nrm.Unitize()) return ON_3dVector::ZAxis;
    return nrm;
}

MoveFacesResult moveFaces(const ON_Brep& b, const std::vector<int>& faces, const ON_3dVector& move, bool alongNormal, double tol)
{
    MoveFacesResult r;
    if (!b.IsSolid()) {
        r.why = "MoveFace works on closed solids.";
        return r;
    }
    // Batch 19: a solid the planar way cannot take goes to the face offsetting (along the normal only).
    auto otherwise = [&](const std::string& why) {
        MoveFacesResult o;
        if (!alongNormal) {
            o.why = why + " Use Direction=Normal for it.";
            return o;
        }
        FaceOffsetting f;
        {
            std::lock_guard<std::mutex> g(offsetLock());
            f = offsetter();
        }
        if (!f) {
            o.why = why + " (Moving curved faces needs Sophicfire built with OCCT.)";
            return o;
        }
        std::vector<int> fs;
        std::vector<double> ds;
        const ON_BoundingBox box = b.BoundingBox();
        ON_3dPoint corners[8];
        box.GetCorners(corners);
        for (int fi : faces)
            if (fi >= 0 && fi < b.m_F.Count() && std::find(fs.begin(), fs.end(), fi) == fs.end()) {
                const ON_3dVector n = outwardNormal(b, fi);
                const double d = move * n;
                // Inwards by the solid's whole depth along the normal or more: the face would pass through the far side.
                double lo = 1e300, hi = -1e300;
                for (const ON_3dPoint& c : corners) lo = std::min(lo, c * n), hi = std::max(hi, c * n);
                if (d < 0 && -d >= hi - lo - tol) {
                    o.why = "Moving that far would make the solid vanish or turn inside out.";
                    return o;
                }
                fs.push_back(fi);
                ds.push_back(d);
            }
        if (fs.empty()) {
            o.why = "No faces to move.";
            return o;
        }
        o = f(b, fs, ds, tol);
        if (!o.brep && o.why.empty()) o.why = "The faces could not be moved.";
        return o;
    };
    const int nf = b.m_F.Count();
    // Each face's plane, its normal pointing out of the solid.
    std::vector<ON_Plane> planes{size_t(nf)};
    for (int i = 0; i < nf; ++i) {
        const ON_BrepFace& f = b.m_F[i];
        ON_Plane pl;
        if (!f.SurfaceOf() || !f.SurfaceOf()->IsPlanar(&pl, tol)) {
            return otherwise("The planar way works on solids bounded by planes only.");
        }
        if (f.m_bRev) pl.Flip();
        planes[size_t(i)] = pl;
    }
    for (int i = 0; i < b.m_E.Count(); ++i)
        if (b.m_E[i].m_edge_index >= 0 && !b.m_E[i].IsLinear(tol)) {
            return otherwise("The planar way works on solids with straight edges only.");
        }
    // The faces meeting at each corner: exactly three.
    const int nv = b.m_V.Count();
    std::vector<std::vector<int>> at{size_t(nv)};
    for (int v = 0; v < nv; ++v) {
        std::set<int> fs;
        for (int k = 0; k < b.m_V[v].m_ei.Count(); ++k) {
            const ON_BrepEdge& e = b.m_E[b.m_V[v].m_ei[k]];
            for (int t = 0; t < e.TrimCount(); ++t)
                if (const ON_BrepTrim* tr = e.Trim(t)) fs.insert(tr->FaceIndexOf());
        }
        if (fs.size() != 3) {
            return otherwise("The planar way works where three faces meet at every corner (here " + std::to_string(fs.size()) + " meet at one).");
        }
        at[size_t(v)].assign(fs.begin(), fs.end());
    }
    // The moved faces' planes.
    std::vector<ON_Plane> moved = planes;
    for (int fi : faces) {
        if (fi < 0 || fi >= nf) continue;
        ON_Plane& p = moved[size_t(fi)];
        const ON_3dVector d = alongNormal ? p.zaxis * (move * p.zaxis) : move;
        p.SetOrigin(p.origin + d);
    }
    std::vector<ON_3dPoint> pos{size_t(nv)};
    if (alongNormal) {
        // Each corner where its three planes now meet (the faces next to the moved ones keep their directions).
        for (int v = 0; v < nv; ++v) {
            const auto& f = at[size_t(v)];
            ON_3dPoint p;
            if (!ON_Intersect(moved[size_t(f[0])], moved[size_t(f[1])], moved[size_t(f[2])], p) &&
                !onSeamEnd(b, v, f, planes, moved, tol, p)) {
                r.why = "Three faces at a corner no longer meet in a point.";
                return r;
            }
            pos[size_t(v)] = p;
        }
    } else {
        // Free: the moved faces' corners go with them; the faces next to them lean to follow (and must stay flat).
        const std::set<int> chosen(faces.begin(), faces.end());
        for (int v = 0; v < nv; ++v) {
            bool goes = false;
            for (int f : at[size_t(v)]) goes = goes || chosen.count(f);
            pos[size_t(v)] = b.m_V[v].point + (goes ? move : ON_3dVector::ZeroVector);
        }
    }
    // No edge may shrink to nothing or turn round.
    for (int i = 0; i < b.m_E.Count(); ++i) {
        const ON_BrepEdge& e = b.m_E[i];
        if (e.m_edge_index < 0) continue;
        const ON_3dVector before = b.m_V[e.m_vi[1]].point - b.m_V[e.m_vi[0]].point;
        const ON_3dVector after = pos[size_t(e.m_vi[1])] - pos[size_t(e.m_vi[0])];
        if (after.Length() <= tol || before * after <= 0) {
            r.why = "Moved too far: a face would vanish or turn over.";
            return r;
        }
    }
    // Each face again, from its loops at the new corners: a planar face each, joined into the solid.
    std::vector<std::unique_ptr<ON_Brep>> pieces;
    for (int fi = 0; fi < nf; ++fi) {
        const ON_BrepFace& f = b.m_F[fi];
        std::vector<std::unique_ptr<ON_Curve>> loops;
        for (int li = 0; li < f.LoopCount(); ++li) {
            const ON_BrepLoop* loop = f.Loop(li);
            std::vector<ON_3dPoint> oldP, newP;
            for (int ti = 0; ti < loop->TrimCount(); ++ti) {
                const ON_BrepTrim* t = loop->Trim(ti);
                if (!t || t->m_vi[0] < 0) continue;
                oldP.push_back(b.m_V[t->m_vi[0]].point);
                newP.push_back(pos[size_t(t->m_vi[0])]);
            }
            if (newP.size() < 3) continue;
            // The loop must still wind the same way and keep some area.
            const ON_3dVector a0 = areaNormal(oldP), a1 = areaNormal(newP);
            if (a1.Length() <= tol * tol || a0 * a1 <= 0) {
                r.why = "Moved too far: a face would vanish or turn over.";
                return r;
            }
            // Still flat (a free move can bend the faces next to the moved ones).
            ON_3dVector nrm = a1;
            nrm.Unitize();
            for (const ON_3dPoint& p : newP)
                if (std::abs((p - newP[0]) * nrm) > tol) {
                    r.why = "That move would bend a face next to the one moved (try Direction=Normal).";
                    return r;
                }
            ON_Polyline pl;
            for (const ON_3dPoint& p : newP) pl.Append(p);
            pl.Append(newP.front());
            loops.push_back(std::make_unique<ON_PolylineCurve>(pl));
        }
        std::vector<const ON_Curve*> raw;
        for (const auto& c : loops) raw.push_back(c.get());
        // Facing out as the face did (a free move leans faces, but never turns them over: checked above).
        ON_3dVector up = areaNormal([&] {
            std::vector<ON_3dPoint> v;
            const ON_BrepLoop* outer = f.OuterLoop();
            for (int ti = 0; outer && ti < outer->TrimCount(); ++ti)
                if (outer->Trim(ti)->m_vi[0] >= 0) v.push_back(pos[size_t(outer->Trim(ti)->m_vi[0])]);
            return v;
        }());
        if (up * planes[size_t(fi)].zaxis < 0) up = -up;
        if (!up.Unitize()) up = moved[size_t(fi)].zaxis;
        PlanarSurfaces ps = planarSurfaces(raw, up, tol);
        if (ps.breps.size() != 1) {
            r.why = "A face could not be made again at its new place.";
            return r;
        }
        pieces.push_back(std::move(ps.breps[0]));
    }
    std::vector<const ON_Brep*> raw;
    for (const auto& p : pieces) raw.push_back(p.get());
    JoinBrepsResult j = joinBreps(raw, tol);
    if (j.breps.size() != 1 || !j.breps[0]->IsSolid()) {
        r.why = "The faces did not close up again.";
        return r;
    }
    r.brep = std::move(j.breps[0]);
    return r;
}

bool planarSolid(const ON_Brep& b, double tol, std::string* why)
{
    PlanarSolid s;
    std::string w;
    const bool ok = analyse(b, tol, s, w);
    if (why) *why = w;
    return ok;
}

MoveFacesResult movePlanes(const ON_Brep& b, const std::vector<std::pair<int, ON_Plane>>& planes, double tol)
{
    MoveFacesResult r;
    PlanarSolid s;
    if (!analyse(b, tol, s, r.why)) return r;
    std::vector<ON_Plane> moved = s.planes;
    for (const auto& [fi, pl] : planes)
        if (fi >= 0 && fi < b.m_F.Count()) moved[size_t(fi)] = pl;
    const int nv = b.m_V.Count();
    std::vector<ON_3dPoint> from{size_t(nv)}, pos{size_t(nv)};
    for (int v = 0; v < nv; ++v) {
        from[size_t(v)] = b.m_V[v].point;
        const auto& f = s.at[size_t(v)];
        ON_3dPoint p;
        if (!ON_Intersect(moved[size_t(f[0])], moved[size_t(f[1])], moved[size_t(f[2])], p) &&
            !onSeamEnd(b, v, f, s.planes, moved, tol, p)) {
            r.why = "Three faces at a corner no longer meet in a point.";
            return r;
        }
        pos[size_t(v)] = p;
    }
    if (!edgesKept(b, from, pos, tol)) {
        r.why = "Moved too far: a face would vanish or turn over.";
        return r;
    }
    std::vector<std::unique_ptr<ON_Brep>> pieces;
    for (int fi = 0; fi < b.m_F.Count(); ++fi) {
        if (!loopsKept(b, fi, from, pos, tol)) {
            r.why = "Moved too far: a face would vanish or turn over.";
            return r;
        }
        auto face = planarFace(loopsAt(b, fi, pos), moved[size_t(fi)].zaxis, tol);
        if (!face) {
            r.why = "A face could not be made again at its new place.";
            return r;
        }
        pieces.push_back(std::move(face));
    }
    std::vector<const ON_Brep*> raw;
    for (const auto& p : pieces) raw.push_back(p.get());
    JoinBrepsResult j = joinBreps(raw, tol);
    if (j.breps.size() != 1 || !j.breps[0]->IsSolid()) {
        r.why = "The faces did not close up again.";
        return r;
    }
    r.brep = std::move(j.breps[0]);
    return r;
}

MoveFacesResult shellSolid(const ON_Brep& b, const std::vector<int>& open, double thickness, double tol)
{
    MoveFacesResult r;
    PlanarSolid s;
    // Open (a box without its top, a ball trimmed flat): capped, the caps left open. Not a solid of flat faces and
    // three faces at every corner: the general way (docs/commands/shell_curved.md).
    if (!b.IsSolid()) return shellOpenBrep(b, open, thickness, tol);
    if (!analyse(b, tol, s, r.why)) return shellCurved(b, open, thickness, tol);
    if (!(thickness > tol)) {
        r.why = "The wall must be thicker than the model's tolerance.";
        return r;
    }
    const int nf = b.m_F.Count();
    const std::set<int> opened(open.begin(), open.end());
    // The inside: every face not opened moved in by the thickness; an opened face's plane stays (the rim lies in it).
    std::vector<ON_Plane> inner = s.planes;
    for (int i = 0; i < nf; ++i)
        if (!opened.count(i)) inner[size_t(i)].SetOrigin(inner[size_t(i)].origin - inner[size_t(i)].zaxis * thickness);
    std::vector<ON_3dPoint> outerPos, innerPos;
    for (int v = 0; v < b.m_V.Count(); ++v) outerPos.push_back(b.m_V[v].point);
    if (!corners(s, inner, innerPos) || !edgesKept(b, outerPos, innerPos, tol)) {
        r.why = "The wall is too thick: the inside would vanish or turn over.";
        return r;
    }
    for (int i = 0; i < nf; ++i)
        if (!loopsKept(b, i, outerPos, innerPos, tol)) {
            r.why = "The wall is too thick: the inside would vanish or turn over.";
            return r;
        }
    std::vector<std::unique_ptr<ON_Brep>> outside, inside;
    for (int i = 0; i < nf; ++i) {
        const ON_3dVector n = s.planes[size_t(i)].zaxis;
        if (opened.count(i)) {
            // The rim: what is left of the opened face's outline when the inside's outline is taken out. Inside it
            // altogether: a face with a hole. Touching it (a neighbouring face opened too: the rim is a U, or strips):
            // the regions between the two outlines, found as CurveBoolean finds them.
            std::vector<std::unique_ptr<ON_Curve>> outerLoops = loopsAt(b, i, outerPos), innerLoops = loopsAt(b, i, innerPos);
            bool touching = false;
            for (const auto& c : innerLoops) {
                ON_Polyline in;
                c->IsPolyline(&in);
                for (const auto& oc : outerLoops) {
                    ON_Polyline out;
                    oc->IsPolyline(&out);
                    for (int k = 0; k < in.Count() && !touching; ++k) {
                        double t = 0;
                        if (out.ClosestPointTo(in[k], &t) && out.PointAt(t).DistanceTo(in[k]) <= tol) touching = true;
                    }
                }
            }
            if (!touching) {
                for (auto& c : innerLoops) outerLoops.push_back(std::move(c));
                auto rim = planarFace(std::move(outerLoops), n, tol);
                if (!rim) {
                    r.why = "A rim round an opening could not be made.";
                    return r;
                }
                outside.push_back(std::move(rim));
                continue;
            }
            // Each edge of the opened face whose neighbour is opened too carries the inside's edge on it: the rim
            // comes apart there into pieces, each running along the outline between two such edges and back along
            // the inside's outline. Built from the very corners the neighbours use, so the edges meet exactly.
            const ON_BrepFace& f = b.m_F[i];
            for (int li = 0; li < f.LoopCount(); ++li) {
                const ON_BrepLoop* loop = f.Loop(li);
                const int m = loop->TrimCount();
                std::vector<int> vs, shared;
                for (int ti = 0; ti < m; ++ti) {
                    const ON_BrepTrim* t = loop->Trim(ti);
                    vs.push_back(t->m_vi[0]);
                    const ON_BrepEdge* e = t->Edge();
                    bool both = false;
                    for (int k = 0; e && k < e->TrimCount(); ++k) {
                        const ON_BrepTrim* o = e->Trim(k);
                        if (o && o != t && o->FaceIndexOf() != i && opened.count(o->FaceIndexOf())) both = true;
                    }
                    if (both) shared.push_back(ti);
                }
                if (shared.empty()) {
                    r.why = "A rim round an opening could not be made.";
                    return r;
                }
                for (size_t k = 0; k < shared.size(); ++k) {
                    const int from = shared[k], to = shared[(k + 1) % shared.size()];
                    ON_Polyline pl;
                    auto add = [&](const ON_3dPoint& p) {
                        if (pl.Count() == 0 || pl[pl.Count() - 1].DistanceTo(p) > tol) pl.Append(p);
                    };
                    // Out along the outline from the end of edge `from` to the start of edge `to` ...
                    int j = (from + 1) % m;
                    add(innerPos[size_t(vs[size_t(j)])]);
                    for (;;) {
                        add(outerPos[size_t(vs[size_t(j)])]);
                        if (j == to) break;
                        j = (j + 1) % m;
                    }
                    // ... and back along the inside's outline.
                    for (;;) {
                        add(innerPos[size_t(vs[size_t(j)])]);
                        if (j == (from + 1) % m) break;
                        j = (j + m - 1) % m;
                    }
                    if (pl.Count() > 1 && pl[0].DistanceTo(pl[pl.Count() - 1]) <= tol) pl.Remove(pl.Count() - 1);
                    if (pl.Count() < 3) continue;  // two opened neighbours meeting at a corner: nothing left there
                    pl.Append(pl[0]);
                    std::vector<std::unique_ptr<ON_Curve>> loops;
                    loops.push_back(std::make_unique<ON_PolylineCurve>(pl));
                    auto rim = planarFace(std::move(loops), n, tol);
                    if (!rim) {
                        r.why = "A rim round an opening could not be made.";
                        return r;
                    }
                    outside.push_back(std::move(rim));
                }
            }
            continue;
        }
        auto o = planarFace(loopsAt(b, i, outerPos), n, tol);
        auto in = planarFace(loopsAt(b, i, innerPos), n, tol);  // facing out of its own volume; turned below or by Join
        if (!o || !in) {
            r.why = "A face could not be made again.";
            return r;
        }
        outside.push_back(std::move(o));
        inside.push_back(std::move(in));
    }
    if (!opened.empty()) {
        // One piece: outside, inside and rims joined (Join turns the inside's faces to agree).
        std::vector<const ON_Brep*> raw;
        for (const auto& p : outside) raw.push_back(p.get());
        for (const auto& p : inside) raw.push_back(p.get());
        JoinBrepsResult j = joinBreps(raw, tol);
        if (j.breps.size() != 1 || !j.breps[0]->IsSolid()) {
            r.why = "The walls did not close up.";
            return r;
        }
        r.brep = std::move(j.breps[0]);
        return r;
    }
    // No openings: the outside closed, and the inside closed and turned inside out (its normals into the cavity),
    // two shells of one solid.
    std::vector<const ON_Brep*> rawOut, rawIn;
    for (const auto& p : outside) rawOut.push_back(p.get());
    for (const auto& p : inside) rawIn.push_back(p.get());
    JoinBrepsResult jo = joinBreps(rawOut, tol), ji = joinBreps(rawIn, tol);
    if (jo.breps.size() != 1 || ji.breps.size() != 1 || !jo.breps[0]->IsSolid() || !ji.breps[0]->IsSolid()) {
        r.why = "The walls did not close up.";
        return r;
    }
    ji.breps[0]->Flip();
    jo.breps[0]->Append(*ji.breps[0]);
    r.brep = std::move(jo.breps[0]);
    return r;
}

namespace {

// A piece to take away, a little bigger than the face's: its outline moved out by a margin and started a margin above
// the face, so that it does not lie flush with the solid's faces (taking away a flush piece fails); the extra lies
// outside the solid. Null when that cannot be made (a face with holes, or the boundary not covering the larger outline).
std::unique_ptr<ON_Brep> grownCutter(const ON_Brep& face, const ON_Brep& boundary, double tol)
{
    if (face.m_F.Count() != 1 || face.m_F[0].LoopCount() != 1) return nullptr;
    const auto n = planarNormal(face, tol);
    if (!n) return nullptr;
    std::vector<const ON_Curve*> edges;
    std::vector<std::unique_ptr<ON_Curve>> owned;
    for (int e = 0; e < face.m_E.Count(); ++e) {
        owned.emplace_back(face.m_E[e].DuplicateCurve());
        edges.push_back(owned.back().get());
    }
    JoinResult j = joinCurves(edges, tol);
    if (j.curves.size() != 1 || !j.curves[0]->IsClosed()) return nullptr;
    ON_Plane pl;
    if (!offsetPlane(*j.curves[0], ON_Plane(face.BoundingBox().Center(), *n), tol, pl)) return nullptr;
    const double margin = 0.01 * face.BoundingBox().Diagonal().Length() + 10 * tol;
    std::unique_ptr<ON_Curve> grown;
    double bigger = 0;
    for (double d : {margin, -margin}) {  // the side that grows
        OffsetResult o = offsetCurve(*j.curves[0], pl, d, OffsetCorner::Sharp, tol);
        if (o.curves.size() != 1) continue;
        const double size = o.curves[0]->BoundingBox().Diagonal().Length();
        if (size > bigger) bigger = size, grown = std::move(o.curves[0]);
    }
    if (!grown) return nullptr;
    auto ps = planarSurfaces({grown.get()}, *n, tol);
    if (ps.breps.size() != 1) return nullptr;
    ON_Brep lifted(*ps.breps[0]);
    lifted.Translate(margin * *n);
    std::string why;
    int sense = 0;
    auto p = extrudeToBoundary(lifted, boundary, tol, why, &sense);
    return p && sense < 0 ? std::move(p) : nullptr;
}

}  // namespace

MoveFacesResult moveFacesToBoundary(const ON_Brep& b, const std::vector<int>& faces, const ON_Brep& boundary, double tol)
{
    MoveFacesResult out;
    if (!b.IsSolid()) {
        out.why = "MoveFace works on closed solids.";
        return out;
    }
    // Every piece first, from the solid as it is (face numbers change once it is cut).
    std::vector<std::pair<std::unique_ptr<ON_Brep>, int>> pieces;  // piece, +1 grown out / -1 in
    std::vector<std::unique_ptr<ON_Curve>> oldEdges;
    for (int f : faces) {
        if (f < 0 || f >= b.m_F.Count()) continue;
        std::unique_ptr<ON_Brep> one(b.DuplicateFace(f, false));
        if (!one) continue;
        if (!planarNormal(*one, tol)) {
            out.why = "Only flat faces are moved to a boundary.";
            return out;
        }
        std::string why;
        int sense = 0;
        auto p = extrudeToBoundary(*one, boundary, tol, why, &sense);
        if (!p) {
            out.why = why;
            return out;
        }
        if (sense < 0)
            if (auto bigger = grownCutter(*one, boundary, tol)) p = std::move(bigger);
        pieces.push_back({std::move(p), sense});
        for (int e = 0; e < one->m_E.Count(); ++e) oldEdges.emplace_back(one->m_E[e].DuplicateCurve());
    }
    if (pieces.empty()) {
        out.why = "No faces to move.";
        return out;
    }
    std::unique_ptr<ON_Brep> now = std::make_unique<ON_Brep>(b);
    for (auto& [p, sense] : pieces) {
        BooleanResult r = booleanSolids(*now, *p, sense > 0 ? BooleanOp::Union : BooleanOp::Difference, tol);
        if (!r.error.empty() || r.breps.size() != 1) {
            out.why = r.error.empty() ? "The solid would come apart or vanish there." : r.error;
            return out;
        }
        now = std::move(r.breps[0]);
    }
    // The seams where the old faces' edges were: faces either side that lie in one plane become one.
    std::vector<std::pair<int, int>> pairs;
    for (int e = 0; e < now->m_E.Count(); ++e) {
        const ON_BrepEdge& edge = now->m_E[e];
        if (edge.m_ti.Count() != 2) continue;
        const ON_3dPoint m = edge.PointAt(edge.Domain().Mid());
        bool onOld = false;
        for (const auto& c : oldEdges) onOld = onOld || c->PointAt(closestParameter(*c, m)).DistanceTo(m) <= 10 * tol;
        if (!onOld) continue;
        pairs.push_back({now->m_T[edge.m_ti[0]].FaceIndexOf(), now->m_T[edge.m_ti[1]].FaceIndexOf()});
    }
    if (!pairs.empty())
        if (MergeFacesResult m = mergeCoplanarFaces(*now, tol, pairs); m.brep) now = std::move(m.brep);
    out.brep = std::move(now);
    return out;
}

}  // namespace dn
