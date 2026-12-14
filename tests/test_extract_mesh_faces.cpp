// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// ExtractMeshFaces, ExtractConnectedMeshFaces, ExtractMeshFacesByArea, ExtractMeshFacesByAspectRatio,
// ExtractMeshFacesByDraftAngle, ExtractDuplicateMeshFaces (docs/commands/extract_mesh_faces.md, section 5).
#include <cmath>
#include <string>

#include "core/CommandRunner.h"
#include "core/MeshEditing.h"
#include "core/MeshExtract.h"
#include "core/MeshPrimitives.h"
#include "core/commands/ExtractMeshFacesCommands.h"
#include "testing.h"

namespace {

ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }

const ON_Mesh* meshAt(const dn::Document& doc, dn::ObjectId id)
{
    const dn::Object* o = doc.find(id);
    return o ? ON_Mesh::Cast(o->geometry.get()) : nullptr;
}

// The one selected object's mesh.
const ON_Mesh* selectedMesh(const dn::Document& doc)
{
    return doc.selected().size() == 1 ? meshAt(doc, doc.selected()[0]) : nullptr;
}

ON_Mesh plane10() { return *dn::meshPlane({P(0, 0), P(10, 0), P(10, 10), P(0, 10)}, 10, 10); }

ON_Mesh box10()
{
    return *dn::meshBox({P(0, 0), P(10, 0), P(10, 10), P(0, 10), P(0, 0, 10), P(10, 0, 10), P(10, 10, 10), P(0, 10, 10)}, 10, 10, 10);
}

int faceFacing(const ON_Mesh& m, const ON_3dVector& dir)
{
    for (int f = 0; f < m.m_F.Count(); ++f)
        if (dn::faceNormal(m, f) * dir > 0.999) return f;
    return -1;
}

// Adds a triangle with its own vertices.
void addTriangle(ON_Mesh& m, const ON_3dPoint& a, const ON_3dPoint& b, const ON_3dPoint& c)
{
    const int v = m.m_V.Count();
    m.SetVertex(v, a), m.SetVertex(v + 1, b), m.SetVertex(v + 2, c);
    m.SetTriangle(m.m_F.Count(), v, v + 1, v + 2);
}

}  // namespace

TEST(extract_mesh_faces_1_pick_three)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    std::string said;
    run.onMessage([&](const std::string& s) { said += s + "\n"; });
    const auto id = doc.add(plane10());
    run.typed("ExtractMeshFaces");
    CHECK(run.active() && run.prompt().pickFaces && run.prompt().pickMeshFaces);
    run.input(dn::Input::pickedFace(id, 0, P(0.5, 0.5)));
    run.input(dn::Input::pickedFace(id, 11, P(1.5, 1.5)));
    run.input(dn::Input::pickedFace(id, 5, P(5.5, 0.5)));
    run.input(dn::Input::pickedFace(id, 7, P(7.5, 0.5)));
    run.input(dn::Input::pickedFace(id, 7, P(7.5, 0.5)));  // clicked again: dropped
    CHECK(!run.preview(P(0, 0)).shapes.empty());
    run.input(dn::Input::enter());
    CHECK(!run.active() && said.find("3 faces extracted.") != std::string::npos);
    const ON_Mesh* taken = selectedMesh(doc);
    CHECK(taken && taken->m_F.Count() == 3 && taken->IsValid());
    CHECK(meshAt(doc, id) && meshAt(doc, id)->m_F.Count() == 97 && meshAt(doc, id)->IsValid());
    CHECK(doc.objects().size() == 2);
    // One undo step.
    run.typed("Undo");
    CHECK(doc.objects().size() == 1 && meshAt(doc, id)->m_F.Count() == 100);
    // A box over faces adds them all; taking every face deletes the mesh.
    run.typed("ExtractMeshFaces");
    std::vector<std::pair<std::uint64_t, int>> all;
    for (int f = 0; f < 100; ++f) all.emplace_back(id, f);
    run.input(dn::Input::pickedFaces(all));
    run.input(dn::Input::enter());
    CHECK(doc.objects().size() == 1 && !doc.find(id) && selectedMesh(doc) && selectedMesh(doc)->m_F.Count() == 100);
    run.typed("Undo");
    // Esc: nothing.
    run.typed("ExtractMeshFaces");
    run.input(dn::Input::pickedFace(id, 0, P(0.5, 0.5)));
    run.input(dn::Input::escape());
    CHECK(!run.active() && doc.objects().size() == 1 && meshAt(doc, id)->m_F.Count() == 100);
}

TEST(extract_mesh_faces_2_connected)
{
    const ON_Mesh box = box10();
    CHECK(box.m_F.Count() == 600);
    const int top = faceFacing(box, ON_3dVector(0, 0, 1));
    CHECK(top >= 0);
    CHECK(dn::connectedMeshFaces(box, top, 30).size() == 100);
    CHECK(dn::connectedMeshFaces(box, top, 0).size() == 600);
    CHECK(dn::connectedMeshFaces(box, top, 90).size() == 600);  // 90 degrees: across the box's edges too

    dn::Document doc;
    dn::CommandRunner run(doc);
    std::string said;
    run.onMessage([&](const std::string& s) { said += s + "\n"; });
    const auto id = doc.add(box);
    run.typed("ExtractConnectedMeshFaces");
    CHECK(run.prompt().pickMeshFaces && run.promptLine().find("AngleTolerance=30") != std::string::npos);
    run.input(dn::Input::pickedFace(id, top, P(5, 5, 10)));
    CHECK(!run.active() && selectedMesh(doc) && selectedMesh(doc)->m_F.Count() == 100);
    CHECK(meshAt(doc, id)->m_F.Count() == 500);
    run.typed("Undo");
    // AngleTolerance 0: the whole box (the mesh is deleted).
    run.typed("ExtractConnectedMeshFaces");
    run.typed("AngleTolerance");
    run.typed("0");
    CHECK(run.promptLine().find("AngleTolerance=0") != std::string::npos);
    run.input(dn::Input::pickedFace(id, top, P(5, 5, 10)));
    CHECK(!doc.find(id) && selectedMesh(doc) && selectedMesh(doc)->m_F.Count() == 600);
    // Remembered.
    run.typed("Undo");
    run.typed("ExtractConnectedMeshFaces");
    CHECK(run.promptLine().find("AngleTolerance=0") != std::string::npos);
    // Esc does not save a change.
    run.typed("45");
    run.input(dn::Input::escape());
    run.typed("ExtractConnectedMeshFaces");
    CHECK(run.promptLine().find("AngleTolerance=0") != std::string::npos);
    run.typed("30");
    run.input(dn::Input::pickedFace(id, top, P(5, 5, 10)));
    CHECK(selectedMesh(doc) && selectedMesh(doc)->m_F.Count() == 100);
}

TEST(extract_mesh_faces_3_by_area)
{
    ON_Mesh m = plane10();
    for (int i = 0; i < 5; ++i) addTriangle(m, P(20 + i, 0), P(20.05 + i, 0), P(20 + i, 0.05));  // area 0.00125
    m.ComputeVertexNormals();
    CHECK(m.IsValid() && m.m_F.Count() == 105);
    CHECK(std::abs(dn::meshFaceArea(m, 0) - 1) < 1e-9 && dn::meshFacesByArea(m, 0, 0.01).size() == 5);

    dn::Document doc;
    dn::CommandRunner run(doc);
    std::string said;
    run.onMessage([&](const std::string& s) { said += s + "\n"; });
    const auto id = doc.add(m);
    doc.setSelection({id});
    run.typed("ExtractMeshFacesByArea");
    CHECK(run.promptLine().find("Minimum area <0>") != std::string::npos);
    run.typed("0");
    run.typed("0.01");
    CHECK(!run.active() && said.find("5 faces extracted.") != std::string::npos);
    CHECK(selectedMesh(doc) && selectedMesh(doc)->m_F.Count() == 5 && meshAt(doc, id)->m_F.Count() == 100);
    // Remembered: Enter, Enter takes 0 to 0.01 again; nothing left to find: said, nothing changes.
    said.clear();
    doc.setSelection({id});
    run.typed("ExtractMeshFacesByArea");
    CHECK(run.promptLine().find("Maximum") == std::string::npos);
    run.input(dn::Input::enter());
    CHECK(run.promptLine().find("Maximum area <0.01>") != std::string::npos);
    run.input(dn::Input::enter());
    CHECK(said.find("No faces with an area in that range.") != std::string::npos && doc.objects().size() == 2);
}

TEST(extract_mesh_faces_4_by_aspect_ratio)
{
    ON_Mesh m = plane10();
    // Three long thin faces (10 x 0.2: ratio 50) and a long thin triangle; an equilateral triangle is not thin.
    for (int i = 0; i < 3; ++i) {
        const int v = m.m_V.Count();
        m.SetVertex(v, P(0, 20 + i)), m.SetVertex(v + 1, P(10, 20 + i)), m.SetVertex(v + 2, P(10, 20.2 + i)),
            m.SetVertex(v + 3, P(0, 20.2 + i));
        m.SetQuad(m.m_F.Count(), v, v + 1, v + 2, v + 3);
    }
    addTriangle(m, P(0, 30), P(10, 30), P(5, 31));
    addTriangle(m, P(0, 40), P(1, 40), P(0.5, 40 + std::sqrt(3.0) / 2));
    m.ComputeVertexNormals();
    CHECK(std::abs(dn::meshFaceAspectRatio(m, 0) - 1) < 1e-9);
    CHECK(std::abs(dn::meshFaceAspectRatio(m, 100) - 50) < 1e-9);
    CHECK(std::abs(dn::meshFaceAspectRatio(m, 103) - 10) < 1e-9);  // 10 long, 1 high: mean width 2 x area / side = 1
    CHECK(dn::meshFaceAspectRatio(m, 104) < 1.2);

    dn::Document doc;
    dn::CommandRunner run(doc);
    const auto id = doc.add(m);
    doc.setSelection({id});
    run.typed("ExtractMeshFacesByAspectRatio");
    CHECK(run.promptLine().find("<10>") != std::string::npos);
    run.input(dn::Input::enter());
    // Ratio 10 exactly is not "greater than 10": the three quads only.
    CHECK(!run.active() && selectedMesh(doc) && selectedMesh(doc)->m_F.Count() == 3 && meshAt(doc, id)->m_F.Count() == 102);
}

TEST(extract_mesh_faces_5_by_draft_angle)
{
    ON_Plane frame = ON_xy_plane;
    auto sphere = dn::meshEllipsoid(frame, 10, 10, 10, 18, 24);
    CHECK(sphere && sphere->IsClosed());
    const ON_Mesh& s = *sphere;
    // 0 to 30 degrees: the ring just above the equator (draft 0 is a wall along z, 90 faces straight up).
    const std::vector<int> ring = dn::meshFacesByDraftAngle(s, ON_3dVector(0, 0, 1), 0, 30);
    bool inRing = !ring.empty();
    for (int f : ring) {
        const ON_3dPoint c = (s.Vertex(s.m_F[f].vi[0]) + s.Vertex(s.m_F[f].vi[2])) * 0.5;
        inRing = inRing && c.z > 0 && c.z < 10 * std::sin(35 * ON_PI / 180);
    }
    CHECK(inRing && ring.size() % 24 == 0);
    // 60 to 90: the cap round the top.
    const std::vector<int> cap = dn::meshFacesByDraftAngle(s, ON_3dVector(0, 0, 1), 60, 90);
    bool onTop = !cap.empty();
    for (int f : cap) onTop = onTop && s.Vertex(s.m_F[f].vi[0]).z > 10 * std::sin(55 * ON_PI / 180);
    CHECK(onTop && cap.size() % 24 == 0);

    dn::Document doc;
    dn::CommandRunner run(doc);
    const auto id = doc.add(s);
    doc.setSelection({id});
    run.typed("ExtractMeshFacesByDraftAngle");
    CHECK(run.promptLine().find("Direction=CPlaneZ") != std::string::npos);
    run.typed("60");
    run.typed("90");
    CHECK(!run.active() && selectedMesh(doc) && selectedMesh(doc)->m_F.Count() == int(cap.size()));
    CHECK(meshAt(doc, id)->m_F.Count() == s.m_F.Count() - int(cap.size()));
    run.typed("Undo");
    // A direction given by two points: downward, 60 to 90 now takes the bottom cap.
    doc.setSelection({id});
    run.typed("ExtractMeshFacesByDraftAngle");
    run.typed("Direction");
    run.input(dn::Input::picked(P(0, 0, 0)));
    run.input(dn::Input::picked(P(0, 0, -5)));
    CHECK(run.promptLine().find("Direction=Custom") != std::string::npos);
    run.input(dn::Input::enter());
    run.input(dn::Input::enter());
    const ON_Mesh* bottom = selectedMesh(doc);
    CHECK(bottom && bottom->m_F.Count() == int(cap.size()) && bottom->BoundingBox().m_max.z < -5);
}

TEST(extract_mesh_faces_6_duplicates)
{
    ON_Mesh m = *dn::meshPlane({P(0, 0), P(3, 0), P(3, 3), P(0, 3)}, 3, 3);
    // Face 4 twice more: once with the same vertices turned round, once with vertices of its own at the same places.
    const ON_MeshFace f = m.m_F[4];
    m.SetQuad(m.m_F.Count(), f.vi[3], f.vi[2], f.vi[1], f.vi[0]);
    const int v = m.m_V.Count();
    for (int k = 0; k < 4; ++k) m.SetVertex(v + k, m.Vertex(f.vi[k]));
    m.SetQuad(m.m_F.Count(), v, v + 1, v + 2, v + 3);
    m.ComputeVertexNormals();
    CHECK(m.m_F.Count() == 11);
    const auto dup = dn::duplicateMeshFaces(m);
    CHECK(dup.size() == 2 && dup[0] == 9 && dup[1] == 10);

    // One face twice: one taken out.
    ON_Mesh once = *dn::meshPlane({P(0, 0), P(3, 0), P(3, 3), P(0, 3)}, 3, 3);
    once.SetQuad(once.m_F.Count(), f.vi[0], f.vi[1], f.vi[2], f.vi[3]);
    once.ComputeVertexNormals();
    dn::Document doc;
    dn::CommandRunner run(doc);
    std::string said;
    run.onMessage([&](const std::string& s) { said += s + "\n"; });
    const auto id = doc.add(once);
    doc.setSelection({id});
    run.typed("ExtractDuplicateMeshFaces");
    CHECK(!run.active() && said.find("1 face extracted.") != std::string::npos);
    CHECK(selectedMesh(doc) && selectedMesh(doc)->m_F.Count() == 1 && meshAt(doc, id)->m_F.Count() == 9);
    doc.setSelection({id});
    run.typed("ExtractDuplicateMeshFaces");
    CHECK(said.find("No duplicate faces.") != std::string::npos);
}

TEST(extract_mesh_faces_7_escape_and_remembered)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    const auto id = doc.add(plane10());
    doc.setSelection({id});
    run.typed("ExtractMeshFacesByAspectRatio");
    run.typed("3");
    CHECK(!run.active());  // nothing that thin: said, nothing changed
    CHECK(doc.objects().size() == 1);
    doc.setSelection({id});
    run.typed("ExtractMeshFacesByAspectRatio");
    CHECK(run.promptLine().find("<3>") != std::string::npos);  // kept although nothing was found
    run.input(dn::Input::escape());
    doc.setSelection({id});
    run.typed("ExtractMeshFacesByArea");
    run.typed("0.5");
    run.input(dn::Input::escape());  // Esc: not remembered
    doc.setSelection({id});
    run.typed("ExtractMeshFacesByArea");
    CHECK(run.promptLine().find("Minimum area <0.5>") == std::string::npos);
    run.input(dn::Input::escape());
    CHECK(meshAt(doc, id)->m_F.Count() == 100 && doc.objects().size() == 1);
}
