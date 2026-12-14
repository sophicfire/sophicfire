// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// OffsetMesh (docs/commands/offset_mesh.md, section 5).
#include <cmath>
#include <string>

#include "core/CommandRunner.h"
#include "core/MeshEditing.h"
#include "core/MeshOffset.h"
#include "core/MeshPrimitives.h"
#include "core/commands/OffsetMeshCommand.h"
#include "testing.h"

namespace {

ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }

const ON_Mesh* meshAt(const dn::Document& doc, dn::ObjectId id)
{
    const dn::Object* o = doc.find(id);
    return o ? ON_Mesh::Cast(o->geometry.get()) : nullptr;
}

ON_Mesh plane10() { return *dn::meshPlane({P(0, 0), P(10, 0), P(10, 10), P(0, 10)}, 10, 10); }

ON_Mesh box10()
{
    return *dn::meshBox({P(0, 0), P(10, 0), P(10, 10), P(0, 10), P(0, 0, 10), P(10, 0, 10), P(10, 10, 10), P(0, 10, 10)}, 10, 10, 10);
}

ON_Mesh sphere(double r) { return *dn::meshEllipsoid(ON_xy_plane, r, r, r, 24, 32); }

// The smallest and largest distance of the mesh's vertices from the origin.
std::pair<double, double> radii(const ON_Mesh& m)
{
    double lo = ON_DBL_MAX, hi = 0;
    for (int v = 0; v < m.m_V.Count(); ++v) {
        const double d = m.Vertex(v).DistanceTo(ON_3dPoint::Origin);
        lo = std::min(lo, d), hi = std::max(hi, d);
    }
    return {lo, hi};
}

// Every face of `a` lies `d` from the plane of the same face of `b`, measured along b's face normal (within `tol`).
bool facesParallelAt(const ON_Mesh& a, const ON_Mesh& b, double d, double tol)
{
    for (int f = 0; f < b.m_F.Count(); ++f) {
        const ON_3dVector n = dn::faceNormal(b, f);
        const ON_3dVector na = dn::faceNormal(a, f);
        if (n * na < 0.9999) return false;
        const ON_3dPoint base = b.Vertex(b.m_F[f].vi[0]);
        for (int k = 0; k < 4; ++k)
            if (std::abs((a.Vertex(a.m_F[f].vi[k]) - base) * n - d) > tol) return false;
    }
    return true;
}

}  // namespace

TEST(offset_mesh_1_plane_up)
{
    dn::OffsetMeshCommand::remembered() = {};
    const ON_Mesh m = plane10();
    const dn::MeshOffsetResult r = dn::offsetMesh(m, 2, false, false);
    CHECK(r.meshes.size() == 1 && r.flipped == 0);
    const ON_Mesh& o = r.meshes[0];
    CHECK(o.IsValid() && o.m_F.Count() == 100 && o.m_V.Count() == m.m_V.Count());
    bool up = true;
    for (int v = 0; v < o.m_V.Count(); ++v) up = up && std::abs(o.Vertex(v).z - 2) < 1e-9 && o.Vertex(v).x == m.Vertex(v).x;
    CHECK(up);

    // The command: a new mesh beside the original.
    dn::Document doc;
    dn::CommandRunner run(doc);
    std::string said;
    run.onMessage([&](const std::string& s) { said += s + "\n"; });
    const auto id = doc.add(m);
    run.typed("OffsetMesh");
    CHECK(run.prompt().selectObjects);
    doc.setSelection({id});
    run.input(dn::Input::enter());
    CHECK(run.promptLine().find("Offset distance <1>") != std::string::npos);
    CHECK(run.promptLine().find("Solid=No") != std::string::npos && run.promptLine().find("BothSides=No") != std::string::npos);
    CHECK(!run.preview(P(0, 0)).arrows.empty() && run.preview(P(0, 0)).arrows[0].dir.z > 0.99);
    run.typed("2");
    CHECK(!run.active() && said.find("1 offset mesh made.") != std::string::npos && doc.objects().size() == 2);
    const ON_Mesh* made = doc.selected().size() == 1 ? meshAt(doc, doc.selected()[0]) : nullptr;
    CHECK(made && made->m_F.Count() == 100 && std::abs(made->BoundingBox().m_min.z - 2) < 1e-9);
    CHECK(meshAt(doc, id)->BoundingBox().m_max.z == 0);  // the original is kept
}

TEST(offset_mesh_2_plane_solid)
{
    dn::OffsetMeshCommand::remembered() = {};
    const dn::MeshOffsetResult r = dn::offsetMesh(plane10(), 2, true, false);
    CHECK(r.meshes.size() == 1);
    const ON_Mesh& s = r.meshes[0];
    CHECK(s.IsValid() && s.IsClosed() && s.m_F.Count() == 240);  // 100 + 100 + 40 walls
    CHECK(std::abs(dn::meshSignedVolume(s) - 200) < 1e-6);  // 10 x 10 x 2, faces outward
    // The walls are sharp against the top and bottom: no vertex normal leans between them.
    bool crisp = true;
    for (int v = 0; v < s.m_V.Count(); ++v) {
        const ON_3dVector n = s.m_N[v];
        crisp = crisp && (std::abs(n.z) > 0.999 || std::abs(n.z) < 1e-6);
    }
    CHECK(crisp);
    // Against the normals: the solid hangs below.
    const ON_Mesh down = dn::offsetMesh(plane10(), -2, true, false).meshes[0];
    CHECK(down.IsClosed() && std::abs(dn::meshSignedVolume(down) - 200) < 1e-6 && std::abs(down.BoundingBox().m_min.z + 2) < 1e-9);

    // The command replaces the original with the solid.
    dn::Document doc;
    dn::CommandRunner run(doc);
    const auto id = doc.add(plane10());
    doc.setSelection({id});
    run.typed("OffsetMesh");
    run.typed("Solid");
    CHECK(run.promptLine().find("Solid=Yes") != std::string::npos);
    run.typed("2");
    CHECK(doc.objects().size() == 1 && meshAt(doc, id) && meshAt(doc, id)->IsClosed());
    CHECK(std::abs(dn::meshSignedVolume(*meshAt(doc, id)) - 200) < 1e-6);
    run.typed("Undo");
    CHECK(meshAt(doc, id)->m_F.Count() == 100 && !meshAt(doc, id)->IsClosed());
}

TEST(offset_mesh_3_box_even_walls)
{
    const ON_Mesh box = box10();
    const dn::MeshOffsetResult r = dn::offsetMesh(box, 1, false, false);
    const ON_Mesh& o = r.meshes[0];
    CHECK(o.IsValid() && o.IsClosed() && r.flipped == 0);
    // Each face parallel to its original, 1 out (within 1%).
    CHECK(facesParallelAt(o, box, 1, 0.01));
    const ON_BoundingBox bb = o.BoundingBox();
    CHECK(bb.m_min.DistanceTo(P(-1, -1, -1)) < 1e-9 && bb.m_max.DistanceTo(P(11, 11, 11)) < 1e-9);
    // The corners moved by the corrected distance: sqrt(3).
    const dn::MeshOffsetDirections d = dn::meshOffsetDirections(box);
    double most = 0;
    for (double s : d.scale) most = std::max(most, s);
    CHECK(std::abs(most - std::sqrt(3.0)) < 1e-9);
    // Inward 0.5: a closed solid with a wall of 0.5 everywhere (outer box and inner box), nothing turned.
    int turned = -1;
    const ON_Mesh inner = dn::offsetMeshLayer(box, -0.5, &turned);
    CHECK(turned == 0 && facesParallelAt(inner, box, -0.5, 0.005));
    const ON_Mesh shell = dn::offsetMesh(box, -0.5, true, false).meshes[0];
    CHECK(shell.IsValid() && shell.IsClosed() && std::abs(dn::meshSignedVolume(shell) - (1000 - 729)) < 1e-6);
    // Inward 1.5 on faces 1 wide: the faces next to the box's edges fold over: warned.
    CHECK(dn::offsetMesh(box, -1.5, false, false).flipped > 0);
}

TEST(offset_mesh_4_sphere_inward)
{
    const ON_Mesh s = sphere(10);
    int flipped = -1;
    const ON_Mesh in = dn::offsetMeshLayer(s, -2, &flipped);
    const auto [lo, hi] = radii(in);
    CHECK(flipped == 0 && lo > 7.9 && hi < 8.05);  // about 8 (corners a little further, so the faces sit at 8)
    // The faces' planes are 2 inside the original's.
    CHECK(facesParallelAt(in, s, -2, 0.02));
}

TEST(offset_mesh_5_warns_when_turning_inside_out)
{
    dn::OffsetMeshCommand::remembered() = {};
    const ON_Mesh s = sphere(5);
    const dn::MeshOffsetResult r = dn::offsetMesh(s, -6, false, false);
    CHECK(r.flipped == s.m_F.Count());
    CHECK(dn::offsetMesh(s, -4, false, false).flipped == 0);

    dn::Document doc;
    dn::CommandRunner run(doc);
    std::string said;
    run.onMessage([&](const std::string& t) { said += t + "\n"; });
    const auto id = doc.add(s);
    doc.setSelection({id});
    run.typed("OffsetMesh");
    run.typed("FlipDirection");
    run.typed("6");
    CHECK(said.find("Warning: " + std::to_string(s.m_F.Count()) + " faces turned inside out") != std::string::npos);
}

TEST(offset_mesh_6_both_sides_and_flip)
{
    dn::OffsetMeshCommand::remembered() = {};
    const ON_Mesh m = plane10();
    const dn::MeshOffsetResult both = dn::offsetMesh(m, 2, false, true);
    CHECK(both.meshes.size() == 2);
    CHECK(std::abs(both.meshes[0].BoundingBox().m_min.z - 1) < 1e-9 && std::abs(both.meshes[1].BoundingBox().m_max.z + 1) < 1e-9);
    const ON_Mesh slab = dn::offsetMesh(m, 2, true, true).meshes[0];
    CHECK(slab.IsClosed() && std::abs(dn::meshSignedVolume(slab) - 200) < 1e-6);
    CHECK(std::abs(slab.BoundingBox().m_min.z + 1) < 1e-9 && std::abs(slab.BoundingBox().m_max.z - 1) < 1e-9);

    dn::Document doc;
    dn::CommandRunner run(doc);
    const auto id = doc.add(m);
    doc.setSelection({id});
    run.typed("OffsetMesh");
    run.typed("FlipDirection");
    CHECK(run.preview(P(0, 0)).arrows[0].dir.z < -0.99);
    run.typed("2");
    const ON_Mesh* down = doc.selected().size() == 1 ? meshAt(doc, doc.selected()[0]) : nullptr;
    CHECK(down && std::abs(down->BoundingBox().m_max.z + 2) < 1e-9);
    doc.setSelection({id});
    run.typed("OffsetMesh");
    run.typed("BothSides");
    CHECK(run.preview(P(0, 0)).arrows.size() % 2 == 0 && run.preview(P(0, 0)).arrows.size() >= 2);
    run.input(dn::Input::enter());
    CHECK(doc.selected().size() == 2 && doc.objects().size() == 4);
}

TEST(offset_mesh_7_escape_and_remembered)
{
    dn::OffsetMeshCommand::remembered() = {};
    dn::Document doc;
    dn::CommandRunner run(doc);
    const auto id = doc.add(plane10());
    doc.setSelection({id});
    run.typed("OffsetMesh");
    run.typed("Solid");
    run.typed("BothSides");
    run.input(dn::Input::escape());
    CHECK(doc.objects().size() == 1);
    doc.setSelection({id});
    run.typed("OffsetMesh");
    CHECK(run.promptLine().find("Solid=No") != std::string::npos && run.promptLine().find("<1>") != std::string::npos);
    run.typed("Solid");
    run.typed("3");
    CHECK(doc.objects().size() == 1 && meshAt(doc, id)->IsClosed());
    run.typed("Undo");
    CHECK(!meshAt(doc, id)->IsClosed());
    doc.setSelection({id});
    run.typed("OffsetMesh");
    CHECK(run.promptLine().find("Offset distance <3>") != std::string::npos && run.promptLine().find("Solid=Yes") != std::string::npos);
    CHECK(run.promptLine().find("BothSides=No") != std::string::npos);
    run.input(dn::Input::escape());
    dn::OffsetMeshCommand::remembered() = {};
}
