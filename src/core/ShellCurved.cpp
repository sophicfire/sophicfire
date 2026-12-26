// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "ShellCurved.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <set>

#include "core/Boolean.h"
#include "core/Cutting.h"
#include "core/CurveMath.h"
#include "core/DivideCreases.h"
#include "core/ExtendSrf.h"
#include "core/Meshing.h"
#include "core/OffsetSrf.h"
#include "core/SplitIso.h"
#include "core/SurfaceIntersect.h"
#include "core/SurfaceTools.h"

namespace dn {

namespace {

// The face's normal at the point of it nearest p, pointing out of the solid (orient: the solid's orientation).
ON_3dVector outwardNormal(const ON_BrepFace& f, const ON_3dPoint& p, int orient)
{
    const ON_Surface* s = f.SurfaceOf();
    double u = 0, v = 0;
    nearestOnSurface(*s, p, u, v);
    ON_3dVector n = s->NormalAt(u, v);
    if (!n.Unitize()) {  // a pole: from just inside
        const ON_Interval du = s->Domain(0), dv = s->Domain(1);
        n = s->NormalAt(du.ParameterAt(std::clamp(du.NormalizedParameterAt(u), 1e-5, 1 - 1e-5)),
                        dv.ParameterAt(std::clamp(dv.NormalizedParameterAt(v), 1e-5, 1 - 1e-5)));
        n.Unitize();
    }
    if (f.m_bRev) n = -n;
    return orient < 0 ? -n : n;
}

// A flat face's plane, its normal out of the solid.
bool outwardPlane(const ON_BrepFace& f, int orient, double tol, ON_Plane& out)
{
    const ON_Surface* s = f.SurfaceOf();
    if (!s || !s->IsPlanar(&out, tol)) return false;
    const ON_3dVector n = outwardNormal(f, out.origin, orient);
    if (n * out.zaxis < 0) out.Flip();
    return true;
}

// The two faces of an edge meet at an angle there (not smoothly): their normals at its middle differ by over 1 degree.
bool angled(const ON_Brep& b, int ei, int orient)
{
    const ON_BrepEdge& e = b.m_E[ei];
    if (e.m_ti.Count() != 2) return true;
    const ON_3dPoint mid = e.PointAt(e.Domain().Mid());
    const ON_3dVector a = outwardNormal(*b.m_T[e.m_ti[0]].Face(), mid, orient);
    const ON_3dVector c = outwardNormal(*b.m_T[e.m_ti[1]].Face(), mid, orient);
    return a * c < std::cos(ON_PI / 180);
}

// A square face in the plane, `half` either way from where the plane's origin is.
std::unique_ptr<ON_Brep> bigSquare(const ON_Plane& pl, double half)
{
    auto* ps = new ON_PlaneSurface(pl);
    ps->SetExtents(0, ON_Interval(-half, half), true);
    ps->SetExtents(1, ON_Interval(-half, half), true);
    std::unique_ptr<ON_Brep> b(ON_Brep::New());
    ON_Surface* s = ps;
    b->Create(s);
    return b;
}

// The nearest distance from p to these faces of b (each within its trims: inside, its surface; else its edges).
double distanceToFaces(const ON_Brep& b, const std::vector<int>& faces, const ON_3dPoint& p)
{
    double best = ON_DBL_MAX;
    for (int fi : faces) {
        const ON_BrepFace& f = b.m_F[fi];
        double u = 0, v = 0;
        nearestOnSurface(*f.SurfaceOf(), p, u, v);
        if (insideTrims(f, u, v)) best = std::min(best, f.SurfaceOf()->PointAt(u, v).DistanceTo(p));
        for (int li = 0; li < f.LoopCount(); ++li)
            for (int ti = 0; ti < f.Loop(li)->TrimCount(); ++ti) {
                const ON_BrepEdge* e = f.Loop(li)->Trim(ti)->Edge();
                if (e) best = std::min(best, e->PointAt(closestParameter(*e, p)).DistanceTo(p));
            }
    }
    return best;
}

// A point well inside the piece: the middle of its largest display triangle, put back on its surface.
bool samplePoint(const ON_Brep& piece, ON_3dPoint& out)
{
    const DisplayMesh m = meshBrep(piece);
    double bestArea = 0;
    for (const auto& f : m.faces) {
        const ON_3dPoint &a = m.vertices[f[0]], &b = m.vertices[f[1]], &c = m.vertices[f[2]];
        const double area = ON_CrossProduct(b - a, c - a).Length();
        if (area > bestArea) bestArea = area, out = (a + b + c) / 3.0;
    }
    if (!(bestArea > 0)) return false;
    double best = ON_DBL_MAX;
    ON_3dPoint on = out;
    for (int fi = 0; fi < piece.m_F.Count(); ++fi) {
        double u = 0, v = 0;
        const ON_Surface* s = piece.m_F[fi].SurfaceOf();
        nearestOnSurface(*s, out, u, v);
        const ON_3dPoint q = s->PointAt(u, v);
        if (q.DistanceTo(out) < best) best = q.DistanceTo(out), on = q;
    }
    out = on;
    return true;
}

// The edge of `cand` whose middle lies nearest p.
int nearestEdge(const ON_Brep& cand, const ON_3dPoint& p)
{
    int best = -1;
    double bestD = ON_DBL_MAX;
    for (int ei = 0; ei < cand.m_E.Count(); ++ei) {
        const ON_BrepEdge& e = cand.m_E[ei];
        const double d = e.PointAt(e.Domain().Mid()).DistanceTo(p);
        if (d < bestD) bestD = d, best = ei;
    }
    return best;
}

std::string mm(double v)
{
    char buf[32];
    std::snprintf(buf, sizeof buf, "%.3g", v);
    return buf;
}

// The trim's path in space on `s` (its (u, v) curve evaluated there, through 64 points).
std::unique_ptr<ON_Curve> onSurface(const ON_Surface& s, const ON_Curve& uv)
{
    const bool closed = uv.IsClosed();
    const int n = 64;
    std::vector<ON_3dPoint> pts;
    for (int i = 0; i < (closed ? n : n + 1); ++i) {
        const ON_3dPoint q = uv.PointAt(uv.Domain().ParameterAt(double(i) / n));
        pts.push_back(s.PointAt(q.x, q.y));
    }
    return curveThrough(pts, closed);
}

// A trimmed face moved in by `d` (along its surface's own normal) as its whole surface, grown past the sides of it
// that the face's angled edges run along (`grow` in space), with the face's other edges (those meeting a neighbour
// smoothly) as cuts in it, in the same (u, v) as the face's trims. Null when the surface cannot be grown that way
// (an angled edge not along a side of it, or its NURBS form on other parameters).
std::unique_ptr<ON_Brep> grownWhole(const ON_BrepFace& f, const std::vector<bool>& angledEdge, double d, double grow, double tol,
                                    std::vector<FaceCut>& cuts)
{
    std::string why;
    std::unique_ptr<ON_Surface> ns = offsetSurface(*f.SurfaceOf(), d, tol, why);
    if (!ns) return nullptr;
    for (int li = 0; li < f.LoopCount(); ++li)
        for (int ti = 0; ti < f.Loop(li)->TrimCount(); ++ti) {
            const ON_BrepTrim* tr = f.Loop(li)->Trim(ti);
            const ON_BrepEdge* e = tr->Edge();
            if (!e || tr->m_type == ON_BrepTrim::seam || !angledEdge[size_t(e->m_edge_index)]) continue;
            int dir = -1;
            bool high = false;
            switch (tr->m_iso) {
            case ON_Surface::W_iso: dir = 0; break;
            case ON_Surface::E_iso: dir = 0, high = true; break;
            case ON_Surface::S_iso: dir = 1; break;
            case ON_Surface::N_iso: dir = 1, high = true; break;
            default: return nullptr;
            }
            const ON_Interval dom = ns->Domain(dir), other = ns->Domain(1 - dir);
            const double at = high ? dom.Max() : dom.Min();
            ON_3dPoint p;
            ON_3dVector du, dv;
            ns->Ev1Der(dir == 0 ? at : other.Mid(), dir == 0 ? other.Mid() : at, p, du, dv);
            const double speed = (dir == 0 ? du : dv).Length();
            if (!(speed > 0)) return nullptr;
            const double step = grow / speed;
            const ON_Interval grown = high ? ON_Interval(dom.Min(), dom.Max() + step) : ON_Interval(dom.Min() - step, dom.Max());
            // Grown on its own parameters (the trims must still fit): as it is (a revolved surface grows its profile),
            // else as its NURBS form when that runs on the same parameters.
            if (!ns->Extend(dir, grown)) {
                auto nurbs = std::make_unique<ON_NurbsSurface>();
                if (ns->GetNurbForm(*nurbs) != 1 || !nurbs->Extend(dir, grown)) return nullptr;
                ns = std::move(nurbs);
            }
        }
    for (int li = 0; li < f.LoopCount(); ++li)
        for (int ti = 0; ti < f.Loop(li)->TrimCount(); ++ti) {
            const ON_BrepTrim* tr = f.Loop(li)->Trim(ti);
            const ON_BrepEdge* e = tr->Edge();
            if (!e || tr->m_type == ON_BrepTrim::seam || angledEdge[size_t(e->m_edge_index)]) continue;
            FaceCut c;
            c.faceA = 0;
            c.uvA.reset(tr->DuplicateCurve());
            c.curve = c.uvA ? onSurface(*ns, *c.uvA) : nullptr;
            if (!c.uvA || !c.curve) return nullptr;
            cuts.push_back(std::move(c));
        }
    std::unique_ptr<ON_Brep> out(ON_Brep::New());
    ON_Surface* raw = ns.release();
    if (!out->Create(raw)) {
        delete raw;
        return nullptr;
    }
    return out;
}

}  // namespace

MoveFacesResult shellOpenBrep(const ON_Brep& b, const std::vector<int>& open, double t, double tol)
{
    MoveFacesResult r;
    CapResult cap = capPlanarHoles(b, tol);
    if (!cap.brep || !cap.brep->IsSolid()) {
        r.why = cap.nonPlanar ? "Shell needs a closed solid, or an open one whose openings are flat (they stay open): an opening here is not flat."
                              : "Shell needs a closed solid, or an open one whose openings are flat (they stay open).";
        return r;
    }
    // Which faces of the capped solid are caps (not on the original), and which are the faces picked to open as well.
    std::vector<int> all;
    for (int i = 0; i < b.m_F.Count(); ++i) all.push_back(i);
    std::vector<ON_3dPoint> picked;
    for (int i : open) {
        std::unique_ptr<ON_Brep> one(b.DuplicateFace(i, false));
        ON_3dPoint p;
        if (one && samplePoint(*one, p)) picked.push_back(p);
    }
    std::vector<int> openings;
    const ON_Brep& c = *cap.brep;
    for (int fi = 0; fi < c.m_F.Count(); ++fi) {
        std::unique_ptr<ON_Brep> one(c.DuplicateFace(fi, false));
        ON_3dPoint p;
        if (!one || !samplePoint(*one, p)) continue;
        bool isPicked = false;
        for (const auto& q : picked) isPicked = isPicked || distanceToFaces(c, {fi}, q) <= 10 * tol;
        if (isPicked || distanceToFaces(b, all, p) > 10 * tol) openings.push_back(fi);
    }
    return shellSolid(c, openings, t, tol);
}

double maxShellThickness(const ON_Brep& b, const std::vector<int>& open)
{
    const int orient = b.SolidOrientation() < 0 ? -1 : 1;
    double limit = ON_DBL_MAX;
    for (int fi = 0; fi < b.m_F.Count(); ++fi) {
        if (std::find(open.begin(), open.end(), fi) != open.end()) continue;
        const ON_BrepFace& f = b.m_F[fi];
        const ON_Surface* s = f.SurfaceOf();
        if (!s || s->IsPlanar(nullptr, 1e-9)) continue;
        const ON_Interval du = s->Domain(0), dv = s->Domain(1);
        const int n = 24;
        for (int i = 0; i <= n; ++i)
            for (int j = 0; j <= n; ++j) {
                const double u = du.ParameterAt(std::clamp(double(i) / n, 1e-4, 1 - 1e-4));
                const double v = dv.ParameterAt(std::clamp(double(j) / n, 1e-4, 1 - 1e-4));
                if (!insideTrims(f, u, v)) continue;
                ON_3dPoint p;
                ON_3dVector su, sv, suu, suv, svv;
                if (!s->Ev2Der(u, v, p, su, sv, suu, suv, svv)) continue;
                ON_3dVector nrm = ON_CrossProduct(su, sv);
                if (!nrm.Unitize()) continue;
                if (f.m_bRev) nrm = -nrm;
                if (orient < 0) nrm = -nrm;
                double gauss, mean, k1, k2;
                ON_3dVector K1, K2;
                if (!ON_EvPrincipalCurvatures(su, sv, suu, suv, svv, nrm, &gauss, &mean, &k1, &k2, K1, K2)) continue;
                // With the normal pointing out, a surface bending away from it (its centre of curvature inside,
                // as a ball's) has a negative curvature: moving in by 1/|k| brings it to a point.
                for (double k : {k1, k2})
                    if (k < -1e-12) limit = std::min(limit, 1 / -k);
            }
    }
    return limit;
}

MoveFacesResult shellCurved(const ON_Brep& b, const std::vector<int>& open, double t, double tol)
{
    MoveFacesResult r;
    if (!b.IsSolid()) {
        r.why = "Shell needs a closed solid.";
        return r;
    }
    if (!(t > tol)) {
        r.why = "The wall must be thicker than the model's tolerance.";
        return r;
    }
    const int orient = b.SolidOrientation() < 0 ? -1 : 1;
    const int nf = b.m_F.Count();
    const std::set<int> opened(open.begin(), open.end());
    std::vector<int> kept;
    for (int i = 0; i < nf; ++i)
        if (!opened.count(i)) kept.push_back(i);
    if (kept.empty()) {
        r.why = "Leave at least one face as a wall.";
        return r;
    }
    // Openings must be flat: the rim round each lies in its plane.
    std::vector<ON_Plane> openPlane(static_cast<size_t>(nf));
    for (int i : open)
        if (!outwardPlane(b.m_F[i], orient, tol, openPlane[size_t(i)])) {
            r.why = "Openings must be flat faces.";
            return r;
        }
    // An opening meeting the faces round it smoothly (a top face inside rounded edges) would need a rounded lip
    // round its edge that is not made yet: its edges must be sharp.
    for (int i : open) {
        const ON_BrepFace& f = b.m_F[i];
        for (int li = 0; li < f.LoopCount(); ++li)
            for (int ti = 0; ti < f.Loop(li)->TrimCount(); ++ti)
                if (const ON_BrepEdge* e = f.Loop(li)->Trim(ti)->Edge(); e && !angled(b, e->m_edge_index, orient)) {
                    r.why = "An opening's edges must be sharp (here they are rounded): shell first, then round the rim.";
                    return r;
                }
    }
    const double most = maxShellThickness(b, open);
    if (t >= most * (1 - 1e-6)) {
        r.why = "The wall is too thick for the curved faces: at most " + mm(most) + " mm here.";
        return r;
    }
    ON_BoundingBox bb = b.BoundingBox();
    const double half = 2 * bb.Diagonal().Length() + 10 * t;
    auto centred = [&](ON_Plane pl) {
        pl.SetOrigin(pl.ClosestPointTo(bb.Center()));
        return pl;
    };
    // Which edges are angled, and per face its angled edges' neighbours.
    std::vector<bool> angle(static_cast<size_t>(b.m_E.Count()));
    for (int ei = 0; ei < b.m_E.Count(); ++ei) angle[size_t(ei)] = angled(b, ei, orient);
    auto neighbours = [&](int fi) {
        std::vector<std::pair<int, int>> out;  // (edge, other face) across its angled edges
        const ON_BrepFace& f = b.m_F[fi];
        for (int li = 0; li < f.LoopCount(); ++li)
            for (int ti = 0; ti < f.Loop(li)->TrimCount(); ++ti) {
                const ON_BrepTrim* tr = f.Loop(li)->Trim(ti);
                const ON_BrepEdge* e = tr->Edge();
                if (!e || !angle[size_t(e->m_edge_index)]) continue;
                for (int k = 0; k < e->m_ti.Count(); ++k) {
                    const ON_BrepTrim& other = b.m_T[e->m_ti[k]];
                    if (other.m_trim_index != tr->m_trim_index && other.Face()) out.push_back({e->m_edge_index, other.Face()->m_face_index});
                }
            }
        return out;
    };
    // The inner face to cut from, for each kept face: the face moved in (grown past its angled edges, so that it
    // reaches the faces it meets there); a flat face meeting all its neighbours at an angle: its whole moved plane.
    std::vector<std::unique_ptr<ON_Brep>> cand(static_cast<size_t>(nf));
    std::vector<std::vector<FaceCut>> preCuts(static_cast<size_t>(nf));  // cuts a grown candidate needs of its own
    for (int fi : kept) {
        const auto nb = neighbours(fi);
        ON_Plane pl;
        size_t edges = 0;
        const ON_BrepFace& f = b.m_F[fi];
        // Its edges to other faces (a seam, where the face meets itself, does not count).
        for (int li = 0; li < f.LoopCount(); ++li)
            for (int ti = 0; ti < f.Loop(li)->TrimCount(); ++ti) {
                const ON_BrepEdge* e = f.Loop(li)->Trim(ti)->Edge();
                bool seam = e && e->m_ti.Count() == 2;
                for (int k = 0; seam && k < 2; ++k) seam = b.m_T[e->m_ti[k]].Face() == &f;
                if (e && !seam) ++edges;
            }
        if (outwardPlane(f, orient, tol, pl) && nb.size() >= edges) {
            pl.SetOrigin(pl.origin - t * pl.zaxis);
            cand[size_t(fi)] = bigSquare(centred(pl), half);
            continue;
        }
        std::unique_ptr<ON_Brep> one(b.DuplicateFace(fi, false));
        if (!one) {
            r.why = "A face could not be copied.";
            return r;
        }
        if (orient < 0) one->Flip();
        std::string why;
        auto moved = offsetFace(*one, -t, tol, why);
        if (!moved) {
            r.why = why.empty() ? std::string("A face could not be moved in by the wall thickness.") : why;
            // 2026-12-26 (card HARD): a face that folds along lines (a loft through a section with a corner) was refused
            // with "The distance is larger than the surface's bend radius", at a thickness far under what
            // maxShellThickness gives for it (0.5 of 1.83): the reason is the fold, not the bending.
            if (const size_t folds = creasesOf(f, false, ON_PI / 180.0).size())
                r.why = "A face folds along " + std::to_string(folds) + (folds == 1 ? " line (a crease)" : " lines (creases)") +
                        ": moved in by the wall thickness it would tear or cross itself along them, and a shell across folds is not made yet. "
                        "Make the face without the fold (a loft through smooth sections, or Rebuild).";
            return r;
        }
        // An angled edge it could not be grown past (a trimmed edge, not one of its surface's) and whose moved edge
        // falls short of the face it meets moved in (a wall leaning in towards an opening). A moved edge that reaches
        // it or goes past (a wall square to it, or leaning out) is cut back as it is.
        bool stuck = false;
        for (const auto& [ei, other] : nb) {
            const ON_BrepEdge& e = b.m_E[ei];
            const ON_3dPoint mid = e.PointAt(e.Domain().Mid());
            const ON_3dPoint movedMid = mid - t * outwardNormal(f, mid, orient);
            const int ce = nearestEdge(*moved, movedMid);
            std::string w;
            std::unique_ptr<ON_Brep> grown;
            if (ce >= 0 && extendRefusal(*moved, ce).empty()) grown = extendSurface(*moved, ce, 3 * t + 10 * tol, w);
            if (grown) {
                moved = std::move(grown);
                continue;
            }
            ON_Plane theirs;
            const bool isOpen = opened.count(other) > 0;
            if (isOpen) theirs = openPlane[size_t(other)];
            else if (outwardPlane(b.m_F[other], orient, tol, theirs)) theirs.SetOrigin(theirs.origin - t * theirs.zaxis);
            else {
                stuck = true;  // a curved neighbour: grow to be sure
                continue;
            }
            if ((movedMid - theirs.origin) * theirs.zaxis < -10 * tol) stuck = true;
        }
        std::vector<FaceCut> own;
        if (stuck && nb.size() < edges) {
            // Some neighbours met smoothly, the angled edge not grown past (the face is trimmed, as a cone with its
            // foot rounded): its surface moved in and grown past that side, cut back along its smooth edges.
            const double d = -t * (f.m_bRev ? -1 : 1) * orient;
            if (auto g = grownWhole(f, angle, d, 3 * t + 10 * tol, tol, own)) {
                moved = std::move(g);
                for (auto& c : own) preCuts[size_t(fi)].push_back(std::move(c));
            }
        } else if (stuck && !b.FaceIsSurface(fi) && nb.size() >= edges) {
            // A trimmed face meeting all its neighbours at an angle (a ball cut flat) whose moved edge falls short of
            // the face it meets: its whole surface moved in instead; the cuts and the keeping below take it back to
            // the right piece. (Not when it meets some neighbour smoothly: there its own edge is where it must end.)
            std::unique_ptr<ON_Brep> plain(ON_Brep::New());
            ON_Surface* copy = ON_Surface::Cast(f.SurfaceOf()->Duplicate());
            if (copy && plain->Create(copy)) {
                if (f.m_bRev != (orient < 0)) plain->Flip();
                std::string w;
                if (auto full = offsetFace(*plain, -t, tol, w)) moved = std::move(full);
            } else delete copy;
        }
        cand[size_t(fi)] = std::move(moved);
    }
    std::vector<std::unique_ptr<ON_Brep>> openSquare(static_cast<size_t>(nf));
    for (int i : open) openSquare[size_t(i)] = bigSquare(centred(openPlane[size_t(i)]), half);
    // Cut each, keep the pieces inside the solid, a wall's thickness from every kept face, inside every opening.
    auto keep = [&](const ON_Brep& piece) {
        ON_3dPoint p;
        if (!samplePoint(piece, p)) return false;
        for (int i : open)
            if ((p - openPlane[size_t(i)].origin) * openPlane[size_t(i)].zaxis > -tol) return false;
        if (!insideSolid(b, p)) return false;
        return distanceToFaces(b, kept, p) >= t * (1 - 1e-3) - tol;
    };
    // Where they cross: each pair of moved faces meeting at an angle intersected once, and both cut along the same
    // curves (so the pieces' edges lie on each other and join, as Boolean's do); an opening's plane cuts only the
    // moved face.
    std::vector<std::vector<FaceCut>> cuts = std::move(preCuts);
    auto own = [](const std::unique_ptr<ON_Curve>& c) { return std::unique_ptr<ON_Curve>(c ? c->DuplicateCurve() : nullptr); };
    std::set<std::pair<int, int>> done;
    for (int fi : kept)
        for (const auto& [ei, other] : neighbours(fi)) {
            (void)ei;
            const bool open = opened.count(other) > 0;
            if (!open && !done.insert({std::min(fi, other), std::max(fi, other)}).second) continue;
            const ON_Brep& o = open ? *openSquare[size_t(other)] : *cand[size_t(other)];
            BrepCuts between = cutsBetween(*cand[size_t(fi)], o, tol);
            for (const FaceCut& c : between.cuts) {
                FaceCut mine;
                mine.faceA = c.faceA;
                mine.curve = own(c.curve);
                mine.uvA = own(c.uvA);
                cuts[size_t(fi)].push_back(std::move(mine));
                if (open) continue;
                FaceCut theirs;
                theirs.faceA = c.faceB;
                theirs.curve = own(c.curve);
                theirs.uvA = own(c.uvB);
                cuts[size_t(other)].push_back(std::move(theirs));
            }
        }
    std::vector<std::unique_ptr<ON_Brep>> inner;
    for (int fi : kept) {
        const ON_Brep& c = *cand[size_t(fi)];
        BrepPieces pieces;
        if (!cuts[size_t(fi)].empty()) pieces = splitAlong(c, cuts[size_t(fi)], tol);
        if (cuts[size_t(fi)].empty() || !pieces.whole || pieces.regions < 1) {
            if (keep(c)) inner.push_back(std::make_unique<ON_Brep>(c));
            continue;
        }
        for (int reg = 0; reg < pieces.regions; ++reg)
            if (auto piece = regionBrep(pieces, reg); piece && keep(*piece)) inner.push_back(std::move(piece));
    }
    if (inner.empty()) {
        r.why = "The wall is too thick: the inside would vanish.";
        return r;
    }
    const double outerVolume = std::abs(meshVolume(b));
    auto checked = [&](std::unique_ptr<ON_Brep> out) {
        MoveFacesResult res;
        // The faces cut from grown surfaces and whole planes: each surface cut back to just round its trims (the
        // object's box, Zoom Extents and the file see the shape, not the planes it was cut from).
        if (out) out->ShrinkSurfaces();
        if (!out || !out->IsValid() || !out->IsSolid()) {
            res.why = "The walls could not be closed up (an angled corner the moved faces do not meet at).";
            return res;
        }
        if (out->SolidOrientation() < 0) out->Flip();
        const double v = meshVolume(*out);
        if (!(v > 0) || v >= outerVolume) {
            res.why = "The shell did not come out right (its volume is off): nothing was changed.";
            return res;
        }
        res.brep = std::move(out);
        return res;
    };
    std::vector<const ON_Brep*> innerPtrs;
    for (const auto& p : inner) innerPtrs.push_back(p.get());
    // The inner faces joined among themselves.
    std::vector<std::unique_ptr<ON_Brep>> innerJoined;
    {
        JoinBrepsResult j = joinBreps(innerPtrs, tol);
        std::vector<bool> used(inner.size(), false);
        for (size_t k = 0; k < j.breps.size(); ++k) {
            for (int u : j.used[k]) used[size_t(u)] = true;
            innerJoined.push_back(std::move(j.breps[k]));
        }
        for (size_t k = 0; k < inner.size(); ++k)
            if (!used[k]) innerJoined.push_back(std::make_unique<ON_Brep>(*inner[k]));
    }
    if (open.empty()) {
        // A sealed hollow: the outside as it is, and the inside (one closed piece) turned to face the hollow.
        if (innerJoined.size() != 1 || !innerJoined[0]->IsSolid()) {
            r.why = "The walls could not be closed up (an angled corner the moved faces do not meet at).";
            return r;
        }
        auto out = std::make_unique<ON_Brep>(b);
        if (orient < 0) out->Flip();
        ON_Brep in(*innerJoined[0]);
        if (in.SolidOrientation() > 0) in.Flip();
        out->Append(in);
        return checked(std::move(out));
    }
    // Openings: the rim in each opening's plane, between its outline and the inner faces' open edges lying there.
    std::vector<std::unique_ptr<ON_Brep>> rims;
    for (int i : open) {
        const ON_Plane& pl = openPlane[size_t(i)];
        std::vector<std::unique_ptr<ON_Curve>> owned;
        const ON_BrepFace& f = b.m_F[i];
        for (int li = 0; li < f.LoopCount(); ++li)
            for (int ti = 0; ti < f.Loop(li)->TrimCount(); ++ti)
                if (const ON_BrepEdge* e = f.Loop(li)->Trim(ti)->Edge()) owned.emplace_back(e->DuplicateCurve());
        for (const auto& in : innerJoined)
            for (int ei = 0; ei < in->m_E.Count(); ++ei) {
                const ON_BrepEdge& e = in->m_E[ei];
                if (e.m_ti.Count() != 1) continue;
                bool onPlane = true;
                for (int k = 0; k <= 8 && onPlane; ++k)
                    onPlane = std::abs(pl.DistanceTo(e.PointAt(e.Domain().ParameterAt(k / 8.0)))) <= 10 * tol;
                if (onPlane) owned.emplace_back(e.DuplicateCurve());
            }
        std::vector<const ON_Curve*> curves;
        for (const auto& c : owned) curves.push_back(c.get());
        PlanarSurfaces ps = planarSurfaces(curves, pl.zaxis, tol);
        for (auto& rim : ps.breps) rims.push_back(std::move(rim));
    }
    ON_Brep outside(b);
    if (orient < 0) outside.Flip();
    for (int i : open) outside.DeleteFace(outside.m_F[i], true);
    outside.Compact();
    std::vector<const ON_Brep*> all = {&outside};
    for (const auto& p : innerJoined) all.push_back(p.get());
    for (const auto& p : rims) all.push_back(p.get());
    JoinBrepsResult j = joinBreps(all, tol);
    if (j.breps.size() != 1 || j.used[0].size() != all.size()) {
        r.why = "The walls could not be closed up (an angled corner the moved faces do not meet at).";
        return r;
    }
    return checked(std::move(j.breps[0]));
}

}  // namespace dn
