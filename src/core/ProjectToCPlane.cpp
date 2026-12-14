// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "ProjectToCPlane.h"

#include <algorithm>
#include <cmath>
#include <optional>

namespace dn {

namespace {

// The points along a flattened curve that lies on one line: its two ends on that line (a circle standing upright
// pressed flat runs to and fro along it; the segment it covers is what is kept).
std::unique_ptr<ON_Curve> asSegment(const ON_Curve& c, double tol)
{
    std::vector<ON_3dPoint> pts;
    const ON_Interval d = c.Domain();
    for (int i = 0; i <= 256; ++i) pts.push_back(c.PointAt(d.ParameterAt(i / 256.0)));
    // The line: from the first point towards the one farthest from it.
    ON_3dPoint a = pts.front(), far = a;
    for (const auto& p : pts)
        if (p.DistanceTo(a) > far.DistanceTo(a)) far = p;
    ON_3dVector dir = far - a;
    if (!dir.Unitize()) return nullptr;
    double lo = 0, hi = 0;
    for (const auto& p : pts) {
        const double t = (p - a) * dir;
        lo = std::min(lo, t), hi = std::max(hi, t);
    }
    if (hi - lo <= tol) return nullptr;
    return std::make_unique<ON_LineCurve>(a + lo * dir, a + hi * dir);
}

// Whether the curve lies on one straight line (it may run back along it, which openNURBS's IsLinear does not
// allow): its polyline points or control points all on the line through the two farthest apart.
bool onOneLine(const ON_Curve& c, double tol)
{
    std::vector<ON_3dPoint> pts;
    if (const auto* pl = ON_PolylineCurve::Cast(&c))
        for (int i = 0; i < pl->PointCount(); ++i) pts.push_back(pl->m_pline[i]);
    else if (const auto* n = ON_NurbsCurve::Cast(&c))
        for (int i = 0; i < n->CVCount(); ++i) {
            ON_3dPoint p;
            n->GetCV(i, p);
            pts.push_back(p);
        }
    else return c.IsLinear(tol);
    if (pts.size() < 2) return false;
    const ON_3dPoint a = pts.front();
    ON_3dPoint far = a;
    for (const auto& p : pts)
        if (p.DistanceTo(a) > far.DistanceTo(a)) far = p;
    const ON_Line line(a, far);
    if (line.Length() <= tol) return false;
    for (const auto& p : pts)
        if (line.DistanceTo(p, false) > tol) return false;
    return true;
}

}  // namespace

Flattened flattenOnto(const ON_Geometry& g, const ON_Plane& plane, double tol, std::unique_ptr<ON_Geometry>& out)
{
    out.reset();
    if (ON_Brep::Cast(&g) || ON_Surface::Cast(&g) || ON_Extrusion::Cast(&g)) return Flattened::Skipped;
    ON_Xform press;
    press.PlanarProjection(plane);
    if (const auto* c = ON_Curve::Cast(&g)) {
        std::unique_ptr<ON_Curve> flat;
        if (const auto* arc = ON_ArcCurve::Cast(c); arc && std::abs(std::abs(arc->m_arc.plane.zaxis * plane.zaxis) - 1) < 1e-9) {
            // Parallel to the plane: only moved onto it, still a circle or arc.
            ON_Xform move;
            move.Translation(plane.ClosestPointTo(arc->m_arc.Center()) - arc->m_arc.Center());
            flat.reset(arc->DuplicateCurve());
            flat->Transform(move);
        } else if (const auto* pl = ON_PolylineCurve::Cast(c)) {
            ON_3dPointArray pts;
            for (int i = 0; i < pl->PointCount(); ++i) {
                const ON_3dPoint p = press * pl->m_pline[i];
                if (pts.Count() == 0 || pts[pts.Count() - 1].DistanceTo(p) > tol) pts.Append(p);
            }
            if (pts.Count() >= 2) flat = std::make_unique<ON_PolylineCurve>(pts);
        } else if (const auto* line = ON_LineCurve::Cast(c)) {
            flat = std::make_unique<ON_LineCurve>(press * line->m_line.from, press * line->m_line.to);
        } else {
            auto* n = new ON_NurbsCurve;
            if (!c->GetNurbForm(*n) || !n->Transform(press)) {
                delete n;
                return Flattened::Skipped;
            }
            flat.reset(n);
        }
        if (!flat) return Flattened::Point;
        ON_BoundingBox bb;
        flat->GetBoundingBox(bb);
        if (bb.Diagonal().Length() <= tol) return Flattened::Point;
        // Fallen onto one line (an upright circle, a wall's outline seen from above): that segment.
        if (!ON_LineCurve::Cast(flat.get()) && onOneLine(*flat, tol)) {
            flat = asSegment(*flat, tol);
            if (!flat) return Flattened::Point;
        }
        out = std::move(flat);
        return Flattened::Done;
    }
    std::unique_ptr<ON_Geometry> moved(ON_Geometry::Cast(g.Duplicate()));
    if (!moved) return Flattened::Skipped;
    // A text, dimension or hatch lying parallel to the plane is only moved onto it (pressing would squash nothing,
    // and keeps its pattern and letters as they are).
    std::optional<ON_Plane> own;
    if (const auto* a = ON_Annotation::Cast(moved.get())) own = a->Plane();
    else if (const auto* h = ON_Hatch::Cast(moved.get())) own = h->Plane();
    if (own && std::abs(std::abs(own->zaxis * plane.zaxis) - 1) < 1e-9) {
        ON_Xform move;
        move.Translation(plane.ClosestPointTo(own->origin) - own->origin);
        if (!moved->Transform(move)) return Flattened::Skipped;
        out = std::move(moved);
        return Flattened::Done;
    }
    if (auto* h = ON_Hatch::Cast(moved.get())) h->ScalePattern(press);
    if (!moved->Transform(press)) return Flattened::Skipped;
    out = std::move(moved);
    return Flattened::Done;
}

}  // namespace dn
