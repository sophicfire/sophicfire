// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "BossRib.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>
#include <vector>

#include "core/Boolean.h"
#include "core/ExtrudeVariants.h"
#include "core/HoleEdit.h"
#include "core/Offset.h"
#include "core/Slab.h"
#include "core/SurfaceIntersect.h"
#include "core/SurfaceTools.h"

namespace dn {

namespace {

// Where the ray from p along dir goes into the solid first (s1, a distance along dir) and where it comes out again
// (s2). Nothing when it misses. A ray starting inside the solid gets s1 = 0.
struct Hit {
    double in = 0, out = 0;
};

std::optional<Hit> rayHit(const ON_Brep& solid, const ON_3dPoint& p, const ON_3dVector& dir, double reach, double tol)
{
    ON_LineCurve line(ON_Line(p - dir * (10 * tol), p + dir * reach));
    std::vector<double> s;
    for (const ON_3dPoint& q : intersectCurveBrep(line, solid, tol)) s.push_back((q - p) * dir);
    std::sort(s.begin(), s.end());
    // Hits closer together than the tolerance are one (a ray through an edge meets both faces there).
    std::vector<double> u;
    for (double v : s)
        if (u.empty() || v - u.back() > 10 * tol) u.push_back(v);
    std::vector<double> ahead;
    for (double v : u)
        if (v > 10 * tol) ahead.push_back(v);
    if (ahead.empty()) return std::nullopt;
    if (insideSolid(solid, p)) return Hit{0, ahead[0]};
    Hit h{ahead[0], ahead.size() > 1 ? ahead[1] : ahead[0]};
    return h;
}

double reachOf(const ON_Brep& solid, const ON_Curve& c)
{
    const ON_BoundingBox bb = solid.BoundingBox();
    ON_BoundingBox all = bb;
    all.Union(c.BoundingBox());
    return 2 * all.Diagonal().Length() + 1;
}

std::vector<ON_3dPoint> samples(const ON_Curve& c, int n, bool withMiddle)
{
    std::vector<ON_3dPoint> out;
    const ON_Interval dom = c.Domain();
    const bool closed = c.IsClosed();
    for (int i = 0; i < n; ++i) out.push_back(c.PointAt(dom.ParameterAt(closed ? i / double(n) : i / double(n - 1))));
    if (withMiddle) {
        ON_3dPoint m(0, 0, 0);
        for (const ON_3dPoint& p : out) m += p;
        out.push_back(m / double(out.size()));
    }
    return out;
}

// Rays from the points along dir: the nearest and furthest way in, and the nearest way out again (over the rays that
// hit). Nothing when none hits.
struct Reach {
    double nearIn = 0, farIn = 0, nearOut = 0;
    int hits = 0;
};

std::optional<Reach> reachAlong(const ON_Brep& solid, const std::vector<ON_3dPoint>& pts, const ON_3dVector& dir, double reach,
                                double tol)
{
    Reach r;
    r.nearIn = r.nearOut = std::numeric_limits<double>::max();
    r.farIn = -std::numeric_limits<double>::max();
    for (const ON_3dPoint& p : pts)
        if (auto h = rayHit(solid, p, dir, reach, tol)) {
            ++r.hits;
            r.nearIn = std::min(r.nearIn, h->in);
            r.farIn = std::max(r.farIn, h->in);
            r.nearOut = std::min(r.nearOut, h->out);
        }
    if (!r.hits) return std::nullopt;
    return r;
}

// How far past where it meets the solid a boss or rib goes on, so the join is a cut through the solid and not two
// faces lying on each other: half the way to where the solid ends, but no more than `most`.
double overshoot(const Reach& r, double most, double tol)
{
    const double room = r.nearOut - r.farIn;
    if (!(room > 4 * tol)) return 0;
    return std::max(2 * tol, std::min(0.5 * room, most));
}

BossRibResult joined(const ON_Brep& solid, BossRibResult shape, const char* missed, double tol)
{
    if (!shape.added) return shape;
    BooleanResult b = booleanSolids(solid, *shape.added, BooleanOp::Union, tol);
    if (!b.error.empty()) {
        shape.why = std::string("It could not be joined into the solid: ") + b.error;
        return shape;
    }
    if (!b.meet) {
        shape.why = missed;
        return shape;
    }
    if (b.breps.size() != 1 || !b.breps[0]->IsSolid()) {
        shape.why = "It could not be joined into the solid as one closed solid.";
        return shape;
    }
    shape.brep = std::move(b.breps[0]);
    return shape;
}

ON_3dVector towardsSolid(const ON_Brep& solid, const std::vector<ON_3dPoint>& pts, ON_3dVector n, double reach, double tol)
{
    if (!n.Unitize()) return ON_3dVector::UnsetVector;
    auto a = reachAlong(solid, pts, n, reach, tol), b = reachAlong(solid, pts, -n, reach, tol);
    if (a && b) return a->nearIn <= b->nearIn ? n : -n;
    if (a) return n;
    if (b) return -n;
    return ON_3dVector::UnsetVector;
}

}  // namespace

// ---------------------------------------------------------------- Boss

ON_3dVector bossDirection(const ON_Brep& solid, const ON_Curve& profile, double tol)
{
    ON_Plane pl;
    if (!profile.IsPlanar(&pl, tol)) return ON_3dVector::UnsetVector;
    return towardsSolid(solid, samples(profile, 32, true), pl.zaxis, reachOf(solid, profile), tol);
}

BossRibResult bossShape(const ON_Brep& solid, const ON_Curve& profile, ON_3dVector dir, const BossOptions& opt, double tol)
{
    BossRibResult r;
    if (!solid.IsSolid()) {
        r.why = "Bosses are made on closed solids.";
        return r;
    }
    ON_Plane pl;
    if (!profile.IsClosed() || !profile.IsPlanar(&pl, tol)) {
        r.why = "The boss's curve must be closed and planar.";
        return r;
    }
    if (!dir.IsValid() || !dir.Unitize()) {
        r.why = "The boss does not reach the solid.";
        return r;
    }
    if (std::abs(dir * pl.zaxis) < 1e-6) {
        r.why = "The boss's direction lies in the curve's plane.";
        return r;
    }
    if (opt.mode == BossMode::Distance && !(opt.distance > tol)) {
        r.why = "The boss's height must be more than 0.";
        return r;
    }
    if (!(std::abs(opt.draft) < 89)) {
        r.why = "The draft angle must be less than 89 degrees.";
        return r;
    }
    const double reach = reachOf(solid, profile);
    auto hit = reachAlong(solid, samples(profile, 32, true), dir, reach, tol);
    if (!hit) {
        r.why = "The boss does not reach the solid.";
        return r;
    }
    // From the free end (top) to where it stands in the solid (foot), as distances along dir from the curve.
    const double size = profile.BoundingBox().Diagonal().Length();
    double top = 0;
    if (opt.mode == BossMode::Distance) top = hit->nearIn - opt.distance;
    else if (hit->nearIn <= 10 * tol) {
        r.why = "The boss's curve lies in the solid; draw it where the boss's free end goes.";
        return r;
    }
    const double foot = hit->farIn + overshoot(*hit, 0.5 * size + 10 * tol, tol);
    if (!(foot > top + 10 * tol)) {
        r.why = "The boss does not reach the solid.";
        return r;
    }
    std::unique_ptr<ON_Curve> moved(profile.DuplicateCurve());
    moved->Translate(dir * top);
    std::string why;
    std::unique_ptr<ON_Brep> b;
    if (std::abs(opt.draft) > 1e-9) {
        // Drawn from the free end towards the solid, the outline growing (a negative angle draws out).
        b = extrudeCurveTapered(*moved, dir * (foot - top), -opt.draft * ON_PI / 180, false, true, tol, why);
    } else {
        ON_Arc arc;
        if (moved->IsArc(nullptr, &arc, tol) && arc.IsCircle() && std::abs(std::abs(arc.plane.zaxis * dir) - 1) < 1e-9)
            b.reset(ON_BrepCylinder(ON_Cylinder(ON_Circle(ON_Plane(arc.Center(), dir), arc.Radius()), foot - top), true, true));
        else
            b = extrudeCurve(*moved, dir * (foot - top), true, tol, why);
    }
    if (!b || !b->IsSolid()) {
        r.why = why.empty() ? "The boss's shape could not be made." : "The boss's shape could not be made: " + why;
        return r;
    }
    if (b->SolidOrientation() == -1) b->Flip();
    r.added = std::move(b);
    return r;
}

BossRibResult makeBoss(const ON_Brep& solid, const ON_Curve& profile, const BossOptions& opt, double tol)
{
    ON_3dVector dir = bossDirection(solid, profile, tol);
    if (dir.IsValid() && opt.flip) dir = -dir;
    return joined(solid, bossShape(solid, profile, dir, opt, tol), "The boss does not reach the solid.", tol);
}

// ---------------------------------------------------------------- Rib

BossRibResult ribShape(const ON_Brep& solid, const ON_Curve& curve, const RibOptions& opt, const ON_Plane& cplane, double tol)
{
    BossRibResult r;
    if (!solid.IsSolid()) {
        r.why = "Ribs are made in closed solids.";
        return r;
    }
    if (curve.IsClosed()) {
        r.why = "The rib's curve must be open.";
        return r;
    }
    ON_Plane pl;
    if (!offsetPlane(curve, cplane, tol, pl)) {
        r.why = "The rib's curve must be planar.";
        return r;
    }
    if (!(opt.thickness > tol)) {
        r.why = "The rib's thickness must be more than 0.";
        return r;
    }
    const double reach = reachOf(solid, curve);
    const double size = std::max(curve.BoundingBox().Diagonal().Length(), opt.thickness);
    // The curve drawn on straight at each end until it stands in the solid (when it points at it).
    std::unique_ptr<ON_Curve> ext(curve.DuplicateCurve());
    {
        const ON_3dPoint s = curve.PointAtStart(), e = curve.PointAtEnd();
        ON_3dVector ts = -curve.TangentAt(curve.Domain().Min()), te = curve.TangentAt(curve.Domain().Max());
        auto drawOn = [&](const ON_3dPoint& p, const ON_3dVector& t) -> double {
            auto h = rayHit(solid, p, t, reach, tol);
            if (!h) return 0;
            Reach one{h->in, h->in, h->out, 1};
            return h->in + overshoot(one, opt.thickness + 10 * tol, tol);
        };
        const double es = drawOn(s, ts), ee = drawOn(e, te);
        if (curve.IsLinear(tol)) {
            ext.reset(new ON_LineCurve(s + ts * es, e + te * ee));
        } else {
            auto* pc = new ON_PolyCurve;
            if (es > tol) pc->Append(new ON_LineCurve(s + ts * es, s));
            pc->Append(curve.DuplicateCurve());
            if (ee > tol) pc->Append(new ON_LineCurve(e, e + te * ee));
            ext.reset(pc);
        }
    }
    const std::vector<ON_3dPoint> pts = samples(curve, 24, false);
    std::string why;
    std::unique_ptr<ON_Brep> b;
    if (opt.direction == RibDirection::Normal) {
        ON_3dVector dir = towardsSolid(solid, pts, pl.zaxis, reach, tol);
        if (!dir.IsValid()) {
            r.why = "The rib does not reach the solid.";
            return r;
        }
        if (opt.flip) dir = -dir;
        auto hit = reachAlong(solid, pts, dir, reach, tol);
        if (!hit) {
            r.why = "The rib does not reach the solid.";
            return r;
        }
        const double depth = hit->farIn + overshoot(*hit, 0.5 * size + 10 * tol, tol);
        const bool center = opt.offset == RibOffset::Center;
        auto outline = slabOutline(*ext, opt.thickness, center, cplane, tol, why);
        if (outline.size() != 1) {
            r.why = why.empty() ? "The rib's outline could not be made." : why;
            return r;
        }
        b = extrudeCurve(*outline[0], dir * depth, true, tol, why);
    } else {
        // In the plane: across the curve's chord, towards the solid.
        ON_3dVector chord = curve.PointAtEnd() - curve.PointAtStart();
        if (!chord.Unitize()) chord = curve.TangentAt(curve.Domain().Mid());
        ON_3dVector across = ON_CrossProduct(pl.zaxis, chord);
        ON_3dVector dir = towardsSolid(solid, pts, across, reach, tol);
        if (!dir.IsValid()) {
            r.why = "The rib does not reach the solid.";
            return r;
        }
        if (opt.flip) dir = -dir;
        auto hit = reachAlong(solid, pts, dir, reach, tol);
        if (!hit) {
            r.why = "The rib does not reach the solid.";
            return r;
        }
        const double depth = hit->farIn + overshoot(*hit, 0.5 * size + 10 * tol, tol);
        // The face of the rib: the curve, its ends drawn along dir, and the curve moved by depth back.
        ON_PolyCurve region;
        region.Append(ext->DuplicateCurve());
        const ON_3dPoint a = ext->PointAtStart(), z = ext->PointAtEnd();
        region.Append(new ON_LineCurve(z, z + dir * depth));
        ON_Curve* back = ext->DuplicateCurve();
        back->Translate(dir * depth);
        back->Reverse();
        region.Append(back);
        region.Append(new ON_LineCurve(a + dir * depth, a));
        ON_3dVector n = pl.zaxis;
        n.Unitize();
        std::unique_ptr<ON_Curve> face(region.DuplicateCurve());
        if (opt.offset == RibOffset::Center) face->Translate(-0.5 * opt.thickness * n);
        b = extrudeCurve(*face, n * opt.thickness, true, tol, why);
    }
    if (!b || !b->IsSolid()) {
        r.why = why.empty() ? "The rib's shape could not be made." : "The rib's shape could not be made: " + why;
        return r;
    }
    if (b->SolidOrientation() == -1) b->Flip();
    r.added = std::move(b);
    return r;
}

BossRibResult makeRib(const ON_Brep& solid, const ON_Curve& curve, const RibOptions& opt, const ON_Plane& cplane, double tol)
{
    return joined(solid, ribShape(solid, curve, opt, cplane, tol), "The rib does not reach the solid.", tol);
}

// ---------------------------------------------------------------- MirrorHole

int holeEdgeOfFace(const ON_Brep& solid, int face, double tol, std::string& why)
{
    if (face < 0 || face >= solid.m_F.Count()) {
        why = "Click the wall of a hole.";
        return -1;
    }
    const ON_BrepFace& f = solid.m_F[face];
    std::string first;
    for (int li = 0; li < f.LoopCount(); ++li)
        for (int ti = 0; ti < f.Loop(li)->TrimCount(); ++ti) {
            const ON_BrepEdge* e = f.Loop(li)->Trim(ti)->Edge();
            if (!e) continue;
            std::string w;
            if (holeAt(solid, e->m_edge_index, tol, w)) return e->m_edge_index;
            if (first.empty()) first = w;
        }
    why = first.empty() ? "That is not the wall of a hole." : first;
    return -1;
}

BossRibResult mirrorHole(const ON_Brep& solid, int face, const ON_Plane& mirror, double tol)
{
    BossRibResult r;
    const int e = holeEdgeOfFace(solid, face, tol, r.why);
    if (e < 0) return r;
    std::string why;
    auto h = holeAt(solid, e, tol, why);
    if (!h) {
        r.why = why;
        return r;
    }
    // Mirrored onto itself (the plane runs through its middle): nothing new to cut.
    ON_Xform x;
    x.Mirror(mirror.origin, mirror.zaxis);
    if ((x * h->centre).DistanceTo(h->centre) <= 10 * tol) {
        r.why = "The mirror plane runs through the hole: its mirror image is the hole itself.";
        return r;
    }
    HoleEditResult m = placeHoles(solid, {*h}, {x}, true, tol);
    if (!m.brep) {
        r.why = m.why;
        return r;
    }
    r.brep = std::move(m.brep);
    return r;
}

}  // namespace dn
