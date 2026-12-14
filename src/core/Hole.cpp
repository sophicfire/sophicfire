// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "Hole.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>

#include "core/Boolean.h"
#include "core/CurveMath.h"
#include "core/CurveTools.h"
#include "core/SurfaceIntersect.h"
#include "core/SurfaceTools.h"

namespace dn {

namespace {

// Where the line through p along dir first meets the solid, as a distance along dir (nothing if it misses).
std::optional<double> firstHit(const ON_Brep& solid, const ON_3dPoint& p, const ON_3dVector& dir, double reach, double tol)
{
    ON_LineCurve line(ON_Line(p - dir * reach, p + dir * reach));
    std::optional<double> best;
    for (const ON_3dPoint& q : intersectCurveBrep(line, solid, tol)) {
        const double s = (q - p) * dir;
        if (!best || s < *best) best = s;
    }
    return best;
}

}  // namespace

ON_3dVector inwardAt(const ON_Brep& solid, int face, const ON_3dPoint& at)
{
    if (face < 0 || face >= solid.m_F.Count()) return ON_3dVector::UnsetVector;
    const ON_BrepFace& f = solid.m_F[face];
    double u = 0, v = 0;
    const ON_Surface* srf = f.SurfaceOf();
    if (!srf) return ON_3dVector::UnsetVector;
    nearestOnSurface(*srf, at, u, v);
    ON_3dVector n = srf->NormalAt(u, v);
    if (f.m_bRev) n = -n;
    if (solid.SolidOrientation() == -1) n = -n;
    n.Unitize();
    return -n;
}

ON_3dVector holeDirection(const ON_Brep& solid, const ON_Curve& profile, double tol)
{
    ON_Plane pl;
    if (!profile.IsPlanar(&pl, tol)) return ON_3dVector::UnsetVector;
    ON_3dVector n = pl.zaxis;
    n.Unitize();
    if ((solid.BoundingBox().Center() - pl.origin) * n < 0) n = -n;
    return n;
}

// Batch 33C: the edges' curves the Boolean approximated (a hole's rim where a plane meets the cylinder came back as a
// NURBS of some 95 points instead of a circle) put back as true arcs and lines where they are one within the tolerance,
// so a circle is a circle again for what reads it (lighter to measure and to save). Each curve is replaced only when it
// starts, ends and runs the same way; nothing is kept unless the polysurface stays valid. The trims in the faces' (u, v)
// are left as they are (an exact trim made a later Boolean tangent to the hole fail to join).
void trueArcsAndLines(ON_Brep& b, double tol)
{
    auto simpler = [&](const ON_Curve& c, double t) -> ON_Curve* {
        const auto* n = ON_NurbsCurve::Cast(&c);
        if (!n || n->CVCount() <= 4) return nullptr;  // already light (lines, arcs, small NURBS)
        ON_Curve* out = nullptr;
        ON_Arc arc;
        ON_Line line(c.PointAtStart(), c.PointAtEnd());
        if (c.IsLinear(t) && line.Length() > t) {
            out = new ON_LineCurve(line);
        } else if (c.IsArc(nullptr, &arc, t)) {
            if (c.IsClosed() && arc.IsCircle()) {
                // Started where the curve starts and turning its way.
                ON_3dVector x = c.PointAtStart() - arc.Center();
                ON_3dVector z = arc.plane.zaxis;
                if (ON_CrossProduct(x, c.TangentAt(c.Domain()[0])) * z < 0) z = -z;
                if (!x.Unitize()) return nullptr;
                const ON_Plane pl(arc.Center(), x, ON_CrossProduct(z, x));
                arc = ON_Arc(ON_Circle(pl, arc.Radius()), 2 * ON_PI);
            }
            out = new ON_ArcCurve(arc);
        }
        if (!out) return nullptr;
        out->SetDomain(c.Domain()[0], c.Domain()[1]);
        // The same ends and the same way round (a closed circle starts where the old one did).
        bool same = out->PointAtStart().DistanceTo(c.PointAtStart()) <= t && out->PointAtEnd().DistanceTo(c.PointAtEnd()) <= t;
        for (double f : {0.25, 0.5, 0.75}) {
            const ON_3dPoint p = c.PointAt(c.Domain().ParameterAt(f));
            const double u = closestParameter(*out, p);
            if (out->PointAt(u).DistanceTo(p) > t) same = false;
            if (std::abs(u - c.Domain().ParameterAt(f)) > 0.25 * c.Domain().Length()) same = false;  // runs the other way
        }
        if (!same) {
            delete out;
            return nullptr;
        }
        return out;
    };
    ON_Brep work(b);
    bool any = false;
    for (int i = 0; i < work.m_C3.Count(); ++i)
        if (ON_Curve* c = work.m_C3[i] ? simpler(*work.m_C3[i], tol) : nullptr) {
            delete work.m_C3[i];
            work.m_C3[i] = c;
            any = true;
        }
    if (!any) return;
    for (int i = 0; i < work.m_E.Count(); ++i) {
        ON_BrepEdge& e = work.m_E[i];
        if (e.m_c3i >= 0) e.SetProxyCurve(work.m_C3[e.m_c3i], e.ProxyCurveDomain());
    }
    if (work.IsValid() && work.IsSolid() == b.IsSolid()) b = std::move(work);
}

HoleResult subtractCutter(const ON_Brep& solid, ON_Brep cutter, double tol)
{
    HoleResult r;
    if (cutter.SolidOrientation() == -1) cutter.Flip();
    BooleanResult b = booleanSolids(solid, cutter, BooleanOp::Difference, tol);
    if (!b.error.empty()) {
        r.why = "The hole could not be cut: " + b.error;
        return r;
    }
    if (!b.meet) {
        r.why = "The hole misses the solid.";
        return r;
    }
    if (b.breps.size() != 1) {
        r.why = b.breps.empty() ? "The hole would take the whole solid away." : "The hole would cut the solid apart.";
        return r;
    }
    r.brep = std::move(b.breps[0]);
    trueArcsAndLines(*r.brep, std::max(tol, 1e-9));  // batch 33C: the rims' 3D curves
    return r;
}

HoleResult cutHole(const ON_Brep& solid, const ON_Curve& profile, ON_3dVector dir, double depth, double tol)
{
    HoleResult r;
    if (!solid.IsSolid()) {
        r.why = "Holes are made in closed solids.";
        return r;
    }
    if (!profile.IsClosed()) {
        r.why = "The hole's curve must be closed.";
        return r;
    }
    ON_Plane pl;
    if (!profile.IsPlanar(&pl, tol)) {
        r.why = "The hole's curve must be planar.";
        return r;
    }
    if (!dir.Unitize()) {
        r.why = "The hole has no direction.";
        return r;
    }
    if (std::abs(dir * pl.zaxis) < 1e-6) {
        r.why = "The hole's direction lies in the curve's plane.";
        return r;
    }
    const ON_BoundingBox bb = solid.BoundingBox();
    const double size = bb.Diagonal().Length();
    const double reach = size + profile.BoundingBox().Diagonal().Length() + (bb.Center() - pl.origin).Length();
    const double margin = 0.01 * size + 10 * tol;
    // Where the profile first meets the solid: lines along dir from points round it and from its middle.
    std::optional<double> first;
    const ON_Interval dom = profile.Domain();
    std::vector<ON_3dPoint> probes;
    for (int i = 0; i < 32; ++i) probes.push_back(profile.PointAt(dom.ParameterAt(i / 32.0)));
    ON_3dPoint mid(0, 0, 0);
    for (const ON_3dPoint& p : probes) mid += p;
    probes.push_back(mid / double(probes.size()));
    for (const ON_3dPoint& p : probes)
        if (auto s = firstHit(solid, p, dir, reach, tol)) first = first ? std::min(*first, *s) : *s;
    if (!first) {
        r.why = "The hole misses the solid.";
        return r;
    }
    double end = depth > 0 ? *first + depth : -std::numeric_limits<double>::max();
    if (depth <= 0)
        for (int i = 0; i < 8; ++i) end = std::max(end, (bb.Corner(i & 1, (i >> 1) & 1, (i >> 2) & 1) - pl.origin) * dir + margin);
    // The cutter, from just before where the profile meets the solid to `end`.
    const double start = *first - margin;
    if (!(end > start + tol)) {
        r.why = "The hole misses the solid.";
        return r;
    }
    std::unique_ptr<ON_Brep> cutter;
    ON_Arc arc;
    if (profile.IsArc(nullptr, &arc, tol) && arc.IsCircle() && std::abs(std::abs(arc.plane.zaxis * dir) - 1) < 1e-9) {
        // A round profile square to the direction: a true cylinder.
        cutter.reset(ON_BrepCylinder(ON_Cylinder(ON_Circle(ON_Plane(arc.Center() + dir * start, dir), arc.Radius()), end - start),
                                     true, true));
    } else {
        std::unique_ptr<ON_Curve> moved(profile.DuplicateCurve());
        moved->Translate(dir * start);
        std::string why;
        cutter = extrudeCurve(*moved, dir * (end - start), true, tol, why);
    }
    if (!cutter || !cutter->IsSolid()) {
        r.why = "The hole's shape could not be made.";
        return r;
    }
    return subtractCutter(solid, *cutter, tol);
}

HoleResult roundHole(const ON_Brep& solid, const ON_3dPoint& at, ON_3dVector dir, double diameter, double depth,
                     double tol, const HoleHead& head)
{
    HoleResult r;
    if (!(diameter > tol)) {
        r.why = "The diameter must be more than 0.";
        return r;
    }
    if (!dir.Unitize()) {
        r.why = "The hole has no direction.";
        return r;
    }
    ON_Plane pl(at, dir);
    ON_ArcCurve circle(ON_Circle(pl, 0.5 * diameter));
    if (head.kind == HoleHead::Kind::None) return cutHole(solid, circle, dir, depth, tol);
    // Batch 33A: the head, cut after the hole, round the same axis.
    if (!(head.diameter > diameter + tol)) {
        r.why = "The counterbore's or countersink's diameter must be more than the hole's.";
        return r;
    }
    if (head.kind == HoleHead::Kind::Counterbore && !(head.depth > tol)) {
        r.why = "The counterbore's depth must be more than 0.";
        return r;
    }
    if (head.kind == HoleHead::Kind::Counterbore && depth > 0 && head.depth >= depth - tol) {
        r.why = "The counterbore must be less deep than the hole.";
        return r;
    }
    if (head.kind == HoleHead::Kind::Countersink && !(head.angle > 1 && head.angle < 179)) {
        r.why = "The countersink's angle must be between 1 and 179 degrees.";
        return r;
    }
    HoleResult h = cutHole(solid, circle, dir, depth, tol);
    if (!h.brep) return h;
    if (head.kind == HoleHead::Kind::Counterbore) {
        ON_ArcCurve wide(ON_Circle(pl, 0.5 * head.diameter));
        HoleResult c = cutHole(*h.brep, wide, dir, head.depth, tol);
        if (!c.brep) c.why = "The counterbore could not be cut: " + c.why;
        return c;
    }
    // A countersink: a cone with its apex on the axis, as wide as asked where it meets the surface, reaching a little
    // out of it.
    const double t = std::tan(0.5 * head.angle * ON_PI / 180.0);
    const double down = 0.5 * head.diameter / t;  // apex below the surface
    const double margin = 0.02 * solid.BoundingBox().Diagonal().Length() + 10 * tol;
    ON_Plane apex(at + dir * down, -dir);
    ON_Cone cone(apex, down + margin, (down + margin) * t);
    std::unique_ptr<ON_Brep> cutter(ON_BrepCone(cone, true));
    if (!cutter || !cutter->IsSolid()) {
        r.why = "The countersink's shape could not be made.";
        return r;
    }
    HoleResult c = subtractCutter(*h.brep, *cutter, tol);
    if (!c.brep) c.why = "The countersink could not be cut: " + c.why;
    return c;
}

}  // namespace dn

namespace dn {

namespace {

// v laid into the plane with normal n, unit; zero when v is along n.
ON_3dVector into(const ON_3dVector& v, const ON_3dVector& n)
{
    ON_3dVector w = v - (v * n) * n;
    if (!w.Unitize()) return ON_3dVector::ZeroVector;
    return w;
}

// A frame with this origin and normal, its x the first of the construction plane's axes that lies across n.
ON_Plane frameAt(const ON_3dPoint& origin, ON_3dVector n, const ON_Plane& cplane)
{
    n.Unitize();
    ON_3dVector x = into(cplane.xaxis, n);
    if (x.IsZero()) x = into(cplane.yaxis, n);
    if (x.IsZero()) x = into(cplane.zaxis, n);
    ON_Plane f;
    f.origin = origin;
    f.zaxis = n;
    f.xaxis = x;
    f.yaxis = ON_CrossProduct(n, x);
    f.UpdateEquation();
    return f;
}

}  // namespace

ON_Plane holeFrame(const ON_Brep& solid, int face, const ON_3dPoint& at, const ON_Plane& cplane)
{
    ON_3dVector out = -inwardAt(solid, face, at);
    if (!out.IsValid() || out.IsZero()) out = cplane.zaxis;
    return frameAt(at, out, cplane);
}

std::unique_ptr<ON_Curve> placedOutline(const ON_Curve& profile, const ON_3dPoint& base, const ON_Plane& target, double rotation,
                                        const ON_Plane& cplane, double tol)
{
    ON_Plane pl;
    if (!profile.IsClosed() || !profile.IsPlanar(&pl, tol)) return nullptr;
    if (pl.zaxis * cplane.zaxis < 0) pl.Flip();
    const ON_Plane source = frameAt(pl.ClosestPointTo(base), pl.zaxis, cplane);
    ON_Plane to = target;
    to.Rotate(rotation, to.zaxis);
    ON_Xform x;
    x.Rotation(source, to);
    std::unique_ptr<ON_Curve> placed(profile.DuplicateCurve());
    placed->Transform(x);
    return placed;
}

HoleResult placeHole(const ON_Brep& solid, const ON_Curve& profile, const ON_3dPoint& base, const ON_Plane& target,
                     double rotation, double depth, const ON_Plane& cplane, double tol)
{
    HoleResult r;
    auto placed = placedOutline(profile, base, target, rotation, cplane, tol);
    if (!placed) {
        r.why = "The hole's outline must be a closed planar curve.";
        return r;
    }
    return cutHole(solid, *placed, -target.zaxis, depth, tol);
}

ON_Xform sectionPlacement(const ON_Line& axis, const ON_Plane& target)
{
    ON_3dVector d = axis.Direction();
    d.Unitize();
    ON_Xform x;
    x.Rotation(ON_Plane(axis.from, -d), target);
    return x;
}

HoleResult revolvedHole(const ON_Brep& solid, const ON_Curve& section, const ON_Line& axis, const ON_Plane& target, double tol)
{
    HoleResult r;
    ON_3dVector d = axis.Direction();
    if (!d.Unitize()) {
        r.why = "The centre line needs two different points.";
        return r;
    }
    ON_Plane pl;
    const bool inPlane = section.IsLinear(tol) ||
                         (section.IsPlanar(&pl, tol) && std::abs(pl.DistanceTo(axis.from)) <= tol && std::abs(pl.DistanceTo(axis.to)) <= tol);
    if (section.IsClosed() || !inPlane) {
        r.why = "The section must be an open planar curve in one plane with the centre line.";
        return r;
    }
    // The section closed onto the centre line: each end not on it joined square across to it; the end nearer
    // the hole's mouth first drawn out past the mouth a little, so the cutter does not stop flush with the face.
    const ON_BoundingBox bb = solid.BoundingBox();
    const double margin = 0.01 * bb.Diagonal().Length() + 10 * tol;
    auto along = [&](const ON_3dPoint& p) { return (p - axis.from) * d; };
    auto foot = [&](const ON_3dPoint& p) { return axis.from + along(p) * d; };
    std::unique_ptr<ON_Curve> sec(section.DuplicateCurve());
    if (along(sec->PointAtStart()) > along(sec->PointAtEnd())) sec->Reverse();  // from the mouth inwards
    // The first piece drawn on backwards along its own direction past the mouth, in one piece with it (an edge
    // lying in the face would put the cut exactly on it).
    auto pieces = explodeCurve(*sec, tol);
    if (pieces.empty()) {
        r.why = "The section could not be used.";
        return r;
    }
    {
        const ON_3dPoint s0 = pieces[0]->PointAtStart();
        ON_3dVector t = pieces[0]->TangentAt(pieces[0]->Domain().Min());
        const double into = t * d;
        if (into > 0.05) {
            ON_PolyCurve first;
            first.Append(new ON_LineCurve(s0 - (margin / into) * t, s0));
            first.Append(pieces[0]->DuplicateCurve());
            ON_NurbsCurve* nc = new ON_NurbsCurve;
            if (first.GetNurbForm(*nc)) pieces[0].reset(nc);
            else delete nc;
        }
    }
    ON_PolyCurve closed;
    const ON_3dPoint s0 = pieces.front()->PointAtStart(), s1 = pieces.back()->PointAtEnd();
    if (s0.DistanceTo(foot(s0)) > tol) closed.Append(new ON_LineCurve(foot(s0), s0));
    for (auto& pc : pieces) closed.Append(pc.release());
    if (s1.DistanceTo(foot(s1)) > tol) closed.Append(new ON_LineCurve(s1, foot(s1)));
    std::string why;
    auto cutter = revolveCurve(closed, ON_Line(axis.from - 2 * margin * d, axis.to), 2 * ON_PI, tol, why);
    if (cutter && !cutter->IsSolid()) {
        CapResult c = capPlanarHoles(*cutter, tol);
        if (c.brep) cutter = std::move(c.brep);
    }
    if (!cutter || !cutter->IsSolid()) {
        r.why = "The hole's shape could not be made from the section.";
        return r;
    }
    // Section frame (mouth on the centre line, normal pointing out of the hole) onto the face's frame.
    cutter->Transform(sectionPlacement(axis, target));
    return subtractCutter(solid, *cutter, tol);
}

}  // namespace dn
