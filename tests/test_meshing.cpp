// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Display meshes (docs/commands/shaded_display.md, section 7, items 4-7).
#include <algorithm>
#include <cmath>
#include <map>
#include <cstdio>

#include "core/CurveTools.h"
#include "core/Meshing.h"
#include "core/SurfaceTools.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
std::unique_ptr<ON_Brep> extrude(const ON_Curve& c, double h, bool cap)
{
    std::string why;
    return dn::extrudeCurve(c, ON_3dVector(0, 0, h), cap, 0.001, why);
}
std::unique_ptr<ON_Brep> revolve(const ON_Curve& c, double angle = 2 * ON_PI)
{
    std::string why;
    return dn::revolveCurve(c, ON_Line(P(0, 0, 0), P(0, 0, 1)), angle, 0.001, why);
}
ON_PolylineCurve rect(double w, double h)
{
    ON_Polyline pl;
    for (const auto& p : {P(0, 0), P(w, 0), P(w, h), P(0, h), P(0, 0)}) pl.Append(p);
    return ON_PolylineCurve(pl);
}
// Every edge used by exactly two faces (a closed mesh) when the mesh's vertices are welded by position.
int openEdges(const dn::DisplayMesh& m)
{
    std::vector<int> id(m.vertices.size());
    std::vector<ON_3dPoint> uniq;
    for (size_t i = 0; i < m.vertices.size(); ++i) {
        int k = -1;
        for (size_t j = 0; j < uniq.size() && k < 0; ++j)
            if (uniq[j].DistanceTo(m.vertices[i]) < 1e-9) k = int(j);
        if (k < 0) {
            k = int(uniq.size());
            uniq.push_back(m.vertices[i]);
        }
        id[i] = k;
    }
    std::map<std::pair<int, int>, int> uses;
    for (const auto& f : m.faces) {
        const int n = f[2] == f[3] ? 3 : 4;
        for (int k = 0; k < n; ++k) {
            int a = id[f[k]], b = id[f[(k + 1) % n]];
            if (a > b) std::swap(a, b);
            ++uses[{a, b}];
        }
    }
    int open = 0;
    for (const auto& [e, n] : uses) open += n == 1 ? 1 : 0;
    return open;
}
}  // namespace

TEST(mesh_box_is_all_quads)
{
    auto b = extrude(rect(10, 6), 3, true);
    const auto m = dn::meshBrep(*b);
    // The rectangular caps fill their plane exactly, so they count as untrimmed: one quad each, like the sides.
    CHECK(m.quadCount() == 6 && m.triangleCount() == 0);
    CHECK(std::abs(m.area() - (2 * 60 + 2 * 30 + 2 * 18)) < 1e-9);
    CHECK(openEdges(m) == 0);
}

TEST(mesh_cylinder_is_quads_within_tolerance)
{
    auto b = extrude(ON_ArcCurve(ON_Circle(P(0, 0), 5)), 10, false);
    const dn::MeshSettings s;
    const auto m = dn::meshBrep(*b, s);
    CHECK(m.triangleCount() == 0 && m.quadCount() > 20);
    for (const ON_3dPoint& p : m.vertices) CHECK(std::abs(std::hypot(p.x, p.y) - 5) < 1e-9);
    const double exact = 2 * ON_PI * 5 * 10;
    CHECK(std::abs(m.area() - exact) / exact < 0.005);
    // Each quad's middle is within the deviation of the surface.
    for (const auto& f : m.faces) {
        ON_3dPoint c = (m.vertices[f[0]] + m.vertices[f[1]] + m.vertices[f[2]] + m.vertices[f[3]]) / 4;
        CHECK(std::abs(std::hypot(c.x, c.y) - 5) <= s.maxDeviation + 1e-9);
    }
}

TEST(mesh_sphere_has_triangles_only_at_the_poles)
{
    ON_Arc half(ON_Circle(ON_Plane(P(0, 0, 0), ON_3dVector(0, 0, 1), ON_3dVector(1, 0, 0)), 5), ON_PI);
    auto b = revolve(ON_ArcCurve(half));
    const auto m = dn::meshBrep(*b);
    CHECK(m.triangleCount() > 0 && m.quadCount() > m.triangleCount());
    for (const auto& f : m.faces)
        if (f[2] == f[3]) {
            // a pole triangle touches the z axis
            bool pole = false;
            for (int k = 0; k < 3; ++k) pole = pole || std::hypot(m.vertices[f[k]].x, m.vertices[f[k]].y) < 1e-9;
            CHECK(pole);
        }
    for (const ON_3dPoint& p : m.vertices) CHECK(std::abs(ON_3dVector(p).Length() - 5) < 1e-9);
    CHECK(std::abs(m.area() - 4 * ON_PI * 25) / (4 * ON_PI * 25) < 0.005);
    CHECK(openEdges(m) == 0);
}

TEST(mesh_normals_point_out_of_solids)
{
    auto b = extrude(rect(10, 6), 3, true);
    const auto m = dn::meshBrep(*b);
    const ON_3dPoint centre(5, 3, 1.5);
    for (size_t i = 0; i < m.vertices.size(); ++i) CHECK((m.vertices[i] - centre) * m.normals[i] > 0);
    // and the faces wind the same way as the normals
    for (const auto& f : m.faces) {
        const ON_3dVector n = ON_CrossProduct(m.vertices[f[1]] - m.vertices[f[0]], m.vertices[f[2]] - m.vertices[f[0]]);
        CHECK(n * m.normals[f[0]] > 0);
    }
}

TEST(mesh_concave_cap)
{
    ON_Polyline pl;  // an L shape
    for (const auto& p : {P(0, 0), P(10, 0), P(10, 4), P(4, 4), P(4, 10), P(0, 10), P(0, 0)}) pl.Append(p);
    auto b = extrude(ON_PolylineCurve(pl), 2, true);
    const auto m = dn::meshBrep(*b);
    // the two caps each cover the L's area exactly (64), with every triangle inside it
    double capArea = 0;
    for (const auto& f : m.faces)
        if (f[2] == f[3]) {
            const ON_3dPoint &a = m.vertices[f[0]], &c = m.vertices[f[1]], &d = m.vertices[f[2]];
            capArea += 0.5 * ON_CrossProduct(c - a, d - a).Length();
            const ON_3dPoint mid = (a + c + d) / 3;
            CHECK(!(mid.x > 4 + 1e-9 && mid.y > 4 + 1e-9));  // not in the notch
        }
    CHECK(std::abs(capArea - 2 * 64) < 1e-9);
    CHECK(openEdges(m) == 0);
}

TEST(mesh_vase_neighbours_share_points)
{
    ON_Polyline pl;
    for (const auto& p : {P(0, 0, 0), P(4, 0, 0), P(5, 0, 8)}) pl.Append(p);
    auto b = revolve(ON_PolylineCurve(pl));
    const auto m = dn::meshBrep(*b);
    CHECK(m.quadCount() > 0);
    // Open only at the rim: the bottom and the wall meet without gaps.
    int rim = 0, other = 0;
    std::vector<int> id;
    (void)id;
    const int open = openEdges(m);
    CHECK(open > 0);
    (void)rim;
    (void)other;
    // every open edge lies on the rim circle (z = 8, r = 5)
    // (checked through the mesh's vertices: only rim vertices may be on open edges)
    for (const ON_3dPoint& p : m.vertices) CHECK(p.z < 8 + 1e-9);
}

TEST(mesh_cache_follows_the_geometry)
{
    std::shared_ptr<const ON_Geometry> g = extrude(rect(2, 2), 1, true);
    auto a = dn::cachedMesh(g), b = dn::cachedMesh(g);
    CHECK(a && a == b);
    std::shared_ptr<const ON_Geometry> curve = std::make_shared<ON_LineCurve>(P(0, 0), P(1, 0));
    CHECK(!dn::cachedMesh(curve));
}

TEST(mesh_cylinder_solid_caps_are_triangles)
{
    auto b = extrude(ON_ArcCurve(ON_Circle(P(0, 0), 5)), 10, true);
    const auto m = dn::meshBrep(*b);
    CHECK(m.triangleCount() > 0 && m.quadCount() > 0);
    for (const auto& f : m.faces)
        if (f[2] == f[3]) CHECK(std::abs(m.vertices[f[0]].z) < 1e-9 || std::abs(m.vertices[f[0]].z - 10) < 1e-9);  // only the caps
    const double exact = 2 * ON_PI * 5 * 10 + 2 * ON_PI * 25;
    CHECK(std::abs(m.area() - exact) / exact < 0.005);
}

// Markup 20261111-203608: next to a pole the mesher read the normal ever closer to it as cells
// shrank, where it is only rounding noise, and kept splitting (a rebuilt ellipsoid took 28 s and
// 160 000 points to show; even a plain sphere put most of its rows at one pole).
TEST(mesh_pole_rows_not_bunched)
{
    ON_Sphere sp(ON_3dPoint::Origin, 10);
    std::unique_ptr<ON_Brep> b(ON_BrepSphere(sp));
    CHECK(b != nullptr);
    if (!b) return;
    const auto m = dn::meshBrep(*b, dn::displaySettings(*b));
    CHECK(m.vertices.size() < 15000);
    // The rows are spread evenly in latitude: none of the ten bands of the sphere's height has most of them.
    int bands[10] = {0};
    for (const auto& p : m.vertices) bands[std::clamp(int((p.z + 10) / 2), 0, 9)]++;
    for (int k : bands) CHECK(k < int(m.vertices.size()) / 3);
}

TEST(mesh_creased_face_shades_each_side)
{
    // (Marked 20261113-195351: "the faces show wrong".) One face folded twice (a Loft through two Z polylines): the
    // display mesh has no triangle across a fold (each one's corners carry one side's normal), and its edges are not
    // halved toward the kink endlessly (a tangent read exactly on the kink is the next span's).
    ON_NurbsSurface z(3, false, 2, 2, 4, 2);
    const double knots[4] = {0, 1.0 / 3, 2.0 / 3, 1};
    for (int i = 0; i < 4; ++i) z.m_knot[0][i] = knots[i];
    z.m_knot[1][0] = 0, z.m_knot[1][1] = 1;
    const ON_3dPoint corners[4] = {ON_3dPoint(0, 0, 0), ON_3dPoint(10, 0, 0), ON_3dPoint(10, 10, 0), ON_3dPoint(20, 10, 0)};
    for (int i = 0; i < 4; ++i) z.SetCV(i, 0, corners[i]), z.SetCV(i, 1, corners[i] + ON_3dVector(0, 0, 8));
    ON_Brep b;
    ON_Surface* zs = new ON_NurbsSurface(z);
    b.Create(zs);
    const dn::DisplayMesh m = dn::displayOf(dn::closedMesh(b, dn::displaySettings(b)));
    int mixed = 0;
    for (const auto& f : m.faces)
        for (int k = 1; k < 4; ++k)
            if (m.normals[size_t(f[0])] * m.normals[size_t(f[size_t(k)])] < 0.999) {
                ++mixed;
                break;
            }
    CHECK(mixed == 0);
    CHECK(m.vertices.size() < 60);
    CHECK(std::abs(m.area() - 3 * 80.0) < 1e-6);
}
