// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Opening extrusions, meshes and objects DNURBS cannot show yet (docs/commands/open_other_objects.md, section 5).
#include <cmath>
#include <filesystem>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/File3dm.h"
#include "core/FilletEdge.h"
#include "core/Meshing.h"
#include "core/Picking.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
bool near(double a, double b, double rel) { return std::abs(a - b) <= rel * std::abs(b); }

double volume(const ON_Brep& b)
{
    dn::MeshSettings fine;
    fine.maxDeviation = 1e-4;
    fine.maxAngle = 2;
    fine.maxPerSpan = 1024;
    const dn::DisplayMesh m = dn::meshBrep(b, fine);
    double v = 0;
    auto tri = [&](int i, int j, int k) {
        v += ON_DotProduct(ON_3dVector(m.vertices[size_t(i)]), ON_CrossProduct(ON_3dVector(m.vertices[size_t(j)]), ON_3dVector(m.vertices[size_t(k)]))) / 6;
    };
    for (const auto& q : m.faces) {
        tri(q[0], q[1], q[2]);
        if (q[2] != q[3]) tri(q[0], q[2], q[3]);
    }
    return v;
}

// A unit-free cube mesh from (x0, y0, 0), size s: 8 vertices, 6 quads, outward.
ON_Mesh cubeMesh(double x0, double y0, double s)
{
    ON_Mesh m;
    for (int i = 0; i < 8; ++i) m.SetVertex(i, ON_3dPoint(x0 + s * (i & 1), y0 + s * ((i >> 1) & 1), s * ((i >> 2) & 1)));
    const int f[6][4] = {{0, 2, 3, 1}, {4, 5, 7, 6}, {0, 1, 5, 4}, {2, 6, 7, 3}, {0, 4, 6, 2}, {1, 3, 7, 5}};
    for (int i = 0; i < 6; ++i) m.SetQuad(i, f[i][0], f[i][1], f[i][2], f[i][3]);
    m.ComputeVertexNormals();
    return m;
}

// A flat grid mesh of n x n quads over [x0, x0 + 10] x [0, 10].
ON_Mesh gridMesh(double x0, int n)
{
    ON_Mesh m;
    for (int j = 0; j <= n; ++j)
        for (int i = 0; i <= n; ++i) m.SetVertex(j * (n + 1) + i, ON_3dPoint(x0 + 10.0 * i / n, 10.0 * j / n, 0));
    int k = 0;
    for (int j = 0; j < n; ++j)
        for (int i = 0; i < n; ++i) {
            const int a = j * (n + 1) + i;
            m.SetQuad(k++, a, a + 1, a + n + 2, a + n + 1);
        }
    m.ComputeVertexNormals();
    return m;
}

// A file as Rhino might write it: a capped box and cylinder as extrusions, an uncapped extrusion, a
// cube mesh, a text dot and a point cloud.
std::string writeMixedFile()
{
    dn::Document d;
    ON_3dPointArray sq;
    for (const auto& p : {P(0, 0), P(10, 0), P(10, 10), P(0, 10), P(0, 0)}) sq.Append(p);
    const ON_PolylineCurve profile(sq);
    std::unique_ptr<ON_Extrusion> box(ON_Extrusion::CreateFrom3dCurve(profile, nullptr, 10, true));
    d.add(*box);
    std::unique_ptr<ON_Extrusion> cyl(ON_Extrusion::Cylinder(ON_Cylinder(ON_Circle(ON_Plane(P(30, 5), ON_3dVector::ZAxis), 5), 10), true, true));
    d.add(*cyl);
    ON_3dPointArray open;
    for (const auto& p : {P(50, 0), P(60, 0), P(60, 10)}) open.Append(p);
    std::unique_ptr<ON_Extrusion> wall(ON_Extrusion::CreateFrom3dCurve(ON_PolylineCurve(open), nullptr, 5, false));
    d.add(*wall);
    d.add(cubeMesh(70, 0, 10));
    d.add(ON_TextDot(P(0, 20), L"note", nullptr));
    ON_PointCloud pc;
    for (int i = 0; i < 10; ++i) pc.AppendPoint(P(i, 30));
    d.add(pc);
    const std::string path = (std::filesystem::temp_directory_path() / "dnurbs_test_mixed.3dm").string();
    dn::write3dm(d, path);
    return path;
}

int count(const dn::Document& d, bool (*kind)(const ON_Geometry*))
{
    int n = 0;
    for (const auto& o : d.objects()) n += kind(o.geometry.get());
    return n;
}
}  // namespace

TEST(openother_1_2_extrusions_become_polysurfaces)
{
    const std::string path = writeMixedFile();
    dn::Document d;
    CHECK(dn::read3dm(d, path));
    CHECK(d.objects().size() == 6);
    CHECK(count(d, [](const ON_Geometry* g) { return ON_Extrusion::Cast(g) != nullptr; }) == 0);
    const ON_Brep* box = ON_Brep::Cast(d.objects()[0].geometry.get());
    const ON_Brep* cyl = ON_Brep::Cast(d.objects()[1].geometry.get());
    const ON_Brep* wall = ON_Brep::Cast(d.objects()[2].geometry.get());
    CHECK(box && box->IsValid() && box->IsSolid() && near(std::abs(volume(*box)), 1000, 1e-6));
    CHECK(cyl && cyl->IsValid() && cyl->IsSolid() && near(std::abs(volume(*cyl)), 250 * ON_PI, 1e-4));
    CHECK(wall && wall->IsValid() && !wall->IsSolid() && wall->m_F.Count() == 2);
    // A polysurface like any other: FilletEdge works on the box.
    int edge = -1;
    for (int i = 0; box && i < box->m_E.Count(); ++i)
        if (box->m_E[i].PointAt(box->m_E[i].Domain().Mid()).DistanceTo(P(10, 10, 5)) < 1e-9) edge = i;
    CHECK(edge >= 0);
    if (edge >= 0) {
        const dn::FilletResult r = dn::filletEdges(*box, {edge}, 1, 0.001);
        CHECK(r.brep && r.brep->IsSolid());
    }
    std::filesystem::remove(path);
}

TEST(openother_3_mesh_shown_picked_moved_saved)
{
    const std::string path = writeMixedFile();
    dn::Document d;
    CHECK(dn::read3dm(d, path));
    const dn::Object* mo = nullptr;
    for (const auto& o : d.objects())
        if (ON_Mesh::Cast(o.geometry.get())) mo = &o;
    CHECK(mo != nullptr);
    if (!mo) return;
    const dn::ObjectId id = mo->id;
    CHECK(dn::canShow(*mo->geometry) && d.isSelectable(*mo));
    // Shown: shaded from its own faces, every edge in wireframe, only open edges (none) in shaded. Its 8 corners are
    // welded, but each face meets the others at 90°: drawn, every face has its own 4 corners (flat, not smeared).
    const auto disp = dn::cachedMesh(mo->geometry);
    CHECK(disp && disp->faces.size() == 6 && disp->vertices.size() == 24);
    size_t edges = 0;
    for (const auto& w : *dn::cachedWire(mo->geometry)) edges += w.pts.size() - 1;
    CHECK(edges == 12);
    CHECK(dn::cachedOutline(mo->geometry)->empty());
    // Picked: a click on its top face (top view, 10 pixels a unit), on an edge, and a window round it.
    const dn::Projector top = [](const ON_3dPoint& p) { return ON_2dPoint(10 * p.x, -10 * p.y); };
    auto up = [](const ON_3dPoint& p) { return -p.z; };
    CHECK(dn::pickFace(d, top, up, ON_2dPoint(750, -50)) == id);
    CHECK(dn::pickNearest(d, top, ON_2dPoint(700, -50), 6) == id);
    const auto inBox = dn::pickInRect(d, top, ON_2dPoint(690, -110), ON_2dPoint(810, 10), false);
    CHECK(inBox.size() == 1 && inBox[0] == id);
    // Moved, then saved and opened again: still a mesh, same counts.
    dn::CommandRunner run{d};
    d.setSelection({id});
    for (const char* t : {"Move", "0,0,0", "0,20,0"}) run.typed(t);
    ON_BoundingBox bb = d.find(id)->geometry->BoundingBox();
    CHECK(std::abs(bb.m_min.y - 20) < 1e-9 && ON_Mesh::Cast(d.find(id)->geometry.get()));
    for (const char* t : {"Undo"}) run.typed(t);
    bb = d.find(id)->geometry->BoundingBox();
    CHECK(std::abs(bb.m_min.y) < 1e-9);
    const std::string again = (std::filesystem::temp_directory_path() / "dnurbs_test_mixed_again.3dm").string();
    CHECK(dn::write3dm(d, again));
    dn::Document back;
    CHECK(dn::read3dm(back, again));
    int meshes = 0;
    for (const auto& o : back.objects())
        if (const auto* m = ON_Mesh::Cast(o.geometry.get())) meshes += m->VertexCount() == 8 && m->FaceCount() == 6;
    CHECK(meshes == 1);
    std::filesystem::remove(path);
    std::filesystem::remove(again);
}

TEST(openother_4_kept_but_not_shown)
{
    const std::string path = writeMixedFile();
    dn::Document d;
    CHECK(dn::read3dm(d, path));
    // Text dots and point clouds are shown now (docs/commands/text_leader_dot.md, point_cloud.md): nothing left out.
    CHECK(dn::notShownSummary(d).empty());
    dn::CommandRunner run{d};
    run.typed("SelAll");
    CHECK(d.selected().size() == 6);  // box, cylinder, wall, mesh, text dot, point cloud
    // Something still not shown (an extrusion object): said, not selected, kept through Delete and saving.
    ON_Extrusion* ex = ON_Extrusion::Cylinder(ON_Cylinder(ON_Circle(P(50, 0), 2), 5), true, true);
    CHECK(ex && d.add(*ex) != 0);
    delete ex;
    const std::string said = dn::notShownSummary(d);
    CHECK(said.find("1 object") != std::string::npos && said.find("point cloud") == std::string::npos);
    run.typed("SelAll");
    CHECK(d.selected().size() == 6);
    run.typed("Delete");
    CHECK(d.objects().size() == 1);  // the extrusion stays
    const std::string again = (std::filesystem::temp_directory_path() / "dnurbs_test_mixed_kept.3dm").string();
    CHECK(dn::write3dm(d, again));
    dn::Document back;
    CHECK(dn::read3dm(back, again));
    CHECK(back.objects().size() == 1);
    // Nothing to say for a file with only things DNURBS shows.
    dn::Document plain;
    plain.add(ON_LineCurve(P(0, 0), P(1, 1)));
    CHECK(dn::notShownSummary(plain).empty());
    std::filesystem::remove(path);
    std::filesystem::remove(again);
}

TEST(openother_5_mesh_delete_undo)
{
    dn::Document d;
    const dn::ObjectId id = d.add(cubeMesh(0, 0, 10));
    dn::CommandRunner run{d};
    d.setSelection({id});
    run.typed("Delete");
    CHECK(d.objects().empty());
    run.typed("Undo");
    CHECK(d.objects().size() == 1 && ON_Mesh::Cast(d.objects()[0].geometry.get()));
}

TEST(openother_6_large_mesh_wire_and_outline)
{
    // 200 x 200 quads: every edge drawn as a few long runs, and the outline as one loop.
    dn::Document d;
    const dn::ObjectId id = d.add(gridMesh(0, 200));
    const auto g = d.find(id)->geometry;
    size_t edges = 0;
    const auto wire = dn::cachedWire(g);
    for (const auto& w : *wire) edges += w.pts.size() - 1;
    CHECK(edges == size_t(2 * 200 * 201));
    CHECK(wire->size() < 2000);
    size_t outline = 0;
    for (const auto& w : *dn::cachedOutline(g)) outline += w.pts.size() - 1;
    CHECK(outline == 800);
}
