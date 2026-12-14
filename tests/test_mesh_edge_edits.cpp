// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// CollapseMeshEdge, CollapseMeshFace, CollapseMeshVertex, SplitMeshEdge, SwapMeshEdge, WeldEdge, UnweldEdge,
// WeldVertices, UnweldVertex (docs/commands/mesh_edge_edits.md, section 5).
#include <cmath>
#include <string>

#include "core/CommandRunner.h"
#include "core/MeshCleanup.h"
#include "core/MeshEdgeEdit.h"
#include "core/MeshEditing.h"
#include "core/MeshPrimitives.h"
#include "core/MeshWeld.h"
#include "core/Picking.h"
#include "core/commands/MeshEdgeEditCommands.h"
#include "testing.h"

namespace {

ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }

const ON_Mesh* meshAt(const dn::Document& doc, dn::ObjectId id)
{
    const dn::Object* o = doc.find(id);
    return o ? ON_Mesh::Cast(o->geometry.get()) : nullptr;
}

// A 4 x 4 grid over 0..4, cut into triangles: 25 vertices, 32 faces.
ON_Mesh grid4()
{
    ON_Mesh m = *dn::meshPlane({P(0, 0), P(4, 0), P(4, 4), P(0, 4)}, 4, 4);
    dn::triangulateMesh(m, false, 1e-6);
    return m;
}

int places(const ON_Mesh& m) { return m.Topology().m_topv.Count(); }

int edgeOf(const ON_Mesh& m, const ON_3dPoint& a, const ON_3dPoint& b) { return dn::findMeshEdge(m, a, b, 1e-6); }

bool hasVertexAt(const ON_Mesh& m, const ON_3dPoint& p) { return dn::findMeshVertex(m, p, 1e-6) >= 0; }

// Runs an edge command on one edge (a, b) of the mesh object.
std::string runOnEdge(dn::CommandRunner& run, const dn::Document& doc, dn::ObjectId id, const char* name, const ON_3dPoint& a,
                      const ON_3dPoint& b)
{
    std::string said;
    run.onMessage([&](const std::string& s) { said += s + "\n"; });
    run.typed(name);
    const int ei = edgeOf(*meshAt(doc, id), a, b);
    run.input(dn::Input::pickedEdge(id, ei, 0.5 * (a + b)));
    run.input(dn::Input::enter());
    return said;
}

// A diagonal edge of the grid's cell at (x, y): the one the triangulation made, and the other one.
std::pair<std::pair<ON_3dPoint, ON_3dPoint>, std::pair<ON_3dPoint, ON_3dPoint>> diagonals(const ON_Mesh& m, double x, double y)
{
    const ON_3dPoint a = P(x, y), b = P(x + 1, y + 1), c = P(x + 1, y), d = P(x, y + 1);
    if (edgeOf(m, a, b) >= 0) return {{a, b}, {c, d}};
    return {{c, d}, {a, b}};
}

}  // namespace

TEST(mesh_edge_edits_1_collapse_inner_edge)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    const ON_Mesh g = grid4();
    CHECK(places(g) == 25 && g.m_F.Count() == 32);
    const auto id = doc.add(g);
    run.typed("CollapseMeshEdge");
    CHECK(run.active() && run.prompt().pickMeshEdges);
    const int ei = edgeOf(*meshAt(doc, id), P(1, 2), P(2, 2));
    CHECK(ei >= 0);
    run.input(dn::Input::pickedEdge(id, ei, P(1.5, 2)));
    CHECK(!run.preview(P(0, 0)).marks.empty());  // the picked edge is shown
    run.input(dn::Input::enter());
    const ON_Mesh* m = meshAt(doc, id);
    CHECK(!run.active() && m);
    CHECK(places(*m) == 24 && m->m_V.Count() == 24 && m->m_F.Count() == 30 && m->IsValid());
    CHECK(hasVertexAt(*m, P(1.5, 2)) && !hasVertexAt(*m, P(1, 2)) && !hasVertexAt(*m, P(2, 2)));
    CHECK(m->HasVertexNormals() && m->m_N.Count() == m->m_V.Count());
    // One undo step.
    run.typed("Undo");
    CHECK(meshAt(doc, id)->m_F.Count() == 32);
}

TEST(mesh_edge_edits_2_collapse_boundary_edge)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    const auto id = doc.add(grid4());
    const std::string said = runOnEdge(run, doc, id, "CollapseMeshEdge", P(1, 0), P(2, 0));
    const ON_Mesh* m = meshAt(doc, id);
    CHECK(places(*m) == 24 && m->m_F.Count() == 31 && m->IsValid());
    CHECK(hasVertexAt(*m, P(1.5, 0)));
    CHECK(said.find("25 -> 24") != std::string::npos && said.find("32 -> 31") != std::string::npos);  // written to history
}

TEST(mesh_edge_edits_3_split_inner_edge)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    const auto id = doc.add(grid4());
    run.typed("SplitMeshEdge");
    CHECK(run.prompt().pickMeshEdges);
    run.input(dn::Input::pickedEdge(id, edgeOf(*meshAt(doc, id), P(2, 1), P(2, 2)), P(2, 1.5)));
    CHECK(run.active() && run.prompt().constrainTo.has_value());
    run.input(dn::Input::enter());  // the middle
    const ON_Mesh* m = meshAt(doc, id);
    CHECK(!run.active() && places(*m) == 26 && m->m_F.Count() == 34 && m->IsValid());
    CHECK(hasVertexAt(*m, P(2, 1.5)) && edgeOf(*m, P(2, 1), P(2, 1.5)) >= 0 && edgeOf(*m, P(2, 1.5), P(2, 2)) >= 0);
    // At a point given: on a quad mesh, each quad cut into a triangle and a quad.
    ON_Mesh q = *dn::meshPlane({P(0, 0), P(2, 0), P(2, 2), P(0, 2)}, 2, 2);
    CHECK(dn::splitMeshEdge(q, edgeOf(q, P(1, 0), P(1, 1)), P(1.3, 0.25)).ok);
    CHECK(places(q) == 10 && q.m_F.Count() == 6 && q.IsValid() && hasVertexAt(q, P(1, 0.25)));
    // Not at an end.
    CHECK(!dn::splitMeshEdge(q, edgeOf(q, P(0, 0), P(1, 0)), P(0, 0)).ok);
}

TEST(mesh_edge_edits_4_swap_diagonal)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    const ON_Mesh g = grid4();
    const auto [was, other] = diagonals(g, 1, 1);
    const auto id = doc.add(g);
    runOnEdge(run, doc, id, "SwapMeshEdge", was.first, was.second);
    const ON_Mesh* m = meshAt(doc, id);
    CHECK(m->m_F.Count() == 32 && places(*m) == 25 && m->IsValid());
    CHECK(edgeOf(*m, was.first, was.second) < 0 && edgeOf(*m, other.first, other.second) >= 0);
    // The faces still face up.
    for (int f = 0; f < m->m_F.Count(); ++f) CHECK(dn::faceNormal(*m, f).z > 0.99);
    // Only between two triangles.
    ON_Mesh q = *dn::meshPlane({P(0, 0), P(2, 0), P(2, 2), P(0, 2)}, 2, 2);
    const dn::MeshEditResult r = dn::swapMeshEdge(q, edgeOf(q, P(1, 0), P(1, 1)));
    CHECK(!r.ok && r.why.find("triangle") != std::string::npos);
}

TEST(mesh_edge_edits_5_weld_then_unweld_edge)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    ON_Mesh box = *dn::meshBox({P(0, 0), P(10, 0), P(10, 10), P(0, 10), P(0, 0, 10), P(10, 0, 10), P(10, 10, 10), P(0, 10, 10)}, 1, 1, 1);
    dn::unweldMesh(box, 30, true);  // sharp along every ridge
    const ON_3dPoint a = P(0, 0, 0), b = P(10, 0, 0);
    CHECK(!dn::meshEdgeWelded(box, edgeOf(box, a, b)));
    const int before = box.m_V.Count();
    const auto id = doc.add(box);
    std::string said = runOnEdge(run, doc, id, "WeldEdge", a, b);
    const ON_Mesh* m = meshAt(doc, id);
    CHECK(m->IsValid() && m->m_V.Count() == before - 2);
    CHECK(dn::meshEdgeWelded(*m, edgeOf(*m, a, b)));
    // Smooth: the faces on both sides share one normal there, between the bottom's and the front's.
    auto normalAt = [](const ON_Mesh& mesh, const ON_3dPoint& p, const ON_3dVector& faceDir) {
        for (int f = 0; f < mesh.m_F.Count(); ++f) {
            if (dn::faceNormal(mesh, f) * faceDir < 0.99) continue;
            for (int k = 0; k < 4; ++k)
                if (ON_3dPoint(mesh.Vertex(mesh.m_F[f].vi[k])).DistanceTo(p) < 1e-9) return ON_3dVector(mesh.m_N[mesh.m_F[f].vi[k]]);
        }
        return ON_3dVector::ZeroVector;
    };
    const ON_3dVector bottom = normalAt(*m, a, ON_3dVector(0, 0, -1));
    const ON_3dVector front = normalAt(*m, P(0, 0, 0), ON_3dVector(0, -1, 0));
    CHECK((bottom - front).Length() < 1e-6 && bottom.z < -0.1 && bottom.y < -0.1);
    // Unweld again: each side its own normal (sharp).
    said = runOnEdge(run, doc, id, "UnweldEdge", a, b);
    m = meshAt(doc, id);
    CHECK(m->IsValid() && m->m_V.Count() == before && !dn::meshEdgeWelded(*m, edgeOf(*m, a, b)));
    CHECK(normalAt(*m, a, ON_3dVector(0, 0, -1)).z < -0.999 && normalAt(*m, a, ON_3dVector(0, -1, 0)).y < -0.999);
    // Welding a welded edge says so.
    said = runOnEdge(run, doc, id, "UnweldEdge", a, b);
    CHECK(said.find("unwelded already") != std::string::npos);
}

TEST(mesh_edge_edits_6_weld_two_vertices)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    // Two triangles apart, their near corners 0.1 apart.
    ON_Mesh m;
    m.SetVertex(0, P(0, 0)), m.SetVertex(1, P(1, 0)), m.SetVertex(2, P(0, 1));
    m.SetVertex(3, P(1.1, 0)), m.SetVertex(4, P(2, 0)), m.SetVertex(5, P(1.1, 1));
    m.SetTriangle(0, 0, 1, 2), m.SetTriangle(1, 3, 4, 5);
    m.ComputeVertexNormals();
    const auto id = doc.add(m);
    run.typed("WeldVertices");
    CHECK(run.prompt().pickMeshVertices);
    const ON_Mesh* mm = meshAt(doc, id);
    run.input(dn::Input::pickedEdge(id, dn::findMeshVertex(*mm, P(1, 0), 1e-9), P(1, 0)));
    run.input(dn::Input::pickedEdge(id, dn::findMeshVertex(*mm, P(1.1, 0), 1e-9), P(1.1, 0)));
    run.input(dn::Input::enter());
    mm = meshAt(doc, id);
    CHECK(mm->m_V.Count() == 5 && mm->m_F.Count() == 2 && mm->IsValid());
    CHECK(hasVertexAt(*mm, P(1.05, 0)) && !hasVertexAt(*mm, P(1, 0)) && !hasVertexAt(*mm, P(1.1, 0)));
    // By distance: a box over all vertices, Distance 0.2 welds only the near pair.
    const auto id2 = doc.add(m);
    run.typed("WeldVertices");
    run.typed("Distance");
    run.typed("0.2");
    std::vector<std::pair<std::uint64_t, int>> all;
    for (int tv = 0; tv < 6; ++tv) all.emplace_back(id2, tv);
    run.input(dn::Input::pickedEdges(all));
    run.input(dn::Input::enter());
    CHECK(meshAt(doc, id2)->m_V.Count() == 5 && hasVertexAt(*meshAt(doc, id2), P(1.05, 0)));
    dn::MeshEdgeEditCommand::rememberedDistance() = 0;
}

TEST(mesh_edge_edits_7_collapse_face_and_vertex)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    const auto id = doc.add(grid4());
    // A face of the cell at (1..2, 1..2).
    const ON_Mesh* m = meshAt(doc, id);
    int face = -1;
    for (int f = 0; f < m->m_F.Count() && face < 0; ++f) {
        const auto c = dn::meshFaceCorners(*m, f);
        bool inCell = true;
        for (const auto& p : c) inCell = inCell && p.x >= 1 && p.x <= 2 && p.y >= 1 && p.y <= 2;
        if (inCell) face = f;
    }
    CHECK(face >= 0);
    ON_3dPoint centre = ON_3dPoint::Origin;
    for (const auto& p : dn::meshFaceCorners(*m, face)) centre += p / 3.0;
    run.typed("CollapseMeshFace");
    CHECK(run.prompt().pickFaces && run.prompt().pickMeshFaces);
    run.input(dn::Input::pickedFace(id, face, centre));
    run.input(dn::Input::enter());
    m = meshAt(doc, id);
    CHECK(places(*m) == 23 && m->IsValid() && hasVertexAt(*m, centre));
    CHECK(m->m_F.Count() < 32);

    const auto id2 = doc.add(grid4());
    const ON_MeshTopology& top = meshAt(doc, id2)->Topology();
    const int valence = top.m_topv[dn::findMeshVertex(*meshAt(doc, id2), P(2, 2), 1e-9)].m_tope_count;
    run.typed("CollapseMeshVertex");
    CHECK(run.prompt().pickMeshVertices);
    run.input(dn::Input::pickedEdge(id2, dn::findMeshVertex(*meshAt(doc, id2), P(2, 2), 1e-9), P(2, 2)));
    run.input(dn::Input::enter());
    m = meshAt(doc, id2);
    // The vertex and its neighbours become one at their centre (2, 2: the grid is symmetric about it).
    CHECK(places(*m) == 25 - valence && m->IsValid() && hasVertexAt(*m, P(2, 2)) && m->m_F.Count() < 32);
}

TEST(mesh_edge_edits_8_refuse_folding_collapse)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    // A tetrahedron: collapsing any edge lays two faces on each other.
    ON_Mesh t;
    t.SetVertex(0, P(0, 0, 0)), t.SetVertex(1, P(1, 0, 0)), t.SetVertex(2, P(0, 1, 0)), t.SetVertex(3, P(0, 0, 1));
    t.SetTriangle(0, 0, 2, 1), t.SetTriangle(1, 0, 1, 3), t.SetTriangle(2, 1, 2, 3), t.SetTriangle(3, 2, 0, 3);
    t.ComputeVertexNormals();
    const auto id = doc.add(t);
    const std::string said = runOnEdge(run, doc, id, "CollapseMeshEdge", P(0, 0, 0), P(1, 0, 0));
    CHECK(said.find("Nothing collapsed") != std::string::npos && said.find("lie on each other") != std::string::npos);
    CHECK(meshAt(doc, id)->m_F.Count() == 4 && meshAt(doc, id)->m_V.Count() == 4);
    // An inner edge joining two points of the boundary (the corner cell's diagonal from (1, 0) to (0, 1)): refused.
    ON_Mesh g = grid4();
    if (edgeOf(g, P(1, 0), P(0, 1)) < 0) CHECK(dn::swapMeshEdge(g, edgeOf(g, P(0, 0), P(1, 1))).ok);
    const int f0 = g.m_F.Count();
    const dn::MeshEditResult r = dn::collapseMeshEdge(g, edgeOf(g, P(1, 0), P(0, 1)));
    CHECK(!r.ok && r.why.find("pinched") != std::string::npos && g.m_F.Count() == f0);
}

TEST(mesh_edge_edits_unweld_vertex)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    const auto id = doc.add(grid4());
    run.typed("UnweldVertex");
    run.input(dn::Input::pickedEdge(id, dn::findMeshVertex(*meshAt(doc, id), P(2, 2), 1e-9), P(2, 2)));
    run.input(dn::Input::enter());
    const ON_Mesh* m = meshAt(doc, id);
    CHECK(m->IsValid() && m->m_V.Count() == 25 + 5 && places(*m) == 25 && m->m_F.Count() == 32);
}

TEST(mesh_edge_edits_picking)
{
    dn::Document doc;
    const auto id = doc.add(grid4());
    // Top view, 10 pixels a unit, y down.
    const dn::Projector project = [](const ON_3dPoint& p) { return ON_2dPoint(p.x * 10, -p.y * 10); };
    const dn::SubRef e = dn::pickMeshEdge(doc, project, ON_2dPoint(15, -21), 4);
    CHECK(e.id == id);
    const ON_Line l = dn::meshEdgeLine(*meshAt(doc, id), e.index);
    CHECK(std::abs(l.from.y - 2) < 1e-9 && std::abs(l.to.y - 2) < 1e-9 && std::abs(l.from.x + l.to.x - 3) < 1e-9);
    const dn::SubRef v = dn::pickMeshVertex(doc, project, ON_2dPoint(31, -19), 4);
    CHECK(v.id == id && v.at.DistanceTo(P(3, 2)) < 1e-9);
    CHECK(!dn::pickMeshVertex(doc, project, ON_2dPoint(35, -25), 4));
    // A window over the cell (1..2, 1..2) and a bit: its four corners; the edges wholly inside.
    CHECK(dn::meshVerticesInRect(doc, project, ON_2dPoint(9, -21), ON_2dPoint(21, -9)).size() == 4);
    CHECK(dn::meshEdgesInRect(doc, project, ON_2dPoint(9, -21), ON_2dPoint(21, -9), false).size() == 5);
}
