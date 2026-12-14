// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "HoleEdit.h"

#include <algorithm>
#include <cmath>

#include "core/CurveMath.h"
#include "core/CurveTools.h"
#include "core/Hole.h"
#include "core/Untrim.h"

namespace dn {

namespace {

std::unique_ptr<ON_Curve> loopCurve(const ON_BrepLoop& L, double tol)
{
    std::vector<std::unique_ptr<ON_Curve>> parts;
    for (int i = 0; i < L.TrimCount(); ++i) {
        const ON_BrepTrim* t = L.Trim(i);
        const ON_BrepEdge* e = t ? t->Edge() : nullptr;
        if (!e) continue;
        std::unique_ptr<ON_Curve> c(e->DuplicateCurve());
        if (t->m_bRev3d) c->Reverse();
        parts.push_back(std::move(c));
    }
    if (parts.empty()) return nullptr;
    if (parts.size() == 1) return std::move(parts[0]);
    std::vector<const ON_Curve*> ptrs;
    for (const auto& p : parts) ptrs.push_back(p.get());
    JoinResult j = joinCurves(ptrs, 10 * tol);
    if (j.curves.size() != 1) return nullptr;
    return std::move(j.curves[0]);
}

double distanceToCurve(const ON_Curve& c, const ON_3dPoint& p) { return c.PointAt(closestParameter(c, p)).DistanceTo(p); }

// The edge (on a hole) passing through p.
int holeEdgeNear(const ON_Brep& b, const ON_3dPoint& p, double tol)
{
    for (int i = 0; i < b.m_E.Count(); ++i) {
        const ON_BrepEdge& e = b.m_E[i];
        bool onHole = false;
        for (int k = 0; k < e.TrimCount(); ++k)
            if (const ON_BrepTrim* t = e.Trim(k); t && t->Loop() && t->Loop()->m_type == ON_BrepLoop::inner) onHole = true;
        if (!onHole || !e.EdgeCurveOf()) continue;
        if (distanceToCurve(*e.EdgeCurveOf(), p) <= 10 * tol) return i;
    }
    return -1;
}

// Batch 30C (docs/commands/ai_native_schema.md): a round hole in a cylindrical face, its wall a cylinder (a cross hole
// in a shaft, as RoundHole cuts it there). Kept as the circle square to the hole's axis where the hole starts (its rim's
// point furthest out), going in along the axis: cutHole cuts the same hole again from that.
// Batch 32A: the hole from its face F, its lining's faces and the trims on F round its mouth (the loop's, or, where the
// cylinder's seam runs through the mouth and splits it into F's outline, those found from the wall).
std::optional<HoleShape> curvedHoleOf(const ON_Brep& b, const ON_BrepFace& F, const std::vector<int>& walls,
                                      const std::vector<const ON_BrepTrim*>& mouth, double tol, std::string& why);

std::optional<HoleShape> curvedHoleAt(const ON_Brep& b, const ON_BrepLoop& L, double tol, std::string& why)
{
    const ON_BrepFace& F = b.m_F[L.m_fi];
    const HoleLining lining = holeLining(b, L.m_loop_index);
    if (!lining.ok || lining.walls.empty()) {
        why = "That is not a hole through or into the solid.";
        return std::nullopt;
    }
    std::vector<const ON_BrepTrim*> mouth;
    for (int i = 0; i < L.TrimCount(); ++i)
        if (L.Trim(i)) mouth.push_back(L.Trim(i));
    return curvedHoleOf(b, F, lining.walls, mouth, tol, why);
}

// Batch 32A (docs/commands/ai_native_features.md): a round hole whose mouth the cylinder's seam runs through (a RoundHole
// drilled where the shaft's seam is: its mouth is part of the face's outline, not a hole in it). From any of its edges:
// the wall (cylinders of one axis and radius, round the picked edge), its flat bottom, and the trims where it meets the
// shaft's face.
std::optional<HoleShape> curvedHoleByEdge(const ON_Brep& b, int edge, double tol, std::string& why)
{
    const ON_BrepEdge& e = b.m_E[edge];
    auto cylOf = [&](int f, ON_Cylinder& c) { return f >= 0 && b.m_F[f].SurfaceOf() && b.m_F[f].SurfaceOf()->IsCylinder(&c, 10 * tol); };
    auto sameCyl = [&](const ON_Cylinder& a, const ON_Cylinder& c) {
        ON_3dVector x = a.Axis(), y = c.Axis();
        x.Unitize(), y.Unitize();
        if (std::abs(std::abs(x * y) - 1) > 1e-6 || std::abs(a.circle.radius - c.circle.radius) > 10 * tol) return false;
        const ON_3dVector d = c.circle.plane.origin - a.circle.plane.origin;
        return (d - (d * x) * x).Length() <= 10 * tol;
    };
    // The faces on the edge; the wall is the smaller cylinder (or the only one, on its seam or its bottom).
    std::vector<int> faces;
    for (int k = 0; k < e.TrimCount(); ++k)
        if (const ON_BrepTrim* t = e.Trim(k)) faces.push_back(t->FaceIndexOf());
    int wall = -1;
    ON_Cylinder wc;
    for (int f : faces) {
        ON_Cylinder c;
        if (cylOf(f, c) && (wall < 0 || c.circle.radius < wc.circle.radius)) wall = f, wc = c;
    }
    if (wall < 0) {
        why = "That edge is not on a hole.";
        return std::nullopt;
    }
    // The wall's faces (one cylinder) and its bottoms; the shaft's face where it meets something else round.
    std::vector<int> walls{wall};
    std::vector<const ON_BrepTrim*> mouth;
    int shaft = -1;
    for (size_t i = 0; i < walls.size(); ++i) {
        const ON_BrepFace& w = b.m_F[walls[i]];
        ON_Cylinder here;
        const bool isWall = cylOf(walls[i], here) && sameCyl(here, wc);
        for (int li = 0; li < w.LoopCount(); ++li)
            for (int ti = 0; ti < w.Loop(li)->TrimCount(); ++ti) {
                const ON_BrepTrim* t = w.Loop(li)->Trim(ti);
                const ON_BrepEdge* we = t ? t->Edge() : nullptr;
                if (!we) continue;
                for (int k = 0; k < we->TrimCount(); ++k) {
                    const ON_BrepTrim* o = we->Trim(k);
                    if (!o || o == t) continue;
                    const int of = o->FaceIndexOf();
                    if (std::find(walls.begin(), walls.end(), of) != walls.end()) continue;
                    ON_Cylinder c;
                    ON_Plane pl;
                    if (cylOf(of, c) && sameCyl(c, wc)) {
                        walls.push_back(of);
                    } else if (isWall && cylOf(of, c) && c.circle.radius > wc.circle.radius + 10 * tol) {
                        if (shaft < 0) shaft = of;
                        ON_Cylinder sc;
                        if (of == shaft || (cylOf(shaft, sc) && sameCyl(sc, c))) mouth.push_back(o);
                    } else if (isWall && b.m_F[of].SurfaceOf() && b.m_F[of].SurfaceOf()->IsPlanar(&pl, tol)) {
                        walls.push_back(of);  // its bottom
                    } else if (!isWall) {
                        why = "That is not a straight round hole (a cylinder wall, a flat bottom).";
                        return std::nullopt;
                    }
                }
            }
        if (walls.size() > 16) break;
    }
    if (shaft < 0 || mouth.empty()) {
        why = "That edge is not on a hole.";
        return std::nullopt;
    }
    // Only the mouth's trims on the shaft's face given as F (the others, across its seam, are on its other faces: the
    // rim's points are taken from all of them).
    return curvedHoleOf(b, b.m_F[shaft], walls, mouth, tol, why);
}

std::optional<HoleShape> curvedHoleOf(const ON_Brep& b, const ON_BrepFace& F, const std::vector<int>& walls,
                                      const std::vector<const ON_BrepTrim*>& mouth, double tol, std::string& why)
{
    ON_Cylinder face;
    if (!F.SurfaceOf()->IsCylinder(&face, 10 * tol)) {
        why = "That hole is in a curved face that is not a cylinder: holes are edited in planar faces and, round ones, in "
              "cylindrical faces.";
        return std::nullopt;
    }
    struct {
        std::vector<int> walls;
    } lining{walls};
    // The wall: a cylinder (the hole's axis and radius); a flat bottom square to it makes it blind.
    std::optional<ON_Cylinder> wall;
    std::vector<int> bottoms;
    for (int w : lining.walls) {
        const ON_Surface* ws = b.m_F[w].SurfaceOf();
        ON_Cylinder c;
        ON_Plane pl;
        if (ws && ws->IsCylinder(&c, 10 * tol)) {
            if (wall && (std::abs(c.circle.radius - wall->circle.radius) > 10 * tol ||
                         std::abs(std::abs(c.Axis() * wall->Axis()) - 1) > 1e-6)) {
                why = "Only straight round holes (one cylinder wall) can be edited in a cylindrical face.";
                return std::nullopt;
            }
            wall = c;
        } else if (ws && ws->IsPlanar(&pl, tol)) {
            bottoms.push_back(w);
        } else {
            why = "Only straight round holes (a cylinder wall, a flat bottom) can be edited in a cylindrical face.";
            return std::nullopt;
        }
    }
    if (!wall) {
        why = "Only round holes can be edited in a cylindrical face (this one's wall is not a cylinder).";
        return std::nullopt;
    }
    ON_3dVector axis = wall->Axis();
    axis.Unitize();
    const ON_3dPoint onAxis = wall->circle.plane.origin;
    // The rim's points: the hole goes in against the face's outward normal there.
    std::vector<ON_3dPoint> rim;
    for (const ON_BrepTrim* t : mouth)
        if (const ON_BrepEdge* e = t ? t->Edge() : nullptr)
            for (int k = 0; k <= 16; ++k) rim.push_back(e->PointAt(e->Domain().ParameterAt(k / 16.0)));
    if (rim.empty()) {
        why = "The hole's outline could not be found.";
        return std::nullopt;
    }
    // The face's normal on the rim (a trim's own surface parameters: openNURBS has no closest point on a surface).
    const ON_2dPoint uv = mouth.front()->PointAtStart();
    const ON_BrepFace& onF = *mouth.front()->Face();  // the face the trim is on (one of the shaft's faces)
    ON_3dVector out = onF.SurfaceOf()->NormalAt(uv.x, uv.y);
    if (onF.m_bRev) out = -out;
    if (b.SolidOrientation() == -1) out = -out;
    if (axis * out > 0) axis = -axis;  // into the solid
    // Where the hole starts along its axis: its rim's point furthest out.
    double start = ON_DBL_MAX;
    for (const ON_3dPoint& p : rim) start = std::min(start, (p - onAxis) * axis);
    HoleShape h;
    h.curved = true;
    h.plane = ON_Plane(onAxis + start * axis, -axis);  // normal out of the solid
    h.dir = axis;
    for (int w : bottoms) {
        ON_Plane pl;
        b.m_F[w].SurfaceOf()->IsPlanar(&pl, tol);
        if (std::abs(std::abs(pl.zaxis * axis) - 1) > 1e-6) {
            why = "Only straight round holes (a flat bottom square to the hole) can be edited in a cylindrical face.";
            return std::nullopt;
        }
        h.depth = std::max(h.depth, (pl.origin - h.plane.origin) * axis);
    }
    auto circle = std::make_unique<ON_ArcCurve>(ON_Circle(h.plane, wall->circle.radius));
    h.profile = std::shared_ptr<const ON_Curve>(circle.release());
    const ON_BrepEdge* first = mouth.front()->Edge();
    h.marker = first ? first->PointAt(first->Domain().Mid()) : rim.front();
    h.centre = h.plane.origin;
    h.turnAxis = face.Axis();
    h.turnAxis.Unitize();
    h.axisPoint = face.circle.plane.origin;
    return h;
}

}  // namespace

std::optional<HoleShape> holeAt(const ON_Brep& b, int edge, double tol, std::string& why)
{
    if (!b.IsSolid()) {
        why = "Holes are edited in closed solids.";
        return std::nullopt;
    }
    if (edge < 0 || edge >= b.m_E.Count()) {
        why = "Click the edge of a hole.";
        return std::nullopt;
    }
    const ON_BrepEdge& e = b.m_E[edge];
    const ON_BrepLoop* L = nullptr;
    for (int k = 0; k < e.TrimCount() && !L; ++k)
        if (const ON_BrepTrim* t = e.Trim(k); t && t->Loop() && t->Loop()->m_type == ON_BrepLoop::inner) L = t->Loop();
    if (!L) return curvedHoleByEdge(b, edge, tol, why);  // batch 32A: a round hole in a shaft, its mouth across the seam
    const ON_BrepFace& F = b.m_F[L->m_fi];
    HoleShape h;
    if (!F.SurfaceOf()) {
        why = "The hole's face has no surface.";
        return std::nullopt;
    }
    if (!F.SurfaceOf()->IsPlanar(&h.plane, tol)) return curvedHoleAt(b, *L, tol, why);  // batch 30C
    if (F.m_bRev) h.plane.Flip();
    if (b.SolidOrientation() == -1) h.plane.Flip();
    h.dir = -h.plane.zaxis;
    const HoleLining lining = holeLining(b, L->m_loop_index);
    if (!lining.ok || lining.walls.empty()) {
        why = "That is not a hole through or into the solid.";
        return std::nullopt;
    }
    auto profile = loopCurve(*L, tol);
    if (!profile || !profile->IsClosed()) {
        why = "The hole's outline could not be found.";
        return std::nullopt;
    }
    // Straight: every edge of the lining lies over the outline (seen along the normal); a flat bottom square to it
    // makes it blind.
    const ON_3dVector n = h.plane.zaxis;
    for (int w : lining.walls) {
        const ON_BrepFace& f = b.m_F[w];
        ON_Plane fp;
        if (f.SurfaceOf() && f.SurfaceOf()->IsPlanar(&fp, tol) && std::abs(std::abs(fp.zaxis * n) - 1) < 1e-9) {
            for (int li = 0; li < f.LoopCount(); ++li)
                for (int ti = 0; ti < f.Loop(li)->TrimCount(); ++ti)
                    if (const ON_BrepEdge* fe = f.Loop(li)->Trim(ti)->Edge())
                        h.depth = std::max(h.depth, (fe->PointAtStart() - h.plane.origin) * h.dir);
        }
        for (int li = 0; li < f.LoopCount(); ++li)
            for (int ti = 0; ti < f.Loop(li)->TrimCount(); ++ti) {
                const ON_BrepEdge* fe = f.Loop(li)->Trim(ti)->Edge();
                if (!fe) continue;
                for (int s = 0; s <= 4; ++s) {
                    const ON_3dPoint p = fe->PointAt(fe->Domain().ParameterAt(s / 4.0));
                    const ON_3dPoint q = p - ((p - h.plane.origin) * n) * n;
                    if (distanceToCurve(*profile, q) > 20 * tol) {
                        why = "Only straight holes (walls square to the face) can be edited this time.";
                        return std::nullopt;
                    }
                }
            }
    }
    const ON_BrepEdge* first = L->Trim(0)->Edge();
    h.marker = first ? first->PointAt(first->Domain().Mid()) : profile->PointAtStart();
    h.centre = profile->BoundingBox().Center();
    h.profile = std::shared_ptr<const ON_Curve>(profile.release());
    h.turnAxis = h.plane.zaxis;
    return h;
}

HoleEditResult placeHoles(const ON_Brep& b, const std::vector<HoleShape>& holes, const std::vector<ON_Xform>& places,
                          bool keep, double tol)
{
    HoleEditResult r;
    auto cur = std::make_unique<ON_Brep>(b);
    if (!keep)
        for (const HoleShape& h : holes) {
            const int e = holeEdgeNear(*cur, h.marker, tol);
            UntrimResult filled = e >= 0 ? untrimAtEdge(*cur, e, true, tol) : UntrimResult{};
            if (!filled.brep) {
                r.why = filled.why.empty() ? "A hole could not be taken out of its place." : filled.why;
                return r;
            }
            cur = std::move(filled.brep);
        }
    // Batch 30C: a round through hole across a shaft; one placed on a line such a hole already takes (turned half a turn
    // round the shaft) is the same hole, left out. Only holes that stay (copies, arrays): a moved hole's old place is filled.
    std::vector<ON_Line> through;
    for (const HoleShape& h : holes)
        if (keep && h.curved && h.depth <= 0) through.emplace_back(h.centre, h.centre + h.dir);
    auto taken = [&](const ON_3dPoint& at, const ON_3dVector& dir) {
        for (const ON_Line& l : through) {
            ON_3dVector d = l.Direction();
            d.Unitize();
            if (std::abs(std::abs(d * dir) - 1) > 1e-6) continue;
            const ON_3dVector off = at - l.from;
            if ((off - (off * d) * d).Length() <= 10 * tol) return true;
        }
        return false;
    };
    for (const ON_Xform& x : places)
        for (const HoleShape& h : holes) {
            std::unique_ptr<ON_Curve> moved(h.profile->DuplicateCurve());
            moved->Transform(x);
            ON_3dVector dir = x * h.dir;
            if (h.curved && h.depth <= 0) {
                ON_3dVector unitDir = dir;
                unitDir.Unitize();
                const ON_3dPoint at = x * h.centre;
                if (taken(at, unitDir)) {
                    ++r.skipped;
                    continue;
                }
                through.emplace_back(at, at + unitDir);
            }
            HoleResult cut = cutHole(*cur, *moved, dir, h.depth, tol);
            if (!cut.brep) {
                r.why = cut.why;
                return r;
            }
            cur = std::move(cut.brep);
            ++r.made;
        }
    r.brep = std::move(cur);
    return r;
}

}  // namespace dn
