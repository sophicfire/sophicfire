// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Intersect nodes (docs/commands/surface_intersect_nodes.md; batch 24 card J): where curves, surfaces, polysurfaces,
// meshes, lines and planes meet one another; contours, isovists and plane regions; collisions; planar regions
// combined and slit to slot together; solids combined, split and bounded; meshes combined and split; curves trimmed and
// split by regions and solids. The geometry is the core's (CurveMath.h, MoreIntersect.h, SurfaceIntersect.h,
// Contour.h, CurveBoolean.h, Boolean.h, Cutting.h, CreateSolid.h, MeshBoolean.h); this file gives it ports.
#include <algorithm>
#include <cmath>

#include "core/Boolean.h"
#include "core/CreateSolid.h"
#include "core/CurveBoolean.h"
#include "core/CurveMath.h"
#include "core/Contour.h"
#include "core/CurveTools.h"
#include "core/Cutting.h"
#include "core/MeshBoolean.h"
#include "core/MoreIntersect.h"
#include "core/PointsFromObjects.h"
#include "core/SurfaceIntersect.h"
#include "core/SurfaceTools.h"
#include "core/ThroughPoints.h"
#include "core/Tr.h"
#include "core/nodes/KindsSrfShared.h"

#ifndef QT_TRANSLATE_NOOP
#define QT_TRANSLATE_NOOP(scope, text) text
#endif

namespace dn::nodes::kindlib::srfx {

namespace {

NodeKind xkind(const char* key, const char* name) { return kind(key, name, "Intersect"); }

// Reports progress; false when the person stopped the computation.
bool keepGoing(RunArgs& a, double fraction) { return !a.ctx.progress || a.ctx.progress(std::string(), fraction); }

const ON_Curve* needCurve(const Data& d, std::string& error, const std::string& what)
{
    const ON_Curve* c = curveOf(d);
    if (!c) error = what;
    return c;
}

bool lineOf(const Data& d, ON_Line& l, std::string& error, const std::string& what)
{
    const ON_Curve* c = curveOf(d);
    if (!c || c->PointAtStart().DistanceTo(c->PointAtEnd()) <= ON_ZERO_TOLERANCE) {
        error = what;
        return false;
    }
    l = ON_Line(c->PointAtStart(), c->PointAtEnd());
    return true;
}

Value lineValue(const ON_Line& l) { return geometry(std::make_unique<ON_LineCurve>(l)); }

// A flat square mesh on the plane covering the box (for cutting a mesh with a plane).
std::unique_ptr<ON_Mesh> planeMesh(const ON_Plane& p, const ON_BoundingBox& box)
{
    const double r = box.Diagonal().Length() + 1;
    double cx, cy;
    p.ClosestPointTo(box.Center(), &cx, &cy);
    auto m = std::make_unique<ON_Mesh>(2, 4, false, false);
    m->SetVertex(0, p.PointAt(cx - r, cy - r));
    m->SetVertex(1, p.PointAt(cx + r, cy - r));
    m->SetVertex(2, p.PointAt(cx + r, cy + r));
    m->SetVertex(3, p.PointAt(cx - r, cy + r));
    m->SetTriangle(0, 0, 1, 2);
    m->SetTriangle(1, 0, 2, 3);
    return m;
}

std::vector<std::unique_ptr<ON_Curve>> meshPlaneCurves(const ON_Mesh& mesh, const ON_Plane& p, double tol)
{
    std::unique_ptr<ON_Mesh> pm = planeMesh(p, mesh.BoundingBox());
    return meshIntersections(mesh, *pm, tol);
}

// Where a plane cuts any one shape (surface, polysurface, curve, mesh).
void cutShape(const ON_Geometry& g, const ON_Plane& p, double tol, Data& curves, Data* points = nullptr)
{
    if (const auto* m = ON_Mesh::Cast(&g)) {
        for (auto& c : meshPlaneCurves(*m, p, tol)) curves.push_back(geometry(std::move(c)));
        return;
    }
    PlaneCut cut = cutWithPlane({&g}, p, tol);
    for (auto& c : cut.curves) curves.push_back(geometry(std::move(c)));
    if (points)
        for (const ON_3dPoint& q : cut.points) points->push_back(Value::point(q));
}

// The nearest hit along a segment from `from` among obstacles (curves, surfaces, polysurfaces, meshes); -1 if none.
int nearestHit(const ON_3dPoint& from, const ON_3dPoint& to, const std::vector<const ON_Geometry*>& obstacles, double tol, ON_3dPoint& hit)
{
    ON_LineCurve ray(from, to);
    int which = -1;
    double best = ON_DBL_MAX;
    for (size_t i = 0; i < obstacles.size(); ++i) {
        std::vector<ON_3dPoint> pts;
        if (const auto* c = ON_Curve::Cast(obstacles[i]))
            for (const CurveHit& h : intersectCurves(ray, *c, tol)) pts.push_back(h.point);
        else if (const auto* m = ON_Mesh::Cast(obstacles[i])) pts = curveMeshIntersections(ray, *m, tol);
        else {
            std::unique_ptr<ON_Brep> made;
            const ON_Brep* b = ON_Brep::Cast(obstacles[i]);
            if (!b)
                if (const auto* s = ON_Surface::Cast(obstacles[i])) made.reset(s->BrepForm()), b = made.get();
            if (!b)
                if (const auto* e = ON_Extrusion::Cast(obstacles[i])) made.reset(e->BrepForm()), b = made.get();
            if (b) pts = intersectCurveBrep(ray, *b, tol);
        }
        for (const ON_3dPoint& p : pts) {
            const double d = from.DistanceTo(p);
            if (d > tol && d < best) best = d, hit = p, which = int(i);
        }
    }
    return which;
}

// ---- regions

// A closed curve as a polygon in the plane's (x, y).
std::vector<ON_2dPoint> polygonIn(const ON_Curve& c, const ON_Plane& p)
{
    std::vector<ON_2dPoint> poly;
    const int n = std::max(64, c.SpanCount() * 16);
    for (int i = 0; i < n; ++i) {
        double x, y;
        p.ClosestPointTo(c.PointAt(c.Domain().ParameterAt(double(i) / n)), &x, &y);
        poly.emplace_back(x, y);
    }
    return poly;
}

bool inPolygon(const std::vector<ON_2dPoint>& poly, const ON_2dPoint& q)
{
    bool in = false;
    for (size_t i = 0, j = poly.size() - 1; i < poly.size(); j = i++)
        if ((poly[i].y > q.y) != (poly[j].y > q.y) && q.x < (poly[j].x - poly[i].x) * (q.y - poly[i].y) / (poly[j].y - poly[i].y) + poly[i].x) in = !in;
    return in;
}

// A point inside a region given as loops (outline, then holes) in the plane.
bool regionPoint(const std::vector<std::vector<ON_2dPoint>>& loops, ON_2dPoint& out)
{
    if (loops.empty() || loops[0].size() < 3) return false;
    double y0 = ON_DBL_MAX, y1 = -ON_DBL_MAX;
    for (const auto& q : loops[0]) y0 = std::min(y0, q.y), y1 = std::max(y1, q.y);
    // A few scan lines across it; the middle of the widest first stretch inside.
    double bestW = 0;
    for (double f : {0.5, 0.37, 0.63, 0.21, 0.79, 0.11, 0.89}) {
        const double y = y0 + f * (y1 - y0) + 1e-7 * (y1 - y0);
        std::vector<double> xs;
        for (const auto& poly : loops)
            for (size_t i = 0, j = poly.size() - 1; i < poly.size(); j = i++)
                if ((poly[i].y > y) != (poly[j].y > y)) xs.push_back(poly[i].x + (y - poly[i].y) * (poly[j].x - poly[i].x) / (poly[j].y - poly[i].y));
        std::sort(xs.begin(), xs.end());
        for (size_t i = 0; i + 1 < xs.size(); i += 2)
            if (xs[i + 1] - xs[i] > bestW) bestW = xs[i + 1] - xs[i], out = ON_2dPoint((xs[i] + xs[i + 1]) / 2, y);
    }
    return bestW > 0;
}

enum class RegionOp { Union, Intersection, Difference };

// Planar closed curves combined: union of A, A and B, or A less B. The outlines as closed curves.
bool regionBoolean(const std::vector<const ON_Curve*>& A, const std::vector<const ON_Curve*>& B, RegionOp op, double tol,
                   std::vector<std::unique_ptr<ON_Curve>>& out, std::string& error)
{
    for (const auto* c : A)
        if (!c->IsClosed()) {
            error = tr("Regions must be closed curves.");
            return false;
        }
    for (const auto* c : B)
        if (!c->IsClosed()) {
            error = tr("Regions must be closed curves.");
            return false;
        }
    std::vector<const ON_Curve*> all = A;
    all.insert(all.end(), B.begin(), B.end());
    if (all.empty()) {
        error = tr("Regions must be closed curves.");
        return false;
    }
    CurveRegions regions(all, tol);
    if (!regions.error().empty()) {
        error = tr(regions.error().c_str());
        return false;
    }
    const ON_Plane& p = regions.plane();
    std::vector<std::vector<ON_2dPoint>> pa, pb;
    for (const auto* c : A) pa.push_back(polygonIn(*c, p));
    for (const auto* c : B) pb.push_back(polygonIn(*c, p));
    auto inside = [](const std::vector<std::vector<ON_2dPoint>>& set, const ON_2dPoint& q) {
        return std::any_of(set.begin(), set.end(), [&](const auto& poly) { return inPolygon(poly, q); });
    };
    std::vector<int> picked;
    for (int r = 0; r < regions.count(); ++r) {
        std::vector<std::vector<ON_2dPoint>> loops;
        for (const auto& loop : regions.loops(r)) {
            std::vector<ON_2dPoint> poly;
            for (const ON_3dPoint& q : loop) {
                double x, y;
                p.ClosestPointTo(q, &x, &y);
                poly.emplace_back(x, y);
            }
            loops.push_back(std::move(poly));
        }
        ON_2dPoint q;
        if (!regionPoint(loops, q)) continue;
        const bool a = inside(pa, q), b = inside(pb, q);
        const bool keep = op == RegionOp::Union ? (a || b) : op == RegionOp::Intersection ? (a && b) : (a && !b);
        if (keep) picked.push_back(r);
    }
    if (!picked.empty()) out = regions.outlines(picked, true);
    return true;
}

// A rectangle in plane p along the line from s to e, w wide.
std::unique_ptr<ON_Curve> slitRectangle(const ON_Plane& p, const ON_3dPoint& s, const ON_3dPoint& e, double w)
{
    ON_3dVector d = e - s;
    if (d.Length() <= ON_ZERO_TOLERANCE) return nullptr;
    d.Unitize();
    ON_3dVector side = ON_CrossProduct(p.zaxis, d);
    side.Unitize();
    side *= w / 2;
    ON_Polyline pl;
    pl.Append(s - side);
    pl.Append(e - side);
    pl.Append(e + side);
    pl.Append(s + side);
    pl.Append(s - side);
    return std::make_unique<ON_PolylineCurve>(pl);
}

// Where the line crosses a closed planar curve, as parameters along the line, in order.
std::vector<double> lineCrossings(const ON_Line& l, const ON_Curve& c, double tol)
{
    std::vector<double> ts;
    ON_LineCurve lc(l);
    // The line curve runs over its length: as 0 to 1 along the line.
    for (const CurveHit& h : intersectCurves(lc, c, tol)) ts.push_back(lc.Domain().NormalizedParameterAt(h.ta));
    std::sort(ts.begin(), ts.end());
    return ts;
}

// ---- curves cut by regions and solids

struct CurvePieces {
    std::vector<std::unique_ptr<ON_Curve>> inside, outside;
    std::vector<ON_3dPoint> cuts;
};

template <typename Inside>
CurvePieces cutCurve(const ON_Curve& c, const std::vector<const ON_Geometry*>& cutters, double tol, Inside inside)
{
    CurvePieces r;
    const std::vector<double> at = curveCutPositions(c, cutters, tol);
    auto pieces = splitCurve(c, at, tol);
    // The cut points: where one piece ends and the next starts (a closed curve's last piece ends at the first cut).
    for (size_t i = 0; i < pieces.size(); ++i)
        if (i + 1 < pieces.size() || (c.IsClosed() && pieces.size() > 1)) r.cuts.push_back(pieces[i]->PointAtEnd());
    for (auto& piece : pieces) {
        const ON_3dPoint mid = piece->PointAt(piece->Domain().Mid());
        (inside(mid) ? r.inside : r.outside).push_back(std::move(piece));
    }
    return r;
}

// Every curve meets every other: the pairs and where.
struct Pairs {
    std::vector<ON_3dPoint> points;
    std::vector<int> a, b;
    std::vector<double> ta, tb;
};

Pairs allPairs(const std::vector<const ON_Curve*>& cs, double tol)
{
    Pairs r;
    for (size_t i = 0; i < cs.size(); ++i)
        for (size_t j = i + 1; j < cs.size(); ++j)
            for (const CurveHit& h : intersectCurves(*cs[i], *cs[j], tol)) {
                r.points.push_back(h.point);
                r.a.push_back(int(i));
                r.b.push_back(int(j));
                r.ta.push_back(h.ta);
                r.tb.push_back(h.tb);
            }
    return r;
}

// Whether two objects touch or one holds the other (a closed polysurface or mesh holds what is inside it).
bool collide(const ON_Geometry& a, const ON_Geometry& b, double tol)
{
    auto pointOfGeom = [](const ON_Geometry& g, ON_3dPoint& p) {
        if (const auto* po = ON_Point::Cast(&g)) return p = po->point, true;
        if (const auto* c = ON_Curve::Cast(&g)) return p = c->PointAtStart(), true;
        if (const auto* m = ON_Mesh::Cast(&g); m && m->VertexCount()) return p = m->Vertex(0), true;
        if (const auto* br = ON_Brep::Cast(&g); br && br->m_V.Count()) return p = br->m_V[0].point, true;
        return false;
    };
    auto holds = [&](const ON_Geometry& outer, const ON_Geometry& inner) {
        ON_3dPoint p;
        if (!pointOfGeom(inner, p)) return false;
        if (const auto* br = ON_Brep::Cast(&outer); br && br->IsSolid()) return insideSolid(*br, p);
        if (const auto* m = ON_Mesh::Cast(&outer); m && m->IsClosed()) {
            // Odd crossings of a ray from the point: inside.
            ON_LineCurve ray(p, p + ON_3dVector(0.5773, 0.5774, 0.5775) * (m->BoundingBox().Diagonal().Length() * 4 + 1));
            return curveMeshIntersections(ray, *m, tol).size() % 2 == 1;
        }
        return false;
    };
    const auto* pa = ON_Point::Cast(&a);
    const auto* pb = ON_Point::Cast(&b);
    if (pa || pb) {
        const ON_3dPoint p = pa ? pa->point : pb->point;
        const ON_Geometry& other = pa ? b : a;
        ON_3dPoint q;
        if (closestPointOn(other, p, q) && q.DistanceTo(p) <= tol) return true;
        return holds(other, pa ? a : b);
    }
    const ObjectHits h = intersectObjects(a, b, tol);
    if (!h.curves.empty() || !h.points.empty()) return true;
    return holds(a, b) || holds(b, a);
}

std::vector<const ON_Geometry*> geometriesIn(const Data& d, std::vector<std::shared_ptr<const ON_Geometry>>& keep)
{
    std::vector<const ON_Geometry*> out;
    for (const Value& v : d) {
        if (const ON_3dPoint* p = v.asPoint()) {
            auto po = std::make_shared<const ON_Point>(*p);
            keep.push_back(po);
            out.push_back(po.get());
        } else if (const ON_Geometry* g = geometryOf(v)) {
            if (const auto* e = ON_Extrusion::Cast(g)) {
                std::shared_ptr<const ON_Geometry> b(e->BrepForm());
                if (b) keep.push_back(b), out.push_back(b.get());
            } else if (const auto* s = ON_Surface::Cast(g)) {
                std::shared_ptr<const ON_Geometry> b(s->BrepForm());
                if (b) keep.push_back(b), out.push_back(b.get());
            } else out.push_back(g);
        }
    }
    return out;
}

bool solidsOut(RunArgs& a, BooleanResult r, std::string& error)
{
    if (!r.error.empty() && r.breps.empty()) {
        error = tr(r.error.c_str());
        return false;
    }
    if (!r.meet && a.item == 0) a.warnings.push_back(tr("The solids do not meet."));
    for (auto& b : r.breps) a.out[0].push_back(geometry(std::move(b)));
    return true;
}

std::vector<const ON_Mesh*> meshesIn(const Data& d, std::vector<std::shared_ptr<const ON_Mesh>>& keep, double tol)
{
    std::vector<const ON_Mesh*> out;
    for (const Value& v : d) {
        const ON_Geometry* g = geometryOf(v);
        if (const auto* m = ON_Mesh::Cast(g)) out.push_back(m);
        else {
            std::shared_ptr<const ON_Brep> kb;
            if (const ON_Brep* b = brepOf(Data{v}, kb))
                if (std::shared_ptr<const ON_Mesh> m{meshOfBrep(*b, tol).release()}) keep.push_back(m), out.push_back(m.get());
        }
    }
    return out;
}

bool meshesOut(RunArgs& a, MeshBooleanResult r, std::string& error)
{
    if (!r.error.empty() && r.meshes.empty()) {
        error = tr(r.error.c_str());
        return false;
    }
    if (!r.met && a.item == 0) a.warnings.push_back(tr("The meshes do not meet."));
    for (auto& m : r.meshes) a.out[0].push_back(geometry(std::make_unique<ON_Mesh>(m)));
    return true;
}

std::vector<NodeKind> intersectKinds()
{
    std::vector<NodeKind> ks;
    // ---------------------------------------------------------------- mathematical
    {
        NodeKind k = xkind("x.brep_line", "Polysurface | Line");
        k.inputs = {in("Polysurface", Type::Geometry), in("Line", Type::Geometry)};
        k.outputs = {out("Points", Type::Point)};
        k.run = [](RunArgs& a, std::string& error) {
            std::shared_ptr<const ON_Brep> keep;
            const ON_Brep* b = brepIn(a.in[0], keep, error, tr("Polysurface takes a surface or polysurface."));
            ON_Line l;
            if (!b || !lineOf(a.in[1], l, error, tr("Line takes a line."))) return false;
            ON_LineCurve lc(l);
            for (const ON_3dPoint& p : intersectCurveBrep(lc, *b, tolerance(a.ctx))) a.out[0].push_back(Value::point(p));
            return true;
        };
        ks.push_back(described(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "Where a line passes through a surface or polysurface")));
    }
    {
        NodeKind k = xkind("x.brep_plane", "Polysurface | Plane");
        k.inputs = {in("Shape", Type::Geometry), in("Plane", Type::Plane, plane(ON_Plane::World_xy))};
        k.outputs = {out("Curves", Type::Geometry), out("Points", Type::Point)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Geometry* g = geometryOf(a.in[0]);
            if (!g) {
                error = tr("Shape takes a surface, polysurface, mesh or curve.");
                return false;
            }
            cutShape(*g, planeOf(a.in[1]), tolerance(a.ctx), a.out[0], &a.out[1]);
            return true;
        };
        ks.push_back(described(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "The section curves where a plane cuts a surface, polysurface or mesh (points for curves)")));
    }
    {
        NodeKind k = xkind("x.curve_plane", "Curve | Plane");
        k.inputs = {in("Curve", Type::Geometry), in("Plane", Type::Plane, plane(ON_Plane::World_xy))};
        k.outputs = {out("Points", Type::Point), out("Parameters", Type::Number), out("U", Type::Number), out("V", Type::Number)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Curve* c = needCurve(a.in[0], error, tr("Curve takes a curve."));
            if (!c) return false;
            const ON_Plane p = planeOf(a.in[1]);
            PlaneCut cut = cutWithPlane({c}, p, tolerance(a.ctx));
            for (const ON_3dPoint& q : cut.points) {
                double u, v;
                p.ClosestPointTo(q, &u, &v);
                a.out[0].push_back(Value::point(q));
                a.out[1].push_back(Value::number(closestParameter(*c, q)));
                a.out[2].push_back(Value::number(u));
                a.out[3].push_back(Value::number(v));
            }
            return true;
        };
        ks.push_back(described(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "Where a curve passes through a plane: points, curve parameters and plane coordinates")));
    }
    {
        NodeKind k = xkind("x.line_line", "Line | Line");
        k.inputs = {in("A", Type::Geometry), in("B", Type::Geometry)};
        k.outputs = {out("Parameter A", Type::Number), out("Parameter B", Type::Number), out("Point A", Type::Point), out("Point B", Type::Point)};
        k.run = [](RunArgs& a, std::string& error) {
            ON_Line la, lb;
            if (!lineOf(a.in[0], la, error, tr("A takes a line.")) || !lineOf(a.in[1], lb, error, tr("B takes a line."))) return false;
            // The nearest points of the two endless lines; parameters 0 to 1 between each line's ends.
            double ta = 0, tb = 0;
            if (!ON_Intersect(la, lb, &ta, &tb)) {
                error = tr("The lines are parallel.");
                return false;
            }
            a.out[0].push_back(Value::number(ta));
            a.out[1].push_back(Value::number(tb));
            a.out[2].push_back(Value::point(la.PointAt(ta)));
            a.out[3].push_back(Value::point(lb.PointAt(tb)));
            return true;
        };
        ks.push_back(described(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "The nearest points of two lines taken as endless (the same point where they cross)")));
    }
    {
        NodeKind k = xkind("x.line_plane", "Line | Plane");
        k.inputs = {in("Line", Type::Geometry), in("Plane", Type::Plane, plane(ON_Plane::World_xy))};
        k.outputs = {out("Point", Type::Point), out("Parameter", Type::Number), out("U", Type::Number), out("V", Type::Number)};
        k.run = [](RunArgs& a, std::string& error) {
            ON_Line l;
            if (!lineOf(a.in[0], l, error, tr("Line takes a line."))) return false;
            const ON_Plane p = planeOf(a.in[1]);
            double t = 0;
            if (!ON_Intersect(l, p, &t)) {
                error = tr("The line is parallel to the plane.");
                return false;
            }
            const ON_3dPoint q = l.PointAt(t);
            double u, v;
            p.ClosestPointTo(q, &u, &v);
            a.out[0].push_back(Value::point(q));
            a.out[1].push_back(Value::number(t));
            a.out[2].push_back(Value::number(u));
            a.out[3].push_back(Value::number(v));
            return true;
        };
        ks.push_back(described(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "Where an endless line meets a plane")));
    }
    {
        NodeKind k = xkind("x.plane_plane", "Plane | Plane");
        k.inputs = {in("A", Type::Plane, plane(ON_Plane::World_xy)), in("B", Type::Plane, plane(ON_Plane::World_yz)), in("Length", Type::Number, num(10))};
        k.outputs = {out("Line", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Plane pa = planeOf(a.in[0]), pb = planeOf(a.in[1]);
            ON_Line l;
            if (!ON_Intersect(pa, pb, l)) {
                error = tr("The planes are parallel.");
                return false;
            }
            // Length long, centred on the point nearest A's origin.
            ON_3dVector d = l.Direction();
            d.Unitize();
            const ON_3dPoint c = l.ClosestPointTo(pa.origin);
            const double h = number(a.in[2]) / 2;
            a.out[0].push_back(lineValue(ON_Line(c - h * d, c + h * d)));
            return true;
        };
        ks.push_back(described(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "The line where two planes meet, Length long, centred near the first plane's origin")));
    }
    {
        NodeKind k = xkind("x.plane3", "Three Planes");
        k.inputs = {in("A", Type::Plane, plane(ON_Plane::World_xy)), in("B", Type::Plane, plane(ON_Plane::World_yz)),
                    in("C", Type::Plane, plane(ON_Plane::World_zx)), in("Length", Type::Number, num(10))};
        k.outputs = {out("Point", Type::Point), out("Line AB", Type::Geometry), out("Line AC", Type::Geometry), out("Line BC", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Plane pa = planeOf(a.in[0]), pb = planeOf(a.in[1]), pc = planeOf(a.in[2]);
            ON_3dPoint q;
            if (!ON_Intersect(pa, pb, pc, q)) {
                error = tr("The planes do not meet at one point.");
                return false;
            }
            a.out[0].push_back(Value::point(q));
            const double h = number(a.in[3]) / 2;
            auto line = [&](const ON_Plane& x, const ON_Plane& y, size_t o) {
                ON_Line l;
                if (!ON_Intersect(x, y, l)) return;
                ON_3dVector d = l.Direction();
                d.Unitize();
                a.out[o].push_back(lineValue(ON_Line(q - h * d, q + h * d)));
            };
            line(pa, pb, 1);
            line(pa, pc, 2);
            line(pb, pc, 3);
            return true;
        };
        ks.push_back(described(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "The point where three planes meet, and the lines where each two meet")));
    }
    {
        NodeKind k = xkind("x.mesh_plane", "Mesh | Plane");
        k.inputs = {in("Mesh", Type::Geometry), in("Plane", Type::Plane, plane(ON_Plane::World_xy))};
        k.outputs = {out("Curves", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            const auto* m = ON_Mesh::Cast(geometryOf(a.in[0]));
            if (!m) {
                error = tr("Mesh takes a mesh.");
                return false;
            }
            for (auto& c : meshPlaneCurves(*m, planeOf(a.in[1]), tolerance(a.ctx))) a.out[0].push_back(geometry(std::move(c)));
            return true;
        };
        ks.push_back(described(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "The polylines where a plane cuts a mesh")));
    }
    {
        NodeKind k = xkind("x.mesh_ray", "Mesh | Ray");
        k.inputs = {in("Mesh", Type::Geometry), in("Point", Type::Point, point(0, 0, 0)), in("Direction", Type::Vector, vector(0, 0, 1))};
        k.outputs = {out("Point", Type::Point), out("Hit", Type::Boolean), out("Distance", Type::Number)};
        k.run = [](RunArgs& a, std::string& error) {
            const auto* m = ON_Mesh::Cast(geometryOf(a.in[0]));
            if (!m) {
                error = tr("Mesh takes a mesh.");
                return false;
            }
            ON_3dVector d = vectorOf(a.in[2]);
            if (!d.Unitize()) {
                error = tr("Direction must not be zero.");
                return false;
            }
            const ON_3dPoint from = pointOf(a.in[1]);
            ON_BoundingBox bb = m->BoundingBox();
            bb.Set(from, true);
            ON_3dPoint hit;
            const int which = nearestHit(from, from + d * (bb.Diagonal().Length() * 2 + 1), {m}, tolerance(a.ctx), hit);
            a.out[1].push_back(Value::boolean(which >= 0));
            if (which >= 0) {
                a.out[0].push_back(Value::point(hit));
                a.out[2].push_back(Value::number(from.DistanceTo(hit)));
            }
            return true;
        };
        ks.push_back(described(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "The first point where a ray from a point along a direction hits a mesh")));
    }
    {
        NodeKind k = xkind("x.contour", "Contour");
        k.inputs = {in("Shape", Type::Geometry), in("Point", Type::Point, point(0, 0, 0)), in("Direction", Type::Vector, vector(0, 0, 1)),
                    in("Distance", Type::Number, num(1))};
        k.outputs = {out("Contours", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Geometry* g = geometryOf(a.in[0]);
            if (!g) {
                error = tr("Shape takes a surface, polysurface, mesh or curve.");
                return false;
            }
            ON_3dVector d = vectorOf(a.in[2]);
            if (!d.Unitize()) {
                error = tr("Direction must not be zero.");
                return false;
            }
            const ON_3dPoint start = pointOf(a.in[1]);
            const double tol = tolerance(a.ctx);
            std::string why;
            // A mesh is spaced by its box (a surface stands in for it, of the same extent).
            std::unique_ptr<ON_Brep> boxStandIn;
            const ON_Geometry* spacing = g;
            if (ON_Mesh::Cast(g)) {
                ON_3dPoint c[8];
                g->BoundingBox().GetCorners(c);
                boxStandIn.reset(ON_BrepBox(c));
                spacing = boxStandIn ? boxStandIn.get() : g;
            }
            const std::vector<double> offs = contourOffsets({spacing}, start, d, number(a.in[3]), tol, why);
            if (offs.empty()) {
                if (!why.empty()) {
                    error = tr(why.c_str());
                    return false;
                }
                return true;
            }
            for (double o : offs) {
                if (!keepGoing(a, 0)) return true;
                ON_Plane p(start + o * d, d);
                cutShape(*g, p, tol, a.out[0]);
            }
            return true;
        };
        ks.push_back(described(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "Sections of a shape by planes Distance apart along a direction from a point")));
    }
    {
        NodeKind k = xkind("x.isovist", "Isovist");
        k.inputs = {in("Plane", Type::Plane, plane(ON_Plane::World_xy)), in("Count", Type::Integer, integer(36)), in("Radius", Type::Number, num(10)),
                    whole("Obstacles", Type::Geometry)};
        k.outputs = {out("Points", Type::Point), out("Distance", Type::Number), out("Index", Type::Integer)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Plane p = planeOf(a.in[0]);
            const long long n = integerOf(a.in[1]);
            const double r = number(a.in[2]);
            if (n < 1 || n > 100000 || r <= ON_ZERO_TOLERANCE) {
                error = tr("Count must be 1 to 100000 and Radius more than zero.");
                return false;
            }
            std::vector<std::shared_ptr<const ON_Geometry>> keep;
            const auto obs = geometriesIn(a.in[3], keep);
            // Rays in the plane, evenly round; each stops at its first obstacle (Index -1 when none, at Radius).
            for (long long i = 0; i < n; ++i) {
                if (i % 64 == 0 && !keepGoing(a, double(i) / double(n))) return true;
                const double ang = 2 * ON_PI * double(i) / double(n);
                const ON_3dVector d = std::cos(ang) * p.xaxis + std::sin(ang) * p.yaxis;
                ON_3dPoint hit = p.origin + r * d;
                const int which = nearestHit(p.origin, hit, obs, tolerance(a.ctx), hit);
                a.out[0].push_back(Value::point(hit));
                a.out[1].push_back(Value::number(p.origin.DistanceTo(hit)));
                a.out[2].push_back(Value::integer(which));
            }
            return true;
        };
        ks.push_back(described(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "What can be seen from a point: Count rays round a plane stopped by obstacles or at Radius")));
    }
    {
        NodeKind k = xkind("x.isovist_ray", "Isovist Ray");
        k.inputs = {in("Start", Type::Point, point(0, 0, 0)), in("Direction", Type::Vector, vector(1, 0, 0)), in("Radius", Type::Number, num(10)),
                    whole("Obstacles", Type::Geometry)};
        k.outputs = {out("Point", Type::Point), out("Distance", Type::Number), out("Index", Type::Integer)};
        k.run = [](RunArgs& a, std::string& error) {
            ON_3dVector d = vectorOf(a.in[1]);
            const double r = number(a.in[2]);
            if (!d.Unitize() || r <= ON_ZERO_TOLERANCE) {
                error = tr("Direction must not be zero and Radius more than zero.");
                return false;
            }
            std::vector<std::shared_ptr<const ON_Geometry>> keep;
            const auto obs = geometriesIn(a.in[3], keep);
            const ON_3dPoint s = pointOf(a.in[0]);
            ON_3dPoint hit = s + r * d;
            const int which = nearestHit(s, hit, obs, tolerance(a.ctx), hit);
            a.out[0].push_back(Value::point(hit));
            a.out[1].push_back(Value::number(s.DistanceTo(hit)));
            a.out[2].push_back(Value::integer(which));
            return true;
        };
        ks.push_back(described(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "One sight line from a point: where it is first stopped by an obstacle, or ends at Radius")));
    }
    {
        NodeKind k = xkind("x.plane_region", "Plane Region");
        k.inputs = {in("Plane", Type::Plane, plane(ON_Plane::World_xy)), whole("Bounds", Type::Plane), in("Size", Type::Number, num(100))};
        k.outputs = {out("Region", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Plane p = planeOf(a.in[0]);
            const double s = number(a.in[2]) / 2;
            if (s <= ON_ZERO_TOLERANCE) {
                error = tr("Size must be more than zero.");
                return false;
            }
            // A square Size wide on the plane, cut by each bounding plane, keeping the side the plane's origin is on.
            std::vector<ON_3dPoint> poly = {p.PointAt(-s, -s), p.PointAt(s, -s), p.PointAt(s, s), p.PointAt(-s, s)};
            for (const Value& v : a.in[1]) {
                const ON_Plane* b = v.asPlane();
                if (!b) continue;
                const double side = b->DistanceTo(p.origin) >= 0 ? 1 : -1;
                std::vector<ON_3dPoint> next;
                for (size_t i = 0; i < poly.size(); ++i) {
                    const ON_3dPoint& c = poly[i];
                    const ON_3dPoint& d = poly[(i + 1) % poly.size()];
                    const double dc = side * b->DistanceTo(c), dd = side * b->DistanceTo(d);
                    if (dc >= 0) next.push_back(c);
                    if ((dc >= 0) != (dd >= 0)) next.push_back(c + (d - c) * (dc / (dc - dd)));
                }
                poly = std::move(next);
                if (poly.size() < 3) break;
            }
            if (poly.size() < 3) {
                error = tr("The bounds leave nothing of the plane.");
                return false;
            }
            ON_Polyline pl;
            for (const auto& q : poly) pl.Append(q);
            pl.Append(poly[0]);
            a.out[0].push_back(geometry(std::make_unique<ON_PolylineCurve>(pl)));
            return true;
        };
        ks.push_back(described(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "The part of a plane (a square Size wide) on the origin's side of every bounding plane")));
    }
    {
        NodeKind k = xkind("x.cloud_section", "Point Cloud Section");
        k.inputs = {whole("Cloud", Type::Point), in("Plane", Type::Plane, plane(ON_Plane::World_xy)), in("Thickness", Type::Number, num(0.1))};
        k.outputs = {out("Curves", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            const auto pts = pointsIn(a.in[0]);
            const double t = number(a.in[2]);
            if (pts.empty() || t <= 0) {
                error = tr("Cloud takes points and Thickness must be more than zero.");
                return false;
            }
            // The points within half the thickness of the plane, laid on it, linked nearest to nearest.
            const ON_Plane p = planeOf(a.in[1]);
            std::vector<ON_3dPoint> near;
            for (const auto& q : pts)
                if (std::abs(p.DistanceTo(q)) <= t / 2) near.push_back(p.ClosestPointTo(q));
            if (near.size() < 2) return true;
            ON_Polyline pl;
            for (const auto& q : chainNearest(near)) pl.Append(q);
            a.out[0].push_back(geometry(std::make_unique<ON_PolylineCurve>(pl)));
            return true;
        };
        ks.push_back(described(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "A polyline through the points of a cloud lying within Thickness of a plane")));
    }
    {
        NodeKind k = xkind("x.cloud_contour", "Point Cloud Contour");
        k.inputs = {whole("Cloud", Type::Point), in("Point", Type::Point, point(0, 0, 0)), in("Direction", Type::Vector, vector(0, 0, 1)),
                    in("Distance", Type::Number, num(1)), in("Thickness", Type::Number, num(0.1))};
        k.outputs = {out("Curves", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            const auto pts = pointsIn(a.in[0]);
            ON_3dVector d = vectorOf(a.in[2]);
            const double step = number(a.in[3]), t = number(a.in[4]);
            if (pts.empty() || !d.Unitize() || step <= ON_ZERO_TOLERANCE || t <= 0) {
                error = tr("Cloud takes points; Direction must not be zero, Distance and Thickness more than zero.");
                return false;
            }
            // Planes Distance apart along Direction from Point, both ways, across the cloud; a section at each.
            const ON_3dPoint s = pointOf(a.in[1]);
            double lo = ON_DBL_MAX, hi = -ON_DBL_MAX;
            for (const auto& q : pts) lo = std::min(lo, (q - s) * d), hi = std::max(hi, (q - s) * d);
            const long long k0 = (long long)std::ceil(lo / step - 1e-9), k1 = (long long)std::floor(hi / step + 1e-9);
            if (k1 - k0 > 1000) {
                error = tr("That would be more than 1000 sections.");
                return false;
            }
            for (long long kk = k0; kk <= k1; ++kk) {
                const ON_Plane p(s + double(kk) * step * d, d);
                std::vector<ON_3dPoint> near;
                for (const auto& q : pts)
                    if (std::abs(p.DistanceTo(q)) <= t / 2) near.push_back(p.ClosestPointTo(q));
                if (near.size() < 2) continue;
                ON_Polyline pl;
                for (const auto& q : chainNearest(near)) pl.Append(q);
                a.out[0].push_back(geometry(std::make_unique<ON_PolylineCurve>(pl)));
            }
            return true;
        };
        ks.push_back(described(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "Sections of a point cloud by planes Distance apart along a direction, each a polyline")));
    }
    // ---------------------------------------------------------------- physical
    {
        NodeKind k = xkind("x.brep_brep", "Polysurface | Polysurface");
        k.inputs = {in("A", Type::Geometry), in("B", Type::Geometry)};
        k.outputs = {out("Curves", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            std::shared_ptr<const ON_Brep> k1, k2;
            const ON_Brep* A = brepIn(a.in[0], k1, error, tr("A takes a surface or polysurface."));
            const ON_Brep* B = A ? brepIn(a.in[1], k2, error, tr("B takes a surface or polysurface.")) : nullptr;
            if (!B) return false;
            SurfaceHits h = intersectBreps(*A, *B, tolerance(a.ctx));
            if (!h.warning.empty() && a.item == 0) a.warnings.push_back(tr(h.warning.c_str()));
            for (auto& c : h.curves) a.out[0].push_back(geometry(std::move(c)));
            return true;
        };
        ks.push_back(described(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "The curves where two surfaces or polysurfaces cross")));
    }
    {
        NodeKind k = xkind("x.brep_curve", "Polysurface | Curve");
        k.inputs = {in("Polysurface", Type::Geometry), in("Curve", Type::Geometry)};
        k.outputs = {out("Points", Type::Point), out("Parameters", Type::Number)};
        k.run = [](RunArgs& a, std::string& error) {
            std::shared_ptr<const ON_Brep> keep;
            const ON_Brep* b = brepIn(a.in[0], keep, error, tr("Polysurface takes a surface or polysurface."));
            const ON_Curve* c = b ? needCurve(a.in[1], error, tr("Curve takes a curve.")) : nullptr;
            if (!c) return false;
            for (const ON_3dPoint& p : intersectCurveBrep(*c, *b, tolerance(a.ctx))) {
                a.out[0].push_back(Value::point(p));
                a.out[1].push_back(Value::number(closestParameter(*c, p)));
            }
            return true;
        };
        ks.push_back(described(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "Where a curve passes through a surface or polysurface, and its parameters there")));
    }
    {
        NodeKind k = xkind("x.surface_curve", "Surface | Curve");
        k.inputs = {in("Surface", Type::Geometry), in("Curve", Type::Geometry)};
        k.outputs = {out("Points", Type::Point), out("U", Type::Number), out("V", Type::Number), out("Normals", Type::Vector),
                     out("Parameters", Type::Number), out("Tangents", Type::Vector)};
        k.run = [](RunArgs& a, std::string& error) {
            std::shared_ptr<const ON_Brep> keep;
            const ON_BrepFace* f = faceIn(a, 0, keep, error);
            const ON_Curve* c = f ? needCurve(a.in[1], error, tr("Curve takes a curve.")) : nullptr;
            if (!c) return false;
            std::unique_ptr<ON_Brep> one(f->Brep()->DuplicateFace(f->m_face_index, false));
            if (!one) return false;
            for (const ON_3dPoint& p : intersectCurveBrep(*c, *one, tolerance(a.ctx))) {
                double u, v;
                nearestOnSurface(*f, p, u, v);
                const double t = closestParameter(*c, p);
                a.out[0].push_back(Value::point(p));
                a.out[1].push_back(Value::number(f->Domain(0).NormalizedParameterAt(u)));
                a.out[2].push_back(Value::number(f->Domain(1).NormalizedParameterAt(v)));
                a.out[3].push_back(Value::vector(faceFrame(*f, u, v).zaxis));
                a.out[4].push_back(Value::number(t));
                a.out[5].push_back(Value::vector(c->TangentAt(t)));
            }
            return true;
        };
        ks.push_back(described(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "Where a curve passes through a surface: points, U and V (0 to 1), normals, curve parameters and tangents")));
    }
    {
        NodeKind k = xkind("x.curve_curve", "Curve | Curve");
        k.inputs = {in("A", Type::Geometry), in("B", Type::Geometry)};
        k.outputs = {out("Points", Type::Point), out("Parameters A", Type::Number), out("Parameters B", Type::Number)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Curve* ca = needCurve(a.in[0], error, tr("A takes a curve."));
            const ON_Curve* cb = ca ? needCurve(a.in[1], error, tr("B takes a curve.")) : nullptr;
            if (!cb) return false;
            for (const CurveHit& h : intersectCurves(*ca, *cb, tolerance(a.ctx))) {
                a.out[0].push_back(Value::point(h.point));
                a.out[1].push_back(Value::number(h.ta));
                a.out[2].push_back(Value::number(h.tb));
            }
            return true;
        };
        ks.push_back(described(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "Where two curves cross or touch, and the parameters on each")));
    }
    {
        NodeKind k = xkind("x.curve_self", "Curve Self Intersections");
        k.inputs = {in("Curve", Type::Geometry)};
        k.outputs = {out("Points", Type::Point), out("Parameters", Type::Number)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Curve* c = needCurve(a.in[0], error, tr("Curve takes a curve."));
            if (!c) return false;
            for (const ON_3dPoint& p : curveSelfIntersections(*c, tolerance(a.ctx))) {
                a.out[0].push_back(Value::point(p));
                a.out[1].push_back(Value::number(closestParameter(*c, p)));
            }
            return true;
        };
        ks.push_back(described(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "Where a curve crosses itself")));
    }
    {
        NodeKind k = xkind("x.multi_curves", "Multiple Curves");
        k.inputs = {whole("Curves", Type::Geometry)};
        k.outputs = {out("Points", Type::Point), out("Index A", Type::Integer), out("Index B", Type::Integer), out("Parameter A", Type::Number),
                     out("Parameter B", Type::Number)};
        k.run = [](RunArgs& a, std::string& error) {
            const auto cs = curvesIn(a.in[0]);
            if (cs.size() < 2) {
                error = tr("Curves takes two or more curves.");
                return false;
            }
            const Pairs pr = allPairs(cs, tolerance(a.ctx));
            for (size_t i = 0; i < pr.points.size(); ++i) {
                a.out[0].push_back(Value::point(pr.points[i]));
                a.out[1].push_back(Value::integer(pr.a[i]));
                a.out[2].push_back(Value::integer(pr.b[i]));
                a.out[3].push_back(Value::number(pr.ta[i]));
                a.out[4].push_back(Value::number(pr.tb[i]));
            }
            return true;
        };
        ks.push_back(described(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "Where any two of some curves cross, which two, and the parameters on each")));
    }
    {
        NodeKind k = xkind("x.mesh_mesh", "Mesh | Mesh");
        k.inputs = {in("A", Type::Geometry), in("B", Type::Geometry)};
        k.outputs = {out("Curves", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            const auto* ma = ON_Mesh::Cast(geometryOf(a.in[0]));
            const auto* mb = ON_Mesh::Cast(geometryOf(a.in[1]));
            if (!ma || !mb) {
                error = tr("A and B take meshes.");
                return false;
            }
            for (auto& c : meshIntersections(*ma, *mb, tolerance(a.ctx))) a.out[0].push_back(geometry(std::move(c)));
            return true;
        };
        ks.push_back(described(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "The polylines where two meshes cross")));
    }
    {
        NodeKind k = xkind("x.mesh_curve", "Mesh | Curve");
        k.inputs = {in("Mesh", Type::Geometry), in("Curve", Type::Geometry)};
        k.outputs = {out("Points", Type::Point), out("Faces", Type::Integer)};
        k.run = [](RunArgs& a, std::string& error) {
            const auto* m = ON_Mesh::Cast(geometryOf(a.in[0]));
            const ON_Curve* c = m ? needCurve(a.in[1], error, tr("Curve takes a curve.")) : nullptr;
            if (!m) error = tr("Mesh takes a mesh.");
            if (!c) return false;
            for (const ON_3dPoint& p : curveMeshIntersections(*c, *m, tolerance(a.ctx))) {
                // The face it passes through: the one whose plane and outline it lies nearest.
                int face = -1;
                double best = ON_DBL_MAX;
                for (int fi = 0; fi < m->FaceCount(); ++fi) {
                    const ON_MeshFace& f = m->m_F[fi];
                    const int nv = f.IsQuad() ? 4 : 3;
                    ON_3dPoint cen(0, 0, 0);
                    for (int j = 0; j < nv; ++j) cen += ON_3dVector(m->Vertex(f.vi[j]));
                    cen = ON_3dPoint(ON_3dVector(cen) / nv);
                    const double d = cen.DistanceTo(p);
                    if (d < best) best = d, face = fi;
                }
                a.out[0].push_back(Value::point(p));
                a.out[1].push_back(Value::integer(face));
            }
            return true;
        };
        ks.push_back(described(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "Where a curve passes through a mesh, and the face nearest each point")));
    }
    {
        NodeKind k = xkind("x.surface_split", "Surface Split");
        k.inputs = {in("Surface", Type::Geometry), whole("Curves", Type::Geometry)};
        k.outputs = {out("Fragments", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            std::shared_ptr<const ON_Brep> keep;
            const ON_Brep* b = brepIn(a.in[0], keep, error, tr("Surface takes a surface or polysurface."));
            if (!b) return false;
            const auto cs = curvesIn(a.in[1]);
            bool cut = false;
            std::string warning;
            int off = 0;
            double offBy = 0;
            auto parts = splitWithCurves(*b, cs, tolerance(a.ctx), false, cut, warning, ON_3dPoint::UnsetPoint, &off, &offBy);
            if (!cut && a.item == 0) {
                a.warnings.push_back(tr("The curves do not divide the surface: it is left whole."));
                if (!warning.empty()) a.warnings.push_back(tr(warning.c_str()));
            }
            // Card N-G1: curves off the surface cut nothing; said, with what to do (a Map to Surface curve's straight sides
            // run under a curved surface's bulge).
            if (off > 0)
                a.warnings.push_back(tr("%1 of the %2 closed curves are not on the surface all the way round (up to %3 off), so they cut no hole: "
                                        "pull them onto it first (Pull Curve).",
                                        std::to_string(off), std::to_string(cs.size()), toText(Value::number(offBy))));
            for (auto& p : parts) a.out[0].push_back(geometry(std::move(p)));
            return true;
        };
        ks.push_back(described(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "A surface cut into pieces along curves pulled onto it; closed curves inside it cut holes")));
    }
    {
        NodeKind k = xkind("x.collision_one", "Collision One to Many");
        k.inputs = {in("Collider", Type::Any), whole("Obstacles", Type::Any)};
        k.outputs = {out("Collision", Type::Boolean), out("Index", Type::Integer)};
        k.run = [](RunArgs& a, std::string& error) {
            std::vector<std::shared_ptr<const ON_Geometry>> keep;
            const auto one = geometriesIn(a.in[0], keep);
            const auto obs = geometriesIn(a.in[1], keep);
            if (one.empty()) {
                error = tr("Collider takes a point or geometry.");
                return false;
            }
            int which = -1;
            for (size_t i = 0; i < obs.size() && which < 0; ++i)
                if (collide(*one[0], *obs[i], tolerance(a.ctx))) which = int(i);
            a.out[0].push_back(Value::boolean(which >= 0));
            a.out[1].push_back(Value::integer(which));
            return true;
        };
        ks.push_back(described(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "Whether one object touches or sits inside any of some others, and the first it meets")));
    }
    {
        NodeKind k = xkind("x.collision_many", "Collision Many to Many");
        k.inputs = {whole("Colliders", Type::Any)};
        k.outputs = {out("Collision", Type::Boolean), out("Count", Type::Integer)};
        k.run = [](RunArgs& a, std::string& error) {
            std::vector<std::shared_ptr<const ON_Geometry>> keep;
            const auto gs = geometriesIn(a.in[0], keep);
            if (gs.empty()) {
                error = tr("Colliders takes points or geometry.");
                return false;
            }
            // For each object: whether it meets any other, and how many.
            std::vector<int> count(gs.size(), 0);
            for (size_t i = 0; i < gs.size(); ++i) {
                if (!keepGoing(a, double(i) / double(gs.size()))) return true;
                for (size_t j = i + 1; j < gs.size(); ++j)
                    if (collide(*gs[i], *gs[j], tolerance(a.ctx))) ++count[i], ++count[j];
            }
            for (int c : count) {
                a.out[0].push_back(Value::boolean(c > 0));
                a.out[1].push_back(Value::integer(c));
            }
            return true;
        };
        ks.push_back(described(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "For each of some objects, whether it touches or sits inside another, and how many")));
    }
    {
        NodeKind k = xkind("x.clash", "Clash");
        k.inputs = {whole("First", Type::Geometry), whole("Second", Type::Geometry)};
        k.outputs = {out("Count", Type::Integer), out("Points", Type::Point), out("First Index", Type::Integer), out("Second Index", Type::Integer)};
        k.run = [](RunArgs& a, std::string& error) {
            std::vector<std::shared_ptr<const ON_Geometry>> keep;
            const auto A = geometriesIn(a.in[0], keep);
            const auto B = geometriesIn(a.in[1], keep);
            if (A.empty() || B.empty()) {
                error = tr("First and Second take geometry.");
                return false;
            }
            // Every pair from the two sets that meets: a point where (the middle of a crossing curve, or a touch point).
            int n = 0;
            const double tol = tolerance(a.ctx);
            for (size_t i = 0; i < A.size(); ++i) {
                if (!keepGoing(a, double(i) / double(A.size()))) return true;
                for (size_t j = 0; j < B.size(); ++j) {
                    if (A[i] == B[j]) continue;
                    const ObjectHits h = intersectObjects(*A[i], *B[j], tol);
                    ON_3dPoint where;
                    if (!h.curves.empty()) where = h.curves[0]->PointAt(h.curves[0]->Domain().Mid());
                    else if (!h.points.empty()) where = h.points[0];
                    else if (collide(*A[i], *B[j], tol)) where = A[i]->BoundingBox().Center();
                    else continue;
                    ++n;
                    a.out[1].push_back(Value::point(where));
                    a.out[2].push_back(Value::integer(int(i)));
                    a.out[3].push_back(Value::integer(int(j)));
                }
            }
            a.out[0].push_back(Value::integer(n));
            return true;
        };
        ks.push_back(described(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "Every pair from two sets of objects that cross or sit one in the other, and where")));
    }
    // ---------------------------------------------------------------- region
    {
        NodeKind k = xkind("x.trim_region", "Trim with Regions");
        k.inputs = {in("Curve", Type::Geometry), whole("Regions", Type::Geometry)};
        k.outputs = {out("Inside", Type::Geometry), out("Outside", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Curve* c = needCurve(a.in[0], error, tr("Curve takes a curve."));
            if (!c) return false;
            const auto regs = curvesIn(a.in[1]);
            ON_Plane p;
            if (regs.empty() || !regs[0]->IsClosed() || !regs[0]->IsPlanar(&p, tolerance(a.ctx))) {
                error = tr("Regions takes closed planar curves.");
                return false;
            }
            // Inside: within any region seen square onto the first region's plane.
            std::vector<std::vector<ON_2dPoint>> polys;
            std::vector<const ON_Geometry*> cutters;
            for (const auto* r : regs) polys.push_back(polygonIn(*r, p)), cutters.push_back(r);
            CurvePieces pieces = cutCurve(*c, cutters, tolerance(a.ctx), [&](const ON_3dPoint& q) {
                double x, y;
                p.ClosestPointTo(q, &x, &y);
                return std::any_of(polys.begin(), polys.end(), [&](const auto& poly) { return inPolygon(poly, ON_2dPoint(x, y)); });
            });
            for (auto& x : pieces.inside) a.out[0].push_back(geometry(std::move(x)));
            for (auto& x : pieces.outside) a.out[1].push_back(geometry(std::move(x)));
            return true;
        };
        ks.push_back(described(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "A curve cut where it crosses closed planar regions, into the pieces inside and outside them")));
    }
    {
        NodeKind k = xkind("x.trim_solid", "Trim with Solids");
        k.inputs = {in("Curve", Type::Geometry), whole("Solids", Type::Geometry)};
        k.outputs = {out("Inside", Type::Geometry), out("Outside", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Curve* c = needCurve(a.in[0], error, tr("Curve takes a curve."));
            if (!c) return false;
            std::vector<std::shared_ptr<const ON_Brep>> keep;
            const auto solids = brepsIn(a.in[1], keep);
            if (solids.empty()) {
                error = tr("Solids takes closed polysurfaces.");
                return false;
            }
            std::vector<const ON_Geometry*> cutters(solids.begin(), solids.end());
            CurvePieces pieces = cutCurve(*c, cutters, tolerance(a.ctx), [&](const ON_3dPoint& q) {
                return std::any_of(solids.begin(), solids.end(), [&](const ON_Brep* s) { return s->IsSolid() && insideSolid(*s, q); });
            });
            for (auto& x : pieces.inside) a.out[0].push_back(geometry(std::move(x)));
            for (auto& x : pieces.outside) a.out[1].push_back(geometry(std::move(x)));
            return true;
        };
        ks.push_back(described(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "A curve cut where it passes through solids, into the pieces inside and outside them")));
    }
    {
        NodeKind k = xkind("x.split_curve_brep", "Split Curve with Polysurfaces");
        k.inputs = {in("Curve", Type::Geometry), whole("Polysurfaces", Type::Geometry)};
        k.outputs = {out("Curves", Type::Geometry), out("Points", Type::Point)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Curve* c = needCurve(a.in[0], error, tr("Curve takes a curve."));
            if (!c) return false;
            std::vector<std::shared_ptr<const ON_Brep>> keep;
            const auto bs = brepsIn(a.in[1], keep);
            std::vector<const ON_Geometry*> cutters(bs.begin(), bs.end());
            CurvePieces pieces = cutCurve(*c, cutters, tolerance(a.ctx), [](const ON_3dPoint&) { return true; });
            for (auto& x : pieces.inside) a.out[0].push_back(geometry(std::move(x)));
            for (const ON_3dPoint& p : pieces.cuts) a.out[1].push_back(Value::point(p));
            return true;
        };
        ks.push_back(described(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "A curve cut where it passes through surfaces or polysurfaces, and the cut points")));
    }
    // ---------------------------------------------------------------- shape: regions
    auto regionKind = [&](const char* key, const char* name, RegionOp op, const char* sentence) {
        NodeKind k = xkind(key, name);
        if (op == RegionOp::Union) k.inputs = {whole("Curves", Type::Geometry)};
        else k.inputs = {whole("A", Type::Geometry), whole("B", Type::Geometry)};
        k.outputs = {out("Result", Type::Geometry)};
        k.run = [op](RunArgs& a, std::string& error) {
            const auto A = curvesIn(a.in[0]);
            const auto B = op == RegionOp::Union ? std::vector<const ON_Curve*>{} : curvesIn(a.in[1]);
            if (A.empty()) {
                error = tr("Regions must be closed curves.");
                return false;
            }
            std::vector<std::unique_ptr<ON_Curve>> res;
            if (!regionBoolean(A, B, op, tolerance(a.ctx), res, error)) return false;
            for (auto& c : res) a.out[0].push_back(geometry(std::move(c)));
            return true;
        };
        ks.push_back(described(std::move(k), sentence));
    };
    regionKind("x.region_union", "Region Union", RegionOp::Union,
               QT_TRANSLATE_NOOP("DNURBS", "The outlines round all the areas inside some closed curves in one plane"));
    regionKind("x.region_intersection", "Region Intersection", RegionOp::Intersection,
               QT_TRANSLATE_NOOP("DNURBS", "The outlines of the areas inside both a curve of A and a curve of B (one plane)"));
    regionKind("x.region_difference", "Region Difference", RegionOp::Difference,
               QT_TRANSLATE_NOOP("DNURBS", "The outlines of the areas inside A's curves and outside B's (one plane)"));
    {
        NodeKind k = xkind("x.region_slits", "Region Slits");
        // Card N-C (docs/commands/node_editor_gh.md): Others (a second group, slotted from the top while Regions are
        // slotted from the bottom), Up (which way is the top) and Overshoot (how far each slot runs past the middle).
        k.inputs = {whole("Regions", Type::Geometry), in("Width", Type::Number, num(0.5)), in("Gap", Type::Number, num(0)),
                    maybe(whole("Others", Type::Geometry)), whole("Up", Type::Vector, vector(0, 0, 1)), in("Overshoot", Type::Number, num(0))};
        k.outputs = {out("Regions", Type::Geometry), out("Others", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            const auto first = curvesIn(a.in[0]);
            const auto second = curvesIn(a.in[3]);
            const double w = number(a.in[1]), gap = number(a.in[2]), tol = tolerance(a.ctx), over = number(a.in[5]);
            // Card 34E (docs/commands/ai_freeform.md): Up takes one direction for every pair, or one per crossing pair in the
            // order the pairs are found (the last one for the rest): rings and radial ribs each want their own "up".
            std::vector<ON_3dVector> ups;
            for (const Value& v : a.in[4]) {
                ON_3dVector u = vectorOf(Data{v});
                ups.push_back(u.Unitize() ? u : ON_3dVector::ZAxis);
            }
            if (ups.empty()) ups.push_back(ON_3dVector::ZAxis);
            int pair = 0, square = 0;
            std::string order;
            if (first.empty() || w <= ON_ZERO_TOLERANCE) {
                error = tr("Regions takes closed planar curves and Width must be more than zero.");
                return false;
            }
            // Regions then Others in one list; with Others, only a region of one group and one of the other cross.
            std::vector<const ON_Curve*> regs = first;
            regs.insert(regs.end(), second.begin(), second.end());
            const size_t nFirst = first.size();
            const bool twoGroups = !second.empty();
            std::vector<ON_Plane> planes(regs.size());
            for (size_t i = 0; i < regs.size(); ++i)
                if (!regs[i]->IsClosed() || !regs[i]->IsPlanar(&planes[i], tol)) {
                    error = tr("Regions takes closed planar curves.");
                    return false;
                }
            // Each crossing pair: along the line their planes share (pointing up), the stretch inside both. The bottom one
            // (the earlier, or the one in Regions) gets a slot from its own bottom edge up to the middle, the top one from
            // the middle up through its own top edge, so they slide together. Each slot runs from the region's own edge
            // (not the other's), so a shorter partner never leaves a closed hole instead of a slot.
            std::vector<std::vector<std::unique_ptr<ON_Curve>>> slots(regs.size());
            for (size_t i = 0; i < regs.size(); ++i)
                for (size_t j = i + 1; j < regs.size(); ++j) {
                    if (twoGroups && (i < nFirst) == (j < nFirst)) continue;
                    ON_Line l;
                    if (!ON_Intersect(planes[i], planes[j], l)) continue;
                    const double big = (regs[i]->BoundingBox().Diagonal().Length() + regs[j]->BoundingBox().Diagonal().Length()) * 2 + 1;
                    ON_3dVector d = l.Direction();
                    d.Unitize();
                    const ON_3dVector& up = ups[std::min(size_t(pair), ups.size() - 1)];
                    if (pair < 12) order += (order.empty() ? "" : ", ") + std::to_string(pair) + ": " + std::to_string(i) + "-" + std::to_string(j);
                    ++pair;
                    if (std::abs(d * up) < 1e-6) ++square;
                    if (d * up < 0) d = -d;
                    const ON_3dPoint c = l.ClosestPointTo(regs[i]->BoundingBox().Center());
                    const ON_Line L(c - big * d, c + big * d);
                    auto inside = [&](const ON_Curve& r) {
                        std::vector<ON_Interval> iv;
                        const auto ts = lineCrossings(L, r, tol);
                        for (size_t q = 0; q + 1 < ts.size(); q += 2) iv.emplace_back(ts[q], ts[q + 1]);
                        return iv;
                    };
                    for (const ON_Interval& x : inside(*regs[i]))
                        for (const ON_Interval& y : inside(*regs[j])) {
                            ON_Interval both;
                            if (!both.Intersection(x, y) || both.Length() * L.Length() <= tol) continue;
                            const double mid = both.Mid();
                            const double ext = (w + gap + tol) / L.Length();
                            const double half = (gap / 2 + over) / L.Length();
                            if (auto r = slitRectangle(planes[i], L.PointAt(x.Min() - ext), L.PointAt(mid + half), w)) slots[i].push_back(std::move(r));
                            if (auto r = slitRectangle(planes[j], L.PointAt(mid - half), L.PointAt(y.Max() + ext), w)) slots[j].push_back(std::move(r));
                        }
                }
            int split = 0;
            for (size_t i = 0; i < regs.size(); ++i) {
                Data& to = a.out[i < nFirst ? 0 : 1];
                if (slots[i].empty()) {
                    to.push_back(geometry(std::unique_ptr<ON_Curve>(regs[i]->DuplicateCurve())));
                    continue;
                }
                std::vector<const ON_Curve*> cut;
                for (auto& s : slots[i]) cut.push_back(s.get());
                std::vector<std::unique_ptr<ON_Curve>> res;
                std::string why;
                bool ok = regionBoolean({regs[i]}, cut, RegionOp::Difference, tol, res, why) && !res.empty();
                if (!ok) {
                    // Card 77H (58L: 6/4 ribs on the 8-7 crate): slots nearly on top of each other (or one ending on
                    // the region's edge) can make the one boolean fail. United first, then taken out; failing that,
                    // one slot at a time, so one awkward slot no longer leaves the whole region unslit.
                    res.clear();
                    std::vector<std::unique_ptr<ON_Curve>> joined;
                    std::string w2;
                    if (cut.size() > 1 && regionBoolean(cut, {}, RegionOp::Union, tol, joined, w2) && !joined.empty()) {
                        std::vector<const ON_Curve*> jc;
                        for (auto& c : joined) jc.push_back(c.get());
                        ok = regionBoolean({regs[i]}, jc, RegionOp::Difference, tol, res, w2) && !res.empty();
                    }
                    if (!ok) {
                        res.clear();
                        res.push_back(std::unique_ptr<ON_Curve>(regs[i]->DuplicateCurve()));
                        int taken = 0;
                        for (const ON_Curve* s : cut) {
                            std::vector<const ON_Curve*> now;
                            for (auto& c : res) now.push_back(c.get());
                            std::vector<std::unique_ptr<ON_Curve>> next;
                            std::string w3;
                            bool cutOne = regionBoolean(now, {s}, RegionOp::Difference, tol, next, w3) && !next.empty();
                            if (!cutOne) {  // a slot side on the region's edge: the slot a hair larger about its middle
                                std::unique_ptr<ON_Curve> grown(s->DuplicateCurve());
                                grown->Transform(ON_Xform::ScaleTransformation(s->BoundingBox().Center(), 1.0 + 20 * tol / std::max(s->BoundingBox().Diagonal().Length(), tol)));
                                next.clear();
                                cutOne = regionBoolean(now, {grown.get()}, RegionOp::Difference, tol, next, w3) && !next.empty();
                            }
                            if (cutOne) {
                                res = std::move(next);
                                ++taken;
                            }
                        }
                        ok = taken > 0;
                        if (ok && taken < int(cut.size()))
                            a.warnings.push_back(tr("%1 of a region's %2 slots could not be cut: it has the others.", int(cut.size()) - taken, int(cut.size())));
                    }
                }
                if (!ok) {
                    a.warnings.push_back(tr("A region could not be slit: it is left as it was."));
                    to.push_back(geometry(std::unique_ptr<ON_Curve>(regs[i]->DuplicateCurve())));
                    continue;
                }
                // Card NODEGAP (8-7 on curved guides): ribs of the other group nearly meeting where they cross this one
                // give slots nearly on top of each other, and the slivers between them (a hundredth of a slot's square
                // in area) came out as pieces: they are dropped, not counted as the region cut in pieces.
                if (res.size() > 1) {
                    const ON_Plane& pl = planes[i];
                    auto area = [&](const ON_Curve& c) {
                        double twice = 0;
                        const ON_Interval d = c.Domain();
                        const int n = std::max(64, 8 * c.SpanCount());
                        ON_2dPoint prev;
                        for (int k = 0; k <= n; ++k) {
                            double x = 0, y = 0;
                            pl.ClosestPointTo(c.PointAt(d.ParameterAt(double(k % n) / n)), &x, &y);
                            if (k > 0) twice += prev.x * y - x * prev.y;
                            prev = ON_2dPoint(x, y);
                        }
                        return std::abs(twice) / 2;
                    };
                    const double least = 0.01 * w * w;
                    if (std::any_of(res.begin(), res.end(), [&](const auto& p) { return area(*p) >= least; }))
                        res.erase(std::remove_if(res.begin(), res.end(), [&](const auto& p) { return area(*p) < least; }), res.end());
                }
                // One region in, one out: when the slots cut it in pieces, the largest piece is kept (a warning says so).
                if (res.size() > 1) {
                    ++split;
                    std::sort(res.begin(), res.end(), [](const auto& p, const auto& q) {
                        const ON_3dVector a1 = p->BoundingBox().Diagonal(), b1 = q->BoundingBox().Diagonal();
                        return a1.x * a1.y + a1.y * a1.z + a1.z * a1.x > b1.x * b1.y + b1.y * b1.z + b1.z * b1.x;
                    });
                }
                to.push_back(geometry(std::move(res.front())));
            }
            if (split) a.warnings.push_back(tr("%1 regions were cut in pieces by their slots (slots wider than the region, or meeting): the largest piece of each is kept.", split));
            if (square)
                a.warnings.push_back(tr("%1 of the %2 crossing pairs meet along a line square to their Up, so which part is on top was a guess: "
                                        "give Up one direction per pair, along each pair's crossing line (pairs in order: %3).",
                                        std::to_string(square), std::to_string(pair), order + (pair > 12 ? " ..." : "")));
            return true;
        };
        ks.push_back(described(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "Flat regions that cross one another given matching slots, Width wide, to slide together: Regions from the bottom, Others (when given) from the top, Up saying which way is up (one for all, or one per crossing pair); Overshoot runs each slot past the middle")));
    }
    // ---------------------------------------------------------------- shape: solids
    {
        NodeKind k = xkind("x.solid_union", "Solid Union");
        k.inputs = {whole("Solids", Type::Geometry)};
        k.outputs = {out("Result", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            std::vector<std::shared_ptr<const ON_Brep>> keep;
            const auto bs = brepsIn(a.in[0], keep);
            if (bs.size() < 1) {
                error = tr("Solids takes closed polysurfaces.");
                return false;
            }
            if (bs.size() == 1) {
                a.out[0].push_back(geometry(std::make_unique<ON_Brep>(*bs[0])));
                return true;
            }
            return solidsOut(a, booleanSets(bs, {}, BooleanOp::Union, tolerance(a.ctx)), error);
        };
        ks.push_back(described(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "Closed polysurfaces joined into what lies in any of them")));
    }
    auto solidPair = [&](const char* key, const char* name, BooleanOp op, const char* sentence) {
        NodeKind k = xkind(key, name);
        k.inputs = {whole("A", Type::Geometry), whole("B", Type::Geometry)};
        k.outputs = {out("Result", Type::Geometry)};
        k.run = [op](RunArgs& a, std::string& error) {
            std::vector<std::shared_ptr<const ON_Brep>> keep;
            const auto A = brepsIn(a.in[0], keep), B = brepsIn(a.in[1], keep);
            if (A.empty() || B.empty()) {
                error = tr("A and B take closed polysurfaces.");
                return false;
            }
            return solidsOut(a, booleanSets(A, B, op, tolerance(a.ctx)), error);
        };
        ks.push_back(described(std::move(k), sentence));
    };
    solidPair("x.solid_intersection", "Solid Intersection", BooleanOp::Intersection,
              QT_TRANSLATE_NOOP("DNURBS", "What lies both in the solids of A and in those of B"));
    solidPair("x.solid_difference", "Solid Difference", BooleanOp::Difference,
              QT_TRANSLATE_NOOP("DNURBS", "The solids of A with those of B taken away (also cuts holes with cutters)"));
    {
        NodeKind k = xkind("x.split_brep", "Split Polysurface");
        k.inputs = {in("Polysurface", Type::Geometry), whole("Cutters", Type::Geometry)};
        k.outputs = {out("Pieces", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            std::shared_ptr<const ON_Brep> keep;
            const ON_Brep* b = brepIn(a.in[0], keep, error, tr("Polysurface takes a surface or polysurface."));
            if (!b) return false;
            std::vector<std::shared_ptr<const ON_Brep>> keepC;
            const auto cutters = brepsIn(a.in[1], keepC);
            if (cutters.empty()) {
                error = tr("Cutters takes surfaces or polysurfaces.");
                return false;
            }
            std::vector<const ON_Geometry*> gs(cutters.begin(), cutters.end());
            BrepPieces p = cutBrep(*b, gs, ON_3dVector::ZeroVector, tolerance(a.ctx));
            if (!p.warning.empty() && a.item == 0) a.warnings.push_back(tr(p.warning.c_str()));
            if (!p.whole || p.regions <= 1) {
                if (a.item == 0) a.warnings.push_back(tr("The cutters do not divide it: it is left whole."));
                a.out[0].push_back(geometry(std::make_unique<ON_Brep>(*b)));
                return true;
            }
            for (int r = 0; r < p.regions; ++r)
                if (auto piece = regionBrep(p, r)) a.out[0].push_back(geometry(std::move(piece)));
            return true;
        };
        ks.push_back(described(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "A surface or polysurface cut into its pieces where other surfaces or solids cross it (left open); a solid through a surface cuts a hole")));
    }
    {
        NodeKind k = xkind("x.boundary_volume", "Boundary Volume");
        k.inputs = {whole("Boundaries", Type::Geometry)};
        k.outputs = {out("Solids", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            std::vector<std::shared_ptr<const ON_Brep>> keep;
            const auto bs = brepsIn(a.in[0], keep);
            if (bs.empty()) {
                error = tr("Boundaries takes surfaces and polysurfaces.");
                return false;
            }
            CreateSolidResult r = createSolids(bs, tolerance(a.ctx));
            if (r.solids.empty()) {
                error = r.why.empty() ? tr("The surfaces close off no space.") : tr(r.why.c_str());
                return false;
            }
            for (auto& s : r.solids) a.out[0].push_back(geometry(std::move(s)));
            return true;
        };
        ks.push_back(described(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "The closed solids that surfaces crossing one another close off")));
    }
    // ---------------------------------------------------------------- shape: meshes
    {
        NodeKind k = xkind("x.mesh_union", "Mesh Union");
        k.inputs = {whole("Meshes", Type::Geometry)};
        k.outputs = {out("Result", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            std::vector<std::shared_ptr<const ON_Mesh>> keep;
            const auto ms = meshesIn(a.in[0], keep, tolerance(a.ctx));
            if (ms.empty()) {
                error = tr("Meshes takes closed meshes.");
                return false;
            }
            if (ms.size() == 1) {
                a.out[0].push_back(geometry(std::make_unique<ON_Mesh>(*ms[0])));
                return true;
            }
            return meshesOut(a, meshBooleanSets(ms, {}, MeshBoolOp::Union), error);
        };
        ks.push_back(described(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "Closed meshes joined into what lies in any of them")));
    }
    auto meshPair = [&](const char* key, const char* name, MeshBoolOp op, const char* sentence) {
        NodeKind k = xkind(key, name);
        k.inputs = {whole("A", Type::Geometry), whole("B", Type::Geometry)};
        k.outputs = {out("Result", Type::Geometry)};
        k.run = [op](RunArgs& a, std::string& error) {
            std::vector<std::shared_ptr<const ON_Mesh>> keep;
            const auto A = meshesIn(a.in[0], keep, tolerance(a.ctx)), B = meshesIn(a.in[1], keep, tolerance(a.ctx));
            if (A.empty() || B.empty()) {
                error = tr("A and B take closed meshes.");
                return false;
            }
            return meshesOut(a, meshBooleanSets(A, B, op), error);
        };
        ks.push_back(described(std::move(k), sentence));
    };
    meshPair("x.mesh_intersection", "Mesh Intersection", MeshBoolOp::Intersection,
             QT_TRANSLATE_NOOP("DNURBS", "What lies both in the closed meshes of A and in those of B"));
    meshPair("x.mesh_difference", "Mesh Difference", MeshBoolOp::Difference,
             QT_TRANSLATE_NOOP("DNURBS", "The closed meshes of A with those of B taken away"));
    {
        NodeKind k = xkind("x.mesh_split", "Mesh Split");
        k.inputs = {in("Mesh", Type::Geometry), whole("Splitters", Type::Geometry)};
        k.outputs = {out("Result", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            const auto* m = ON_Mesh::Cast(geometryOf(a.in[0]));
            std::vector<std::shared_ptr<const ON_Mesh>> keep;
            const auto cutters = meshesIn(a.in[1], keep, tolerance(a.ctx));
            if (!m || cutters.empty()) {
                error = tr("Mesh takes a mesh and Splitters meshes.");
                return false;
            }
            // Cut by each splitter in turn.
            std::vector<ON_Mesh> pieces = {*m};
            for (const ON_Mesh* c : cutters) {
                std::vector<ON_Mesh> next;
                for (const ON_Mesh& p : pieces) {
                    MeshBooleanResult r = meshSplit(p, *c);
                    if (r.met && !r.meshes.empty()) next.insert(next.end(), r.meshes.begin(), r.meshes.end());
                    else next.push_back(p);
                }
                pieces = std::move(next);
            }
            for (auto& p : pieces) a.out[0].push_back(geometry(std::make_unique<ON_Mesh>(p)));
            return true;
        };
        ks.push_back(described(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "A mesh cut into pieces where other meshes cross it")));
    }
    return ks;
}

[[maybe_unused]] const char* const kWords[] = {
    QT_TRANSLATE_NOOP("DNURBS", "Intersect"),
    QT_TRANSLATE_NOOP("DNURBS", "Polysurface | Line"), QT_TRANSLATE_NOOP("DNURBS", "Polysurface | Plane"), QT_TRANSLATE_NOOP("DNURBS", "Curve | Plane"),
    QT_TRANSLATE_NOOP("DNURBS", "Line | Line"), QT_TRANSLATE_NOOP("DNURBS", "Line | Plane"), QT_TRANSLATE_NOOP("DNURBS", "Plane | Plane"),
    QT_TRANSLATE_NOOP("DNURBS", "Three Planes"), QT_TRANSLATE_NOOP("DNURBS", "Mesh | Plane"), QT_TRANSLATE_NOOP("DNURBS", "Mesh | Ray"),
    QT_TRANSLATE_NOOP("DNURBS", "Contour"), QT_TRANSLATE_NOOP("DNURBS", "Isovist"), QT_TRANSLATE_NOOP("DNURBS", "Isovist Ray"),
    QT_TRANSLATE_NOOP("DNURBS", "Plane Region"), QT_TRANSLATE_NOOP("DNURBS", "Point Cloud Section"), QT_TRANSLATE_NOOP("DNURBS", "Point Cloud Contour"),
    QT_TRANSLATE_NOOP("DNURBS", "Polysurface | Polysurface"), QT_TRANSLATE_NOOP("DNURBS", "Polysurface | Curve"),
    QT_TRANSLATE_NOOP("DNURBS", "Surface | Curve"), QT_TRANSLATE_NOOP("DNURBS", "Curve | Curve"), QT_TRANSLATE_NOOP("DNURBS", "Curve Self Intersections"),
    QT_TRANSLATE_NOOP("DNURBS", "Multiple Curves"), QT_TRANSLATE_NOOP("DNURBS", "Mesh | Mesh"), QT_TRANSLATE_NOOP("DNURBS", "Mesh | Curve"),
    QT_TRANSLATE_NOOP("DNURBS", "Surface Split"), QT_TRANSLATE_NOOP("DNURBS", "Collision One to Many"), QT_TRANSLATE_NOOP("DNURBS", "Collision Many to Many"),
    QT_TRANSLATE_NOOP("DNURBS", "Clash"), QT_TRANSLATE_NOOP("DNURBS", "Trim with Regions"), QT_TRANSLATE_NOOP("DNURBS", "Trim with Solids"),
    QT_TRANSLATE_NOOP("DNURBS", "Split Curve with Polysurfaces"), QT_TRANSLATE_NOOP("DNURBS", "Region Union"),
    QT_TRANSLATE_NOOP("DNURBS", "Region Intersection"), QT_TRANSLATE_NOOP("DNURBS", "Region Difference"), QT_TRANSLATE_NOOP("DNURBS", "Region Slits"),
    QT_TRANSLATE_NOOP("DNURBS", "Solid Union"), QT_TRANSLATE_NOOP("DNURBS", "Solid Intersection"), QT_TRANSLATE_NOOP("DNURBS", "Solid Difference"),
    QT_TRANSLATE_NOOP("DNURBS", "Split Polysurface"), QT_TRANSLATE_NOOP("DNURBS", "Boundary Volume"), QT_TRANSLATE_NOOP("DNURBS", "Mesh Union"),
    QT_TRANSLATE_NOOP("DNURBS", "Mesh Intersection"), QT_TRANSLATE_NOOP("DNURBS", "Mesh Difference"), QT_TRANSLATE_NOOP("DNURBS", "Mesh Split"),
    // Ports.
    QT_TRANSLATE_NOOP("DNURBS", "Line"), QT_TRANSLATE_NOOP("DNURBS", "Parameter"), QT_TRANSLATE_NOOP("DNURBS", "Parameter A"),
    QT_TRANSLATE_NOOP("DNURBS", "Parameter B"), QT_TRANSLATE_NOOP("DNURBS", "Point A"), QT_TRANSLATE_NOOP("DNURBS", "Point B"),
    QT_TRANSLATE_NOOP("DNURBS", "Line AB"), QT_TRANSLATE_NOOP("DNURBS", "Line AC"), QT_TRANSLATE_NOOP("DNURBS", "Line BC"),
    QT_TRANSLATE_NOOP("DNURBS", "Mesh"), QT_TRANSLATE_NOOP("DNURBS", "Hit"), QT_TRANSLATE_NOOP("DNURBS", "Contours"),
    QT_TRANSLATE_NOOP("DNURBS", "Obstacles"), QT_TRANSLATE_NOOP("DNURBS", "Bounds"), QT_TRANSLATE_NOOP("DNURBS", "Size"),
    QT_TRANSLATE_NOOP("DNURBS", "Region"), QT_TRANSLATE_NOOP("DNURBS", "Cloud"), QT_TRANSLATE_NOOP("DNURBS", "Thickness"),
    QT_TRANSLATE_NOOP("DNURBS", "Normals"), QT_TRANSLATE_NOOP("DNURBS", "Tangents"), QT_TRANSLATE_NOOP("DNURBS", "Parameters A"),
    QT_TRANSLATE_NOOP("DNURBS", "Parameters B"), QT_TRANSLATE_NOOP("DNURBS", "Index A"), QT_TRANSLATE_NOOP("DNURBS", "Index B"),
    QT_TRANSLATE_NOOP("DNURBS", "Faces"), QT_TRANSLATE_NOOP("DNURBS", "Fragments"), QT_TRANSLATE_NOOP("DNURBS", "Collider"),
    QT_TRANSLATE_NOOP("DNURBS", "Collision"), QT_TRANSLATE_NOOP("DNURBS", "Colliders"), QT_TRANSLATE_NOOP("DNURBS", "First"),
    QT_TRANSLATE_NOOP("DNURBS", "Second"), QT_TRANSLATE_NOOP("DNURBS", "First Index"), QT_TRANSLATE_NOOP("DNURBS", "Second Index"),
    QT_TRANSLATE_NOOP("DNURBS", "Regions"), QT_TRANSLATE_NOOP("DNURBS", "Outside"), QT_TRANSLATE_NOOP("DNURBS", "Width"),
    QT_TRANSLATE_NOOP("DNURBS", "Gap"), QT_TRANSLATE_NOOP("DNURBS", "Others"), QT_TRANSLATE_NOOP("DNURBS", "Up"), QT_TRANSLATE_NOOP("DNURBS", "Overshoot"), QT_TRANSLATE_NOOP("DNURBS", "Cutters"), QT_TRANSLATE_NOOP("DNURBS", "Pieces"),
    QT_TRANSLATE_NOOP("DNURBS", "Boundaries"), QT_TRANSLATE_NOOP("DNURBS", "Meshes"), QT_TRANSLATE_NOOP("DNURBS", "Splitters"),
};

}  // namespace

// Made when the list of kinds is first used (NodeKinds.h, addKindSource).
[[maybe_unused]] const bool intersectAdded = addKindSource([] { return intersectKinds(); });

}  // namespace dn::nodes::kindlib::srfx
