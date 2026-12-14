// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 44C (docs/commands/nodes_attributes.md, "测量场"): measure fields written as attributes, each on simple shapes
// with known answers: a sphere's curvature, distances along a plane and round a cylinder, a slab's thickness, what a
// wall hides, which way faces turn, faces' areas; the same numbers on one core and on all; Element Code reading a second
// geometry (@@name, nearest2, near2); the nodes in a graph; timings on 100 000 points.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "core/Document.h"
#include "core/nodes/Attributes.h"
#include "core/nodes/ElementCode.h"
#include "core/nodes/Evaluator.h"
#include "core/nodes/GraphBuild.h"
#include "core/nodes/Json.h"
#include "core/nodes/MeasureFields.h"
#include "testing.h"
#include "timing.h"

using namespace dn::nodes;
namespace at = dn::nodes::attr;
namespace ms = dn::nodes::measure;

namespace {

using GeomPtr = at::GeomPtr;

// An n x n grid of quads, `size` across, centred on the origin in the XY plane (normals +z).
GeomPtr gridMesh(int n, double size, double z = 0)
{
    auto m = std::make_shared<ON_Mesh>();
    for (int j = 0; j <= n; ++j)
        for (int i = 0; i <= n; ++i) m->SetVertex(j * (n + 1) + i, ON_3dPoint(-size / 2 + size * i / n, -size / 2 + size * j / n, z));
    for (int j = 0; j < n; ++j)
        for (int i = 0; i < n; ++i) {
            const int a = j * (n + 1) + i;
            m->SetQuad(m->FaceCount(), a, a + 1, a + n + 2, a + n + 1);
        }
    m->ComputeFaceNormals();
    m->ComputeVertexNormals();
    return m;
}

// An open cylinder round the z axis: `around` points round, `up` rows from z 0 to `h` (normals out).
GeomPtr cylinderMesh(double r, double h, int around, int up)
{
    auto m = std::make_shared<ON_Mesh>();
    for (int j = 0; j <= up; ++j)
        for (int i = 0; i < around; ++i) {
            const double t = 2 * ON_PI * i / around;
            m->SetVertex(j * around + i, ON_3dPoint(r * std::cos(t), r * std::sin(t), h * j / up));
        }
    for (int j = 0; j < up; ++j)
        for (int i = 0; i < around; ++i) {
            const int a = j * around + i, b = j * around + (i + 1) % around;
            m->SetQuad(m->FaceCount(), a, b, b + around, a + around);
        }
    m->ComputeFaceNormals();
    m->ComputeVertexNormals();
    return m;
}

// A sphere of quads (poles: triangles), normals out.
GeomPtr sphereMesh(double r, int around, int rows, ON_3dPoint c = ON_3dPoint::Origin)
{
    auto m = std::make_shared<ON_Mesh>();
    m->SetVertex(0, c + ON_3dVector(0, 0, -r));
    for (int j = 1; j < rows; ++j)
        for (int i = 0; i < around; ++i) {
            const double phi = -ON_PI / 2 + ON_PI * j / rows, t = 2 * ON_PI * i / around;
            m->SetVertex(1 + (j - 1) * around + i, c + ON_3dVector(r * std::cos(phi) * std::cos(t), r * std::cos(phi) * std::sin(t), r * std::sin(phi)));
        }
    const int top = 1 + (rows - 1) * around;
    m->SetVertex(top, c + ON_3dVector(0, 0, r));
    for (int i = 0; i < around; ++i) m->SetTriangle(m->FaceCount(), 0, 1 + (i + 1) % around, 1 + i);
    for (int j = 1; j < rows - 1; ++j)
        for (int i = 0; i < around; ++i) {
            const int a = 1 + (j - 1) * around + i, b = 1 + (j - 1) * around + (i + 1) % around;
            m->SetQuad(m->FaceCount(), a, b, b + around, a + around);
        }
    for (int i = 0; i < around; ++i) m->SetTriangle(m->FaceCount(), 1 + (rows - 2) * around + i, 1 + (rows - 2) * around + (i + 1) % around, top);
    m->ComputeFaceNormals();
    m->ComputeVertexNormals();
    return m;
}

GeomPtr brepBox(ON_3dPoint a, ON_3dPoint b)
{
    ON_3dPoint c[8] = {ON_3dPoint(a.x, a.y, a.z), ON_3dPoint(b.x, a.y, a.z), ON_3dPoint(b.x, b.y, a.z), ON_3dPoint(a.x, b.y, a.z),
                       ON_3dPoint(a.x, a.y, b.z), ON_3dPoint(b.x, a.y, b.z), ON_3dPoint(b.x, b.y, b.z), ON_3dPoint(a.x, b.y, b.z)};
    return GeomPtr(ON_BrepBox(c));
}

GeomPtr cloud(const std::vector<ON_3dPoint>& pts)
{
    auto pc = std::make_shared<ON_PointCloud>();
    for (const auto& p : pts) pc->m_P.Append(p);
    return pc;
}

double secondsSince(std::chrono::steady_clock::time_point t0)
{
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
}

struct Run {
    dn::Document model;
    Graph g;
    EvalContext ctx;
    bool ok = false;
    std::string why;
    explicit Run(const std::string& request)
    {
        ctx.model = &model;
        const auto req = dn::json::parse(request, &why);
        if (!req) return;
        const BuildResult b = buildGraph(g, *req);
        if (!b.ok) {
            why = b.error;
            return;
        }
        Evaluator ev(g);
        ev.runAll(ctx);
        ok = true;
    }
    const Data& out(const char* name, const char* port) const
    {
        static const Data none;
        const NodeId n = findNamedNode(g, name);
        const NodeState* s = g.state(n);
        const NodeKind* k = g.kindOf(n);
        const int o = k ? k->outputIndex(port) : -1;
        return s && o >= 0 && size_t(o) < s->outputs.size() ? s->outputs[size_t(o)] : none;
    }
    std::string error(const char* name) const
    {
        const NodeState* s = g.state(findNamedNode(g, name));
        return s ? s->error : "no state";
    }
};

const at::Column* column(const Data& d, const char* name)
{
    if (d.empty()) return nullptr;
    const auto* g = d.front().asGeometry();
    if (!g || !*g) return nullptr;
    const at::AttrPtr a = at::attributesOf(*g);
    return a ? a->find(name) : nullptr;
}

const at::Column* column(const GeomPtr& g, const char* name)
{
    const at::AttrPtr a = at::attributesOf(g);
    return a ? a->find(name) : nullptr;
}

}  // namespace

// Curvature: exact on a surface sphere; within a few percent on a meshed sphere; zero on a plane.
TEST(measure_44c_curvature_sphere)
{
    const double r = 5;
    ON_Sphere sph(ON_3dPoint(1, 2, 3), r);
    const GeomPtr brep(ON_BrepSphere(sph));
    for (at::Domain d : {at::Domain::Point, at::Domain::Face}) {
        ms::Curvature c;
        std::string why;
        CHECK(ms::curvature(brep, d, c, why));
        CHECK(!c.mean.empty());
        bool ok = true;
        for (size_t i = 0; i < c.mean.size(); ++i)
            ok = ok && std::fabs(c.mean[i] - 1 / r) < 1e-6 && std::fabs(c.gauss[i] - 1 / (r * r)) < 1e-6 && std::fabs(c.kmax[i] - 1 / r) < 1e-5 &&
                 std::fabs(c.kmin[i] - 1 / r) < 1e-5;
        CHECK(ok);
        if (!ok) std::printf("    brep sphere: mean %g gauss %g max %g min %g\n", c.mean[0], c.gauss[0], c.kmax[0], c.kmin[0]);
    }
    // A cylinder surface: mean 1/(2r), Gaussian 0, max 1/r, min 0.
    ON_Cylinder cyl(ON_Circle(ON_Plane::World_xy, 2.0), 6.0);
    const GeomPtr cb(ON_BrepCylinder(cyl, false, false));
    ms::Curvature cc;
    std::string why;
    CHECK(ms::curvature(cb, at::Domain::Face, cc, why));
    CHECK(!cc.mean.empty() && std::fabs(std::fabs(cc.mean[0]) - 0.25) < 1e-6 && std::fabs(cc.gauss[0]) < 1e-9);
    CHECK(!cc.kmax.empty() && std::fabs(std::max(std::fabs(cc.kmax[0]), std::fabs(cc.kmin[0])) - 0.5) < 1e-6);
    // A meshed sphere (96 round, 48 rows): away from the poles within 2% (mean) and 4% (Gaussian).
    const GeomPtr m = sphereMesh(r, 96, 48);
    ms::Curvature c;
    CHECK(ms::curvature(m, at::Domain::Point, c, why));
    const auto pos = at::elementPositions(*m, at::Domain::Point);
    double worstH = 0, worstK = 0;
    for (size_t i = 0; i < pos.size(); ++i) {
        if (std::fabs(pos[i].z) > 0.8 * r) continue;
        worstH = std::max(worstH, std::fabs(c.mean[i] * r - 1));
        worstK = std::max(worstK, std::fabs(c.gauss[i] * r * r - 1));
    }
    CHECK(worstH < 0.02);
    CHECK(worstK < 0.04);
    std::printf("    mesh sphere: mean off by %.3f%%, Gaussian by %.3f%% at most\n", worstH * 100, worstK * 100);
    // Faces of the meshed sphere too (between their corners).
    ms::Curvature cf;
    CHECK(ms::curvature(m, at::Domain::Face, cf, why));
    CHECK(cf.mean.size() == size_t(ON_Mesh::Cast(m.get())->FaceCount()));
    CHECK(std::fabs(cf.mean[cf.mean.size() / 2] * r - 1) < 0.03);
    // A flat grid: zero inside.
    const GeomPtr plane = gridMesh(10, 10);
    ms::Curvature cp;
    CHECK(ms::curvature(plane, at::Domain::Point, cp, why));
    CHECK(std::fabs(cp.mean[60]) < 1e-9 && std::fabs(cp.gauss[60]) < 1e-9);
}

// Geodesic distance: on a plane it is the straight distance; round a cylinder, the unrolled one.
TEST(measure_44c_geodesic_plane_cylinder)
{
    const GeomPtr plane = gridMesh(60, 12);
    std::vector<double> v;
    std::string why;
    CHECK(ms::geodesicFrom(plane, at::Domain::Point, {ON_3dPoint(0, 0, 0)}, nullptr, v, why));
    const auto pos = at::elementPositions(*plane, at::Domain::Point);
    double worst = 0;
    for (size_t i = 0; i < pos.size(); ++i) {
        const double want = pos[i].DistanceTo(ON_3dPoint::Origin);
        if (want > 1) worst = std::max(worst, std::fabs(v[i] - want) / want);
    }
    CHECK(worst < 0.02);
    std::printf("    plane: off by %.3f%% at most\n", worst * 100);
    // A source between points (off the grid) and a source given as a group: the same field.
    std::vector<double> v2;
    CHECK(ms::geodesicFrom(plane, at::Domain::Point, {ON_3dPoint(0.03, 0.07, 0)}, nullptr, v2, why));
    CHECK(std::fabs(v2[0] - ON_3dPoint(-6, -6, 0).DistanceTo(ON_3dPoint(0.03, 0.07, 0))) < 0.15);
    std::vector<unsigned char> flags(pos.size(), 0);
    flags[size_t(30 * 61 + 30)] = 1;  // the middle point
    std::vector<double> v3;
    CHECK(ms::geodesicFrom(plane, at::Domain::Point, {}, &flags, v3, why));
    CHECK(v3.size() == v.size() && std::equal(v.begin(), v.end(), v3.begin(), [](double p, double q) { return std::fabs(p - q) < 1e-9; }));
    // Faces: between their corners.
    std::vector<double> vf;
    CHECK(ms::geodesicFrom(plane, at::Domain::Face, {ON_3dPoint(0, 0, 0)}, nullptr, vf, why));
    const auto fpos = at::elementPositions(*plane, at::Domain::Face);
    CHECK(vf.size() == fpos.size() && std::fabs(vf[0] - fpos[0].DistanceTo(ON_3dPoint::Origin)) < 0.15);
    // Round a cylinder of radius 3 (unrolled: r * angle across, z up).
    const double r = 3;
    const GeomPtr cyl = cylinderMesh(r, 10, 96, 40);
    std::vector<double> vc;
    CHECK(ms::geodesicFrom(cyl, at::Domain::Point, {ON_3dPoint(r, 0, 0)}, nullptr, vc, why));
    const auto cpos = at::elementPositions(*cyl, at::Domain::Point);
    worst = 0;
    for (size_t i = 0; i < cpos.size(); ++i) {
        const double ang = std::fabs(std::atan2(cpos[i].y, cpos[i].x));
        const double want = std::hypot(r * ang, cpos[i].z);
        if (want > 1) worst = std::max(worst, std::fabs(vc[i] - want) / want);
    }
    CHECK(worst < 0.03);
    std::printf("    cylinder: off by %.3f%% at most\n", worst * 100);
    // No sources: an error.
    CHECK(!ms::geodesicFrom(cyl, at::Domain::Point, {}, nullptr, vc, why) && !why.empty());
}

// Thickness: a slab 2 thick (surfaces and mesh); side faces across the slab's width.
TEST(measure_44c_thickness_slab)
{
    const GeomPtr slab = brepBox(ON_3dPoint(0, 0, 0), ON_3dPoint(10, 8, 2));
    std::vector<double> v;
    std::string why;
    CHECK(ms::thickness(slab, at::Domain::Face, 0, v, why));
    CHECK(v.size() == 6);
    const auto fpos = at::elementPositions(*slab, at::Domain::Face);
    const auto fn = at::elementNormals(*slab, at::Domain::Face);
    for (size_t f = 0; f < v.size(); ++f) {
        const double want = std::fabs(fn[f].z) > 0.9 ? 2 : std::fabs(fn[f].x) > 0.9 ? 10 : 8;
        CHECK(std::fabs(v[f] - want) < 1e-6);
        if (std::fabs(v[f] - want) >= 1e-6) std::printf("    face %zu at %g,%g,%g: %g, want %g\n", f, fpos[f].x, fpos[f].y, fpos[f].z, v[f], want);
    }
    // A mesh slab with a grid top: every top point 2 (its normal is +z, inward is -z).
    auto m = std::make_shared<ON_Mesh>();
    {
        ON_Mesh top(*ON_Mesh::Cast(gridMesh(8, 8, 2).get())), bottom(*ON_Mesh::Cast(gridMesh(8, 8, 0).get()));
        bottom.Flip();
        m->Append(top);
        m->Append(bottom);
        m->ComputeFaceNormals();
    }
    CHECK(ms::thickness(m, at::Domain::Face, 0, v, why));
    bool all2 = v.size() == 128;
    for (double x : v) all2 = all2 && std::fabs(x - 2) < 1e-9;
    CHECK(all2);
    // A limit shorter than the wall: nothing met (-1).
    CHECK(ms::thickness(m, at::Domain::Face, 1.5, v, why) && v[0] == -1);
}

// Distance: to a sphere (signed inside), to a curve, to points.
TEST(measure_44c_distance)
{
    const GeomPtr sphere = sphereMesh(2, 128, 64);
    const GeomPtr pts = cloud({ON_3dPoint(5, 0, 0), ON_3dPoint(0, 0, 0), ON_3dPoint(0, 0.5, 0.5), ON_3dPoint(0, -7, 0)});
    std::vector<double> v;
    std::vector<ON_3dVector> near;
    std::string why;
    CHECK(ms::distanceTo(pts, at::Domain::Point, {sphere}, true, v, &near, why));
    CHECK(v.size() == 4);
    CHECK(std::fabs(v[0] - 3) < 0.01 && std::fabs(v[1] + 2) < 0.01 && v[2] < 0 && std::fabs(v[3] - 5) < 0.01);
    CHECK(near[0].x > 1.98 && std::fabs(near[0].y) < 0.01);
    CHECK(ms::distanceTo(pts, at::Domain::Point, {sphere}, false, v, nullptr, why) && v[1] > 0);
    // a line (exact) and points
    const GeomPtr line(new ON_LineCurve(ON_3dPoint(0, 10, 0), ON_3dPoint(10, 10, 0)));
    CHECK(ms::distanceTo(pts, at::Domain::Point, {line}, true, v, nullptr, why));
    CHECK(std::fabs(v[0] - 10) < 1e-9 && std::fabs(v[3] - 17) < 1e-9);
    const GeomPtr two = cloud({ON_3dPoint(5, 1, 0), ON_3dPoint(0, -9, 0)});
    CHECK(ms::distanceTo(pts, at::Domain::Point, {two}, true, v, nullptr, why));
    CHECK(std::fabs(v[0] - 1) < 1e-12 && std::fabs(v[3] - 2) < 1e-12);
    // nothing to measure to
    CHECK(!ms::distanceTo(pts, at::Domain::Point, {}, true, v, nullptr, why));
}

// Visibility: a wall hides the middle of a row of points from a viewpoint; two viewpoints give halves.
TEST(measure_44c_visibility_wall)
{
    std::vector<ON_3dPoint> row;
    for (int i = -10; i <= 10; ++i) row.push_back(ON_3dPoint(i, 10, 1));
    const GeomPtr pts = cloud(row);
    const GeomPtr wall = brepBox(ON_3dPoint(-2.2, 4, 0), ON_3dPoint(2.2, 5, 3));
    std::vector<long long> cnt;
    std::vector<double> fr;
    std::string why;
    CHECK(ms::visibility(pts, at::Domain::Point, {ON_3dPoint(0, 0, 1)}, {wall}, true, true, 0, cnt, fr, why));
    CHECK(cnt.size() == row.size());
    // The wall spans x -2.2..2.2 at y 4..5: from (0,0) a point at x is hidden when its line passes the wall,
    // i.e. |x| * 4/10 <= 2.2 (front): |x| <= 5 hidden (whole numbers).
    bool ok = true;
    for (size_t i = 0; i < row.size(); ++i) {
        const bool hidden = std::fabs(row[i].x) <= 5;
        ok = ok && cnt[i] == (hidden ? 0 : 1) && fr[i] == (hidden ? 0.0 : 1.0);
    }
    CHECK(ok);
    // Two viewpoints, one past the wall's end: the middle points see that one only.
    CHECK(ms::visibility(pts, at::Domain::Point, {ON_3dPoint(0, 0, 1), ON_3dPoint(-30, 10, 1)}, {wall}, true, true, 0, cnt, fr, why));
    CHECK(cnt[10] == 1 && fr[10] == 0.5);
    // A limit on the distance: none seen.
    CHECK(ms::visibility(pts, at::Domain::Point, {ON_3dPoint(0, 0, 1)}, {wall}, true, true, 5, cnt, fr, why) && cnt[0] == 0);
    // Faces of a wall facing away from the viewpoint do not see it (Facing Only); without it they do (nothing between).
    const GeomPtr facade = gridMesh(4, 4, 0);  // faces up (+z)
    CHECK(ms::visibility(facade, at::Domain::Face, {ON_3dPoint(0, 0, -10)}, {}, true, true, 0, cnt, fr, why) && cnt[0] == 0);
    CHECK(ms::visibility(facade, at::Domain::Face, {ON_3dPoint(0, 0, -10)}, {}, false, false, 0, cnt, fr, why) && cnt[0] == 1);
    CHECK(ms::visibility(facade, at::Domain::Face, {ON_3dPoint(0, 0, 10)}, {}, true, true, 0, cnt, fr, why) && cnt[0] == 1);
}

// Facing: up faces against up, a point, the summer noon sun at 30 degrees north.
TEST(measure_44c_facing_and_size)
{
    const GeomPtr g = gridMesh(10, 10);
    std::vector<double> v;
    std::string why;
    CHECK(ms::facing(g, at::Domain::Face, ON_3dVector(0, 0, 1), {}, false, v, why) && std::fabs(v[0] - 1) < 1e-12);
    CHECK(ms::facing(g, at::Domain::Face, ON_3dVector(1, 0, 0), {}, false, v, why) && std::fabs(v[0]) < 1e-12);
    CHECK(ms::facing(g, at::Domain::Face, {}, ON_3dPoint(-4.5, -4.5, 10), true, v, why) && std::fabs(v[0] - 1) < 1e-12);
    // Sizes: 100 faces of 1, edges of 1, points' shares adding up to the whole's 100.
    CHECK(ms::sizes(g, at::Domain::Face, v, why) && v.size() == 100 && std::fabs(v[37] - 1) < 1e-12);
    CHECK(ms::sizes(g, at::Domain::Edge, v, why) && std::fabs(v[0] - 1) < 1e-12);
    CHECK(ms::sizes(g, at::Domain::Point, v, why));
    double s = 0;
    for (double x : v) s += x;
    CHECK(std::fabs(s - 100) < 1e-9);
    CHECK(ms::sizes(g, at::Domain::Detail, v, why) && std::fabs(v[0] - 100) < 1e-9);
    const GeomPtr box = brepBox(ON_3dPoint(0, 0, 0), ON_3dPoint(3, 4, 5));
    CHECK(ms::sizes(box, at::Domain::Detail, v, why) && std::fabs(v[0] - 2 * (12 + 15 + 20)) < 1e-6);
    CHECK(ms::sizes(box, at::Domain::Edge, v, why) && v.size() == 12);
    // The node: the summer sun at noon, 30 N: an up face faces it at sin(altitude) (about 83.4 degrees).
    Run r(R"({"nodes": [{"name": "p", "kind": "mesh.plane"},
        {"name": "f", "kind": "measure.facing", "set": {"Domain": "face", "Towards": "sun", "Month": 6, "Day": 21, "Hour": 12, "Latitude": 30, "Longitude": 120, "Time Zone": 8}},
        {"name": "s", "kind": "measure.size", "set": {"Domain": "face"}}],
        "links": ["p.Mesh -> f.Geometry", "f.Geometry -> s.Geometry"]})");
    CHECK(r.ok && r.error("f").empty() && r.error("s").empty());
    if (!r.error("f").empty()) std::printf("    %s\n", r.error("f").c_str());
    const at::Column* fc = column(r.out("s", "Geometry"), "facing");
    const at::Column* fa = column(r.out("s", "Geometry"), "facing_angle");
    const at::Column* ar = column(r.out("s", "Geometry"), "area");
    CHECK(fc && fc->num[0] > 0.98 && fc->num[0] < 1.0);
    CHECK(fa && std::fabs(fa->num[0] - std::acos(fc->num[0]) * 180 / ON_PI) < 1e-9);
    CHECK(ar && std::fabs(ar->num[0] - 1) < 1e-9);
    CHECK(!r.out("s", "Total").empty() && std::fabs(*r.out("s", "Total").front().asNumber() - 100) < 1e-9);
    // Midnight: the sun is down.
    Run night(R"({"nodes": [{"name": "p", "kind": "mesh.plane"}, {"name": "f", "kind": "measure.facing", "set": {"Hour": 0}}], "links": ["p.Mesh -> f.Geometry"]})");
    CHECK(night.error("f").find("below the horizon") != std::string::npos);
}

// Every field the same on one core as on all, bit for bit.
TEST(measure_44c_parallel_same)
{
    const GeomPtr m = sphereMesh(5, 300, 200);  // about 60 000 points
    const GeomPtr other = sphereMesh(3, 64, 32, ON_3dPoint(4, 1, 0));
    ms::Common one, all;
    one.threads = 1, all.threads = 8;
    std::string why;
    std::vector<double> a, b;
    CHECK(ms::distanceTo(m, at::Domain::Point, {other}, true, a, nullptr, why, one));
    CHECK(ms::distanceTo(m, at::Domain::Point, {other}, true, b, nullptr, why, all));
    CHECK(a.size() > 50000 && std::memcmp(a.data(), b.data(), a.size() * sizeof(double)) == 0);
    CHECK(ms::thickness(m, at::Domain::Face, 0, a, why, one) && ms::thickness(m, at::Domain::Face, 0, b, why, all));
    CHECK(a == b);
    ms::Curvature c1, c2;
    CHECK(ms::curvature(m, at::Domain::Face, c1, why, one) && ms::curvature(m, at::Domain::Face, c2, why, all));
    CHECK(c1.mean == c2.mean && c1.gauss == c2.gauss);
    std::vector<long long> n1, n2;
    const std::vector<ON_3dPoint> vps = {ON_3dPoint(20, 0, 0), ON_3dPoint(0, 20, 3), ON_3dPoint(-20, -5, 8)};
    CHECK(ms::visibility(m, at::Domain::Point, vps, {other}, true, true, 0, n1, a, why, one));
    CHECK(ms::visibility(m, at::Domain::Point, vps, {other}, true, true, 0, n2, b, why, all));
    CHECK(n1 == n2 && a == b);
    // a sphere's thickness through its centre: the diameter, about 10
    CHECK(ms::thickness(m, at::Domain::Point, 0, a, why, all) && std::fabs(a[a.size() / 2] - 10) < 0.01);
}

// Element Code reads a second geometry: @@name of the nearest element, @@name[j], @@P[j], nearest2, near2, counts.
TEST(measure_44c_element_code_second_input)
{
    // Points along x; the second geometry: two points carrying "h" (1 and 5) and a group "park".
    const GeomPtr row = cloud({ON_3dPoint(0, 0, 0), ON_3dPoint(1, 0, 0), ON_3dPoint(4, 0, 0), ON_3dPoint(9, 0, 0)});
    GeomPtr two = cloud({ON_3dPoint(0, 1, 0), ON_3dPoint(10, 1, 0)});
    {
        auto h = at::makeColumn("h", at::Domain::Point, at::AType::Number, 2);
        h->num = {1, 5};
        auto park = at::makeColumn("park", at::Domain::Point, at::AType::Flag, 2);
        park->flag = {0, 1};
        auto attrs = std::make_shared<at::Attributes>();
        attrs->columns = {h, park};
        two = at::withAttributes(two, attrs);
    }
    code::Options o;
    o.other = two;
    const code::Result r = code::run(row, at::Domain::Point,
                                     "@h = @@h\n@k:integer = nearest2()\n@d = distance(P, @@P[nearest2()])\n@second = @@h[1]\n@inpark:group = @@park\n"
                                     "c = 0\nfor j in near2(3) { c += 1 }\n@c = c\n@n = npoints2()",
                                     o);
    CHECK(r.ok);
    if (!r.ok) std::printf("    %s\n", r.error.c_str());
    const at::Column* h = column(r.geometry, "h");
    const at::Column* k = column(r.geometry, "k");
    const at::Column* d = column(r.geometry, "d");
    const at::Column* c = column(r.geometry, "c");
    const at::Column* ip = column(r.geometry, "inpark");
    CHECK(h && h->num == std::vector<double>({1, 1, 1, 5}));
    CHECK(k && k->ints == std::vector<long long>({0, 0, 0, 1}));
    CHECK(d && std::fabs(d->num[0] - 1) < 1e-12 && std::fabs(d->num[3] - std::sqrt(2.0)) < 1e-12);
    CHECK(c && c->num == std::vector<double>({1, 1, 0, 1}));
    CHECK(ip && ip->flag == std::vector<unsigned char>({0, 0, 0, 1}));
    CHECK(column(r.geometry, "second") && column(r.geometry, "second")->num[2] == 5);
    CHECK(column(r.geometry, "n") && column(r.geometry, "n")->num[0] == 2);
    // A face attribute of a mesh read by the nearest face; a parallel run the same.
    const GeomPtr grid = gridMesh(100, 10);  // 10 201 points, 10 000 faces
    GeomPtr faces = gridMesh(2, 10, 0);       // four faces: 0 1 / 2 3
    {
        auto q = at::makeColumn("q", at::Domain::Face, at::AType::Number, 4);
        q->num = {10, 20, 30, 40};
        auto attrs = std::make_shared<at::Attributes>();
        attrs->columns = {q};
        faces = at::withAttributes(faces, attrs);
    }
    code::Options o1, o8;
    o1.other = o8.other = faces;
    o1.threads = 1, o8.threads = 8;
    const code::Result a = code::run(grid, at::Domain::Point, "@q = @@q + rand(1)", o1), b = code::run(grid, at::Domain::Point, "@q = @@q + rand(1)", o8);
    CHECK(a.ok && b.ok);
    const at::Column* qa = column(a.geometry, "q");
    const at::Column* qb = column(b.geometry, "q");
    CHECK(qa && qb && qa->num == qb->num);
    CHECK(qa && std::floor(qa->num[0]) == 10 && std::floor(qa->num.back()) == 40);
    // Errors: nothing connected; writing the second; an attribute it has not.
    code::Options none;
    CHECK(code::run(row, at::Domain::Point, "@h = @@h", none).error.find("nothing is connected") != std::string::npos);
    CHECK(code::run(row, at::Domain::Point, "@@h = 1", o).error.find("does not change") != std::string::npos);
    const std::string e = code::run(row, at::Domain::Point, "@x = @@height", o).error;
    CHECK(e.find("no attribute @@height") != std::string::npos && e.find("@@h (point)") != std::string::npos);
    CHECK(code::check(row, at::Domain::Point, "@x = @@h", two).empty());
    CHECK(!code::check(row, at::Domain::Point, "@x = @@h").empty());
}

// The nodes in a graph: thickness of a box, distance of a mesh plane to points, Element Code with Other wired.
TEST(measure_44c_nodes_in_graph)
{
    Run r(R"({"nodes": [{"name": "box", "kind": "sf.box_2pt", "set": {"A": "0,0,0", "B": "10,10,3"}},
        {"name": "t", "kind": "measure.thickness", "set": {"Domain": "face"}},
        {"name": "p", "kind": "mesh.plane", "set": {"Width Count": 4, "Height Count": 4}},
        {"name": "dist", "kind": "measure.distance", "set": {"Domain": "face"}},
        {"name": "cv", "kind": "measure.curvature"},
        {"name": "code", "kind": "attr.code", "set": {"Domain": "face", "Code": "@t = @@thickness\n@deep:group = @t > 5"}}],
        "links": ["box.Box -> t.Geometry", "p.Mesh -> dist.Geometry", "box.Box -> dist.Target", "box.Box -> cv.Geometry",
                  "dist.Geometry -> code.Geometry", "t.Geometry -> code.Other"]})");
    CHECK(r.ok);
    if (!r.ok) std::printf("    %s\n", r.why.c_str());
    for (const char* n : {"t", "dist", "cv", "code"}) {
        CHECK(r.error(n).empty());
        if (!r.error(n).empty()) std::printf("    %s: %s\n", n, r.error(n).c_str());
    }
    const at::Column* th = column(r.out("t", "Geometry"), "thickness");
    CHECK(th && th->domain == at::Domain::Face && th->num.size() == 6);
    if (th) {
        int three = 0, ten = 0;
        for (double x : th->num) three += std::fabs(x - 3) < 1e-6, ten += std::fabs(x - 10) < 1e-6;
        CHECK(three == 2 && ten == 4);
    }
    CHECK(r.out("t", "Values").size() == 6);
    const at::Column* di = column(r.out("dist", "Geometry"), "distance");
    CHECK(di && di->num.size() == 16);
    CHECK(column(r.out("dist", "Geometry"), "distance_point") != nullptr);
    CHECK(column(r.out("cv", "Geometry"), "mean_curvature") && column(r.out("cv", "Geometry"), "gaussian_curvature"));
    const at::Column* tc = column(r.out("code", "Geometry"), "t");
    const at::Column* deep = column(r.out("code", "Geometry"), "deep");
    CHECK(tc && tc->num.size() == 16 && deep && deep->flag.size() == 16);
    CHECK(column(r.out("code", "Geometry"), "distance") != nullptr);  // the first geometry's own attributes kept
    // Without a target: a clear error.
    Run bad(R"({"nodes": [{"name": "p", "kind": "mesh.plane"}, {"name": "dist", "kind": "measure.distance"}], "links": ["p.Mesh -> dist.Geometry"]})");
    CHECK(!bad.error("dist").empty());
}

// Timings on about 100 000 points (printed; generous limits so a loaded machine passes).
TEST(measure_44c_timing_100k)
{
    const GeomPtr m = sphereMesh(10, 400, 250);  // 99 602 points
    const GeomPtr target = sphereMesh(4, 128, 64, ON_3dPoint(12, 0, 0));
    const size_t n = at::elementCount(*m, at::Domain::Point);
    CHECK(n > 99000);
    std::string why;
    std::vector<double> v;
    std::vector<long long> cnt;
    auto t0 = std::chrono::steady_clock::now();
    CHECK(ms::distanceTo(m, at::Domain::Point, {target}, true, v, nullptr, why));
    const double tDist = secondsSince(t0);
    t0 = std::chrono::steady_clock::now();
    CHECK(ms::geodesicFrom(m, at::Domain::Point, {ON_3dPoint(10, 0, 0)}, nullptr, v, why));
    const double tGeo = secondsSince(t0);
    t0 = std::chrono::steady_clock::now();
    CHECK(ms::thickness(m, at::Domain::Point, 0, v, why));
    const double tThick = secondsSince(t0);
    t0 = std::chrono::steady_clock::now();
    ms::Curvature c;
    CHECK(ms::curvature(m, at::Domain::Point, c, why));
    const double tCurv = secondsSince(t0);
    std::vector<ON_3dPoint> vps;
    for (int k = 0; k < 8; ++k) vps.push_back(ON_3dPoint(40 * std::cos(k * 0.785), 40 * std::sin(k * 0.785), 5));
    t0 = std::chrono::steady_clock::now();
    CHECK(ms::visibility(m, at::Domain::Point, vps, {target}, true, true, 0, cnt, v, why));
    const double tVis = secondsSince(t0);
    t0 = std::chrono::steady_clock::now();
    CHECK(ms::facing(m, at::Domain::Point, ON_3dVector(0, 0, 1), {}, false, v, why));
    const double tFace = secondsSince(t0);
    std::printf("    %zu points: distance %.3f s, geodesic %.3f s, thickness %.3f s, curvature %.3f s, visibility (8 viewpoints) %.3f s, facing %.3f s\n", n,
                tDist, tGeo, tThick, tCurv, tVis, tFace);
    CHECK(tDist < testing::loadScaled(10) && tGeo < testing::loadScaled(20) && tThick < testing::loadScaled(10) && tCurv < testing::loadScaled(20) && tVis < testing::loadScaled(20));
    // the same on one core (how much the cores give)
    ms::Common one;
    one.threads = 1;
    t0 = std::chrono::steady_clock::now();
    CHECK(ms::distanceTo(m, at::Domain::Point, {target}, true, v, nullptr, why, one));
    const double tDist1 = secondsSince(t0);
    t0 = std::chrono::steady_clock::now();
    CHECK(ms::visibility(m, at::Domain::Point, vps, {target}, true, true, 0, cnt, v, why, one));
    const double tVis1 = secondsSince(t0);
    std::printf("    one core: distance %.3f s, visibility %.3f s\n", tDist1, tVis1);
    t0 = std::chrono::steady_clock::now();
    ms::TriMesh tm = ms::trianglesOf(m);
    const double tTri = secondsSince(t0);
    t0 = std::chrono::steady_clock::now();
    const ms::RayTree tree(std::move(tm));
    std::printf("    of which the triangles (welded) %.3f s, the tree %.3f s\n", tTri, secondsSince(t0));
}
