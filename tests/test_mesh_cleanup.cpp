// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// TriangulateMesh, TriangulateNonPlanarQuads, SplitDisjointMesh, CullDegenerateMeshFaces (docs/commands/mesh_cleanup.md,
// section 5).
#include <cmath>
#include <string>

#include "core/CommandRunner.h"
#include "core/Measure.h"
#include "core/MeshCleanup.h"
#include "core/MeshEditing.h"
#include "core/MeshPrimitives.h"
#include "core/MeshWeld.h"
#include "core/commands/MeshCleanupCommands.h"
#include "testing.h"

namespace {

ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }

int triangles(const ON_Mesh& m)
{
    int n = 0;
    for (int f = 0; f < m.m_F.Count(); ++f) n += m.m_F[f].IsTriangle() ? 1 : 0;
    return n;
}

// Four quads side by side, each with its own vertices; quads 0 and 2 have a corner lifted by `lift`, quad 3 by a
// little less than the tolerance.
ON_Mesh fourQuads(double lift)
{
    ON_Mesh m;
    for (int q = 0; q < 4; ++q) {
        const double x = 2.0 * q;
        const double up = (q == 0 || q == 2) ? lift : q == 3 ? 0.0005 : 0.0;
        const int v = m.m_V.Count();
        m.SetVertex(v, ON_3dPoint(x, 0, 0));
        m.SetVertex(v + 1, ON_3dPoint(x + 1, 0, 0));
        m.SetVertex(v + 2, ON_3dPoint(x + 1, 1, up));
        m.SetVertex(v + 3, ON_3dPoint(x, 1, 0));
        m.SetQuad(q, v, v + 1, v + 2, v + 3);
    }
    m.ComputeVertexNormals();
    return m;
}

}  // namespace

TEST(mesh_cleanup_1_triangulate)
{
    auto plane = dn::meshPlane({P(0, 0), P(10, 0), P(10, 7), P(0, 7)}, 10, 10);
    const double area = dn::meshArea(*plane);
    ON_Mesh m(*plane);
    CHECK(dn::triangulateMesh(m, false, 0.001) == 100);
    CHECK(m.m_F.Count() == 200 && triangles(m) == 200 && m.IsValid());
    CHECK(std::abs(dn::meshArea(m) - area) < 1e-9 && m.m_V.Count() == plane->m_V.Count());
    bool up = true;
    for (int f = 0; f < m.m_F.Count(); ++f) up = up && dn::faceNormal(m, f).z > 0.999 && m.m_FN[f].z > 0.999;
    CHECK(up);
    // Along the shorter diagonal: a cell 1 x 0.7 has both the same, a skewed one does not.
    ON_Mesh skew;
    skew.SetVertex(0, P(0, 0)), skew.SetVertex(1, P(4, 0)), skew.SetVertex(2, P(5, 1)), skew.SetVertex(3, P(1, 1));
    skew.SetQuad(0, 0, 1, 2, 3);
    CHECK(dn::triangulateMesh(skew, false, 0.001) == 1);
    // The diagonal 1-3 (length 3.16) is shorter than 0-2 (5.10): both triangles use 1 and 3.
    bool shortDiagonal = true;
    for (int f = 0; f < 2; ++f) {
        int has = 0;
        for (int i = 0; i < 3; ++i) has += (skew.m_F[f].vi[i] == 1 || skew.m_F[f].vi[i] == 3) ? 1 : 0;
        shortDiagonal = shortDiagonal && has == 2;
    }
    CHECK(shortDiagonal);
    // Already triangles: nothing to do.
    CHECK(dn::triangulateMesh(m, false, 0.001) == 0);
}

TEST(mesh_cleanup_2_non_planar_only)
{
    ON_Mesh m = fourQuads(0.5);
    CHECK(dn::quadOffPlane(m, 0) > 0.1 && dn::quadOffPlane(m, 1) == 0 && dn::quadOffPlane(m, 3) < 0.001);
    CHECK(dn::triangulateMesh(m, true, 0.001) == 2);
    CHECK(m.m_F.Count() == 6 && triangles(m) == 4 && m.IsValid());
    // In place: quad 0's two triangles first, then quad 1 still a quad, ... quad 3 (warped less than the tolerance) kept.
    CHECK(m.m_F[0].IsTriangle() && m.m_F[1].IsTriangle() && m.m_F[2].IsQuad() && m.m_F[5].IsQuad());
}

TEST(mesh_cleanup_3_split_disjoint)
{
    ON_Plane a = ON_xy_plane, b = ON_xy_plane;
    b.origin = P(30, 0, 0);
    auto s1 = dn::meshEllipsoid(a, 10, 10, 10, 12, 16);
    auto s2 = dn::meshEllipsoid(b, 5, 5, 5, 8, 10);
    ON_Mesh both(*s1);
    both.Append(*s2);
    CHECK(both.IsValid());
    const auto pieces = dn::splitDisjointMesh(both);
    CHECK(pieces.size() == 2);
    if (pieces.size() == 2) {
        CHECK(pieces[0].IsClosed() && pieces[1].IsClosed() && pieces[0].IsValid() && pieces[1].IsValid());
        CHECK(pieces[0].m_F.Count() == s1->m_F.Count() && pieces[1].m_V.Count() == s2->m_V.Count());
    }
    // Faces only touching at a place (not welded) count as one piece.
    ON_Mesh loose(*s1);
    dn::unweldMesh(loose, 0, true);  // every face its own vertices
    CHECK(dn::splitDisjointMesh(loose).size() == 1);

    // The command: two objects, the original's name and colour on both.
    dn::Document doc;
    dn::CommandRunner run(doc);
    std::string said;
    run.onMessage([&](const std::string& s) { said += s + "\n"; });
    const auto id = doc.add(both);
    doc.setObjectName(id, "Balls");
    doc.setObjectColor(id, ON_Color(200, 30, 30));
    doc.setSelection({id});
    run.typed("SplitDisjointMesh");
    CHECK(said.find("Split into 2 meshes.") != std::string::npos && doc.objects().size() == 2);
    bool kept = true;
    for (const auto& o : doc.objects())
        kept = kept && o.name == "Balls" && o.color == ON_Color(200, 30, 30) && ON_Mesh::Cast(o.geometry.get())->IsClosed();
    CHECK(kept && doc.selected().size() == 2);
    run.typed("Undo");
    CHECK(doc.objects().size() == 1 && ON_Mesh::Cast(doc.find(id)->geometry.get())->m_F.Count() == both.m_F.Count());
    // One piece: said so, nothing changes.
    said.clear();
    const auto one = doc.add(*s1);
    doc.setSelection({one});
    run.typed("SplitDisjointMesh");
    CHECK(said.find("The mesh is one piece: nothing to split.") != std::string::npos && doc.objects().size() == 2);
}

TEST(mesh_cleanup_4_cull_degenerate)
{
    auto plane = dn::meshPlane({P(0, 0), P(4, 0), P(4, 4), P(0, 4)}, 4, 4);
    ON_Mesh m(*plane);
    const int nv = m.m_V.Count(), nf = m.m_F.Count();
    CHECK(nv == 25 && nf == 16);
    // Three faces with no area: corners in a line, a corner twice, a sliver 0.0001 high.
    int v = m.m_V.Count();
    m.SetVertex(v, P(0, 0, 1)), m.SetVertex(v + 1, P(1, 0, 1)), m.SetVertex(v + 2, P(3, 0, 1));
    m.SetTriangle(m.m_F.Count(), v, v + 1, v + 2);
    m.SetTriangle(m.m_F.Count(), 0, 0, 6);
    v = m.m_V.Count();
    m.SetVertex(v, P(0, 2, 1)), m.SetVertex(v + 1, P(10, 2, 1)), m.SetVertex(v + 2, P(5, 2.0001, 1));
    m.SetTriangle(m.m_F.Count(), v, v + 1, v + 2);
    // Two quads with two corners at one place (a vertex of their own there): they still have area.
    v = m.m_V.Count();
    m.SetVertex(v, m.Vertex(1)), m.SetVertex(v + 1, m.Vertex(8));
    m.SetQuad(m.m_F.Count(), 0, 1, 6, v);
    m.SetQuad(m.m_F.Count(), 7, 8, v + 1, 12);
    m.ComputeVertexNormals();
    m.ComputeFaceNormals();
    CHECK(m.m_F.Count() == nf + 5 && m.m_V.Count() == nv + 8);
    const dn::CullResult r = dn::cullDegenerateMeshFaces(m, 0.001);
    CHECK(r.removed == 3 && r.toTriangles == 2 && r.vertices == 8);
    CHECK(m.m_F.Count() == nf + 2 && triangles(m) == 2 && m.m_V.Count() == nv && m.IsValid());
    CHECK(m.m_N.Count() == m.m_V.Count() && m.m_FN.Count() == m.m_F.Count());
    // Nothing left to cull.
    const dn::CullResult again = dn::cullDegenerateMeshFaces(m, 0.001);
    CHECK(!again.removed && !again.toTriangles && !again.vertices);
}

TEST(mesh_cleanup_5_commands_undo_escape)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    std::string said;
    run.onMessage([&](const std::string& s) { said += s + "\n"; });
    auto plane = dn::meshPlane({P(0, 0), P(10, 0), P(10, 10), P(0, 10)}, 10, 10);
    const auto id = doc.add(*plane);
    auto faces = [&] { return ON_Mesh::Cast(doc.find(id)->geometry.get())->m_F.Count(); };
    // Nothing selected: asks; Esc does nothing.
    run.typed("TriangulateMesh");
    CHECK(run.active() && run.prompt().selectObjects);
    run.input(dn::Input::escape());
    CHECK(!run.active() && faces() == 100);
    // Picked, then Enter.
    run.typed("TriangulateMesh");
    doc.setSelection({id});
    run.input(dn::Input::enter());
    CHECK(said.find("100 quads cut into triangles.") != std::string::npos && faces() == 200);
    run.typed("Undo");
    CHECK(faces() == 100);
    // Picked first: done at once.
    doc.setSelection({id});
    run.typed("TriangulateNonPlanarQuads");
    CHECK(!run.active() && said.find("No non-planar quads.") != std::string::npos && faces() == 100);
    doc.setSelection({id});
    run.typed("CullDegenerateMeshFaces");
    CHECK(said.find("No degenerate faces.") != std::string::npos);
    const auto warped = doc.add(fourQuads(0.5));
    doc.setSelection({warped});
    run.typed("TriangulateNonPlanarQuads");
    CHECK(said.find("2 non-planar quads cut into triangles.") != std::string::npos);
}
