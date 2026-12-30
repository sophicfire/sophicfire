// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Point nodes, more vector nodes and Blend Colours (docs/commands/vector_transform_nodes.md; batch 24 card K): points
// from plane, polar, cylindrical and barycentric coordinates and back, numbers <-> points, nearest points, culling
// duplicates, grouping and sorting points, projecting and pulling points onto geometry, text tags, point clouds, vector
// division and the sun's direction. Registered with addKindSource, so no shared file lists them.
#include <algorithm>
#include <cctype>
#include <cmath>
#include <map>
#include <numeric>

#include "core/Annotation.h"
#include "core/CurveMath.h"
#include "core/PointCloudTools.h"
#include "core/PointsFromObjects.h"
#include "core/QuadRemesh.h"
#include "core/SurfaceTools.h"
#include "core/Tr.h"
#include "core/nodes/KindsVT.h"

#ifndef QT_TRANSLATE_NOOP
#define QT_TRANSLATE_NOOP(scope, text) text
#endif

namespace dn::nodes::kindlib {

namespace {

[[maybe_unused]] const char* const kPointWords[] = {
    QT_TRANSLATE_NOOP("DNURBS", "Point Oriented"), QT_TRANSLATE_NOOP("DNURBS", "Point Polar"), QT_TRANSLATE_NOOP("DNURBS", "Point Cylindrical"),
    QT_TRANSLATE_NOOP("DNURBS", "To Polar"), QT_TRANSLATE_NOOP("DNURBS", "Barycentric Point"), QT_TRANSLATE_NOOP("DNURBS", "Numbers to Points"),
    QT_TRANSLATE_NOOP("DNURBS", "Points to Numbers"), QT_TRANSLATE_NOOP("DNURBS", "Closest Points"), QT_TRANSLATE_NOOP("DNURBS", "Cull Duplicates"),
    QT_TRANSLATE_NOOP("DNURBS", "Point Groups"), QT_TRANSLATE_NOOP("DNURBS", "Sort Points"), QT_TRANSLATE_NOOP("DNURBS", "Sort along Curve"),
    QT_TRANSLATE_NOOP("DNURBS", "Project Point"), QT_TRANSLATE_NOOP("DNURBS", "Pull Point"), QT_TRANSLATE_NOOP("DNURBS", "Text Tag"),
    QT_TRANSLATE_NOOP("DNURBS", "Text Tag 3D"), QT_TRANSLATE_NOOP("DNURBS", "Point Cloud"), QT_TRANSLATE_NOOP("DNURBS", "Deconstruct Point Cloud"),
    QT_TRANSLATE_NOOP("DNURBS", "Cloud Closest Point"), QT_TRANSLATE_NOOP("DNURBS", "Reduce Point Cloud"), QT_TRANSLATE_NOOP("DNURBS", "Divide Vector"),
    QT_TRANSLATE_NOOP("DNURBS", "Solar Incidence"), QT_TRANSLATE_NOOP("DNURBS", "Blend Colours"),
    // ports
    QT_TRANSLATE_NOOP("DNURBS", "U"), QT_TRANSLATE_NOOP("DNURBS", "V"), QT_TRANSLATE_NOOP("DNURBS", "W"), QT_TRANSLATE_NOOP("DNURBS", "XY Angle"),
    QT_TRANSLATE_NOOP("DNURBS", "Z Angle"), QT_TRANSLATE_NOOP("DNURBS", "Elevation"), QT_TRANSLATE_NOOP("DNURBS", "Mask"),
    QT_TRANSLATE_NOOP("DNURBS", "Numbers"), QT_TRANSLATE_NOOP("DNURBS", "Points"), QT_TRANSLATE_NOOP("DNURBS", "Indices"),
    QT_TRANSLATE_NOOP("DNURBS", "Distances"), QT_TRANSLATE_NOOP("DNURBS", "Tolerance"), QT_TRANSLATE_NOOP("DNURBS", "Mode"),
    QT_TRANSLATE_NOOP("DNURBS", "Valence"), QT_TRANSLATE_NOOP("DNURBS", "Groups"), QT_TRANSLATE_NOOP("DNURBS", "Direction"),
    QT_TRANSLATE_NOOP("DNURBS", "Closest"), QT_TRANSLATE_NOOP("DNURBS", "Location"), QT_TRANSLATE_NOOP("DNURBS", "Tag"),
    QT_TRANSLATE_NOOP("DNURBS", "Size"), QT_TRANSLATE_NOOP("DNURBS", "Cloud"), QT_TRANSLATE_NOOP("DNURBS", "Colours"),
    QT_TRANSLATE_NOOP("DNURBS", "Normals"), QT_TRANSLATE_NOOP("DNURBS", "Latitude"), QT_TRANSLATE_NOOP("DNURBS", "Longitude"),
    QT_TRANSLATE_NOOP("DNURBS", "Time Zone"), QT_TRANSLATE_NOOP("DNURBS", "Year"), QT_TRANSLATE_NOOP("DNURBS", "Month"),
    QT_TRANSLATE_NOOP("DNURBS", "Day"), QT_TRANSLATE_NOOP("DNURBS", "Hour"), QT_TRANSLATE_NOOP("DNURBS", "North"),
    QT_TRANSLATE_NOOP("DNURBS", "Above Horizon"), QT_TRANSLATE_NOOP("DNURBS", "Colour"), QT_TRANSLATE_NOOP("DNURBS", "Colour A"),
    QT_TRANSLATE_NOOP("DNURBS", "Colour B"), QT_TRANSLATE_NOOP("DNURBS", "Count"), QT_TRANSLATE_NOOP("DNURBS", "Distance"),
    QT_TRANSLATE_NOOP("DNURBS", "Index"), QT_TRANSLATE_NOOP("DNURBS", "Text"), QT_TRANSLATE_NOOP("DNURBS", "Geometry"),
};

double rad(double deg) { return deg * ON_PI / 180.0; }
double deg(double r) { return r * 180.0 / ON_PI; }

// Clusters of points no further than `d` from another of their cluster (a sweep along x, joined by union-find).
std::vector<int> clusters(const std::vector<ON_3dPoint>& p, double d)
{
    std::vector<int> parent(p.size());
    std::iota(parent.begin(), parent.end(), 0);
    std::function<int(int)> find = [&](int i) { return parent[size_t(i)] == i ? i : parent[size_t(i)] = find(parent[size_t(i)]); };
    std::vector<size_t> order(p.size());
    std::iota(order.begin(), order.end(), 0);
    std::sort(order.begin(), order.end(), [&](size_t a, size_t b) { return p[a].x < p[b].x; });
    for (size_t i = 0; i < order.size(); ++i)
        for (size_t j = i + 1; j < order.size() && p[order[j]].x - p[order[i]].x <= d; ++j)
            if (p[order[i]].DistanceTo(p[order[j]]) <= d) {
                const int a = find(int(order[i])), b = find(int(order[j]));
                if (a != b) parent[size_t(std::max(a, b))] = std::min(a, b);
            }
    std::vector<int> root(p.size());
    for (size_t i = 0; i < p.size(); ++i) root[i] = find(int(i));
    return root;
}

std::vector<ON_3dPoint> pointsOf(const Data& d)
{
    std::vector<ON_3dPoint> r;
    r.reserve(d.size());
    for (const Value& v : d) r.push_back(pointOf({v}));
    return r;
}

// The nearest hit of a ray on a mesh's faces (each quad as two triangles); false when it misses.
bool rayMesh(const ON_Mesh& m, const ON_3dPoint& o, const ON_3dVector& dir, double& best)
{
    bool hit = false;
    auto tri = [&](const ON_3dPoint& a, const ON_3dPoint& b, const ON_3dPoint& c) {
        const ON_3dVector e1 = b - a, e2 = c - a, pv = ON_CrossProduct(dir, e2);
        const double det = e1 * pv;
        if (std::abs(det) < 1e-14) return;
        const ON_3dVector tv = o - a;
        const double u = (tv * pv) / det;
        if (u < -1e-12 || u > 1 + 1e-12) return;
        const ON_3dVector qv = ON_CrossProduct(tv, e1);
        const double v = (dir * qv) / det;
        if (v < -1e-12 || u + v > 1 + 1e-12) return;
        const double t = (e2 * qv) / det;
        if (t >= 0 && t < best) best = t, hit = true;
    };
    for (int i = 0; i < m.FaceCount(); ++i) {
        const ON_MeshFace& f = m.m_F[i];
        const ON_3dPoint a = m.Vertex(f.vi[0]), b = m.Vertex(f.vi[1]), c = m.Vertex(f.vi[2]), d = m.Vertex(f.vi[3]);
        tri(a, b, c);
        if (f.IsQuad()) tri(a, c, d);
    }
    return hit;
}

// Where a ray (from `o` along unit `dir`) first meets geometry; false when it does not.
bool rayHit(const ON_Geometry& g, const ON_3dPoint& o, const ON_3dVector& dir, ON_3dPoint& at)
{
    double best = ON_DBL_MAX;
    if (const auto* m = ON_Mesh::Cast(&g)) {
        if (!rayMesh(*m, o, dir, best)) return false;
        at = o + dir * best;
        return true;
    }
    const ON_Mesh m = meshForRemesh(g);
    if (m.FaceCount() == 0 || !rayMesh(m, o, dir, best)) return false;
    at = o + dir * best;
    // Onto the exact surface: along the ray where there is one face, else the surface point nearest the mesh's hit.
    const ON_Brep* b = ON_Brep::Cast(&g);
    const ON_Surface* s = b && b->m_F.Count() == 1 ? b->m_F[0].SurfaceOf() : ON_Surface::Cast(&g);
    if (s) {
        const ON_3dPoint q = ontoSurfaceAlong(*s, ON_Line(o, o + dir), at);
        if (q.IsValid() && q.DistanceTo(at) < 0.1 * (1 + at.DistanceTo(o))) at = q;
    } else {
        ON_3dPoint q;
        if (closestPointOn(g, at, q)) at = q;
    }
    return true;
}

// The day of the year (1 ...) of a date.
int dayOfYear(int y, int m, int d)
{
    static const int before[] = {0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334};
    const bool leap = (y % 4 == 0 && y % 100 != 0) || y % 400 == 0;
    m = std::clamp(m, 1, 12);
    return before[m - 1] + d + (leap && m > 2 ? 1 : 0);
}

}  // namespace

std::vector<NodeKind> pointKinds()
{
    std::vector<NodeKind> ks;
    const char* P = "Point";
    {
        NodeKind k = kind("pt.oriented", "Point Oriented", P);
        k.inputs = {in("Plane", Type::Plane, plane(ON_Plane::World_xy)), in("U", Type::Number, num(0)), in("V", Type::Number, num(0)),
                    in("W", Type::Number, num(0))};
        k.outputs = {out("Point", Type::Point)};
        k.run = [](RunArgs& a, std::string&) {
            a.out[0].push_back(Value::point(planeOf(a.in[0]).PointAt(number(a.in[1]), number(a.in[2]), number(a.in[3]))));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("pt.polar", "Point Polar", P);
        k.inputs = {in("Plane", Type::Plane, plane(ON_Plane::World_xy)), in("XY Angle", Type::Number, num(0)), in("Z Angle", Type::Number, num(0)),
                    in("Distance", Type::Number, num(1))};
        k.outputs = {out("Point", Type::Point)};
        k.run = [](RunArgs& a, std::string&) {
            const double phi = rad(number(a.in[1])), theta = rad(number(a.in[2])), r = number(a.in[3]);
            a.out[0].push_back(Value::point(planeOf(a.in[0]).PointAt(r * std::cos(theta) * std::cos(phi), r * std::cos(theta) * std::sin(phi), r * std::sin(theta))));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("pt.cylindrical", "Point Cylindrical", P);
        k.inputs = {in("Plane", Type::Plane, plane(ON_Plane::World_xy)), in("Angle", Type::Number, num(0)), in("Radius", Type::Number, num(1)),
                    in("Elevation", Type::Number, num(0))};
        k.outputs = {out("Point", Type::Point)};
        k.run = [](RunArgs& a, std::string&) {
            const double t = rad(number(a.in[1])), r = number(a.in[2]);
            a.out[0].push_back(Value::point(planeOf(a.in[0]).PointAt(r * std::cos(t), r * std::sin(t), number(a.in[3]))));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("pt.to.polar", "To Polar", P);
        k.inputs = {in("Point", Type::Point, point(1, 0, 0)), in("Plane", Type::Plane, plane(ON_Plane::World_xy))};
        k.outputs = {out("XY Angle", Type::Number), out("Z Angle", Type::Number), out("Distance", Type::Number)};
        k.run = [](RunArgs& a, std::string&) {
            double x, y;
            const ON_Plane pl = planeOf(a.in[1]);
            const ON_3dPoint p = pointOf(a.in[0]);
            pl.ClosestPointTo(p, &x, &y);
            const double z = (p - pl.origin) * pl.zaxis;
            a.out[0].push_back(Value::number(deg(std::atan2(y, x))));
            a.out[1].push_back(Value::number(deg(std::atan2(z, std::hypot(x, y)))));
            a.out[2].push_back(Value::number(std::sqrt(x * x + y * y + z * z)));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("pt.barycentric", "Barycentric Point", P);
        k.inputs = {in("A", Type::Point, point(0, 0, 0)), in("B", Type::Point, point(1, 0, 0)), in("C", Type::Point, point(0, 1, 0)),
                    in("U", Type::Number, num(1)), in("V", Type::Number, num(1)), in("W", Type::Number, num(1))};
        k.outputs = {out("Point", Type::Point)};
        k.run = [](RunArgs& a, std::string& error) {
            const double u = number(a.in[3]), v = number(a.in[4]), w = number(a.in[5]), s = u + v + w;
            if (std::abs(s) < 1e-14) return error = tr("U, V and W add up to zero: no point."), false;
            const ON_3dVector p = (ON_3dVector(pointOf(a.in[0])) * u + ON_3dVector(pointOf(a.in[1])) * v + ON_3dVector(pointOf(a.in[2])) * w) / s;
            a.out[0].push_back(Value::point(ON_3dPoint(p)));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("pt.from.numbers", "Numbers to Points", P);
        k.inputs = {whole("Numbers", Type::Number), in("Mask", Type::Text, text("xyz"))};
        k.outputs = {out("Points", Type::Point)};
        k.run = [](RunArgs& a, std::string& error) {
            const std::string mask = words(a.in[1]);
            if (mask.empty() || mask.size() > 3 || mask.find_first_not_of("xyzXYZ") != std::string::npos)
                return error = tr("Mask is one to three of x, y and z (such as xyz or xy)."), false;
            const Data n = withoutEmpty(a, 0, "Numbers");
            const size_t m = mask.size();
            for (size_t i = 0; i + m <= n.size(); i += m) {
                double c[3] = {0, 0, 0};
                for (size_t j = 0; j < m; ++j) c[std::tolower(mask[j]) - 'x'] = *n[i + j].asNumber();
                a.out[0].push_back(Value::point(ON_3dPoint(c[0], c[1], c[2])));
            }
            if (n.size() % m) a.warnings.push_back(tr("The last %1 number(s) do not make a whole point and are left out.", int(n.size() % m)));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("pt.to.numbers", "Points to Numbers", P);
        k.inputs = {whole("Points", Type::Point), in("Mask", Type::Text, text("xyz"))};
        k.outputs = {out("Numbers", Type::Number)};
        k.run = [](RunArgs& a, std::string& error) {
            const std::string mask = words(a.in[1]);
            if (mask.empty() || mask.find_first_not_of("xyzXYZ") != std::string::npos)
                return error = tr("Mask is made of x, y and z (such as xyz or xy)."), false;
            for (const Value& v : withoutEmpty(a, 0, "Points"))
                for (char ch : mask) a.out[0].push_back(Value::number((*v.asPoint())[std::tolower(ch) - 'x']));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("pt.closest.n", "Closest Points", P);
        k.inputs = {in("Point", Type::Point, point(0, 0, 0)), whole("Points", Type::Point), in("Count", Type::Integer, integer(3))};
        k.outputs = {out("Points", Type::Point), out("Indices", Type::Integer), out("Distances", Type::Number)};
        ks.push_back(branching(std::move(k), [](RunArgs& a, std::vector<Tree>&, std::string& error) {
            const long long n = integerOf(a.in[2]);
            if (n < 1) return error = tr("Count must be 1 or more."), false;
            const ON_3dPoint p = pointOf(a.in[0]);
            const std::vector<ON_3dPoint> pts = pointsOf(a.in[1]);
            std::vector<size_t> idx(pts.size());
            std::iota(idx.begin(), idx.end(), 0);
            const size_t m = std::min(size_t(n), idx.size());
            std::partial_sort(idx.begin(), idx.begin() + long(m), idx.end(), [&](size_t x, size_t y) { return p.DistanceTo(pts[x]) < p.DistanceTo(pts[y]); });
            for (size_t i = 0; i < m; ++i) {
                a.out[0].push_back(Value::point(pts[idx[i]]));
                a.out[1].push_back(Value::integer((long long)idx[i]));
                a.out[2].push_back(Value::number(p.DistanceTo(pts[idx[i]])));
            }
            return true;
        }));
    }
    {
        NodeKind k = kind("pt.cull.dup", "Cull Duplicates", P);
        k.inputs = {whole("Points", Type::Point), in("Tolerance", Type::Number, num(0.001)), in("Mode", Type::Integer, integer(0))};
        k.outputs = {out("Points", Type::Point), out("Indices", Type::Integer), out("Valence", Type::Integer)};
        k.run = [](RunArgs& a, std::string& error) {
            const long long mode = integerOf(a.in[2]);
            if (mode < 0 || mode > 2) return error = tr("Mode: 0 keeps one of each, 1 keeps their average, 2 drops them all."), false;
            const std::vector<ON_3dPoint> pts = pointsOf(a.in[0]);
            const std::vector<int> root = clusters(pts, std::max(0.0, number(a.in[1])));
            std::map<int, std::vector<size_t>> members;
            for (size_t i = 0; i < pts.size(); ++i) members[root[i]].push_back(i);
            for (const auto& [first, list] : members) {  // keyed by the cluster's first point: the input's order
                if (mode == 2 && list.size() > 1) continue;
                ON_3dVector s = ON_3dVector::ZeroVector;
                for (size_t i : list) s += ON_3dVector(pts[i]);
                a.out[0].push_back(Value::point(mode == 1 ? ON_3dPoint(s / double(list.size())) : pts[size_t(first)]));
                a.out[1].push_back(Value::integer(first));
                a.out[2].push_back(Value::integer((long long)list.size()));
            }
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("pt.groups", "Point Groups", P);
        k.inputs = {whole("Points", Type::Point), in("Distance", Type::Number, num(1))};
        k.outputs = {out("Groups", Type::Point), out("Indices", Type::Integer)};
        ks.push_back(branching(std::move(k), [](RunArgs& a, std::vector<Tree>& sub, std::string&) {
            const std::vector<ON_3dPoint> pts = pointsOf(a.in[0]);
            const std::vector<int> root = clusters(pts, std::max(0.0, number(a.in[1])));
            std::map<int, std::vector<size_t>> members;
            for (size_t i = 0; i < pts.size(); ++i) members[root[i]].push_back(i);
            int g = 0;
            for (const auto& [first, list] : members) {
                Data p, ix;
                for (size_t i : list) p.push_back(Value::point(pts[i])), ix.push_back(Value::integer((long long)i));
                sub[0].branches.push_back({{g}, std::move(p)});
                sub[1].branches.push_back({{g}, std::move(ix)});
                ++g;
            }
            return true;
        }));
    }
    {
        NodeKind k = kind("pt.sort", "Sort Points", P);
        k.inputs = {whole("Points", Type::Point)};
        k.outputs = {out("Points", Type::Point), out("Indices", Type::Integer)};
        k.run = [](RunArgs& a, std::string&) {
            const std::vector<ON_3dPoint> pts = pointsOf(a.in[0]);
            std::vector<size_t> idx(pts.size());
            std::iota(idx.begin(), idx.end(), 0);
            std::stable_sort(idx.begin(), idx.end(), [&](size_t x, size_t y) {
                const ON_3dPoint &p = pts[x], &q = pts[y];
                return p.x != q.x ? p.x < q.x : p.y != q.y ? p.y < q.y : p.z < q.z;
            });
            for (size_t i : idx) a.out[0].push_back(Value::point(pts[i])), a.out[1].push_back(Value::integer((long long)i));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("pt.sort.curve", "Sort along Curve", P);
        k.inputs = {whole("Points", Type::Point), in("Curve", Type::Geometry)};
        k.outputs = {out("Points", Type::Point), out("Indices", Type::Integer)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Curve* c = curveOf(a.in[1]);
            if (!c) return error = tr("Curve takes a curve."), false;
            const std::vector<ON_3dPoint> pts = pointsOf(a.in[0]);
            std::vector<double> t(pts.size());
            for (size_t i = 0; i < pts.size(); ++i) t[i] = closestParameter(*c, pts[i]);
            std::vector<size_t> idx(pts.size());
            std::iota(idx.begin(), idx.end(), 0);
            std::stable_sort(idx.begin(), idx.end(), [&](size_t x, size_t y) { return t[x] < t[y]; });
            for (size_t i : idx) a.out[0].push_back(Value::point(pts[i])), a.out[1].push_back(Value::integer((long long)i));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("pt.project", "Project Point", P);
        k.inputs = {in("Point", Type::Point, point(0, 0, 10)), in("Direction", Type::Vector, vector(0, 0, -1)), whole("Geometry", Type::Geometry)};
        k.outputs = {out("Point", Type::Point), out("Index", Type::Integer)};
        k.run = [](RunArgs& a, std::string& error) {
            ON_3dVector d = vectorOf(a.in[1]);
            if (!d.Unitize()) return error = tr("A zero vector has no direction."), false;
            const ON_3dPoint p = pointOf(a.in[0]);
            double best = ON_DBL_MAX;
            ON_3dPoint at;
            long long which = -1;
            for (size_t i = 0; i < a.in[2].size(); ++i) {
                const ON_Geometry* g = geometryOf(a.in[2][i]);
                ON_3dPoint q;
                if (g && rayHit(*g, p, d, q) && p.DistanceTo(q) < best) best = p.DistanceTo(q), at = q, which = (long long)i;
            }
            if (which < 0) {
                a.warnings.push_back(tr("The point projects onto none of the geometry."));
                return true;
            }
            a.out[0].push_back(Value::point(at));
            a.out[1].push_back(Value::integer(which));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("pt.pull", "Pull Point", P);
        k.inputs = {in("Point", Type::Point, point(0, 0, 0)), whole("Geometry", Type::Any), in("Closest", Type::Boolean, boolean(true))};
        k.outputs = {out("Point", Type::Point), out("Distance", Type::Number)};
        k.run = [](RunArgs& a, std::string&) {
            const ON_3dPoint p = pointOf(a.in[0]);
            const bool closest = yes(a.in[2]);
            double best = ON_DBL_MAX;
            ON_3dPoint at;
            for (const Value& v : a.in[1]) {
                ON_3dPoint q;
                bool ok = false;
                if (const ON_3dPoint* pt = v.asPoint()) q = *pt, ok = true;
                else if (const ON_Geometry* g = geometryOf(v)) ok = closestPointOn(*g, p, q);
                if (!ok) continue;
                if (!closest) a.out[0].push_back(Value::point(q)), a.out[1].push_back(Value::number(p.DistanceTo(q)));
                else if (p.DistanceTo(q) < best) best = p.DistanceTo(q), at = q;
            }
            if (closest && best < ON_DBL_MAX) a.out[0].push_back(Value::point(at)), a.out[1].push_back(Value::number(best));
            if (a.out[0].empty()) a.warnings.push_back(tr("Nothing to pull the point to."));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("pt.tag", "Text Tag", P);
        k.inputs = {in("Location", Type::Point, point(0, 0, 0)), in("Text", Type::Text, text("Tag"))};
        k.outputs = {out("Tag", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            auto dot = makeDot(pointOf(a.in[0]), words(a.in[1]));
            if (!dot) return error = tr("The tag could not be made."), false;
            a.out[0].push_back(geometry(std::move(dot)));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("pt.tag3d", "Text Tag 3D", P);
        k.inputs = {in("Location", Type::Plane, plane(ON_Plane::World_xy)), in("Text", Type::Text, text("Tag")), in("Size", Type::Number, num(1))};
        k.outputs = {out("Tag", Type::Geometry)};
        k.mainThread = true;  // the text styles are shared
        k.run = [](RunArgs& a, std::string& error) {
            if (number(a.in[2]) <= 0) return error = tr("Size must be more than 0."), false;
            auto t = makeText(words(a.in[1]), planeOf(a.in[0]), number(a.in[2]));
            if (!t) return error = tr("The tag could not be made."), false;
            a.out[0].push_back(geometry(std::move(t)));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("pt.cloud", "Point Cloud", P);
        k.inputs = {whole("Points", Type::Point), maybe(whole("Colours", Type::Text)), maybe(whole("Normals", Type::Vector))};
        k.outputs = {out("Cloud", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            auto c = std::make_unique<ON_PointCloud>();
            const Data p = withoutEmpty(a, 0, "Points"), cols = withoutEmpty(a, 1, "Colours"), ns = withoutEmpty(a, 2, "Normals");
            for (const Value& v : p) c->m_P.Append(*v.asPoint());
            if (!cols.empty()) {
                for (size_t i = 0; i < p.size(); ++i) {
                    ON_Color col;
                    if (!readColour(toText(cols[std::min(i, cols.size() - 1)]), col))
                        return error = tr("Colours are #rrggbb or r,g,b (0 to 255)."), false;
                    c->m_C.Append(col);
                }
            }
            if (!ns.empty())
                for (size_t i = 0; i < p.size(); ++i) c->m_N.Append(*ns[std::min(i, ns.size() - 1)].asVector());
            if (c->m_P.Count() == 0) {
                a.warnings.push_back(tr("The list is empty: nothing to do."));
                return true;
            }
            a.out[0].push_back(geometry(std::move(c)));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("pt.cloud.deconstruct", "Deconstruct Point Cloud", P);
        k.inputs = {in("Cloud", Type::Geometry)};
        k.outputs = {out("Points", Type::Point), out("Normals", Type::Vector), out("Colours", Type::Text)};
        k.run = [](RunArgs& a, std::string& error) {
            const auto* c = ON_PointCloud::Cast(geometryOf(a.in[0]));
            if (!c) return error = tr("Cloud takes a point cloud."), false;
            for (int i = 0; i < c->m_P.Count(); ++i) {
                a.out[0].push_back(Value::point(c->m_P[i]));
                if (c->HasPointNormals()) a.out[1].push_back(Value::vector(c->m_N[i]));
                if (c->HasPointColors()) a.out[2].push_back(Value::text(colourText(c->m_C[i])));
            }
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("pt.cloud.closest", "Cloud Closest Point", P);
        k.inputs = {in("Point", Type::Point, point(0, 0, 0)), in("Cloud", Type::Geometry)};
        k.outputs = {out("Point", Type::Point), out("Index", Type::Integer), out("Distance", Type::Number)};
        k.run = [](RunArgs& a, std::string& error) {
            const auto* c = ON_PointCloud::Cast(geometryOf(a.in[1]));
            if (!c || c->m_P.Count() == 0) return error = tr("Cloud takes a point cloud."), false;
            const ON_3dPoint p = pointOf(a.in[0]);
            int best = 0;
            for (int i = 1; i < c->m_P.Count(); ++i)
                if (p.DistanceTo(c->m_P[i]) < p.DistanceTo(c->m_P[best])) best = i;
            a.out[0].push_back(Value::point(c->m_P[best]));
            a.out[1].push_back(Value::integer(best));
            a.out[2].push_back(Value::number(p.DistanceTo(c->m_P[best])));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("pt.cloud.reduce", "Reduce Point Cloud", P);
        k.inputs = {in("Cloud", Type::Geometry), in("Count", Type::Integer, integer(1000))};
        k.outputs = {out("Cloud", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            const auto* c = ON_PointCloud::Cast(geometryOf(a.in[0]));
            if (!c || c->m_P.Count() == 0) return error = tr("Cloud takes a point cloud."), false;
            const long long n = integerOf(a.in[1]);
            if (n < 1) return error = tr("Count must be 1 or more."), false;
            if (n >= c->m_P.Count()) {
                a.out[0].push_back(a.in[0][0]);
                return true;
            }
            a.out[0].push_back(geometry(std::make_unique<ON_PointCloud>(reduceToFraction(*c, double(n) / double(c->m_P.Count())))));
            return true;
        };
        ks.push_back(std::move(k));
    }
    // ---- vector
    {
        NodeKind k = kind("vector.divide", "Divide Vector", "Vector");
        k.inputs = {in("Vector", Type::Vector, vector(1, 0, 0)), in("Factor", Type::Number, num(2))};
        k.outputs = {out("Vector", Type::Vector), out("Length", Type::Number)};
        k.run = [](RunArgs& a, std::string& error) {
            const double f = number(a.in[1]);
            if (std::abs(f) < 1e-300) return error = tr("Division by zero."), false;
            const ON_3dVector v = vectorOf(a.in[0]) / f;
            a.out[0].push_back(Value::vector(v));
            a.out[1].push_back(Value::number(v.Length()));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("vector.solar", "Solar Incidence", "Vector");
        k.inputs = {in("Latitude", Type::Number, num(31.23)), in("Longitude", Type::Number, num(121.47)), in("Time Zone", Type::Number, num(8)),
                    in("Year", Type::Integer, integer(2026)), in("Month", Type::Integer, integer(6)), in("Day", Type::Integer, integer(21)),
                    in("Hour", Type::Number, num(12)), in("North", Type::Number, num(0))};
        k.outputs = {out("Direction", Type::Vector), out("Elevation", Type::Number), out("Above Horizon", Type::Boolean), out("Colour", Type::Text)};
        k.run = [](RunArgs& a, std::string& error) {
            const double lat = number(a.in[0]), lon = number(a.in[1]), zone = number(a.in[2]), hour = number(a.in[6]);
            if (lat < -90 || lat > 90 || lon < -180 || lon > 180) return error = tr("Latitude is -90 to 90 and longitude -180 to 180 degrees."), false;
            const int n = dayOfYear(int(integerOf(a.in[3])), int(integerOf(a.in[4])), int(integerOf(a.in[5])));
            // The usual approximation of the sun's place (the fractional year, equation of time and declination).
            const double g = 2 * ON_PI / 365.0 * (n - 1 + (hour - 12) / 24.0);
            const double eqt = 229.18 * (0.000075 + 0.001868 * std::cos(g) - 0.032077 * std::sin(g) - 0.014615 * std::cos(2 * g) - 0.040849 * std::sin(2 * g));
            const double decl = 0.006918 - 0.399912 * std::cos(g) + 0.070257 * std::sin(g) - 0.006758 * std::cos(2 * g) + 0.000907 * std::sin(2 * g) -
                                0.002697 * std::cos(3 * g) + 0.00148 * std::sin(3 * g);
            const double solarMinutes = hour * 60 + eqt + 4 * lon - 60 * zone;
            const double ha = rad(solarMinutes / 4 - 180), phi = rad(lat);
            const double cosZen = std::clamp(std::sin(phi) * std::sin(decl) + std::cos(phi) * std::cos(decl) * std::cos(ha), -1.0, 1.0);
            const double el = ON_PI / 2 - std::acos(cosZen);
            const double az = std::atan2(std::sin(ha), std::cos(ha) * std::sin(phi) - std::tan(decl) * std::cos(phi)) + ON_PI;  // from north, clockwise
            // North is +Y turned by North degrees anticlockwise; east is to its right.
            const double turn = rad(number(a.in[7]));
            const ON_3dVector north(-std::sin(turn), std::cos(turn), 0), east(std::cos(turn), std::sin(turn), 0);
            const ON_3dVector toSun = (north * std::cos(az) + east * std::sin(az)) * std::cos(el) + ON_3dVector(0, 0, std::sin(el));
            a.out[0].push_back(Value::vector(-toSun));
            a.out[1].push_back(Value::number(deg(el)));
            a.out[2].push_back(Value::boolean(el > 0));
            // Warm and low near the horizon, pale high up, dark below.
            const ON_Color c = el <= 0 ? ON_Color(40, 40, 60) : blendColour(ON_Color(255, 120, 40), ON_Color(255, 250, 225), std::min(1.0, deg(el) / 40));
            a.out[3].push_back(Value::text(colourText(c)));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("col.blend", "Blend Colours", "Vector");
        k.inputs = {in("Colour A", Type::Text, text("#ff0000")), in("Colour B", Type::Text, text("#0000ff")), in("Factor", Type::Number, num(0.5))};
        k.outputs = {out("Colour", Type::Text)};
        k.run = [](RunArgs& a, std::string& error) {
            ON_Color x, y;
            if (!readColour(words(a.in[0]), x) || !readColour(words(a.in[1]), y)) return error = tr("Colours are #rrggbb or r,g,b (0 to 255)."), false;
            a.out[0].push_back(Value::text(colourText(blendColour(x, y, number(a.in[2])))));
            return true;
        };
        ks.push_back(std::move(k));
    }
    return ks;
}

namespace {
[[maybe_unused]] const bool kPointsAdded = addKindSource([] {
    addKindDescription("pt.oriented", QT_TRANSLATE_NOOP("DNURBS", "A point at U, V, W in a plane's own axes"));
    addKindDescription("pt.polar", QT_TRANSLATE_NOOP("DNURBS", "A point from two angles (degrees) and a distance in a plane"));
    addKindDescription("pt.cylindrical", QT_TRANSLATE_NOOP("DNURBS", "A point from an angle (degrees), a radius and a height in a plane"));
    addKindDescription("pt.to.polar", QT_TRANSLATE_NOOP("DNURBS", "A point's two angles (degrees) and distance in a plane"));
    addKindDescription("pt.barycentric", QT_TRANSLATE_NOOP("DNURBS", "The point weighted U, V, W between three points"));
    addKindDescription("pt.from.numbers", QT_TRANSLATE_NOOP("DNURBS", "A list of numbers read as points, x, y and z as the mask says"));
    addKindDescription("pt.to.numbers", QT_TRANSLATE_NOOP("DNURBS", "The coordinates of points one after another, as the mask says"));
    addKindDescription("pt.closest.n", QT_TRANSLATE_NOOP("DNURBS", "The Count points of a list nearest a point, nearest first"));
    addKindDescription("pt.cull.dup", QT_TRANSLATE_NOOP("DNURBS", "Points closer than the tolerance merged: one kept, averaged or all dropped"));
    addKindDescription("pt.groups", QT_TRANSLATE_NOOP("DNURBS", "Points split into groups, each point within the distance of another of its group"));
    addKindDescription("pt.sort", QT_TRANSLATE_NOOP("DNURBS", "Points sorted by x, then y, then z"));
    addKindDescription("pt.sort.curve", QT_TRANSLATE_NOOP("DNURBS", "Points sorted by where they lie along a curve"));
    addKindDescription("pt.project", QT_TRANSLATE_NOOP("DNURBS", "Where a point lands on geometry going along a direction"));
    addKindDescription("pt.pull", QT_TRANSLATE_NOOP("DNURBS", "The nearest place on geometry to a point (or one on each)"));
    addKindDescription("pt.tag", QT_TRANSLATE_NOOP("DNURBS", "A text dot at a point, always facing the screen"));
    addKindDescription("pt.tag3d", QT_TRANSLATE_NOOP("DNURBS", "Text lying in a plane, at a size"));
    addKindDescription("pt.cloud", QT_TRANSLATE_NOOP("DNURBS", "A point cloud from points, with colours and normals if given"));
    addKindDescription("pt.cloud.deconstruct", QT_TRANSLATE_NOOP("DNURBS", "The points, normals and colours of a point cloud"));
    addKindDescription("pt.cloud.closest", QT_TRANSLATE_NOOP("DNURBS", "The point of a point cloud nearest a point"));
    addKindDescription("pt.cloud.reduce", QT_TRANSLATE_NOOP("DNURBS", "About Count points of a cloud, spread evenly"));
    addKindDescription("vector.divide", QT_TRANSLATE_NOOP("DNURBS", "A vector divided by a number, and its length"));
    addKindDescription("vector.solar", QT_TRANSLATE_NOOP("DNURBS", "The direction of the sun's rays at a place, date and hour"));
    addKindDescription("col.blend", QT_TRANSLATE_NOOP("DNURBS", "A colour part way from Colour A to Colour B"));
    return pointKinds();
});
}  // namespace

}  // namespace dn::nodes::kindlib
