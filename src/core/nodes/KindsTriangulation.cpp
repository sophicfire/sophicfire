// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Triangulation nodes (batch 24 card M, docs/commands/mesh_display_nodes.md): Delaunay meshes and edges, convex hulls in
// a plane and in space, Voronoi cells (plane, space, one cell, nested generations), metaball outlines, quadtrees and
// octrees, nearest-neighbour links, crack patterns and faceted domes. Category "Mesh". The geometry is in
// core/PointPatterns.h and Meshing.h (delaunayTriangles); this file reads inputs and hands values on.
#include <algorithm>
#include <cmath>
#include <set>

#include "core/Meshing.h"
#include "core/PointPatterns.h"
#include "core/PolyMesh.h"
#include "core/Tr.h"
#include "core/nodes/KindsCommon.h"

#ifndef QT_TRANSLATE_NOOP
#define QT_TRANSLATE_NOOP(scope, text) text
#endif

namespace dn::nodes::kindlib {

namespace {

constexpr size_t kMaxPoints = 200000;

NodeKind triKind(const char* key, const char* name) { return kind(key, name, "Mesh"); }

Port pointsIn() { return whole(QT_TRANSLATE_NOOP("DNURBS", "Points"), Type::Point); }
Port planeIn() { return in(QT_TRANSLATE_NOOP("DNURBS", "Plane"), Type::Plane, plane(ON_Plane::World_xy)); }

// Card 40G: the error for a point too far out (or not finite) to triangulate.
std::string farText() { return tr("A point is too far out (beyond 1e12) or not a finite number."); }

bool pointsArg(const Data& d, std::vector<ON_3dPoint>& pts, size_t least, std::string& error)
{
    pts.clear();
    for (const Value& v : d)
        if (const ON_3dPoint* p = v.asPoint()) {
            // Card 40G: ±1e300 coordinates hung Voronoi past the node's time limit; such a point has no precision left.
            if (farOut(*p)) {
                error = farText();
                return false;
            }
            pts.push_back(*p);
        }
    if (pts.size() < least) {
        error = tr("Needs at least %1 points.", int(least));
        return false;
    }
    if (pts.size() > kMaxPoints) {
        error = tr("At most %1 points.", int(kMaxPoints));
        return false;
    }
    return true;
}

std::vector<ON_2dPoint> flat(const std::vector<ON_3dPoint>& pts, const ON_Plane& pl)
{
    std::vector<ON_2dPoint> out;
    for (const ON_3dPoint& p : pts) {
        double u = 0, v = 0;
        pl.ClosestPointTo(p, &u, &v);
        out.push_back(ON_2dPoint(u, v));
    }
    return out;
}

Value polyline2(const std::vector<ON_2dPoint>& pts, const ON_Plane& pl, bool close)
{
    ON_Polyline l;
    for (const ON_2dPoint& p : pts) l.Append(pl.PointAt(p.x, p.y));
    if (close && !pts.empty()) l.Append(pl.PointAt(pts[0].x, pts[0].y));
    return geometry(new ON_PolylineCurve(l));
}

Value polyline3(const std::vector<ON_3dPoint>& pts, bool close)
{
    ON_Polyline l;
    for (const ON_3dPoint& p : pts) l.Append(p);
    if (close && !pts.empty()) l.Append(pts[0]);
    return geometry(new ON_PolylineCurve(l));
}

Value line(const ON_3dPoint& a, const ON_3dPoint& b) { return geometry(new ON_LineCurve(ON_Line(a, b))); }

Value boxBrep(const ON_BoundingBox& b)
{
    ON_3dPoint c[8] = {ON_3dPoint(b.m_min.x, b.m_min.y, b.m_min.z), ON_3dPoint(b.m_max.x, b.m_min.y, b.m_min.z),
                       ON_3dPoint(b.m_max.x, b.m_max.y, b.m_min.z), ON_3dPoint(b.m_min.x, b.m_max.y, b.m_min.z),
                       ON_3dPoint(b.m_min.x, b.m_min.y, b.m_max.z), ON_3dPoint(b.m_max.x, b.m_min.y, b.m_max.z),
                       ON_3dPoint(b.m_max.x, b.m_max.y, b.m_max.z), ON_3dPoint(b.m_min.x, b.m_max.y, b.m_max.z)};
    return geometry(ON_BrepBox(c));
}

std::string indexText(const std::vector<int>& v)
{
    std::string s;
    for (size_t i = 0; i < v.size(); ++i) s += (i ? "," : "") + std::to_string(v[i]);
    return s;
}

// The region the 2D Voronoi cells are cut to: the boundary curve's points (its convex hull when it bends inwards), or
// the points' box with a margin.
bool boundaryOf(const Data& curveData, const ON_Plane& pl, const std::vector<ON_2dPoint>& pts, std::vector<ON_2dPoint>& out,
                std::vector<std::string>& warnings, std::string& error)
{
    out.clear();
    if (const ON_Curve* c = curveOf(curveData)) {
        if (!c->IsClosed()) {
            error = tr("The boundary must be a closed curve.");
            return false;
        }
        std::vector<ON_2dPoint> ring;
        const int n = c->IsPolyline() ? 0 : 96;
        ON_SimpleArray<ON_3dPoint> poly;
        if (n == 0 && c->IsPolyline(&poly) && poly.Count() >= 4)
            for (int i = 0; i + 1 < poly.Count(); ++i) ring.push_back(flat({poly[i]}, pl)[0]);
        else
            for (int i = 0; i < 96; ++i) ring.push_back(flat({c->PointAt(c->Domain().ParameterAt(i / 96.0))}, pl)[0]);
        const auto hull = convexHull2D(ring);
        if (hull.size() < 3) {
            error = tr("The boundary has no area.");
            return false;
        }
        if (hull.size() < ring.size()) {
            // Points left out of the hull: either collinear ones (fine) or a bend inwards.
            double area = 0, hullArea = 0;
            for (size_t i = 0; i < ring.size(); ++i) area += ring[i].x * ring[(i + 1) % ring.size()].y - ring[(i + 1) % ring.size()].x * ring[i].y;
            for (size_t i = 0; i < hull.size(); ++i) {
                const ON_2dPoint& a = ring[size_t(hull[i])];
                const ON_2dPoint& b = ring[size_t(hull[(i + 1) % hull.size()])];
                hullArea += a.x * b.y - b.x * a.y;
            }
            if (std::abs(hullArea) - std::abs(area) > 1e-9 * std::abs(hullArea)) warnings.push_back(tr("The boundary bends inwards: its convex hull is used."));
        }
        for (int i : hull) out.push_back(ring[size_t(i)]);
        return true;
    }
    ON_2dPoint lo = pts[0], hi = pts[0];
    for (const ON_2dPoint& p : pts) {
        lo.x = std::min(lo.x, p.x), lo.y = std::min(lo.y, p.y);
        hi.x = std::max(hi.x, p.x), hi.y = std::max(hi.y, p.y);
    }
    const double m = std::max(std::max(hi.x - lo.x, hi.y - lo.y) * 0.1, 1.0);
    out = {ON_2dPoint(lo.x - m, lo.y - m), ON_2dPoint(hi.x + m, lo.y - m), ON_2dPoint(hi.x + m, hi.y + m), ON_2dPoint(lo.x - m, hi.y + m)};
    return true;
}

ON_BoundingBox boxOf(const Data& d, const std::vector<ON_3dPoint>& pts)
{
    if (const ON_Geometry* g = geometryOf(d)) {
        ON_BoundingBox b = g->BoundingBox();
        // Card 40G: a box too far out (or not finite) is passed over like a flat one.
        if (b.IsValid() && b.Diagonal().MinimumCoordinate() > 0 && !farOut(b.m_min) && !farOut(b.m_max)) return b;
    }
    ON_BoundingBox b;
    for (const ON_3dPoint& p : pts) b.Set(p, b.IsValid());
    const double m = std::max(b.Diagonal().MaximumCoordinate() * 0.1, 1.0);
    b.m_min -= ON_3dVector(m, m, m);
    b.m_max += ON_3dVector(m, m, m);
    return b;
}

std::function<bool(double)> stepper(RunArgs& a, const char* what)
{
    return [&a, what](double f) { return !a.ctx.progress || a.ctx.progress(what, f); };
}

std::vector<NodeKind> triangulationKinds()
{
    std::vector<NodeKind> ks;
    {
        NodeKind k = triKind("mesh.delaunay", QT_TRANSLATE_NOOP("DNURBS", "Delaunay Mesh"));
        k.inputs = {pointsIn(), planeIn()};
        k.outputs = {out(QT_TRANSLATE_NOOP("DNURBS", "Mesh"), Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            std::vector<ON_3dPoint> pts;
            if (!pointsArg(a.in[0], pts, 3, error)) return false;
            std::vector<int> used;
            const auto tris = delaunayTriangles(flat(pts, planeOf(a.in[1])), &used);
            if (tris.empty()) {
                error = tr("The points lie in a line: no triangles.");
                return false;
            }
            PolyMesh pm;
            pm.v = pts;
            for (const auto& t : tris) pm.f.push_back({t[0], t[1], t[2]});
            pm.resetParents();
            pm.compact();
            a.out[0].push_back(geometry(new ON_Mesh(meshFromPoly(pm))));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = triKind("mesh.delaunay_edges", QT_TRANSLATE_NOOP("DNURBS", "Delaunay Edges"));
        k.inputs = {pointsIn(), planeIn()};
        k.outputs = {out(QT_TRANSLATE_NOOP("DNURBS", "Connectivity"), Type::Text), out(QT_TRANSLATE_NOOP("DNURBS", "Edges"), Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            std::vector<ON_3dPoint> pts;
            if (!pointsArg(a.in[0], pts, 3, error)) return false;
            std::vector<int> used;
            const auto tris = delaunayTriangles(flat(pts, planeOf(a.in[1])), &used);
            std::vector<std::set<int>> nb(pts.size());
            std::set<std::pair<int, int>> edges;
            for (const auto& t : tris)
                for (int k = 0; k < 3; ++k) {
                    const int u = t[size_t(k)], v = t[size_t((k + 1) % 3)];
                    nb[size_t(u)].insert(v), nb[size_t(v)].insert(u);
                    edges.insert(std::minmax(u, v));
                }
            for (size_t i = 0; i < pts.size(); ++i) {
                const std::set<int>& n = nb[size_t(used.empty() ? int(i) : used[i])];
                a.out[0].push_back(Value::text(indexText(std::vector<int>(n.begin(), n.end()))));
            }
            for (const auto& [u, v] : edges) a.out[1].push_back(line(pts[size_t(u)], pts[size_t(v)]));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = triKind("mesh.convex_hull_2d", QT_TRANSLATE_NOOP("DNURBS", "Convex Hull"));
        k.inputs = {pointsIn(), planeIn()};
        k.outputs = {out(QT_TRANSLATE_NOOP("DNURBS", "Hull"), Type::Geometry), out(QT_TRANSLATE_NOOP("DNURBS", "Hull Through Points"), Type::Geometry),
                     out(QT_TRANSLATE_NOOP("DNURBS", "Indices"), Type::Integer)};
        k.run = [](RunArgs& a, std::string& error) {
            std::vector<ON_3dPoint> pts;
            if (!pointsArg(a.in[0], pts, 3, error)) return false;
            const ON_Plane pl = planeOf(a.in[1]);
            const auto f = flat(pts, pl);
            const auto hull = convexHull2D(f);
            if (hull.size() < 3) {
                error = tr("The points lie in a line: no hull.");
                return false;
            }
            std::vector<ON_2dPoint> h2;
            std::vector<ON_3dPoint> h3;
            for (int i : hull) {
                h2.push_back(f[size_t(i)]);
                h3.push_back(pts[size_t(i)]);
                a.out[2].push_back(Value::integer(i));
            }
            a.out[0].push_back(polyline2(h2, pl, true));
            a.out[1].push_back(polyline3(h3, true));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = triKind("mesh.convex_hull_3d", QT_TRANSLATE_NOOP("DNURBS", "Convex Hull 3D"));
        k.inputs = {pointsIn()};
        k.outputs = {out(QT_TRANSLATE_NOOP("DNURBS", "Hull"), Type::Geometry), out(QT_TRANSLATE_NOOP("DNURBS", "Indices"), Type::Integer)};
        k.run = [](RunArgs& a, std::string& error) {
            std::vector<ON_3dPoint> pts;
            if (!pointsArg(a.in[0], pts, 4, error)) return false;
            const auto tris = convexHull3D(pts, stepper(a, "Convex Hull 3D"));
            if (tris.empty()) {
                error = tr("The points lie in a plane (or the work was stopped): no hull.");
                return false;
            }
            PolyMesh pm;
            pm.v = pts;
            std::set<int> corners;
            for (const auto& t : tris) {
                pm.f.push_back({t[0], t[1], t[2]});
                corners.insert(t.begin(), t.end());
            }
            pm.resetParents();
            pm.compact();
            a.out[0].push_back(geometry(new ON_Mesh(meshFromPoly(pm))));
            for (int i : corners) a.out[1].push_back(Value::integer(i));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = triKind("mesh.voronoi", QT_TRANSLATE_NOOP("DNURBS", "Voronoi"));
        k.inputs = {pointsIn(), in(QT_TRANSLATE_NOOP("DNURBS", "Radius"), Type::Number, num(0)),
                    maybe(in(QT_TRANSLATE_NOOP("DNURBS", "Boundary"), Type::Geometry)), planeIn()};
        k.outputs = {out(QT_TRANSLATE_NOOP("DNURBS", "Cells"), Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            std::vector<ON_3dPoint> pts;
            if (!pointsArg(a.in[0], pts, 1, error)) return false;
            const ON_Plane pl = planeOf(a.in[3]);
            const auto f = flat(pts, pl);
            std::vector<ON_2dPoint> boundary;
            if (!boundaryOf(a.in[2], pl, f, boundary, a.warnings, error)) return false;
            const auto cells = voronoi2D(f, boundary, std::max(0.0, number(a.in[1])), stepper(a, "Voronoi"));
            if (cells.size() != f.size()) {
                error = tr("Stopped.");
                return false;
            }
            int none = 0;
            for (const auto& c : cells) {
                if (c.size() < 3) {
                    ++none;
                    continue;
                }
                a.out[0].push_back(polyline2(c, pl, true));
            }
            if (none) a.warnings.push_back(tr("%1 points have no cell (outside the boundary, or at the place of another point).", none));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = triKind("mesh.voronoi_3d", QT_TRANSLATE_NOOP("DNURBS", "Voronoi 3D"));
        k.inputs = {pointsIn(), maybe(in(QT_TRANSLATE_NOOP("DNURBS", "Box"), Type::Geometry))};
        k.outputs = {out(QT_TRANSLATE_NOOP("DNURBS", "Cells"), Type::Geometry), out(QT_TRANSLATE_NOOP("DNURBS", "Boundary"), Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            std::vector<ON_3dPoint> pts;
            if (!pointsArg(a.in[0], pts, 1, error)) return false;
            if (pts.size() > 20000) {
                error = tr("At most %1 points.", 20000);
                return false;
            }
            const ON_BoundingBox box = boxOf(a.in[1], pts);
            const auto cells = voronoi3D(pts, box, stepper(a, "Voronoi 3D"));
            if (cells.size() != pts.size()) {
                error = tr("Stopped.");
                return false;
            }
            int none = 0;
            for (const auto& c : cells) {
                if (c.empty()) {
                    ++none;
                    continue;
                }
                a.out[0].push_back(geometry(new ON_Mesh(cellMesh(c))));
            }
            a.out[1].push_back(boxBrep(box));
            if (none) a.warnings.push_back(tr("%1 points have no cell (outside the box, or at the place of another point).", none));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = triKind("mesh.voronoi_cell", QT_TRANSLATE_NOOP("DNURBS", "Voronoi Cell"));
        k.inputs = {in(QT_TRANSLATE_NOOP("DNURBS", "Point"), Type::Point, point(0, 0, 0)), whole(QT_TRANSLATE_NOOP("DNURBS", "Neighbours"), Type::Point),
                    maybe(in(QT_TRANSLATE_NOOP("DNURBS", "Box"), Type::Geometry))};
        k.outputs = {out(QT_TRANSLATE_NOOP("DNURBS", "Cell"), Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_3dPoint p = pointOf(a.in[0]);
            std::vector<ON_3dPoint> others;
            if (!pointsArg(a.in[1], others, 1, error)) return false;
            std::vector<ON_3dPoint> all = others;
            all.push_back(p);
            ConvexCell cell = boxCell(boxOf(a.in[2], all));
            for (const ON_3dPoint& q : others) {
                if (q.DistanceTo(p) < 1e-12) continue;
                cell = clipCell(cell, (p + q) / 2, q - p);
                if (cell.size() < 4) break;
            }
            if (cell.size() < 4) {
                error = tr("The point has no cell inside the box.");
                return false;
            }
            a.out[0].push_back(geometry(new ON_Mesh(cellMesh(cell))));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = triKind("mesh.voronoi_groups", QT_TRANSLATE_NOOP("DNURBS", "Voronoi Groups"));
        k.inputs = {maybe(in(QT_TRANSLATE_NOOP("DNURBS", "Boundary"), Type::Geometry)), planeIn(),
                    whole(QT_TRANSLATE_NOOP("DNURBS", "Generation 1"), Type::Point),
                    maybe(whole(QT_TRANSLATE_NOOP("DNURBS", "Generation 2"), Type::Point)),
                    maybe(whole(QT_TRANSLATE_NOOP("DNURBS", "Generation 3"), Type::Point))};
        k.outputs = {out(QT_TRANSLATE_NOOP("DNURBS", "Diagram 1"), Type::Geometry), out(QT_TRANSLATE_NOOP("DNURBS", "Diagram 2"), Type::Geometry),
                     out(QT_TRANSLATE_NOOP("DNURBS", "Diagram 3"), Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            // Each diagram is the Voronoi of its generation and every earlier one, so finer diagrams nest in coarser.
            const ON_Plane pl = planeOf(a.in[1]);
            // One boundary for every diagram (from all the generations' points when none is given), so they nest.
            std::vector<ON_3dPoint> every;
            for (int gen = 0; gen < 3; ++gen)
                for (const Value& v : a.in[size_t(2 + gen)])
                    if (const ON_3dPoint* p = v.asPoint()) {
                        if (farOut(*p)) return error = farText(), false;  // card 40G
                        every.push_back(*p);
                    }
            if (every.empty()) {
                error = tr("Generation 1 has no points.");
                return false;
            }
            std::vector<ON_2dPoint> boundary;
            if (!boundaryOf(a.in[0], pl, flat(every, pl), boundary, a.warnings, error)) return false;
            std::vector<ON_3dPoint> all;
            for (int gen = 0; gen < 3; ++gen) {
                std::vector<ON_3dPoint> more;
                for (const Value& v : a.in[size_t(2 + gen)])
                    if (const ON_3dPoint* p = v.asPoint()) more.push_back(*p);
                if (more.empty() && gen > 0) break;
                all.insert(all.end(), more.begin(), more.end());
                if (all.empty()) {
                    error = tr("Generation 1 has no points.");
                    return false;
                }
                for (const auto& c : voronoi2D(flat(all, pl), boundary, 0))
                    if (c.size() >= 3) a.out[size_t(gen)].push_back(polyline2(c, pl, true));
            }
            return true;
        };
        ks.push_back(std::move(k));
    }
    for (bool throughPoint : {false, true}) {
        NodeKind k = triKind(throughPoint ? "mesh.metaball_point" : "mesh.metaball",
                             throughPoint ? QT_TRANSLATE_NOOP("DNURBS", "MetaBall through Point") : QT_TRANSLATE_NOOP("DNURBS", "MetaBall"));
        k.inputs = {pointsIn(), maybe(whole(QT_TRANSLATE_NOOP("DNURBS", "Charges"), Type::Number)), planeIn()};
        if (throughPoint) k.inputs.push_back(in(QT_TRANSLATE_NOOP("DNURBS", "Point"), Type::Point, point(0, 0, 0)));
        else k.inputs.push_back(in(QT_TRANSLATE_NOOP("DNURBS", "Threshold"), Type::Number, num(0.1)));
        k.inputs.push_back(in(QT_TRANSLATE_NOOP("DNURBS", "Accuracy"), Type::Number, num(0)));
        k.outputs = {out(QT_TRANSLATE_NOOP("DNURBS", "Isocurves"), Type::Geometry)};
        if (throughPoint) k.outputs.push_back(out(QT_TRANSLATE_NOOP("DNURBS", "Threshold"), Type::Number));
        k.run = [throughPoint](RunArgs& a, std::string& error) {
            std::vector<ON_3dPoint> pts;
            if (!pointsArg(a.in[0], pts, 1, error)) return false;
            const ON_Plane pl = planeOf(a.in[2]);
            const auto f = flat(pts, pl);
            std::vector<double> charges;
            for (const Value& v : a.in[1]) charges.push_back(number({v}));
            double t = 0;
            if (throughPoint) {
                t = metaballField(f, charges, flat({pointOf(a.in[3])}, pl)[0]);
                a.out[1].push_back(Value::number(t));
            } else t = number(a.in[3]);
            if (!(t > 0) || !std::isfinite(t)) {
                error = tr("The threshold must be more than zero.");
                return false;
            }
            for (const auto& o : metaballOutlines(f, charges, t, std::max(0.0, number(a.in[4])))) {
                const bool closed = o.size() > 3 && o.front().DistanceTo(o.back()) < 1e-9;
                std::vector<ON_2dPoint> pts2 = o;
                if (closed) pts2.pop_back();
                a.out[0].push_back(polyline2(pts2, pl, closed));
            }
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = triKind("mesh.quadtree", QT_TRANSLATE_NOOP("DNURBS", "QuadTree"));
        k.inputs = {pointsIn(), planeIn(), in(QT_TRANSLATE_NOOP("DNURBS", "Square"), Type::Boolean, boolean(true)),
                    in(QT_TRANSLATE_NOOP("DNURBS", "Group"), Type::Integer, integer(1))};
        k.outputs = {out(QT_TRANSLATE_NOOP("DNURBS", "Quads"), Type::Geometry), out(QT_TRANSLATE_NOOP("DNURBS", "Leaf"), Type::Integer)};
        k.run = [](RunArgs& a, std::string& error) {
            std::vector<ON_3dPoint> pts;
            if (!pointsArg(a.in[0], pts, 1, error)) return false;
            const ON_Plane pl = planeOf(a.in[1]);
            const TreeCells2D t = quadTree(flat(pts, pl), yes(a.in[2]), int(std::max(1LL, integerOf(a.in[3]))));
            for (const auto& [lo, hi] : t.cells)
                a.out[0].push_back(polyline2({lo, ON_2dPoint(hi.x, lo.y), hi, ON_2dPoint(lo.x, hi.y)}, pl, true));
            for (int c : t.cellOf) a.out[1].push_back(Value::integer(c));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = triKind("mesh.octree", QT_TRANSLATE_NOOP("DNURBS", "OcTree"));
        k.inputs = {pointsIn(), in(QT_TRANSLATE_NOOP("DNURBS", "Square"), Type::Boolean, boolean(true)),
                    in(QT_TRANSLATE_NOOP("DNURBS", "Group"), Type::Integer, integer(1))};
        k.outputs = {out(QT_TRANSLATE_NOOP("DNURBS", "Boxes"), Type::Geometry), out(QT_TRANSLATE_NOOP("DNURBS", "Leaf"), Type::Integer)};
        k.run = [](RunArgs& a, std::string& error) {
            std::vector<ON_3dPoint> pts;
            if (!pointsArg(a.in[0], pts, 1, error)) return false;
            const TreeCells3D t = ocTree(pts, yes(a.in[1]), int(std::max(1LL, integerOf(a.in[2]))));
            for (const ON_BoundingBox& b : t.cells) a.out[0].push_back(boxBrep(b));
            for (int c : t.cellOf) a.out[1].push_back(Value::integer(c));
            return true;
        };
        ks.push_back(std::move(k));
    }
    for (bool inPlane : {true, false}) {
        NodeKind k = triKind(inPlane ? "mesh.proximity_2d" : "mesh.proximity_3d",
                             inPlane ? QT_TRANSLATE_NOOP("DNURBS", "Proximity 2D") : QT_TRANSLATE_NOOP("DNURBS", "Proximity 3D"));
        k.inputs = {pointsIn()};
        if (inPlane) k.inputs.push_back(planeIn());
        k.inputs.push_back(in(QT_TRANSLATE_NOOP("DNURBS", "Group"), Type::Integer, integer(3)));
        k.inputs.push_back(in(QT_TRANSLATE_NOOP("DNURBS", "Min Radius"), Type::Number, num(0)));
        k.inputs.push_back(in(QT_TRANSLATE_NOOP("DNURBS", "Max Radius"), Type::Number, num(0)));
        k.outputs = {out(QT_TRANSLATE_NOOP("DNURBS", "Links"), Type::Geometry), out(QT_TRANSLATE_NOOP("DNURBS", "Topology"), Type::Text)};
        k.run = [inPlane](RunArgs& a, std::string& error) {
            std::vector<ON_3dPoint> pts;
            if (!pointsArg(a.in[0], pts, 2, error)) return false;
            if (pts.size() > 20000) {
                error = tr("At most %1 points.", 20000);
                return false;
            }
            const size_t o = inPlane ? 1 : 0;
            std::vector<ON_3dPoint> use = pts;
            if (inPlane) {
                use.clear();
                for (const ON_2dPoint& p : flat(pts, planeOf(a.in[1]))) use.push_back(ON_3dPoint(p.x, p.y, 0));
            }
            const auto near = proximity(use, int(integerOf(a.in[1 + o])), number(a.in[2 + o]), number(a.in[3 + o]));
            std::set<std::pair<int, int>> links;
            for (size_t i = 0; i < near.size(); ++i) {
                a.out[1].push_back(Value::text(indexText(near[i])));
                for (int j : near[i]) links.insert(std::minmax(int(i), j));
            }
            for (const auto& [i, j] : links) a.out[0].push_back(line(pts[size_t(i)], pts[size_t(j)]));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = triKind("mesh.substrate", QT_TRANSLATE_NOOP("DNURBS", "Substrate"));
        k.inputs = {in(QT_TRANSLATE_NOOP("DNURBS", "Border"), Type::Geometry), in(QT_TRANSLATE_NOOP("DNURBS", "Count"), Type::Integer, integer(60)),
                    whole(QT_TRANSLATE_NOOP("DNURBS", "Angles"), Type::Number, num(90)), in(QT_TRANSLATE_NOOP("DNURBS", "Deviation"), Type::Number, num(3)),
                    in(QT_TRANSLATE_NOOP("DNURBS", "Seed"), Type::Integer, integer(1))};
        k.outputs = {out(QT_TRANSLATE_NOOP("DNURBS", "Cracks"), Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Curve* c = curveOf(a.in[0]);
            ON_Plane pl;
            if (!c || !c->IsClosed() || !c->IsPlanar(&pl, tolerance(a.ctx))) {
                error = tr("The border must be a closed, flat curve.");
                return false;
            }
            const long long count = integerOf(a.in[1]);
            if (count < 1 || count > 5000) {
                error = tr("Count must be 1 to 5000.");
                return false;
            }
            std::vector<ON_2dPoint> border;
            for (int i = 0; i < 128; ++i) border.push_back(flat({c->PointAt(c->Domain().ParameterAt(i / 128.0))}, pl)[0]);
            std::vector<double> angles;
            for (const Value& v : a.in[2]) angles.push_back(number({v}));
            const auto cracks = substrate(border, int(count), angles, std::abs(number(a.in[3])), std::uint64_t(integerOf(a.in[4])));
            for (const auto& s : cracks) a.out[0].push_back(line(pl.PointAt(s[0].x, s[0].y), pl.PointAt(s[1].x, s[1].y)));
            if (int(cracks.size()) < count) a.warnings.push_back(tr("Only %1 cracks found room.", int(cracks.size())));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = triKind("mesh.facet_dome", QT_TRANSLATE_NOOP("DNURBS", "Facet Dome"));
        k.inputs = {pointsIn(), in(QT_TRANSLATE_NOOP("DNURBS", "Centre"), Type::Point, point(0, 0, 0)),
                    in(QT_TRANSLATE_NOOP("DNURBS", "Radius"), Type::Number, num(10)), in(QT_TRANSLATE_NOOP("DNURBS", "Up Axis"), Type::Vector, vector(0, 0, 1))};
        k.outputs = {out(QT_TRANSLATE_NOOP("DNURBS", "Facets"), Type::Geometry), out(QT_TRANSLATE_NOOP("DNURBS", "Dome"), Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            std::vector<ON_3dPoint> pts;
            if (!pointsArg(a.in[0], pts, 4, error)) return false;
            const double r = number(a.in[2]);
            if (!(r > 0)) {
                error = tr("Sizes must be more than zero.");
                return false;
            }
            const auto facets = facetDome(pts, pointOf(a.in[1]), r, vectorOf(a.in[3]));
            if (facets.empty()) {
                error = tr("The points do not spread over the dome enough to close it.");
                return false;
            }
            PolyMesh pm;
            for (const auto& f : facets) {
                a.out[0].push_back(polyline3(f, true));
                std::vector<int> face;
                for (const ON_3dPoint& p : f) {
                    face.push_back(int(pm.v.size()));
                    pm.v.push_back(p);
                }
                pm.f.push_back(face);
            }
            pm.resetParents();
            pm = weldPoints(pm, r * 1e-7);
            a.out[1].push_back(geometry(new ON_Mesh(meshFromPoly(pm))));
            return true;
        };
        ks.push_back(std::move(k));
    }

    const std::vector<std::pair<const char*, const char*>> said = {
        {"mesh.delaunay", QT_TRANSLATE_NOOP("DNURBS", "Triangles joining points with no point inside any triangle's circle (seen in the plane)")},
        {"mesh.delaunay_edges", QT_TRANSLATE_NOOP("DNURBS", "The edges of the Delaunay triangles, and each point's neighbours")},
        {"mesh.convex_hull_2d", QT_TRANSLATE_NOOP("DNURBS", "The smallest convex outline round the points, seen in the plane")},
        {"mesh.convex_hull_3d", QT_TRANSLATE_NOOP("DNURBS", "The smallest convex closed mesh round the points")},
        {"mesh.voronoi", QT_TRANSLATE_NOOP("DNURBS", "The region nearer to each point than to any other, in a plane")},
        {"mesh.voronoi_3d", QT_TRANSLATE_NOOP("DNURBS", "The space nearer to each point than to any other, inside a box, as closed meshes")},
        {"mesh.voronoi_cell", QT_TRANSLATE_NOOP("DNURBS", "One point's Voronoi cell among its neighbours")},
        {"mesh.voronoi_groups", QT_TRANSLATE_NOOP("DNURBS", "Voronoi diagrams of point generations added one after another")},
        {"mesh.metaball", QT_TRANSLATE_NOOP("DNURBS", "Outlines where the points' charges add up to the threshold")},
        {"mesh.metaball_point", QT_TRANSLATE_NOOP("DNURBS", "The metaball outline through a given point")},
        {"mesh.quadtree", QT_TRANSLATE_NOOP("DNURBS", "Squares split in four until each holds few enough points")},
        {"mesh.octree", QT_TRANSLATE_NOOP("DNURBS", "Boxes split in eight until each holds few enough points")},
        {"mesh.proximity_2d", QT_TRANSLATE_NOOP("DNURBS", "Lines from each point to its nearest neighbours, seen in a plane")},
        {"mesh.proximity_3d", QT_TRANSLATE_NOOP("DNURBS", "Lines from each point to its nearest neighbours")},
        {"mesh.substrate", QT_TRANSLATE_NOOP("DNURBS", "A pattern of straight cracks branching off one another inside an outline")},
        {"mesh.facet_dome", QT_TRANSLATE_NOOP("DNURBS", "A dome of flat facets, one round each point on a sphere")},
    };
    for (const auto& [key, line] : said) addKindDescription(key, line);
    return ks;
}

[[maybe_unused]] const bool added = addKindSource(triangulationKinds);

}  // namespace

}  // namespace dn::nodes::kindlib
