// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "core/DimPlacement.h"

#include <algorithm>
#include <cmath>

#include "core/Blocks.h"

namespace dn {

namespace {

ON_3dVector levelPart(const ON_3dVector& v, const ON_3dVector& up) { return v - (v * up) * up; }

// The upright plane through `at` along `along`, turned so that it is read from the viewer's side (with no view known,
// from the front or the right, as the Front and Right views are).
ON_Plane uprightPlane(const ON_3dPoint& at, ON_3dVector along, const ON_Plane& cplane, const std::optional<ON_3dVector>& look)
{
    const ON_3dVector up = cplane.zaxis;
    const double towards = look ? ON_CrossProduct(along, up) * *look : 0;
    if (std::abs(towards) > 1e-6) {
        if (towards > 0) along = -along;
    } else if (along * cplane.xaxis < -1e-9 || (std::abs(along * cplane.xaxis) <= 1e-9 && along * cplane.yaxis < 0)) {
        along = -along;
    }
    return ON_Plane(at, along, up);
}

bool holds(ON_BoundingBox box, const ON_3dPoint& p, double tol)
{
    if (!box.IsValid()) return false;
    const ON_3dVector grow(tol, tol, tol);
    box.m_min -= grow, box.m_max += grow;
    return box.IsPointIn(p);
}

}  // namespace

const char* dimPlaneModeName(DimPlaneMode m)
{
    return m == DimPlaneMode::Flat ? "Flat" : m == DimPlaneMode::Upright ? "Upright" : "Auto";
}

ON_3dPoint rayOnPlane(const DimCursor& cursor, const ON_Plane& plane)
{
    double t = 0;
    if (!cursor.ray || !ON_Intersect(*cursor.ray, plane, &t) || !(t > 0 || cursor.parallel)) return ON_3dPoint::UnsetPoint;
    return cursor.ray->PointAt(t);
}

bool choosesDimPlane(const ON_Plane& cplane, const std::optional<ON_3dVector>& look)
{
    if (std::abs(cplane.zaxis.z) < 1 - 1e-9) return false;
    if (!look) return true;
    ON_3dVector d = *look;
    return !d.Unitize() || std::abs(d * cplane.zaxis) < 1 - 1e-6;
}

std::vector<UprightFace> uprightFacesAt(const Document& doc, const ON_3dVector& up, const ON_3dPoint& p1, const ON_3dPoint& p2)
{
    std::vector<UprightFace> out;
    const double tol = std::max(doc.absoluteTolerance(), 1e-9);
    auto take = [&](const ON_Plane& pl, const ON_BoundingBox* box, const std::vector<ON_3dPoint>& corners) {
        if (std::abs(pl.zaxis * up) > 1e-3) return;
        auto on = [&](const ON_3dPoint& p) { return std::abs(pl.DistanceTo(p)) <= 2 * tol && (!box || holds(*box, p, 2 * tol)); };
        const bool a = on(p1), b = on(p2);
        if (!a && !b) return;
        UprightFace f;
        f.along = ON_CrossProduct(up, pl.zaxis);
        if (!f.along.Unitize()) return;
        f.both = a && b;
        for (const ON_3dPoint& q : corners) {
            const double s = (q - p1) * f.along;
            f.ahead = f.ahead || s > 2 * tol;
            f.behind = f.behind || s < -2 * tol;
        }
        out.push_back(f);
    };
    auto brep = [&](const ON_Brep& b) {
        if (const ON_BoundingBox all = b.BoundingBox(); !holds(all, p1, 2 * tol) && !holds(all, p2, 2 * tol)) return;
        for (int i = 0; i < b.m_F.Count(); ++i) {
            const ON_BrepFace& f = b.m_F[i];
            if (f.m_face_index < 0) continue;
            const ON_BoundingBox box = f.BoundingBox();
            if (!holds(box, p1, 2 * tol) && !holds(box, p2, 2 * tol)) continue;
            ON_Plane pl;
            if (!f.IsPlanar(&pl, tol)) continue;
            std::vector<ON_3dPoint> corners;
            for (int l = 0; l < f.LoopCount(); ++l)
                if (const ON_BrepLoop* loop = f.Loop(l))
                    for (int t = 0; t < loop->TrimCount(); ++t)
                        if (const ON_BrepTrim* trim = loop->Trim(t))
                            for (int k = 0; k < 2; ++k)
                                if (const ON_BrepVertex* v = trim->Vertex(k)) corners.push_back(v->point);
            take(pl, &box, corners);
        }
    };
    for (const Object& o : doc.objects()) {
        if (!o.geometry || !doc.isVisible(o)) continue;
        if (const auto* b = ON_Brep::Cast(o.geometry.get())) brep(*b);
        else if (const auto* d = ON_Dimension::Cast(o.geometry.get())) take(d->Plane(), nullptr, {});  // on with a row of dimensions
        else if (const auto* ref = ON_InstanceRef::Cast(o.geometry.get()); ref && (holds(ref->m_bbox, p1, 2 * tol) || holds(ref->m_bbox, p2, 2 * tol)))
            for (const BlockPiece& piece : blockPieces(doc, o))
                if (const auto* pb = ON_Brep::Cast(piece.geometry.get())) {
                    ON_Brep moved(*pb);
                    if (moved.Transform(piece.xf)) brep(moved);
                }
    }
    return out;
}

DimPlacement placeDimension(DimKind kind, DimPlaneMode mode, const ON_Plane& cplane, const ON_3dPoint& p1, const ON_3dPoint& p2,
                            const DimCursor& cursor, const std::vector<UprightFace>& faces, double tolerance)
{
    DimPlacement out;
    const double tol = std::max(tolerance, 1e-9);
    const ON_3dVector up = cplane.zaxis, v = p2 - p1, w = levelPart(v, up);
    const double rise = std::abs(v * up), run = w.Length();
    std::optional<ON_3dVector> look = cursor.look;
    if (look && !look->Unitize()) look.reset();
    const bool byRay = cursor.ray && !cursor.exact;
    const bool free = byRay || (cursor.ray && cursor.loose);  // where the cursor is says which plane, not a snap
    const bool oneFace = std::any_of(faces.begin(), faces.end(), [](const UprightFace& f) { return f.both; });

    // One above the other: upright, only the way it stands out is open. (Nearly so, on no common wall: their height.)
    out.height = kind != DimKind::Horizontal && rise > tol &&
                 (run <= tol || (kind != DimKind::Aligned && rise > 5 * run && !oneFace));
    if (out.height) {
        out.upright = true;
        out.kind = kind == DimKind::Aligned ? DimKind::Aligned : DimKind::Vertical;
        struct Way {
            ON_3dVector dir;
            double worth;
        };
        std::vector<Way> ways;
        for (const ON_3dVector& a : {-cplane.xaxis, cplane.xaxis, cplane.yaxis, -cplane.yaxis}) ways.push_back({a, 0});
        for (const UprightFace& f : faces) {
            if (!f.both) continue;
            // Along the wall both points are on; away from where it goes on, when it ends here.
            const bool oneSided = f.ahead != f.behind;
            ways.push_back({f.along, 0.6 + (oneSided && f.behind ? 0.4 : 0)});
            ways.push_back({-f.along, 0.6 + (oneSided && f.ahead ? 0.4 : 0)});
        }
        const Way* best = nullptr;
        double bestScore = -1e300, offset = 0;
        const ON_3dVector off = cursor.point.IsValid() ? levelPart(cursor.point - p1, up) : ON_3dVector::ZeroVector;
        for (const Way& way : ways) {
            double score = 0, s = 0;
            if (byRay) {
                const ON_3dPoint hit = rayOnPlane(cursor, ON_Plane(p1, way.dir, up));
                if (!hit.IsValid()) continue;
                s = (hit - p1) * way.dir;
                if (!(s > 0)) continue;
                const ON_3dVector n = ON_CrossProduct(way.dir, up);
                const double facing = look ? std::abs(n * *look) : 1;
                if (facing < 0.05) continue;  // edge on: the cursor says nothing there
                score = facing + way.worth;
            } else {
                s = off * way.dir;
                // With nothing to tell the side: to the left (-x), else the front (-y).
                score = (off.Length() > tol ? s / off.Length() : 0) + 1e-6 * way.worth - 1e-8 * (way.dir * cplane.xaxis + 0.5 * (way.dir * cplane.yaxis));
            }
            if (score > bestScore + 1e-12) best = &way, bestScore = score, offset = s;
        }
        const ON_3dVector dir = best ? best->dir : ON_3dVector(-cplane.xaxis);
        if (!(offset > tol)) offset = 1;
        out.plane = uprightPlane(p1, dir, cplane, look);
        out.linePoint = p1 + offset * dir + ((v * up) / 2) * up;
        return out;
    }

    ON_3dVector along = w;
    if (!along.Unitize()) along = cplane.xaxis;
    // Points at different depths by a wall (one on it, one on something in front): its direction, as an elevation shows.
    if (kind != DimKind::Aligned && !oneFace)
        for (const UprightFace& f : faces) {
            const double c = f.along * along;
            if (std::abs(c) > std::cos(20 * ON_PI / 180)) {
                along = c > 0 ? f.along : -f.along;
                break;
            }
        }
    const bool level = rise <= tol;
    const bool onPlane = std::abs(cplane.DistanceTo(p1)) <= tol && std::abs(cplane.DistanceTo(p2)) <= tol;
    out.upright = !level || !onPlane;
    if (level && look && std::abs(*look * up) > 0.97) out.upright = false;  // seen from nearly above
    if (level && out.upright && free && run > tol) {
        // Pulled level, away from the points (the user, 2026-12-28): the cursor is beside what the points sweep going up or
        // down, and within what they sweep going out level; or straight out from their middle. Else it stands up.
        auto along01 = [&](const ON_Plane& pl) -> std::optional<double> {  // where along the points, 0 to 1 between them
            const ON_3dPoint hit = rayOnPlane(cursor, pl);
            if (!hit.IsValid()) return std::nullopt;
            return (hit - p1) * along / run;
        };
        auto beyond = [](double s) { return std::max({-s, s - 1, 0.0}); };
        auto offMiddle = [](double s) { return std::abs(2 * s - 1); };
        ON_3dVector way = cursor.ray->Direction();
        if (way.Unitize() && std::abs(way * up) > 0.1) {  // else the level plane is seen edge on
            const auto stood = along01(ON_Plane(p1, along, up)), flat = along01(ON_Plane(p1, along, ON_CrossProduct(up, along)));
            const ON_3dVector n = ON_CrossProduct(along, up);
            const bool edgeOn = std::abs(n * way) < 0.05;
            if (flat && (edgeOn || !stood || (beyond(*stood) > 0.15 && beyond(*flat) < 0.5 * beyond(*stood)) ||
                         (offMiddle(*stood) > 0.3 && offMiddle(*flat) < 0.35 * offMiddle(*stood)))) out.upright = false;
        }
    }
    if (level && !free && cursor.point.IsValid()) {
        // A point given: the plane it lies in, with the two points.
        const ON_3dVector q = cursor.point - p1;
        const double above = std::abs(q * up), beside = std::abs(levelPart(q, up) * ON_CrossProduct(up, along));
        if (std::max(above, beside) > tol) {
            // A snap may lie anywhere behind the cursor: it changes the plane only when it is truly in the other one.
            const double sure = cursor.ray ? 0.05 : 1;
            if (out.upright && above <= sure * beside && above < beside) out.upright = false;
            else if (!out.upright && beside <= sure * above) out.upright = true;
        }
    }
    if (level && kind == DimKind::Vertical) out.upright = false;  // no height to measure
    if (mode != DimPlaneMode::Auto) out.upright = mode == DimPlaneMode::Upright;
    out.kind = kind;
    if (out.upright) {
        out.plane = uprightPlane(p1, along, cplane, look);
        if (kind == DimKind::Auto && level) out.kind = DimKind::Horizontal;
    } else {
        out.plane = cplane;
        if (!onPlane) out.plane.SetOrigin(cplane.origin + ((p1 - cplane.origin) * up) * up);
    }
    out.linePoint = cursor.point;
    // On the construction plane itself the cursor's point is already right (Ortho, Grid Snap).
    const bool elsewhere = !byRay && free && cursor.point.IsValid() && std::abs(out.plane.DistanceTo(cursor.point)) > tol;
    if (elsewhere || (byRay && (out.upright || !onPlane)))
        if (const ON_3dPoint hit = rayOnPlane(cursor, out.plane); hit.IsValid()) out.linePoint = hit;
    return out;
}

std::unique_ptr<ON_DimLinear> makePlacedDimension(const DimPlacement& at, const ON_3dPoint& p1, const ON_3dPoint& p2)
{
    if (!at.linePoint.IsValid()) return nullptr;
    return makeLinearDimension(at.kind, at.plane, at.plane.ClosestPointTo(p1), at.plane.ClosestPointTo(p2), at.linePoint);
}

}  // namespace dn
