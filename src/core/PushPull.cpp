// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "PushPull.h"

#include <algorithm>
#include <cmath>
#include <vector>

#include "core/Boolean.h"
#include "core/CurveMath.h"
#include "core/Cutting.h"
#include "core/FaceEdit.h"
#include "core/SurfaceIntersect.h"
#include "core/ExtrudeSrf.h"
#include "core/MergeFaces.h"
#include "core/MoveFace.h"
#include "core/SurfaceTools.h"

namespace dn {

namespace {

bool frontPlane(const ON_BrepFace& f, double tol, ON_Plane& pl)
{
    if (!f.SurfaceOf() || !f.SurfaceOf()->IsPlanar(&pl, tol)) return false;
    if (f.m_bRev) pl.Flip();
    return true;
}

// The region swept from `from` to `to` along its normal (distances; to > from), a closed solid.
std::unique_ptr<ON_Brep> slab(const PushPullRegion& r, double from, double to, double tol)
{
    ON_Brep base(*r.region);
    base.Translate(from * r.normal);
    std::string why;
    auto s = extrudeSurface(base, (to - from) * r.normal, true, tol, why);
    if (s && s->SolidOrientation() == -1) s->Flip();
    return s;
}

// A whole face's outlines (its edge and any holes' edges) moved out, away from the face, by `margin` along some of its edges, so the block's sides do not lie in faces of
// the solid: pulling, where the solid rises just across the edge (a wall: the block's side then runs inside it);
// pushing, where the solid ends just across the edge (the cutter's side then stands outside it). Kept along the
// other edges (where the solid goes on in the face's plane, e.g. the other part of a split face). Straight-edged
// faces with no holes only; nothing otherwise.
std::unique_ptr<ON_Brep> grownFace(const ON_Brep& solid, int face, const ON_3dVector& n, double margin, double tol, bool pull)
{
    const ON_BrepFace& f = solid.m_F[face];
    ON_Plane pl;
    if (!frontPlane(f, tol, pl)) return nullptr;
    // Each loop (the outline and any holes) as its straight sides, in walking order.
    std::vector<std::vector<ON_Line>> loops;
    for (int li = 0; li < f.LoopCount(); ++li) {
        const ON_BrepLoop* loop = f.Loop(li);
        std::vector<ON_Line> sides;
        for (int i = 0; i < loop->TrimCount(); ++i) {
            const ON_BrepTrim* t = loop->Trim(i);
            const ON_BrepEdge* e = t->Edge();
            if (!e || !e->EdgeCurveOf() || !e->EdgeCurveOf()->IsLinear(tol)) return nullptr;
            ON_3dPoint a = e->PointAtStart(), c = e->PointAtEnd();
            if (t->m_bRev3d) std::swap(a, c);
            sides.push_back(ON_Line(a, c));
        }
        loops.push_back(std::move(sides));
    }
    // Whether a point (in the face's plane) is on the face: inside an odd number of its loops.
    auto onFace = [&](const ON_3dPoint& p) {
        double px, py;
        pl.ClosestPointTo(p, &px, &py);
        bool in = false;
        for (const auto& sides : loops) {
            bool inLoop = false;
            for (const ON_Line& s : sides) {
                double ax, ay, bx, by;
                pl.ClosestPointTo(s.from, &ax, &ay);
                pl.ClosestPointTo(s.to, &bx, &by);
                if ((ay > py) != (by > py) && px < (bx - ax) * (py - ay) / (by - ay) + ax) inLoop = !inLoop;
            }
            in = in != inLoop;
        }
        return in;
    };
    const double eps = 1e-3 * solid.BoundingBox().Diagonal().Length() + 10 * tol;
    std::vector<const ON_Curve*> outlines;
    std::vector<std::unique_ptr<ON_Curve>> keep;
    for (const auto& sides : loops) {
        std::vector<ON_Line> lines;
        for (const ON_Line& s : sides) {
            // Away from the face: the side of the edge where the face is not.
            ON_3dVector out = ON_CrossProduct(s.Direction(), n);
            if (!out.Unitize()) return nullptr;
            if (onFace(s.PointAt(0.5) + eps * out)) out = -out;
            // Pulling: grown into the solid where it rises across the edge (a wall), so the block's side is inside it.
            // Pushing: grown out where the solid ends across the edge (the outside, or a pocket already pushed
            // down), so the cutter's side is clear of the solid.
            const bool grow = pull ? insideSolid(solid, s.PointAt(0.5) + eps * out + eps * n)
                                   : !insideSolid(solid, s.PointAt(0.5) + eps * out - eps * n);
            const ON_3dVector shift = grow ? margin * out : ON_3dVector::ZeroVector;
            lines.push_back(ON_Line(s.from + shift, s.to + shift));
        }
        ON_Polyline poly;
        for (size_t i = 0; i < lines.size(); ++i) {
            const ON_Line& p = lines[(i + lines.size() - 1) % lines.size()];
            const ON_Line& q = lines[i];
            ON_3dVector dp = p.Direction(), dq = q.Direction();
            dp.Unitize();
            dq.Unitize();
            if (std::abs(dp * dq) > 1 - 1e-9) {
                // Running on in one line (an edge split where another seam meets it): the corner is just its start.
                if (q.from.DistanceTo(p.to) > tol && std::abs((q.from - p.to) * ON_CrossProduct(dp, n)) > tol) return nullptr;
                continue;
            }
            double a = 0, c = 0;
            if (!ON_Intersect(p, q, &a, &c)) return nullptr;
            poly.Append(q.PointAt(c));
        }
        if (poly.Count() < 3) return nullptr;
        poly.Append(poly[0]);
        keep.push_back(std::make_unique<ON_PolylineCurve>(poly));
        outlines.push_back(keep.back().get());
    }
    auto ps = planarSurfaces(outlines, n, tol);
    if (ps.breps.size() != 1) return nullptr;
    return std::move(ps.breps[0]);
}

// Edges between two faces lying in one plane (facing the same way): seams drawn on purpose.
bool seamBetween(const ON_Brep& b, int ei, double tol, int& f, int& g)
{
    const ON_BrepEdge& e = b.m_E[ei];
    if (e.TrimCount() != 2) return false;
    f = e.Trim(0)->FaceIndexOf();
    g = e.Trim(1)->FaceIndexOf();
    ON_Plane pf, pg;
    if (f == g || f < 0 || g < 0 || !frontPlane(b.m_F[f], tol, pf) || !frontPlane(b.m_F[g], tol, pg)) return false;
    return pf.zaxis * pg.zaxis > 1 - 1e-9 && std::abs(pf.DistanceTo(pg.origin)) <= tol;
}

std::vector<std::unique_ptr<ON_Curve>> seams(const ON_Brep& b, double tol)
{
    std::vector<std::unique_ptr<ON_Curve>> out;
    for (int ei = 0; ei < b.m_E.Count(); ++ei) {
        int f, g;
        if (seamBetween(b, ei, tol, f, g)) out.emplace_back(b.m_E[ei].DuplicateCurve());
    }
    return out;
}

bool onAny(const std::vector<std::unique_ptr<ON_Curve>>& curves, const ON_3dPoint& p, double tol)
{
    for (const auto& c : curves) {
        if (c->PointAt(closestParameter(*c, p)).DistanceTo(p) <= 10 * tol) return true;
    }
    return false;
}

// Seams the operation left (not lying on one of `keep`) taken away one pair of faces at a time.
std::unique_ptr<ON_Brep> mergeNewSeams(std::unique_ptr<ON_Brep> b, const std::vector<std::unique_ptr<ON_Curve>>& keep, double tol)
{
    for (int guard = 0; guard < 1000; ++guard) {
        bool merged = false;
        for (int ei = 0; ei < b->m_E.Count() && !merged; ++ei) {
            int f, g;
            if (!seamBetween(*b, ei, tol, f, g)) continue;
            const ON_BrepEdge& e = b->m_E[ei];
            if (onAny(keep, e.PointAt(e.Domain().Mid()), tol)) continue;
            MergeFacesResult m = mergeCoplanarFaces(*b, tol, f, g);
            if (m.brep) {
                b = std::move(m.brep);
                merged = true;
            }
        }
        if (!merged) break;
    }
    return b;
}

// The face made one with the neighbours lying in its plane that touch it directly (only those: faces further on, e.g.
// the inner rings of nested insets, keep their lines).
std::unique_ptr<ON_Brep> mergeWithNeighbours(const ON_Brep& b, int face, double tol)
{
    std::vector<std::pair<int, int>> pairs;
    for (int ei = 0; ei < b.m_E.Count(); ++ei) {
        int f, g;
        if (!seamBetween(b, ei, tol, f, g)) continue;
        if (f == face || g == face) pairs.emplace_back(f, g);
    }
    if (pairs.empty()) return nullptr;
    MergeFacesResult m = mergeCoplanarFaces(b, tol, pairs);
    return m.brep ? std::move(m.brep) : nullptr;
}

// The faces joined to `face` across seams in its plane (itself included).
std::vector<int> coplanarGroup(const ON_Brep& b, int face, double tol)
{
    std::vector<int> out{face};
    for (size_t k = 0; k < out.size(); ++k)
        for (int ei = 0; ei < b.m_E.Count(); ++ei) {
            int f, g;
            if (!seamBetween(b, ei, tol, f, g)) continue;
            const int other = f == out[k] ? g : g == out[k] ? f : -1;
            if (other >= 0 && std::find(out.begin(), out.end(), other) == out.end()) out.push_back(other);
        }
    return out;
}

// The face of `b` that is face `was` moved by `move`: in its plane, holding its moved middle, the smallest such.
int faceAt(const ON_Brep& b, const ON_BrepFace& was, const ON_3dVector& move, double tol)
{
    ON_BoundingBox wb;
    for (int li = 0; li < was.LoopCount(); ++li)
        for (int ti = 0; ti < was.Loop(li)->TrimCount(); ++ti)
            if (const ON_BrepEdge* e = was.Loop(li)->Trim(ti)->Edge()) wb.Union(e->BoundingBox());
    const ON_3dPoint mid = wb.Center() + move;
    int best = -1;
    double bd = 1e300;
    for (int i = 0; i < b.m_F.Count(); ++i) {
        ON_Plane pl;
        if (!frontPlane(b.m_F[i], tol, pl) || std::abs(pl.DistanceTo(mid)) > tol) continue;
        ON_BoundingBox fb;
        const ON_BrepFace& f = b.m_F[i];
        for (int li = 0; li < f.LoopCount(); ++li)
            for (int ti = 0; ti < f.Loop(li)->TrimCount(); ++ti)
                if (const ON_BrepEdge* e = f.Loop(li)->Trim(ti)->Edge()) fb.Union(e->BoundingBox());
        fb.m_min -= ON_3dVector(tol, tol, tol);
        fb.m_max += ON_3dVector(tol, tol, tol);
        if (!fb.IsPointIn(mid)) continue;
        const double d = fb.Diagonal().Length();
        if (d < bd) bd = d, best = i;
    }
    return best;
}

}  // namespace

std::optional<PushPullRegion> faceRegion(const ON_Brep& solid, int face, double tol, std::string& why)
{
    if (!solid.IsSolid()) {
        why = "PushPull works on closed solids.";
        return std::nullopt;
    }
    if (face < 0 || face >= solid.m_F.Count()) {
        why = "Click a face.";
        return std::nullopt;
    }
    ON_Plane pl;
    if (!frontPlane(solid.m_F[face], tol, pl)) {
        why = "Only planar faces can be pushed or pulled this time.";
        return std::nullopt;
    }
    PushPullRegion r;
    r.region.reset(solid.DuplicateFace(face, false));
    if (!r.region) {
        why = "The face could not be used.";
        return std::nullopt;
    }
    r.normal = solid.SolidOrientation() == -1 ? -pl.zaxis : pl.zaxis;
    r.normal.Unitize();
    r.face = face;
    return r;
}

std::optional<PushPullRegion> curveRegion(const ON_Brep& solid, const ON_Curve& outline, double tol, std::string& why)
{
    if (!solid.IsSolid()) {
        why = "PushPull works on closed solids.";
        return std::nullopt;
    }
    ON_Plane cp;
    if (!outline.IsClosed() || !outline.IsPlanar(&cp, tol)) {
        why = "The curve must be closed and planar.";
        return std::nullopt;
    }
    // The planar face it lies on: in the face's plane, inside the face's box.
    ON_BoundingBox cb = outline.BoundingBox();
    for (int fi = 0; fi < solid.m_F.Count(); ++fi) {
        ON_Plane pl;
        if (!frontPlane(solid.m_F[fi], tol, pl)) continue;
        if (std::abs(std::abs(pl.zaxis * cp.zaxis) - 1) > 1e-9 || std::abs(pl.DistanceTo(cp.origin)) > tol) continue;
        ON_BoundingBox fb = solid.m_F[fi].BoundingBox();
        fb.m_min -= ON_3dVector(tol, tol, tol);
        fb.m_max += ON_3dVector(tol, tol, tol);
        if (!fb.Includes(cb)) continue;
        PushPullRegion r;
        r.normal = solid.SolidOrientation() == -1 ? -pl.zaxis : pl.zaxis;
        r.normal.Unitize();
        auto ps = planarSurfaces({&outline}, r.normal, tol);
        if (ps.breps.size() != 1) {
            why = "The curve's area could not be made.";
            return std::nullopt;
        }
        r.region = std::move(ps.breps[0]);
        r.face = fi;
        return r;
    }
    why = "The curve does not lie on a planar face of the solid.";
    return std::nullopt;
}

std::unique_ptr<ON_Brep> pushPullBlock(const PushPullRegion& region, double distance, double tol)
{
    if (std::abs(distance) <= tol) return nullptr;
    return distance > 0 ? slab(region, 0, distance, tol) : slab(region, distance, 0, tol);
}

PushPullResult pushPull(const ON_Brep& solid, const PushPullRegion& region, double distance, double tol)
{
    PushPullResult r;
    if (std::abs(distance) <= tol) {
        r.why = "The distance must not be zero.";
        return r;
    }
    // A whole face of a planar solid whose neighbours meet it at an angle: just move it (exact, no new faces).
    bool wholeFace = false;
    if (region.face >= 0 && region.region && region.region->m_F.Count() == 1) {
        const ON_BrepFace& f = solid.m_F[region.face];
        wholeFace = std::abs(region.region->m_F[0].BoundingBox().Diagonal().Length() - f.BoundingBox().Diagonal().Length()) <= tol &&
                    region.region->m_L.Count() == f.LoopCount();
        if (wholeFace) {
            MoveFacesResult m = moveFaces(solid, {region.face}, distance * region.normal, true, tol);
            if (m.brep) {
                r.brep = std::move(m.brep);
                return r;
            }
            // Pulling a face with neighbours in its own plane (parts of a split face): the face and all of them moved
            // out together (exact), then the neighbours pushed back down again, which leaves the step.
            if (distance > 0) {
                const std::vector<int> group = coplanarGroup(solid, region.face, tol);
                if (group.size() > 1) {
                    MoveFacesResult all = moveFaces(solid, group, distance * region.normal, true, tol);
                    if (all.brep) {
                        std::unique_ptr<ON_Brep> cur = std::move(all.brep);
                        bool ok = true;
                        for (int g : group) {
                            if (g == region.face) continue;
                            const int at = faceAt(*cur, solid.m_F[g], distance * region.normal, tol);
                            std::string why;
                            auto back = at >= 0 ? faceRegion(*cur, at, tol, why) : std::nullopt;
                            PushPullResult down = back ? pushPull(*cur, *back, -distance, tol) : PushPullResult{};
                            if (!down.brep) {
                                ok = false;
                                break;
                            }
                            cur = std::move(down.brep);
                        }
                        if (ok) {
                            r.brep = std::move(cur);
                            return r;
                        }
                    }
                }
            }
        }
    }
    // Otherwise a block added or taken away. Pulling, it stands flush on the region (its sides then only touch the
    // solid's sides along an edge). Pushing, it reaches a little above the face, and for a whole face it is grown out
    // past the solid where the face meets the solid's sides, so none of its faces lies in a face of the solid.
    const double margin = 0.01 * solid.BoundingBox().Diagonal().Length() + 10 * tol;
    std::unique_ptr<ON_Brep> block;
    PushPullRegion shape;
    shape.normal = region.normal;
    shape.face = region.face;
    if (wholeFace) shape.region = grownFace(solid, region.face, region.normal, margin, tol, distance > 0);
    if (!shape.region) shape.region = std::make_unique<ON_Brep>(*region.region);
    if (distance > 0) block = slab(shape, 0, distance, tol);
    else block = slab(shape, distance, wholeFace ? 0.0 : margin, tol);  // a whole face: flush (a wall may rise above it)
    if (!block || !block->IsSolid()) {
        r.why = "The block to add or take away could not be made.";
        return r;
    }
    // Pushing in: the region's face made one with its neighbours in the same plane first (the other part of a split
    // face), so no edge of the solid lies where the cutter's side meets the face. Other faces are left as they are.
    // Lines the solid has between faces in one plane, other than the region face's own edges: they stay.
    std::vector<std::unique_ptr<ON_Curve>> keep;
    for (int ei = 0; ei < solid.m_E.Count(); ++ei) {
        int f, g;
        if (seamBetween(solid, ei, tol, f, g) && f != region.face && g != region.face) keep.emplace_back(solid.m_E[ei].DuplicateCurve());
    }
    std::unique_ptr<ON_Brep> joinedUp;
    if (distance < 0 && region.face >= 0) joinedUp = mergeWithNeighbours(solid, region.face, tol);
    const ON_Brep& target = joinedUp ? *joinedUp : solid;
    BooleanResult b = booleanSolids(target, *block, distance > 0 ? BooleanOp::Union : BooleanOp::Difference, tol);
    if (!b.error.empty()) {
        r.why = "It could not be done: " + b.error;
        return r;
    }
    if (b.breps.size() != 1) {
        r.why = b.breps.empty() ? "That would take the whole solid away." : "That would cut the solid apart.";
        return r;
    }
    // Faces left in one plane where the block met the solid's sides made one again; seams the solid already had
    // between faces in one plane (lines drawn with SplitFace) stay.
    r.brep = mergeNewSeams(std::move(b.breps[0]), keep, tol);
    // Lines the merge before the cut took away, drawn in again: exactly where they were (not carried on to the
    // face's edge: an inset's corner line would cross the frame again), all of them in one cut (one line alone may
    // not divide a face, e.g. a corner line across a ring).
    std::vector<FaceCut> lost;
    for (const auto& line : keep) {
        if (!line->IsLinear(tol)) continue;
        const ON_3dPoint mid = line->PointAt(line->Domain().Mid());
        bool there = false;
        for (int ei = 0; ei < r.brep->m_E.Count() && !there; ++ei) {
            const ON_BrepEdge& e = r.brep->m_E[ei];
            there = e.PointAt(closestParameter(e, mid)).DistanceTo(mid) <= 10 * tol;
        }
        if (there) continue;
        int on = -1;
        for (int fi = 0; fi < r.brep->m_F.Count() && on < 0; ++fi) {
            ON_Plane pl;
            if (!frontPlane(r.brep->m_F[fi], tol, pl) || std::abs(pl.DistanceTo(mid)) > tol) continue;
            ON_BoundingBox fb;
            const ON_BrepFace& f = r.brep->m_F[fi];
            for (int li = 0; li < f.LoopCount(); ++li)
                for (int ti = 0; ti < f.Loop(li)->TrimCount(); ++ti)
                    if (const ON_BrepEdge* e = f.Loop(li)->Trim(ti)->Edge()) fb.Union(e->BoundingBox());
            fb.m_min -= ON_3dVector(tol, tol, tol);
            fb.m_max += ON_3dVector(tol, tol, tol);
            if (fb.IsPointIn(mid)) on = fi;
        }
        if (on < 0) continue;
        ON_Plane fp;
        frontPlane(r.brep->m_F[on], tol, fp);
        const double h = 0.01 * r.brep->m_F[on].BoundingBox().Diagonal().Length() + 10 * tol;
        // A little past both ends, so the cut reaches the edges it ends on.
        ON_3dVector dir = line->PointAtEnd() - line->PointAtStart();
        const double len = dir.Length();
        if (!dir.Unitize()) continue;
        const double over = 0.02 * len + 10 * tol;
        ON_LineCurve low(line->PointAtStart() - over * dir - h * fp.zaxis, line->PointAtEnd() + over * dir - h * fp.zaxis);
        std::string bladeWhy;
        auto blade = extrudeCurve(low, 2 * h * fp.zaxis, false, tol, bladeWhy);
        if (!blade) continue;
        BrepCuts bc = cutsBetween(*r.brep, *blade, tol);
        for (auto& fc : bc.cuts)
            if (fc.faceA == on && fc.curve && fc.uvA) lost.push_back(std::move(fc));
    }
    if (!lost.empty()) {
        BrepPieces again = splitAlong(*r.brep, lost, tol);
        if (again.whole && again.whole->IsSolid() == r.brep->IsSolid() && again.whole->m_F.Count() > r.brep->m_F.Count())
            r.brep = std::move(again.whole);
    }
    return r;
}

}  // namespace dn
