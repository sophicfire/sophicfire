// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// The user's checks of the mesh and curve batches (2026-11-13): TriangulateMesh's diagonals, Weld on meshes side by
// side and Join for meshes, a mesh's normals with Dir and Flip, a mesh's vertices as control points and for the Vertex
// snap, and the Parabola toolbar variants.
#include <cmath>
#include <memory>
#include <string>

#include "core/CommandRunner.h"
#include "core/ControlPoints.h"
#include "core/Direction.h"
#include "core/MeshPrimitives.h"
#include "core/Meshing.h"
#include "core/PrimitiveShape.h"
#include "core/Snap.h"
#include "testing.h"

namespace {

ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }

const ON_Mesh* lastMesh(const dn::Document& doc)
{
    for (auto it = doc.objects().rbegin(); it != doc.objects().rend(); ++it)
        if (const auto* m = ON_Mesh::Cast(it->geometry.get())) return m;
    return nullptr;
}

}  // namespace

TEST(mesh_feedback_triangulate_one_way)
{
    // A grid of exact squares: every square cut along the same diagonal.
    dn::Document doc;
    dn::CommandRunner run(doc);
    // Card 75D: the face counts given (MeshPlane remembers them from the last mesh plane made, in any test before).
    for (const char* t : {"MeshPlane", "XFaces=10", "YFaces=10", "0,0,0", "20,10,0"}) run.typed(t);
    const ON_Mesh* m = lastMesh(doc);
    CHECK(m != nullptr);
    if (!m) return;
    doc.setSelection({doc.objects().back().id});
    run.typed("TriangulateMesh");
    m = lastMesh(doc);
    CHECK(m && m->TriangleCount() == 200 && m->QuadCount() == 0);
    if (!m) return;
    // The longest side of each triangle is its cut: all of them one way (up to sign).
    ON_3dVector first(0, 0, 0);
    bool same = true;
    for (int f = 0; f < m->FaceCount(); ++f) {
        const ON_MeshFace& F = m->m_F[f];
        ON_3dVector longest(0, 0, 0);
        for (int k = 0; k < 3; ++k) {
            const ON_3dVector e = m->Vertex(F.vi[(k + 1) % 3]) - m->Vertex(F.vi[k]);
            if (e.Length() > longest.Length()) longest = e;
        }
        longest.Unitize();
        if (first.IsZero()) first = longest;
        same = same && std::abs(std::abs(first * longest) - 1) < 1e-6;
    }
    CHECK(same);
}

TEST(mesh_feedback_join_then_weld)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    std::string said;
    run.onMessage([&](const std::string& s) { said += s + "\n"; });
    for (const char* t : {"MeshPlane", "XFaces=10", "YFaces=10", "0,0,0", "10,10,0", "MeshPlane", "10,0,0", "20,10,0"}) run.typed(t);
    CHECK(doc.objects().size() == 2);
    // Weld on the two side by side: nothing to weld, said why.
    doc.setSelection({doc.objects()[0].id, doc.objects()[1].id});
    run.typed("Weld");
    run.input(dn::Input::enter());
    CHECK(said.find("Join them first") != std::string::npos);
    // Join: one mesh; then Weld at 180 makes the shared side's 11 places one each.
    doc.setSelection({doc.objects()[0].id, doc.objects()[1].id});
    run.typed("Join");
    CHECK(doc.objects().size() == 1 && said.find("2 meshes joined into one") != std::string::npos);
    const int before = lastMesh(doc)->VertexCount();
    doc.setSelection({doc.objects()[0].id});
    run.typed("Weld");
    run.input(dn::Input::typed("180"));
    CHECK(lastMesh(doc)->VertexCount() == before - 11);
}

TEST(mesh_feedback_dir_flip_mesh)
{
    // Dir's arrows on a mesh plane point up, along its faces' normals; Flip turns them down.
    const auto m = dn::meshPlane({P(0, 0), P(10, 0), P(10, 10), P(0, 10)}, 4, 4);
    CHECK(m != nullptr);
    if (!m) return;
    const auto marks = dn::directionMarks(*m);
    CHECK(marks.size() == 16);
    bool up = true;
    for (const auto& mk : marks) up = up && mk.dir.z > 0.999;
    CHECK(up);
    std::string why;
    const auto f = dn::flipped(*m, why);
    CHECK(f != nullptr);
    if (f) {
        bool down = true;
        for (const auto& mk : dn::directionMarks(*f)) down = down && mk.dir.z < -0.999;
        CHECK(down);
    }
}

TEST(mesh_feedback_vertices_as_points)
{
    // A mesh box, as MeshBox makes it (each corner split in three for its sharp edges): one control point per corner;
    // moving it moves every copy.
    dn::PrimitiveShape shape;
    shape.kind = dn::PrimitiveShape::Kind::Box;
    shape.corners = {P(0, 0), P(4, 0), P(4, 4), P(0, 4), P(0, 0, 4), P(4, 0, 4), P(4, 4, 4), P(0, 4, 4)};
    dn::MeshFaceCounts counts;
    counts.x = counts.y = counts.z = 2;
    const auto box = dn::meshForShape(shape, counts);
    CHECK(box != nullptr);
    if (!box) return;
    auto pts = dn::controlPoints(*box);
    CHECK(pts.size() == 26);  // 3 x 3 x 3 places, the middle one inside not on the mesh
    size_t corner = pts.size();
    for (size_t i = 0; i < pts.size(); ++i)
        if (pts[i].DistanceTo(P(4, 4, 4)) < 1e-9) corner = i;
    CHECK(corner < pts.size());
    if (corner < pts.size()) {
        int copies = 0;
        for (int i = 0; i < box->VertexCount(); ++i) copies += ON_3dPoint(box->Vertex(i)).DistanceTo(P(4, 4, 4)) < 1e-9;
        pts[corner] = P(5, 5, 5);
        const auto moved = dn::withControlPoints(*box, pts);
        const auto* mm = ON_Mesh::Cast(moved.get());
        CHECK(mm && mm->IsValid());
        int atOld = 0, atNew = 0;
        for (int i = 0; mm && i < mm->VertexCount(); ++i) {
            atOld += ON_3dPoint(mm->Vertex(i)).DistanceTo(P(4, 4, 4)) < 1e-9;
            atNew += ON_3dPoint(mm->Vertex(i)).DistanceTo(P(5, 5, 5)) < 1e-9;
        }
        CHECK(atOld == 0 && atNew == copies && copies >= 1);
    }
    // No control polygon drawn for a mesh (its face edges are drawn already).
    CHECK(dn::controlPolygons(*box).empty());
    // The Vertex snap: a mesh's corner near the cursor.
    dn::Document doc;
    doc.add(*box);
    const dn::Projector top = [](const ON_3dPoint& p) { return ON_2dPoint(100 + 10 * p.x, 100 - 10 * p.y); };
    dn::SnapSettings settings;
    settings.on = {dn::SnapKind::Vertex};
    const auto r = dn::findSnap(doc, top, ON_2dPoint(100 + 10 * 4 + 3, 100 - 10 * 4 + 2), settings);
    CHECK(r.kind == dn::SnapKind::Vertex && std::abs(r.point.x - 4) < 1e-9 && std::abs(r.point.y - 4) < 1e-9);
    CHECK(dn::snapImplemented(dn::SnapKind::Vertex));
    // PointsOn takes a mesh.
    dn::CommandRunner run(doc);
    doc.setSelection({doc.objects().back().id});
    run.typed("PointsOn");
    CHECK(doc.pointsOn(doc.objects().back().id));
}

TEST(mesh_feedback_parabola_variants)
{
    // The toolbar's two Parabola buttons: from the vertex, then from the focus (not left at the vertex by the last run).
    dn::Document doc;
    dn::CommandRunner run(doc);
    run.start("Parabola", "Vertex");
    CHECK(run.prompt().text.find("Vertex of parabola") != std::string::npos);
    for (const char* t : {"0,0,0", "0,1,0", "4,4,0"}) run.typed(t);
    run.start("Parabola", "Focus");
    CHECK(run.prompt().text.find("Focus of parabola") != std::string::npos);
    run.input(dn::Input::escape());
}

TEST(mesh_feedback_sharp_corners_shaded_from_near_faces)
{
    // 2026-11-14, the user: a mesh sphere with collapsed vertices looked muddy. A steep pyramid's tip has one normal
    // (straight up) far from each side's own direction: drawn, each side's tip corner takes a normal near that side.
    ON_Mesh m(4, 5, true, false);
    m.SetVertex(0, ON_3dPoint(-1, -1, 0));
    m.SetVertex(1, ON_3dPoint(1, -1, 0));
    m.SetVertex(2, ON_3dPoint(1, 1, 0));
    m.SetVertex(3, ON_3dPoint(-1, 1, 0));
    m.SetVertex(4, ON_3dPoint(0, 0, 3));
    m.SetTriangle(0, 0, 1, 4);
    m.SetTriangle(1, 1, 2, 4);
    m.SetTriangle(2, 2, 3, 4);
    m.SetTriangle(3, 3, 0, 4);
    m.ComputeVertexNormals();
    const dn::DisplayMesh d = dn::displayOfMeshObject(m);
    bool near = true;
    for (const auto& f : d.faces) {
        ON_3dVector fn = ON_CrossProduct(d.vertices[size_t(f[1])] - d.vertices[size_t(f[0])], d.vertices[size_t(f[2])] - d.vertices[size_t(f[0])]);
        fn.Unitize();
        for (int k = 0; k < 3; ++k) near = near && d.normals[size_t(f[size_t(k)])] * fn >= std::cos(40.0 * ON_PI / 180.0) - 1e-9;
    }
    CHECK(near);
    CHECK(d.faces.size() == 4 && d.vertices.size() > 5);  // the tip is drawn as copies, one per side
    // A gently curved mesh keeps its own normals: nothing copied.
    const auto plane = dn::meshPlane({P(0, 0), P(10, 0), P(10, 10), P(0, 10)}, 4, 4);
    CHECK(plane && dn::displayOfMeshObject(*plane).vertices.size() == size_t(plane->VertexCount()));
}
