// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "ExtrudeVariants.h"

#include <cmath>
#include <vector>

#include "core/CurveTools.h"
#include "core/ExtrudeSrf.h"
#include "core/Offset.h"
#include "core/SurfaceTools.h"

namespace dn {

namespace {

using BrepPtr = std::unique_ptr<ON_Brep>;
using CurvePtr = std::unique_ptr<ON_Curve>;

// A curve as a brep of edges only (one per segment), for openNURBS' edge extrusions.
BrepPtr wireOf(const ON_Curve& c, double tol)
{
    auto segs = explodeCurve(c, tol);
    if (segs.empty()) return nullptr;
    auto b = std::make_unique<ON_Brep>();
    const bool closed = c.IsClosed();
    const int n = int(segs.size());
    for (int i = 0; i < n; ++i) b->NewVertex(segs[size_t(i)]->PointAtStart(), 0.0);
    if (!closed) b->NewVertex(segs.back()->PointAtEnd(), 0.0);
    for (int i = 0; i < n; ++i) {
        const int c3 = b->AddEdgeCurve(segs[size_t(i)]->DuplicateCurve());
        ON_BrepEdge& e = b->NewEdge(b->m_V[i], b->m_V[closed ? (i + 1) % n : i + 1], c3);
        e.m_tolerance = 0.0;
    }
    return b;
}

// The open edges of a surface or polysurface, joined into loops.
std::vector<CurvePtr> openLoops(const ON_Brep& b, double tol)
{
    std::vector<CurvePtr> raw;
    for (int i = 0; i < b.m_E.Count(); ++i)
        if (b.m_E[i].TrimCount() == 1 && b.m_E[i].EdgeCurveOf()) raw.emplace_back(b.m_E[i].DuplicateCurve());
    std::vector<const ON_Curve*> ptrs;
    for (const auto& c : raw) ptrs.push_back(c.get());
    JoinResult j = joinCurves(ptrs, 10 * tol);
    std::vector<bool> used(raw.size(), false);
    for (const auto& u : j.used)
        for (int i : u) used[size_t(i)] = true;
    std::vector<CurvePtr> out;
    for (auto& c : j.curves) out.push_back(std::move(c));
    for (size_t i = 0; i < raw.size(); ++i)
        if (!used[i]) out.push_back(std::move(raw[i]));
    return out;
}

// The pieces joined into one; with `closeUp`, planar openings filled (a solid); normals out when closed.
// With `mustClose` a result that does not close is refused; otherwise it is kept open and `why` says so.
BrepPtr assemble(std::vector<BrepPtr> pieces, bool closeUp, bool mustClose, double tol, std::string& why)
{
    if (pieces.empty()) {
        why = "Nothing could be made.";
        return nullptr;
    }
    BrepPtr r;
    if (pieces.size() == 1) {
        r = std::move(pieces[0]);
    } else {
        std::vector<const ON_Brep*> ptrs;
        for (const auto& p : pieces) ptrs.push_back(p.get());
        JoinBrepsResult j = joinBreps(ptrs, tol);
        if (j.breps.size() != 1 || j.used[0].size() != pieces.size()) {
            why = "The faces did not join up.";
            return nullptr;
        }
        r = std::move(j.breps[0]);
    }
    if (closeUp && !r->IsSolid()) {
        CapResult c = capPlanarHoles(*r, tol);
        if (c.brep) r = std::move(c.brep);
    }
    if (closeUp && !r->IsSolid()) {
        why = "The result could not be closed into a solid.";
        if (mustClose) return nullptr;
        why += " It is left open.";
    }
    if (r->IsSolid() && r->SolidOrientation() == -1) r->Flip();
    if (!r->IsValid()) {
        why = "The result is not valid.";
        return nullptr;
    }
    return r;
}

// A curve or a surface's plane, its normal turned towards v. False (why set) when there is none.
bool profilePlane(const ON_Curve& c, const ON_3dVector& v, double tol, ON_Plane& pl, std::string& why)
{
    if (c.IsLinear(tol)) {
        ON_3dVector d = c.PointAtEnd() - c.PointAtStart();
        if (!d.Unitize()) return false;
        const ON_3dVector n = v - (v * d) * d;
        pl = ON_Plane(c.PointAtStart(), n);
        if (n.Length() <= 1e-9 * v.Length() || !pl.IsValid()) {
            why = "The direction runs along the curve.";
            return false;
        }
    } else if (!c.IsPlanar(&pl, tol)) {
        why = "A tapered extrusion needs a planar curve.";
        return false;
    }
    if (pl.zaxis * v < 0) pl.Flip();
    if (std::abs(pl.zaxis * v) <= 1e-6 * v.Length()) {
        why = "The direction lies in the curve's plane.";
        return false;
    }
    return true;
}

std::vector<ON_2dPoint> polygonIn(const ON_Curve& c, const ON_Plane& pl)
{
    std::vector<ON_2dPoint> out;
    const ON_Interval d = c.Domain();
    const int n = 256 * std::max(1, c.SpanCount());
    for (int i = 0; i < n; ++i) {
        double x, y;
        pl.ClosestPointTo(c.PointAt(d.ParameterAt(double(i) / n)), &x, &y);
        out.emplace_back(x, y);
    }
    return out;
}

bool insidePolygon(const std::vector<ON_2dPoint>& poly, const ON_2dPoint& p)
{
    bool in = false;
    for (size_t i = 0, j = poly.size() - 1; i < poly.size(); j = i++)
        if ((poly[i].y > p.y) != (poly[j].y > p.y) &&
            p.x < (poly[j].x - poly[i].x) * (p.y - poly[i].y) / (poly[j].y - poly[i].y) + poly[i].x)
            in = !in;
    return in;
}

double signedArea(const std::vector<ON_2dPoint>& p)
{
    double a = 0;
    for (size_t i = 0, j = p.size() - 1; i < p.size(); j = i++) a += p[j].x * p[i].y - p[i].x * p[j].y;
    return 0.5 * a;
}

// Which way is into the area the loops enclose (even-odd), from loop `which`: +1 to its left (seen from the
// plane's normal), -1 to its right. Open curves: +1.
double intoArea(const std::vector<const ON_Curve*>& loops, size_t which, const ON_Plane& pl, double eps)
{
    const ON_Curve& c = *loops[which];
    if (!c.IsClosed()) return 1;
    const double t = c.Domain().ParameterAt(0.37);
    ON_3dVector left = ON_CrossProduct(pl.zaxis, c.TangentAt(t));
    if (!left.Unitize()) return 1;
    double x, y;
    pl.ClosestPointTo(c.PointAt(t) + eps * left, &x, &y);
    bool in = false;
    for (const ON_Curve* l : loops)
        if (l->IsClosed() && insidePolygon(polygonIn(*l, pl), ON_2dPoint(x, y))) in = !in;
    return in ? 1 : -1;
}

// The far outline of a tapered extrusion: the profile offset in its plane by `offset` (positive: left), moved by v.
CurvePtr farOutline(const ON_Curve& c, const ON_Plane& pl, double offset, const ON_3dVector& v, double tol, std::string& why)
{
    CurvePtr top;
    if (std::abs(offset) <= tol) {
        top.reset(c.DuplicateCurve());
    } else {
        OffsetResult o = offsetCurve(c, pl, offset, OffsetCorner::Sharp, tol);
        if (o.curves.size() != 1 || o.curves[0]->IsClosed() != c.IsClosed()) {
            why = "The draft angle is too steep: the far outline would vanish or cross itself.";
            return nullptr;
        }
        top = std::move(o.curves[0]);
        if (c.IsClosed()) {
            const double a0 = signedArea(polygonIn(c, pl)), a1 = signedArea(polygonIn(*top, pl));
            if (a0 * a1 <= 0 || std::abs(a1) <= tol * tol) {
                why = "The draft angle is too steep: the far outline would vanish or cross itself.";
                return nullptr;
            }
        }
    }
    top->Translate(v);
    return top;
}

// Ruled faces between a profile and its far outline, segment to segment.
bool ruledWalls(const ON_Curve& bottom, const ON_Curve& top, const ON_3dVector& v, double tol, std::vector<BrepPtr>& out,
                std::string& why)
{
    auto segB = explodeCurve(bottom, tol);
    auto segT = explodeCurve(top, tol);
    const size_t n = segB.size();
    if (n == 0 || segT.size() != n) {
        why = "The draft angle is too steep: some sides of the far outline would vanish.";
        return false;
    }
    // Match the far outline's segments to the profile's: same direction, starting next to each other.
    size_t shift = 0;
    if (bottom.IsClosed()) {
        double best = 1e300;
        for (size_t k = 0; k < n; ++k) {
            const double d = (segT[k]->PointAtStart() - v).DistanceTo(segB[0]->PointAtStart());
            if (d < best) best = d, shift = k;
        }
    }
    for (size_t i = 0; i < n; ++i) {
        const ON_Curve& a = *segB[i];
        const ON_Curve& b = *segT[(i + shift) % n];
        const ON_3dVector ta = a.PointAtEnd() - a.PointAtStart(), tb = b.PointAtEnd() - b.PointAtStart();
        if (ta * tb < 0) {
            why = "The draft angle is too steep: the far outline turns over.";
            return false;
        }
        ON_NurbsSurface* ns = new ON_NurbsSurface;
        if (!ns->CreateRuledSurface(a, b)) {
            delete ns;
            why = "A side face could not be made.";
            return false;
        }
        auto brep = std::make_unique<ON_Brep>();
        if (!brep->Create(ns)) {
            delete ns;
            why = "A side face could not be made.";
            return false;
        }
        out.push_back(std::move(brep));
    }
    return true;
}

// Side faces of a curve swept along a path: one piece per smooth stretch of the path.
bool alongWalls(const ON_Curve& c, const ON_Curve& path, double tol, std::vector<BrepPtr>& out, std::string& why)
{
    const ON_3dPoint start = path.PointAtStart();
    for (auto& seg : explodeCurve(path, tol)) {
        CurvePtr moved(c.DuplicateCurve());
        moved->Translate(seg->PointAtStart() - start);
        auto w = wireOf(*moved, tol);
        if (!w) {
            why = "The profile could not be used.";
            return false;
        }
        const int edges = w->m_E.Count();
        for (int i = 0; i < edges; ++i)
            if (!ON_BrepExtrudeEdge(*w, i, *seg)) {
                why = "A side face could not be made.";
                return false;
            }
        weld(*w, tol);
        out.push_back(std::move(w));
    }
    return true;
}

bool apexOffPlane(const ON_Curve& c, const ON_3dPoint& apex, double tol, std::string& why)
{
    ON_Plane pl;
    if (c.IsLinear(tol)) {
        const ON_Line l(c.PointAtStart(), c.PointAtEnd());
        if (l.DistanceTo(apex) <= tol) {
            why = "The point lies on the curve's line.";
            return false;
        }
    } else if (c.IsPlanar(&pl, tol) && std::abs(pl.DistanceTo(apex)) <= tol) {
        why = "The point lies in the curve's plane: the result would be flat.";
        return false;
    }
    return true;
}

}  // namespace

// ---------------------------------------------------------------- to a point

std::unique_ptr<ON_Brep> extrudeCurveToPoint(const ON_Curve& c, const ON_3dPoint& apex, bool cap, double tol, std::string& why)
{
    if (!apexOffPlane(c, apex, tol, why)) return nullptr;
    auto w = wireOf(c, tol);
    if (!w) return nullptr;
    const int edges = w->m_E.Count();
    for (int i = 0; i < edges; ++i)
        if (!ON_BrepConeEdge(*w, i, apex)) {
            why = "A side face could not be made.";
            return nullptr;
        }
    weld(*w, tol);
    std::vector<BrepPtr> pieces;
    pieces.push_back(std::move(w));
    return assemble(std::move(pieces), cap && c.IsClosed(), false, tol, why);
}

std::unique_ptr<ON_Brep> extrudeSurfaceToPoint(const ON_Brep& b, const ON_3dPoint& apex, bool solid, double tol, std::string& why)
{
    if (b.IsSolid()) {
        why = "A closed solid has no open edges to extrude.";
        return nullptr;
    }
    if (auto n = planarNormal(b, tol)) {
        const ON_Plane pl(b.m_V.Count() ? b.m_V[0].point : ON_3dPoint::Origin, *n);
        if (std::abs(pl.DistanceTo(apex)) <= tol) {
            why = "The point lies in the surface's plane: the result would be flat.";
            return nullptr;
        }
    }
    std::vector<BrepPtr> pieces;
    for (const auto& loop : openLoops(b, tol)) {
        auto w = wireOf(*loop, tol);
        if (!w) continue;
        const int edges = w->m_E.Count();
        for (int i = 0; i < edges; ++i)
            if (!ON_BrepConeEdge(*w, i, apex)) {
                why = "A side face could not be made.";
                return nullptr;
            }
        weld(*w, tol);
        pieces.push_back(std::move(w));
    }
    if (pieces.empty()) {
        why = "The surface has no open edges.";
        return nullptr;
    }
    if (solid) pieces.push_back(std::make_unique<ON_Brep>(b));
    return assemble(std::move(pieces), solid, solid, tol, why);
}

// ---------------------------------------------------------------- with a draft angle

namespace {

bool validAngle(double angle, std::string& why)
{
    if (!(std::abs(angle) < ON_PI * 89 / 180)) {
        why = "The draft angle must be less than 89 degrees.";
        return false;
    }
    return true;
}

// Side faces for the loops (all in plane pl, normal along v), each drawn in into the area by height * tan(angle).
bool taperedWalls(const std::vector<const ON_Curve*>& loops, const ON_Plane& pl, const ON_3dVector& v, double angle,
                  bool bothSides, double tol, std::vector<BrepPtr>& out, std::string& why)
{
    ON_BoundingBox box;
    for (const ON_Curve* l : loops) box.Union(l->BoundingBox());
    // Far enough in that the sampled outline (256 points a span) cannot be on the wrong side of the test point.
    const double eps = 2e-3 * box.Diagonal().Length() + tol;
    const double height = std::abs(v * pl.zaxis);
    for (size_t i = 0; i < loops.size(); ++i) {
        const double offset = intoArea(loops, i, pl, eps) * height * std::tan(angle);
        for (int side = 0; side < (bothSides ? 2 : 1); ++side) {
            const ON_3dVector w = side ? -v : v;
            CurvePtr top = farOutline(*loops[i], pl, offset, w, tol, why);
            if (!top || !ruledWalls(*loops[i], *top, w, tol, out, why)) return false;
        }
    }
    return true;
}

}  // namespace

std::unique_ptr<ON_Brep> extrudeCurveTapered(const ON_Curve& c, const ON_3dVector& v, double angle, bool bothSides, bool cap,
                                             double tol, std::string& why)
{
    if (v.Length() <= tol) {
        why = "The distance must not be zero.";
        return nullptr;
    }
    if (!validAngle(angle, why)) return nullptr;
    ON_Plane pl;
    if (!profilePlane(c, v, tol, pl, why)) return nullptr;
    std::vector<BrepPtr> pieces;
    if (!taperedWalls({&c}, pl, v, angle, bothSides, tol, pieces, why)) return nullptr;
    return assemble(std::move(pieces), cap && c.IsClosed(), false, tol, why);
}

std::unique_ptr<ON_Brep> extrudeSurfaceTapered(const ON_Brep& b, const ON_3dVector& v, double angle, bool bothSides,
                                               bool solid, double tol, std::string& why)
{
    if (v.Length() <= tol) {
        why = "The distance must not be zero.";
        return nullptr;
    }
    if (!validAngle(angle, why)) return nullptr;
    if (b.IsSolid()) {
        why = "A closed solid has no open edges to extrude.";
        return nullptr;
    }
    const auto n = planarNormal(b, tol);
    if (!n) {
        why = "A tapered extrusion needs a planar surface.";
        return nullptr;
    }
    ON_Plane pl(b.m_V.Count() ? b.m_V[0].point : ON_3dPoint::Origin, *n);
    if (pl.zaxis * v < 0) pl.Flip();
    if (std::abs(pl.zaxis * v) <= 1e-6 * v.Length()) {
        why = "The direction lies in the surface's plane.";
        return nullptr;
    }
    const auto loops = openLoops(b, tol);
    std::vector<const ON_Curve*> ptrs;
    for (const auto& l : loops) ptrs.push_back(l.get());
    std::vector<BrepPtr> pieces;
    if (!taperedWalls(ptrs, pl, v, angle, bothSides, tol, pieces, why)) return nullptr;
    if (solid && !bothSides) pieces.push_back(std::make_unique<ON_Brep>(b));
    return assemble(std::move(pieces), solid, solid, tol, why);
}

// ---------------------------------------------------------------- along a curve

std::unique_ptr<ON_Brep> extrudeCurveAlong(const ON_Curve& c, const ON_Curve& path, bool cap, double tol, std::string& why)
{
    if (path.PointAtStart().DistanceTo(path.PointAtEnd()) <= tol && !path.IsClosed()) {
        why = "The path is too short.";
        return nullptr;
    }
    std::vector<BrepPtr> pieces;
    if (!alongWalls(c, path, tol, pieces, why)) return nullptr;
    return assemble(std::move(pieces), cap && c.IsClosed(), false, tol, why);
}

std::unique_ptr<ON_Brep> extrudeSurfaceAlong(const ON_Brep& b, const ON_Curve& path, bool solid, double tol, std::string& why)
{
    if (b.IsSolid()) {
        why = "A closed solid has no open edges to extrude.";
        return nullptr;
    }
    const ON_3dVector move = path.PointAtEnd() - path.PointAtStart();
    if (move.Length() <= tol) {
        why = "The path must end away from where it starts.";
        return nullptr;
    }
    std::vector<BrepPtr> pieces;
    for (const auto& loop : openLoops(b, tol))
        if (!alongWalls(*loop, path, tol, pieces, why)) return nullptr;
    if (solid) {
        pieces.push_back(std::make_unique<ON_Brep>(b));
        auto top = std::make_unique<ON_Brep>(b);
        top->Translate(move);
        pieces.push_back(std::move(top));
    }
    return assemble(std::move(pieces), solid, solid, tol, why);
}

}  // namespace dn
