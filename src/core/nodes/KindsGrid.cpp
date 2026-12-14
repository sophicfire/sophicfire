// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Grid nodes (docs/commands/vector_transform_nodes.md; batch 24 card K): square, rectangular, hexagonal, triangular and
// radial grids of cells (closed polylines) and points, a branch per column; points spread evenly (each new point the
// best of several random tries, farthest from those already there) in a region, a box or on geometry; points on a
// sphere and random points on geometry. Seeds give the same points everywhere. Registered with addKindSource.
#include <algorithm>
#include <cmath>
#include <random>
#include <unordered_map>

#include "core/CurveMath.h"
#include "core/PointsFromObjects.h"
#include "core/QuadRemesh.h"
#include "core/Tr.h"
#include "core/nodes/KindsVT.h"
#include "core/nodes/Limits.h"

#ifndef QT_TRANSLATE_NOOP
#define QT_TRANSLATE_NOOP(scope, text) text
#endif

namespace dn::nodes::kindlib {

namespace {

[[maybe_unused]] const char* const kGridWords[] = {
    QT_TRANSLATE_NOOP("DNURBS", "Square Grid"), QT_TRANSLATE_NOOP("DNURBS", "Rectangular Grid"), QT_TRANSLATE_NOOP("DNURBS", "Hexagonal Grid"),
    QT_TRANSLATE_NOOP("DNURBS", "Triangular Grid"), QT_TRANSLATE_NOOP("DNURBS", "Radial Grid"), QT_TRANSLATE_NOOP("DNURBS", "Populate 2D"),
    QT_TRANSLATE_NOOP("DNURBS", "Populate 3D"), QT_TRANSLATE_NOOP("DNURBS", "Populate Geometry"), QT_TRANSLATE_NOOP("DNURBS", "Spherical Cloud"),
    QT_TRANSLATE_NOOP("DNURBS", "Random Cloud"), QT_TRANSLATE_NOOP("DNURBS", "Grid"),
    // ports
    QT_TRANSLATE_NOOP("DNURBS", "Cells"), QT_TRANSLATE_NOOP("DNURBS", "Size X"), QT_TRANSLATE_NOOP("DNURBS", "Size Y"),
    QT_TRANSLATE_NOOP("DNURBS", "Extent X"), QT_TRANSLATE_NOOP("DNURBS", "Extent Y"), QT_TRANSLATE_NOOP("DNURBS", "Rings"),
    QT_TRANSLATE_NOOP("DNURBS", "Segments"), QT_TRANSLATE_NOOP("DNURBS", "Region"), QT_TRANSLATE_NOOP("DNURBS", "Seed"),
    QT_TRANSLATE_NOOP("DNURBS", "Population"), QT_TRANSLATE_NOOP("DNURBS", "Center"), QT_TRANSLATE_NOOP("DNURBS", "Radius"),
};

// Our own random numbers: 64-bit Mersenne twister, turned into [0, 1) here (the same on every machine).
struct Rng {
    std::mt19937_64 g;
    explicit Rng(long long seed) : g(std::uint64_t(seed)) {}
    double operator()() { return double(g() >> 11) * (1.0 / 9007199254740992.0); }
};

Value closedPolyline(std::vector<ON_3dPoint> pts)
{
    pts.push_back(pts.front());
    ON_Polyline pl;
    for (const ON_3dPoint& p : pts) pl.Append(p);
    return geometry(std::make_unique<ON_PolylineCurve>(pl));
}

bool extents(const Data& x, const Data& y, long long& ex, long long& ey, std::string& error, const char* what = "This grid")
{
    ex = integerOf(x), ey = integerOf(y);
    // Card 40G: an infinite or 2^40 extent wrapped ex * ey round to a small number and the grid ate all the memory.
    const long long cells = countProduct({ex, ey}, 1000000);
    if (cells < 0) return error = tr("Extents are 1 or more (a million cells at most)."), false;
    // A cell and a point each: checked before anything is made.
    return fitsOneRun(cells + (ex + 1) * (ey + 1), cells, tr(what) + " (" + std::to_string(ex) + " x " + std::to_string(ey) + ")", error);
}

// A cell size: more than 0 and finite.
bool cellSize(double s, std::string& error)
{
    if (!(s > 0) || farOut(s)) return error = tr("Size must be more than 0."), false;
    return true;
}

// A rectangular lattice of cells sx by sy: cells and corner points, a branch per column.
bool rectGrid(RunArgs& a, std::vector<Tree>& sub, const ON_Plane& pl, double sx, double sy, long long ex, long long ey, std::string& error)
{
    if (!cellSize(sx, error) || !cellSize(sy, error)) return false;
    for (long long i = 0; i <= ex; ++i) {
        Data cells, pts;
        for (long long j = 0; j <= ey; ++j) {
            pts.push_back(Value::point(pl.PointAt(double(i) * sx, double(j) * sy)));
            if (i < ex && j < ey)
                cells.push_back(closedPolyline({pl.PointAt(double(i) * sx, double(j) * sy), pl.PointAt(double(i + 1) * sx, double(j) * sy),
                                                pl.PointAt(double(i + 1) * sx, double(j + 1) * sy), pl.PointAt(double(i) * sx, double(j + 1) * sy)}));
        }
        if (!cells.empty()) sub[0].branches.push_back({{int(i)}, std::move(cells)});
        sub[1].branches.push_back({{int(i)}, std::move(pts)});
    }
    (void)a;
    return true;
}

// Nearest distance from p to points kept in a hash of cells `h` wide (searching `reach` cells round).
struct Spread {
    double h;
    std::unordered_map<long long, std::vector<ON_3dPoint>> cells;
    explicit Spread(double size) : h(size > 0 ? size : 1) {}
    long long key(long long i, long long j, long long k) const { return (i * 73856093) ^ (j * 19349663) ^ (k * 83492791); }
    void add(const ON_3dPoint& p) { cells[key(cell(p.x), cell(p.y), cell(p.z))].push_back(p); }
    long long cell(double v) const { return (long long)std::floor(v / h); }
    double nearest(const ON_3dPoint& p) const
    {
        double best = ON_DBL_MAX;
        const long long ci = cell(p.x), cj = cell(p.y), ck = cell(p.z);
        for (long long i = ci - 2; i <= ci + 2; ++i)
            for (long long j = cj - 2; j <= cj + 2; ++j)
                for (long long k = ck - 2; k <= ck + 2; ++k) {
                    const auto it = cells.find(key(i, j, k));
                    if (it == cells.end()) continue;
                    for (const ON_3dPoint& q : it->second) best = std::min(best, p.DistanceTo(q));
                }
        return best;
    }
};

// `count` points spread evenly: each the best of a few tries from `sample` (farthest from those there already).
bool spread(RunArgs& a, long long count, long long seed, double cellSize, const std::function<bool(Rng&, ON_3dPoint&)>& sample, std::string& error)
{
    if (count < 1 || count > 100000) return error = tr("Count is 1 to 100000."), false;
    Rng rng(seed);
    Spread s(cellSize);
    for (const Value& v : withoutEmpty(a, 3, "Points")) s.add(*v.asPoint());
    for (long long n = 0; n < count; ++n) {
        if (a.ctx.progress && n % 256 == 0 && !a.ctx.progress(std::string(), double(n) / double(count))) return error = tr("Stopped."), false;
        ON_3dPoint best;
        double bd = -1;
        for (int t = 0; t < 12; ++t) {
            ON_3dPoint p;
            int guard = 0;
            while (!sample(rng, p))
                if (++guard > 1000) return error = tr("No room to put points in."), false;
            const double d = s.nearest(p);
            if (d > bd) bd = d, best = p;
        }
        s.add(best);
        a.out[0].push_back(Value::point(best));
    }
    return true;
}

// Triangles of a mesh to pick from by area.
struct AreaPick {
    ON_Mesh mesh;
    std::vector<std::array<ON_3dPoint, 3>> tris;
    std::vector<double> sums;
    explicit AreaPick(ON_Mesh m) : mesh(std::move(m))
    {
        double total = 0;
        auto add = [&](const ON_3dPoint& p, const ON_3dPoint& q, const ON_3dPoint& r) {
            total += 0.5 * ON_CrossProduct(q - p, r - p).Length();
            tris.push_back({p, q, r});
            sums.push_back(total);
        };
        for (int i = 0; i < mesh.FaceCount(); ++i) {
            const ON_MeshFace& f = mesh.m_F[i];
            add(mesh.Vertex(f.vi[0]), mesh.Vertex(f.vi[1]), mesh.Vertex(f.vi[2]));
            if (f.IsQuad()) add(mesh.Vertex(f.vi[0]), mesh.Vertex(f.vi[2]), mesh.Vertex(f.vi[3]));
        }
    }
    double area() const { return sums.empty() ? 0 : sums.back(); }
    ON_3dPoint pick(Rng& r) const
    {
        const double at = r() * area();
        const size_t i = size_t(std::lower_bound(sums.begin(), sums.end(), at) - sums.begin());
        const auto& t = tris[std::min(i, tris.size() - 1)];
        double u = r(), v = r();
        if (u + v > 1) u = 1 - u, v = 1 - v;
        return t[0] + (t[1] - t[0]) * u + (t[2] - t[0]) * v;
    }
};

// A place on geometry: a curve by length, else its surface (by area).
struct OnGeometry {
    const ON_Curve* curve = nullptr;
    std::unique_ptr<AreaPick> area;
    double length = 0;
    const ON_Geometry* exact = nullptr;
    bool make(const ON_Geometry& g, std::string& error)
    {
        if ((curve = ON_Curve::Cast(&g))) {
            length = arcLength(*curve, curve->Domain().Min(), curve->Domain().Max());
            if (length <= 0) return error = tr("The curve has no length."), false;
            return true;
        }
        ON_Mesh m = ON_Mesh::Cast(&g) ? *ON_Mesh::Cast(&g) : meshForRemesh(g);
        if (m.FaceCount() == 0) return error = tr("Geometry takes a curve, surface, polysurface or mesh."), false;
        area = std::make_unique<AreaPick>(std::move(m));
        if (!ON_Mesh::Cast(&g)) exact = &g;
        return area->area() > 0 || (error = tr("The geometry has no area."), false);
    }
    double size(long long count) const { return curve ? length / double(count) : std::sqrt(area->area() / double(count)); }
    ON_3dPoint pick(Rng& r) const
    {
        if (curve) {
            const std::vector<double> t = parametersAtLengths(*curve, {r() * length});
            return curve->PointAt(t.empty() ? curve->Domain().ParameterAt(r()) : t[0]);
        }
        return area->pick(r);
    }
};

}  // namespace

std::vector<NodeKind> gridKinds()
{
    std::vector<NodeKind> ks;
    const char* G = "Grid";
    {
        NodeKind k = kind("grid.square", "Square Grid", G);
        k.inputs = {in("Plane", Type::Plane, plane(ON_Plane::World_xy)), in("Size", Type::Number, num(1)), in("Extent X", Type::Integer, integer(10)),
                    in("Extent Y", Type::Integer, integer(10))};
        k.outputs = {out("Cells", Type::Geometry), out("Points", Type::Point)};
        ks.push_back(branching(std::move(k), [](RunArgs& a, std::vector<Tree>& sub, std::string& error) {
            long long ex, ey;
            return extents(a.in[2], a.in[3], ex, ey, error, "Square Grid") && rectGrid(a, sub, planeOf(a.in[0]), number(a.in[1]), number(a.in[1]), ex, ey, error);
        }));
    }
    {
        NodeKind k = kind("grid.rect", "Rectangular Grid", G);
        k.inputs = {in("Plane", Type::Plane, plane(ON_Plane::World_xy)), in("Size X", Type::Number, num(1)), in("Size Y", Type::Number, num(2)),
                    in("Extent X", Type::Integer, integer(10)), in("Extent Y", Type::Integer, integer(5))};
        k.outputs = {out("Cells", Type::Geometry), out("Points", Type::Point)};
        ks.push_back(branching(std::move(k), [](RunArgs& a, std::vector<Tree>& sub, std::string& error) {
            long long ex, ey;
            return extents(a.in[3], a.in[4], ex, ey, error, "Rectangular Grid") && rectGrid(a, sub, planeOf(a.in[0]), number(a.in[1]), number(a.in[2]), ex, ey, error);
        }));
    }
    {
        NodeKind k = kind("grid.hex", "Hexagonal Grid", G);
        k.inputs = {in("Plane", Type::Plane, plane(ON_Plane::World_xy)), in("Size", Type::Number, num(1)), in("Extent X", Type::Integer, integer(10)),
                    in("Extent Y", Type::Integer, integer(10))};
        k.outputs = {out("Cells", Type::Geometry), out("Points", Type::Point)};
        ks.push_back(branching(std::move(k), [](RunArgs& a, std::vector<Tree>& sub, std::string& error) {
            long long ex, ey;
            if (!extents(a.in[2], a.in[3], ex, ey, error, "Hexagonal Grid")) return false;
            const double r = number(a.in[1]);
            if (!cellSize(r, error)) return false;
            const ON_Plane pl = planeOf(a.in[0]);
            const double h = std::sqrt(3.0) * r;
            // Flat-topped hexagons r from centre to corner, columns 1.5 r apart, every other column half a cell up.
            for (long long i = 0; i < ex; ++i) {
                Data cells, pts;
                for (long long j = 0; j < ey; ++j) {
                    const double cx = 1.5 * r * double(i), cy = h * double(j) + (i % 2 ? h / 2 : 0);
                    std::vector<ON_3dPoint> c;
                    for (int s = 0; s < 6; ++s) c.push_back(pl.PointAt(cx + r * std::cos(s * ON_PI / 3), cy + r * std::sin(s * ON_PI / 3)));
                    cells.push_back(closedPolyline(c));
                    pts.push_back(Value::point(pl.PointAt(cx, cy)));
                }
                sub[0].branches.push_back({{int(i)}, std::move(cells)});
                sub[1].branches.push_back({{int(i)}, std::move(pts)});
            }
            return true;
        }));
    }
    {
        NodeKind k = kind("grid.tri", "Triangular Grid", G);
        k.inputs = {in("Plane", Type::Plane, plane(ON_Plane::World_xy)), in("Size", Type::Number, num(1)), in("Extent X", Type::Integer, integer(10)),
                    in("Extent Y", Type::Integer, integer(10))};
        k.outputs = {out("Cells", Type::Geometry), out("Points", Type::Point)};
        ks.push_back(branching(std::move(k), [](RunArgs& a, std::vector<Tree>& sub, std::string& error) {
            long long ex, ey;
            if (!extents(a.in[2], a.in[3], ex, ey, error, "Triangular Grid")) return false;
            const double s = number(a.in[1]);
            if (!cellSize(s, error)) return false;
            const ON_Plane pl = planeOf(a.in[0]);
            const double h = s * std::sqrt(3.0) / 2;
            // Equilateral triangles of side s, Extent X across (pointing up and down in turn) and Extent Y rows up.
            for (long long i = 0; i < ex; ++i) {
                Data cells, pts;
                for (long long j = 0; j < ey; ++j) {
                    const double x0 = s / 2 * double(i), y0 = h * double(j);
                    const bool up = (i + j) % 2 == 0;
                    std::vector<ON_3dPoint> c = up ? std::vector<ON_3dPoint>{pl.PointAt(x0, y0), pl.PointAt(x0 + s, y0), pl.PointAt(x0 + s / 2, y0 + h)}
                                                   : std::vector<ON_3dPoint>{pl.PointAt(x0, y0 + h), pl.PointAt(x0 + s / 2, y0), pl.PointAt(x0 + s, y0 + h)};
                    ON_3dVector m = (ON_3dVector(c[0]) + ON_3dVector(c[1]) + ON_3dVector(c[2])) / 3;
                    cells.push_back(closedPolyline(c));
                    pts.push_back(Value::point(ON_3dPoint(m)));
                }
                sub[0].branches.push_back({{int(i)}, std::move(cells)});
                sub[1].branches.push_back({{int(i)}, std::move(pts)});
            }
            return true;
        }));
    }
    {
        NodeKind k = kind("grid.radial", "Radial Grid", G);
        k.inputs = {in("Plane", Type::Plane, plane(ON_Plane::World_xy)), in("Size", Type::Number, num(1)), in("Rings", Type::Integer, integer(5)),
                    in("Segments", Type::Integer, integer(12))};
        k.outputs = {out("Cells", Type::Geometry), out("Points", Type::Point)};
        ks.push_back(branching(std::move(k), [](RunArgs& a, std::vector<Tree>& sub, std::string& error) {
            const long long rings = integerOf(a.in[2]), segs = integerOf(a.in[3]);
            const double s = number(a.in[1]);
            if (!cellSize(s, error)) return false;
            // Card 40G: an infinite Rings wrapped rings * segs round and the grid ate all the memory.
            const long long cells = segs < 3 ? -1 : countProduct({rings, segs}, 1000000);
            if (cells < 0) return error = tr("Rings are 1 or more and Segments 3 or more."), false;
            if (!fitsOneRun(2 * cells + 1, cells, tr("Radial Grid") + " (" + std::to_string(rings) + " x " + std::to_string(segs) + ")", error)) return false;
            const ON_Plane pl = planeOf(a.in[0]);
            auto at = [&](long long r, long long p) {
                const double t = 2 * ON_PI * double(p) / double(segs);
                return pl.PointAt(s * double(r) * std::cos(t), s * double(r) * std::sin(t));
            };
            // Ring by ring outwards (a branch each): the cells between ring r and r+1, the points on ring r+1.
            Data centre{Value::point(pl.origin)};
            sub[1].branches.push_back({{0}, std::move(centre)});
            for (long long r = 0; r < rings; ++r) {
                Data cells, pts;
                for (long long p = 0; p < segs; ++p) {
                    cells.push_back(closedPolyline(r > 0 ? std::vector<ON_3dPoint>{at(r, p), at(r + 1, p), at(r + 1, p + 1), at(r, p + 1)}
                                                         : std::vector<ON_3dPoint>{pl.origin, at(1, p), at(1, p + 1)}));
                    pts.push_back(Value::point(at(r + 1, p)));
                }
                sub[0].branches.push_back({{int(r)}, std::move(cells)});
                sub[1].branches.push_back({{int(r + 1)}, std::move(pts)});
            }
            return true;
        }));
    }
    {
        NodeKind k = kind("pop.2d", "Populate 2D", G);
        k.inputs = {in("Region", Type::Geometry), in("Count", Type::Integer, integer(100)), in("Seed", Type::Integer, integer(1)),
                    maybe(whole("Points", Type::Point))};
        k.outputs = {out("Population", Type::Point)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Curve* c = curveOf(a.in[0]);
            ON_Plane pl;
            if (!c || !c->IsClosed() || !c->IsPlanar(&pl, 1e-6)) return error = tr("Region takes a closed flat curve (such as a rectangle)."), false;
            // The outline as a fine polygon in its plane, for the inside test.
            std::vector<ON_2dPoint> poly;
            const int n = 256;
            for (int i = 0; i < n; ++i) {
                double u, v;
                pl.ClosestPointTo(c->PointAt(c->Domain().ParameterAt(double(i) / n)), &u, &v);
                poly.emplace_back(u, v);
            }
            double minU = ON_DBL_MAX, minV = ON_DBL_MAX, maxU = -ON_DBL_MAX, maxV = -ON_DBL_MAX, area2 = 0;
            for (size_t i = 0; i < poly.size(); ++i) {
                const ON_2dPoint &p = poly[i], &q = poly[(i + 1) % poly.size()];
                minU = std::min(minU, p.x), maxU = std::max(maxU, p.x), minV = std::min(minV, p.y), maxV = std::max(maxV, p.y);
                area2 += p.x * q.y - q.x * p.y;
            }
            auto inside = [&](double u, double v) {
                bool in = false;
                for (size_t i = 0, j = poly.size() - 1; i < poly.size(); j = i++)
                    if ((poly[i].y > v) != (poly[j].y > v) && u < (poly[j].x - poly[i].x) * (v - poly[i].y) / (poly[j].y - poly[i].y) + poly[i].x) in = !in;
                return in;
            };
            const long long count = integerOf(a.in[1]);
            const double cell = std::sqrt(std::abs(area2) / 2 / double(std::max(1LL, count)));
            return spread(a, count, integerOf(a.in[2]), cell, [&](Rng& r, ON_3dPoint& p) {
                const double u = minU + (maxU - minU) * r(), v = minV + (maxV - minV) * r();
                if (!inside(u, v)) return false;
                p = pl.PointAt(u, v);
                return true;
            }, error);
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("pop.3d", "Populate 3D", G);
        k.inputs = {in("Region", Type::Any), in("Count", Type::Integer, integer(100)), in("Seed", Type::Integer, integer(1)), maybe(whole("Points", Type::Point))};
        k.outputs = {out("Population", Type::Point)};
        k.run = [](RunArgs& a, std::string& error) {
            Corners c;
            if (!boxCorners(a.in[0][0], c)) return error = tr("Region takes a box or any geometry (its bounding box)."), false;
            ON_BoundingBox b;
            for (const ON_3dPoint& p : c) b.Set(p, b.IsValid());
            const long long count = integerOf(a.in[1]);
            const ON_3dVector d = b.Diagonal();
            const double cell = std::cbrt(std::max(1e-12, d.x * d.y * d.z) / double(std::max(1LL, count)));
            return spread(a, count, integerOf(a.in[2]), cell, [&](Rng& r, ON_3dPoint& p) {
                const double u = r(), v = r(), w = r();
                p = trilinear(c, u, v, w);
                return true;
            }, error);
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("pop.geo", "Populate Geometry", G);
        k.inputs = {in("Geometry", Type::Geometry), in("Count", Type::Integer, integer(100)), in("Seed", Type::Integer, integer(1)),
                    maybe(whole("Points", Type::Point))};
        k.outputs = {out("Population", Type::Point)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Geometry* g = geometryOf(a.in[0]);
            OnGeometry on;
            if (!g || !on.make(*g, error)) return error.empty() ? (error = tr("Geometry takes a curve, surface, polysurface or mesh."), false) : false;
            const long long count = integerOf(a.in[1]);
            if (!spread(a, count, integerOf(a.in[2]), on.size(std::max(1LL, count)), [&](Rng& r, ON_3dPoint& p) {
                    p = on.pick(r);
                    return true;
                }, error))
                return false;
            if (on.exact)  // onto the exact surface from its mesh
                for (Value& v : a.out[0]) {
                    ON_3dPoint q;
                    if (closestPointOn(*on.exact, *v.asPoint(), q)) v = Value::point(q);
                }
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("cloud.sphere", "Spherical Cloud", G);
        k.inputs = {in("Center", Type::Point, point(0, 0, 0)), in("Radius", Type::Number, num(1)), in("Count", Type::Integer, integer(100))};
        k.outputs = {out("Cloud", Type::Point), out("Normals", Type::Vector)};
        k.run = [](RunArgs& a, std::string& error) {
            const long long n = integerOf(a.in[2]);
            if (n < 1 || n > 1000000) return error = tr("Count is 1 to 1000000."), false;
            const ON_3dPoint c = pointOf(a.in[0]);
            const double r = number(a.in[1]);
            // A spiral of even steps in height and the golden angle round: evenly spread.
            const double golden = ON_PI * (3 - std::sqrt(5.0));
            for (long long i = 0; i < n; ++i) {
                const double z = 1 - (2 * double(i) + 1) / double(n), rr = std::sqrt(std::max(0.0, 1 - z * z)), t = golden * double(i);
                const ON_3dVector d(rr * std::cos(t), rr * std::sin(t), z);
                a.out[0].push_back(Value::point(c + d * r));
                a.out[1].push_back(Value::vector(d));
            }
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("cloud.random", "Random Cloud", G);
        k.inputs = {in("Geometry", Type::Geometry), in("Count", Type::Integer, integer(100)), in("Seed", Type::Integer, integer(1))};
        k.outputs = {out("Cloud", Type::Point)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Geometry* g = geometryOf(a.in[0]);
            OnGeometry on;
            if (!g || !on.make(*g, error)) return error.empty() ? (error = tr("Geometry takes a curve, surface, polysurface or mesh."), false) : false;
            const long long n = integerOf(a.in[1]);
            if (n < 1 || n > 1000000) return error = tr("Count is 1 to 1000000."), false;
            Rng r(integerOf(a.in[2]));
            for (long long i = 0; i < n; ++i) {
                ON_3dPoint p = on.pick(r), q;
                if (on.exact && closestPointOn(*on.exact, p, q)) p = q;
                a.out[0].push_back(Value::point(p));
            }
            return true;
        };
        ks.push_back(std::move(k));
    }
    return ks;
}

namespace {
[[maybe_unused]] const bool kGridsAdded = addKindSource([] {
    addKindDescription("grid.square", QT_TRANSLATE_NOOP("DNURBS", "Square cells in a plane and their corner points, a branch per column"));
    addKindDescription("grid.rect", QT_TRANSLATE_NOOP("DNURBS", "Rectangular cells in a plane and their corner points, a branch per column"));
    addKindDescription("grid.hex", QT_TRANSLATE_NOOP("DNURBS", "Hexagonal cells in a plane and their centres, a branch per column"));
    addKindDescription("grid.tri", QT_TRANSLATE_NOOP("DNURBS", "Triangular cells in a plane and their centres, a branch per column"));
    addKindDescription("grid.radial", QT_TRANSLATE_NOOP("DNURBS", "Rings of cells round a plane's origin and the points on each ring"));
    addKindDescription("pop.2d", QT_TRANSLATE_NOOP("DNURBS", "Points spread evenly inside a closed flat curve; the same Seed gives the same points"));
    addKindDescription("pop.3d", QT_TRANSLATE_NOOP("DNURBS", "Points spread evenly inside a box; the same Seed gives the same points"));
    addKindDescription("pop.geo", QT_TRANSLATE_NOOP("DNURBS", "Points spread evenly on a curve, surface, polysurface or mesh"));
    addKindDescription("cloud.sphere", QT_TRANSLATE_NOOP("DNURBS", "Points spread evenly on a sphere, with their normals"));
    addKindDescription("cloud.random", QT_TRANSLATE_NOOP("DNURBS", "Random points on a curve, surface, polysurface or mesh (not spread out)"));
    return gridKinds();
});
}  // namespace

}  // namespace dn::nodes::kindlib
