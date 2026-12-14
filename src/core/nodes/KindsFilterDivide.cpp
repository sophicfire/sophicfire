// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 38B (docs/commands/batch38_nodes_from_gh.md): nodes found missing when the user's own Grasshopper definitions
// were built again with DNURBS's nodes. Points in Region (the points inside closed curves or solids, or near curves:
// anchors picked in one step), Divide Triangles (each edge into N, each triangle into N x N) and Geometry (a plain
// container that passes its data on, to give a result a name). Registered with addKindSource, so no shared file lists
// them.
#include <algorithm>
#include <cmath>
#include <memory>

#include "core/CurveMath.h"
#include "core/DrawPartials.h"
#include "core/Meshing.h"
#include "core/PointsFromObjects.h"
#include "core/PolyMesh.h"
#include "core/Tr.h"
#include "core/nodes/KindsCommon.h"

#ifndef QT_TRANSLATE_NOOP
#define QT_TRANSLATE_NOOP(scope, text) text
#endif

namespace dn::nodes::kindlib {

namespace {

[[maybe_unused]] const char* const kWords[] = {
    QT_TRANSLATE_NOOP("DNURBS", "Points in Region"), QT_TRANSLATE_NOOP("DNURBS", "Divide Triangles"), QT_TRANSLATE_NOOP("DNURBS", "Geometry"),
    // ports
    QT_TRANSLATE_NOOP("DNURBS", "Points"), QT_TRANSLATE_NOOP("DNURBS", "Regions"), QT_TRANSLATE_NOOP("DNURBS", "Distance"),
    QT_TRANSLATE_NOOP("DNURBS", "Mode"), QT_TRANSLATE_NOOP("DNURBS", "Inside"), QT_TRANSLATE_NOOP("DNURBS", "Outside"),
    QT_TRANSLATE_NOOP("DNURBS", "Pattern"), QT_TRANSLATE_NOOP("DNURBS", "Indices"), QT_TRANSLATE_NOOP("DNURBS", "Mesh"),
    QT_TRANSLATE_NOOP("DNURBS", "Count"), QT_TRANSLATE_NOOP("DNURBS", "Parents"),
};

// Winding number of a closed mesh round p: about +-1 inside, 0 outside (the solid angles of its triangles).
double winding(const ON_Mesh& m, const ON_3dPoint& p)
{
    double sum = 0;
    auto tri = [&](int i, int j, int k) {
        const ON_3dVector a = ON_3dPoint(m.Vertex(i)) - p, b = ON_3dPoint(m.Vertex(j)) - p, c = ON_3dPoint(m.Vertex(k)) - p;
        const double la = a.Length(), lb = b.Length(), lc = c.Length();
        const double num = a * ON_CrossProduct(b, c);
        const double den = la * lb * lc + (a * b) * lc + (a * c) * lb + (b * c) * la;
        sum += 2 * std::atan2(num, den);
    };
    for (int f = 0; f < m.m_F.Count(); ++f) {
        const ON_MeshFace& F = m.m_F[f];
        tri(F.vi[0], F.vi[1], F.vi[2]);
        if (F.IsQuad()) tri(F.vi[0], F.vi[2], F.vi[3]);
    }
    return sum / (4 * ON_PI);
}

// One region, worked out once for all the points.
struct Region {
    const ON_Geometry* g = nullptr;
    const ON_Curve* curve = nullptr;       // a curve (closed and planar: it has an inside)
    bool hasInside = false;
    ON_Plane plane;                        // a closed planar curve's plane
    std::vector<ON_2dPoint> polygon;       // ... and the curve flattened into it, finely
    std::shared_ptr<const ON_Brep> keep;   // an extrusion's or surface's brep form
    const ON_Brep* brep = nullptr;
    std::unique_ptr<ON_Mesh> closed;       // a closed brep's or mesh's own triangles, for the inside test
    const ON_Mesh* mesh = nullptr;
    ON_BoundingBox box;                    // a closed one's box (points outside it are outside)
};

bool insidePolygon(const std::vector<ON_2dPoint>& poly, const ON_2dPoint& q)
{
    bool in = false;
    for (size_t i = 0, j = poly.size() - 1; i < poly.size(); j = i++) {
        const ON_2dPoint& a = poly[i];
        const ON_2dPoint& b = poly[j];
        if ((a.y > q.y) != (b.y > q.y) && q.x < (b.x - a.x) * (q.y - a.y) / (b.y - a.y) + a.x) in = !in;
    }
    return in;
}

// How far p is from the region's curve, surface or mesh.
double distanceTo(const Region& r, const ON_3dPoint& p)
{
    if (r.curve) return r.curve->PointAt(closestParameter(*r.curve, p)).DistanceTo(p);
    ON_3dPoint q;
    if (r.brep ? closestPointOn(*r.brep, p, q) : closestPointOn(*r.g, p, q)) return q.DistanceTo(p);
    return ON_DBL_MAX;
}

bool insideOf(const Region& r, const ON_3dPoint& p)
{
    if (!r.hasInside) return false;
    if (r.curve) {
        double x = 0, y = 0;
        r.plane.ClosestPointTo(p, &x, &y);
        return insidePolygon(r.polygon, ON_2dPoint(x, y));
    }
    const ON_Mesh* m = r.closed ? r.closed.get() : r.mesh;
    if (!m || !r.box.IsPointIn(p)) return false;
    return std::abs(winding(*m, p)) > 0.5;
}

// The region a value gives, or false and `why`.
bool regionOf(const Value& v, double tol, Region& r, std::string& why)
{
    r.g = geometryOf(v);
    if (!r.g) {
        why = tr("Regions takes closed curves, curves, closed polysurfaces (a box) or closed meshes.");
        return false;
    }
    if ((r.curve = ON_Curve::Cast(r.g))) {
        if (r.curve->IsClosed() && curvePlane(*r.curve, ON_Plane::World_xy, tol, r.plane)) {
            r.hasInside = true;
            // Flattened finely into its plane, for an even-odd test: each span (so a polyline's corners are points of
            // it) in equal steps, 32 a span (at least 128 in all, at most about 20,000).
            const int spans = std::max(1, r.curve->SpanCount());
            std::vector<double> knots(size_t(spans + 1));
            if (!r.curve->GetSpanVector(knots.data())) knots = {r.curve->Domain().Min(), r.curve->Domain().Max()};
            const int count = int(knots.size() - 1);
            const int per = std::max(1, std::min(std::max(32, 128 / count), 20000 / count));
            for (size_t s = 0; s + 1 < knots.size(); ++s)
                for (int i = 0; i < per; ++i) {
                    double x = 0, y = 0;
                    r.plane.ClosestPointTo(r.curve->PointAt(knots[s] + (knots[s + 1] - knots[s]) * i / per), &x, &y);
                    r.polygon.emplace_back(x, y);
                }
        }
        return true;
    }
    if ((r.mesh = ON_Mesh::Cast(r.g))) {
        r.hasInside = r.mesh->IsClosed();
        r.box = r.mesh->BoundingBox();
        return true;
    }
    if ((r.brep = brepOf({v}, r.keep))) {
        if (r.brep->IsSolid()) {
            MeshSettings s;
            s.maxDeviation = std::max(tol, 2e-4 * r.brep->BoundingBox().Diagonal().Length());
            s.maxAngle = 5;
            r.closed = std::make_unique<ON_Mesh>(closedMesh(*r.brep, s));
            r.hasInside = r.closed->m_F.Count() > 0;
            r.box = r.brep->BoundingBox();
        }
        return true;
    }
    if (ON_Point::Cast(r.g) || ON_PointCloud::Cast(r.g)) return true;  // near points only
    why = tr("Regions takes closed curves, curves, closed polysurfaces (a box) or closed meshes.");
    return false;
}

}  // namespace

static std::vector<NodeKind> filterDivideKinds()
{
    std::vector<NodeKind> ks;
    {
        NodeKind k = kind("pt.in.region", "Points in Region", "Point");
        k.inputs = {whole("Points", Type::Point), whole("Regions", Type::Geometry), in("Distance", Type::Number, num(0)),
                    in("Mode", Type::Integer, integer(0))};
        k.outputs = {out("Inside", Type::Point), out("Outside", Type::Point), out("Pattern", Type::Boolean), out("Indices", Type::Integer)};
        k.run = [](RunArgs& a, std::string& error) {
            const long long mode = integerOf(a.in[3]);
            if (mode < 0 || mode > 2) {
                error = tr("Mode: 0 inside or within Distance, 1 inside only, 2 within Distance only.");
                return false;
            }
            const double dist = number(a.in[2]);
            if (!finite(dist, error)) return false;
            if (dist < 0) {
                error = tr("Distance must be 0 or more.");
                return false;
            }
            if (a.in[1].empty()) {
                error = tr("There are no regions.");
                return false;
            }
            const double tol = tolerance(a.ctx);
            std::vector<Region> regions(a.in[1].size());
            bool anyInside = false;
            for (size_t i = 0; i < regions.size(); ++i) {
                if (!regionOf(a.in[1][i], tol, regions[i], error)) return false;
                anyInside = anyInside || regions[i].hasInside;
            }
            if (mode == 1 && !anyInside) {
                error = tr("Mode 1 keeps points inside, but no region has an inside: give closed planar curves, closed polysurfaces or closed meshes.");
                return false;
            }
            if (mode == 2 && dist <= 0) {
                error = tr("Mode 2 keeps points within Distance: give a Distance above 0.");
                return false;
            }
            // A point on the region (within the tolerance) counts as near it, whatever Distance is.
            const double reach = std::max(dist, tol);
            long long index = 0;
            for (const Value& v : a.in[0]) {
                const ON_3dPoint p = pointOf({v});
                bool keep = false;
                for (const Region& r : regions) {
                    if (mode != 2 && insideOf(r, p)) keep = true;
                    else if (mode != 1 && distanceTo(r, p) <= reach) keep = true;
                    if (keep) break;
                }
                a.out[keep ? 0 : 1].push_back(Value::point(p));
                a.out[2].push_back(Value::boolean(keep));
                if (keep) a.out[3].push_back(Value::integer(index));
                ++index;
            }
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("mesh.divide_triangles", "Divide Triangles", "Mesh");
        k.inputs = {in("Mesh", Type::Geometry), in("Count", Type::Integer, integer(2))};
        k.outputs = {out("Mesh", Type::Geometry), out("Parents", Type::Integer)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Mesh* m = ON_Mesh::Cast(geometryOf(a.in[0]));
            if (!m) {
                error = tr("Needs a mesh.");
                return false;
            }
            const PolyMesh pm = polyFromMesh(*m);
            if (pm.f.empty()) {
                error = tr("The mesh has no faces.");
                return false;
            }
            const long long n = integerOf(a.in[1]);
            if (n < 1 || n > 1000) {
                error = tr("Count must be 1 to 1000.");
                return false;
            }
            const double faces = subdividedFaceCount(pm, int(n), "divide");
            if (faces > 2.0e6) {
                error = tr("Count %1 would make about %2 faces (at most %3): use a lower count.", (long long)n, (long long)faces, 2000000LL);
                return false;
            }
            const PolyMesh r = triangleDivide(pm, int(n));
            a.out[0].push_back(geometry(new ON_Mesh(meshFromPoly(r))));
            for (int p : r.parent) a.out[1].push_back(Value::integer(p));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        // Passes what comes in on unchanged, branches and all: a place to give a result a name (op=build's "name") and
        // to link many nodes from.
        NodeKind k = kind("geometry", "Geometry", "Params");
        k.wholeTree = true;
        // Of any type, so nothing is converted on the way through (points stay points, numbers numbers).
        Port p = in("Geometry", Type::Any);
        p.optional = true;
        k.inputs = {p};
        k.outputs = {out("Geometry", Type::Any)};
        k.run = [](RunArgs& a, std::string&) {
            (*a.outTrees)[0] = (*a.inTrees)[0];
            return true;
        };
        ks.push_back(std::move(k));
    }
    return ks;
}

namespace {
[[maybe_unused]] const bool kAdded = addKindSource([] {
    addKindDescription("pt.in.region",
                       QT_TRANSLATE_NOOP("DNURBS", "The points inside closed curves (in their plane), closed polysurfaces (a box) or closed meshes, or within Distance of any region; Mode 1 inside only, 2 near only. Picks anchors in one step"));
    addKindDescription("mesh.divide_triangles",
                       QT_TRANSLATE_NOOP("DNURBS", "Each edge into Count equal parts and each triangle into Count x Count triangles (quads and larger faces cut into triangles first); no point moves"));
    addKindDescription("geometry", QT_TRANSLATE_NOOP("DNURBS", "Holds geometry (or any data) and passes it on unchanged, branches and all: give it a name to name a result"));
    return filterDivideKinds();
});
}  // namespace

}  // namespace dn::nodes::kindlib
