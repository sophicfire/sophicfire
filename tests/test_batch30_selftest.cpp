// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Batch 30C (docs/commands/ai_native_schema.md): what the third AI self-test (docs/commands/mcp_ai_round3.md, section 6)
// found in the program. A mesh's faces picked on their own and deleted (Delete, DeleteMeshFaces), Thicken handing a SubD
// to OffsetSubD, ArrayHolePolar round a cylinder, get_object's new details (layer and lock state, a dimension's value, an
// SDF object's kind, a sublayer's full name), why an object cannot be selected, and list_faces' filters on polysurfaces.
// FilletEdge's variable radius needs OCCT: tests/occt/test_occt_batch30.cpp.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>
#include <vector>

#include "core/CommandRunner.h"
#include "core/Dimension.h"
#include "core/Document.h"
#include "core/Hole.h"
#include "core/HoleEdit.h"
#include "core/MeshSubDParts.h"
#include "core/ObjectInfo.h"
#include "core/ToolsFiles.h"
#include "testing.h"

namespace {

struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    dn::CommandFilePlayer player{run};
    std::vector<std::string> said;
    Session()
    {
        run.onMessage([this](const std::string& m) { said.push_back(m); });
        player.onMessage([this](const std::string& m) { said.push_back(m); });
        run.onFinished([this](const std::string&) { player.commandEnded(true); });
        run.onCancelled([this](const std::string&) { player.commandEnded(false); });
    }
    // One line played as run_command plays it; true when it ran to its end.
    bool line(const std::string& text)
    {
        said.clear();
        player.play(dn::commandFileLines(text), "test");
        if (std::getenv("DN_DEBUG_B30"))
            for (const auto& m : said) std::printf("    said: %s\n", m.c_str());
        return !player.playing() && player.stoppedAt() == -1 && !run.active();
    }
    bool saidSomething(const std::string& part) const
    {
        return std::any_of(said.begin(), said.end(), [&](const std::string& s) { return s.find(part) != std::string::npos; });
    }
    const dn::Object& last() const { return doc.objects().back(); }
    void selectOnly(dn::ObjectId id)
    {
        doc.clearSelection();
        doc.select(id);
    }
};

const ON_Mesh* meshOf(const dn::Document& doc, dn::ObjectId id)
{
    const dn::Object* o = doc.find(id);
    return o ? ON_Mesh::Cast(o->geometry.get()) : nullptr;
}

bool near(double a, double b, double tol = 1e-6) { return std::abs(a - b) <= tol; }

std::string text(const dn::Info& i, const char* key)
{
    const dn::Info* v = i.get(key);
    return v ? v->text : std::string();
}
bool flag(const dn::Info& i, const char* key)
{
    const dn::Info* v = i.get(key);
    return v && v->flag;
}
double number(const dn::Info& i, const char* key)
{
    const dn::Info* v = i.get(key);
    return v ? v->number : ON_DBL_QNAN;
}

}  // namespace

// Row 7: select_parts on a mesh's faces with no command running picks them on their own; Delete then deletes only
// those faces (the mesh stays, with fewer faces), as after a Ctrl+Shift pick.
TEST(b30_mesh_faces_picked_then_delete)
{
    Session s;
    CHECK(s.line("MeshBox XFaces=2 YFaces=2 ZFaces=2 0,0,0 10,10,0 10"));
    const dn::ObjectId id = s.last().id;
    const int before = meshOf(s.doc, id)->FaceCount();
    CHECK(before == 24);
    s.selectOnly(id);  // the object selected too: picking faces makes the selection give way
    dn::PartsPicked p = dn::selectMeshSubDParts(s.doc, nullptr, id, {0, 1, 2}, dn::PartKind::Face, "set");
    CHECK(p.why.empty() && !p.input);
    CHECK(s.doc.selected().empty());
    CHECK(s.doc.meshFaceParts().size() == 3);
    CHECK((dn::pickedMeshFaceIndices(s.doc, id) == std::vector<int>{0, 1, 2}));
    // add and remove
    p = dn::selectMeshSubDParts(s.doc, nullptr, id, {5}, dn::PartKind::Face, "add");
    CHECK(p.why.empty() && s.doc.meshFaceParts().size() == 4);
    p = dn::selectMeshSubDParts(s.doc, nullptr, id, {0}, dn::PartKind::Face, "remove");
    CHECK(p.why.empty() && (dn::pickedMeshFaceIndices(s.doc, id) == std::vector<int>{1, 2, 5}));
    // A bad index is refused, the picks kept.
    p = dn::selectMeshSubDParts(s.doc, nullptr, id, {999}, dn::PartKind::Face, "set");
    CHECK(!p.why.empty() && s.doc.meshFaceParts().size() == 3);
    // Edges and vertices still go to a command only.
    p = dn::selectMeshSubDParts(s.doc, nullptr, id, {0}, dn::PartKind::Edge, "set");
    CHECK(!p.why.empty() && p.why.find("Delete or DeleteMeshFaces") != std::string::npos);
    CHECK(s.line("Delete"));
    CHECK(s.saidSomething("3 mesh faces deleted"));
    CHECK(s.doc.find(id) != nullptr);
    CHECK(meshOf(s.doc, id)->FaceCount() == before - 3);
    CHECK(s.doc.meshFaceParts().empty());
    // Undo brings them back (one step).
    CHECK(s.line("Undo"));
    CHECK(meshOf(s.doc, id)->FaceCount() == before);
    // With an object selected, Delete deletes the object as before (the picks give way to the selection).
    s.selectOnly(id);
    CHECK(s.line("Delete"));
    CHECK(s.doc.find(id) == nullptr);
}

// DeleteMeshFaces: with faces picked it runs at once; otherwise it asks for them (clicked, or select_parts while it
// waits); every face of a mesh deleted deletes the mesh.
TEST(b30_delete_mesh_faces_command)
{
    Session s;
    CHECK(s.line("MeshBox XFaces=1 YFaces=1 ZFaces=1 0,0,0 10,10,0 10"));
    const dn::ObjectId id = s.last().id;
    CHECK(meshOf(s.doc, id)->FaceCount() == 6);
    dn::selectMeshSubDParts(s.doc, nullptr, id, {0}, dn::PartKind::Face, "set");
    CHECK(s.line("DeleteMeshFaces"));
    CHECK(s.saidSomething("1 mesh face deleted"));
    CHECK(meshOf(s.doc, id)->FaceCount() == 5);
    // Asked for: a face clicked, two more given as select_parts gives them to a waiting command, Enter.
    s.run.typed("DeleteMeshFaces");
    CHECK(s.run.active() && s.run.prompt().pickMeshFaces);
    s.run.input(dn::Input::pickedFace(id, 0, ON_3dPoint::UnsetPoint));
    dn::PartsPicked p = dn::selectMeshSubDParts(s.doc, &s.run.prompt(), id, {1, 2}, dn::PartKind::Face, "set");
    CHECK(p.why.empty() && p.input);
    s.run.input(*p.input);
    s.run.input(dn::Input::enter());
    CHECK(!s.run.active());
    CHECK(meshOf(s.doc, id)->FaceCount() == 2);
    // The last two: the mesh goes.
    dn::selectMeshSubDParts(s.doc, nullptr, id, {0, 1}, dn::PartKind::Face, "set");
    CHECK(s.line("DeleteMeshFaces"));
    CHECK(s.doc.find(id) == nullptr);
    CHECK(s.saidSomething("no faces left"));
    // Nothing chosen: Enter ends it, nothing changed.
    CHECK(s.line("MeshBox XFaces=1 YFaces=1 ZFaces=1 0,0,0 10,10,0 10"));
    s.run.typed("DeleteMeshFaces");
    s.run.input(dn::Input::enter());
    CHECK(!s.run.active() && meshOf(s.doc, s.last().id)->FaceCount() == 6);
}

// ExtractMeshFaces starts with faces picked before, as DeleteMeshFaces does.
TEST(b30_extract_mesh_faces_starts_with_picks)
{
    Session s;
    CHECK(s.line("MeshBox XFaces=1 YFaces=1 ZFaces=1 0,0,0 10,10,0 10"));
    const dn::ObjectId id = s.last().id;
    dn::selectMeshSubDParts(s.doc, nullptr, id, {0, 1}, dn::PartKind::Face, "set");
    CHECK(s.line("ExtractMeshFaces"));
    CHECK(s.saidSomething("2 faces extracted"));
    CHECK(meshOf(s.doc, id)->FaceCount() == 4);
    CHECK(s.doc.objects().size() == 2);
}

// Decision 4: Thicken given a SubD hands it to OffsetSubD Solid=Yes and says so.
TEST(b30_thicken_subd_uses_offset_subd)
{
    Session s;
    CHECK(s.line("SubDPlane XFaces=2 YFaces=2 0,0,0 10,10,0"));
    const dn::ObjectId plane = s.last().id;
    s.selectOnly(plane);
    // Selected first, the thickness typed, Enter.
    s.said.clear();
    s.run.typed("Thicken");
    CHECK(s.run.active());
    CHECK(s.run.prompt().text.find("OffsetSubD Solid=Yes") != std::string::npos);
    CHECK(s.saidSomething("Thicken hands a SubD to OffsetSubD Solid=Yes"));
    s.run.typed("2");
    CHECK(!s.run.active());
    CHECK(s.saidSomething("Thicken used OffsetSubD Solid=Yes"));
    CHECK(s.doc.objects().size() == 2);
    const auto* made = ON_SubD::Cast(s.last().geometry.get());
    CHECK(made && made->IsSolid());
    ON_BoundingBox b = s.last().geometry->BoundingBox();
    CHECK(b.m_max.z - b.m_min.z > 1.5);  // 2 thick (the limit surface a little less than the net)
    // Picked after it starts (Enter), with Thickness= and Side=In as the line gives them.
    s.selectOnly(plane);
    CHECK(s.line("Thicken Thickness=3 Side=In Enter"));
    CHECK(s.doc.objects().size() == 3);
    b = s.last().geometry->BoundingBox();
    CHECK(b.m_min.z < -2);  // inward: below the plane
    // OffsetSubD's own Solid is as it was (No) for its own next run.
    s.selectOnly(plane);
    s.run.typed("OffsetSubD");
    bool solidNo = false;
    for (const auto& opt : s.run.prompt().options)
        if (opt.name == "Solid") solidNo = opt.value == "No";
    CHECK(s.run.active() && solidNo);
    s.run.input(dn::Input::escape());
    // A line selected is not taken (the prompt takes surfaces, polysurfaces and SubD): Enter ends it, nothing made.
    CHECK(s.line("Line 0,0,0 10,0,0"));
    const size_t count = s.doc.objects().size();
    s.selectOnly(s.last().id);
    s.run.typed("Thicken");
    s.run.input(dn::Input::enter());
    CHECK(!s.run.active() && s.doc.objects().size() == count);
}

// Row 9: a hole in a cylinder's side, arrayed round the cylinder's axis: a ring of 8 cross holes.
TEST(b30_array_hole_polar_round_a_cylinder)
{
    Session s;
    const double tol = s.doc.absoluteTolerance();
    std::unique_ptr<ON_Brep> shaft(ON_BrepCylinder(ON_Cylinder(ON_Circle(ON_xy_plane, 20), 40), true, true));
    CHECK(shaft != nullptr);
    // A blind hole 3 in diameter, 8 deep, at mid height on the +X side.
    dn::HoleResult h = dn::roundHole(*shaft, ON_3dPoint(0, 20, 20), ON_3dVector(0, -1, 0), 3, 8, tol);
    CHECK(h.brep != nullptr);
    const dn::ObjectId id = s.doc.add(*h.brep);
    auto brep = [&] { return ON_Brep::Cast(s.doc.find(id)->geometry.get()); };
    const int facesBefore = brep()->m_F.Count();
    // The hole's edge on the cylinder.
    int edge = -1;
    for (int i = 0; i < brep()->m_E.Count() && edge < 0; ++i) {
        const ON_BrepEdge& e = brep()->m_E[i];
        const ON_3dPoint m = e.PointAt(e.Domain().Mid());
        if (std::abs(std::hypot(m.x, m.y) - 20) < 0.01 && m.y > 15 && std::abs(m.z - 20) < 2) edge = i;
    }
    CHECK(edge >= 0);
    std::string why;
    const auto shape = dn::holeAt(*brep(), edge, tol, why);
    CHECK(shape.has_value());
    if (!shape) std::printf("    holeAt: %s\n", why.c_str());
    if (shape) {
        CHECK(shape->curved);
        CHECK(near(std::abs(shape->turnAxis.z), 1, 1e-6));
        CHECK(near(shape->depth, 8, 0.01));
        CHECK(shape->dir.y < -0.999);
    }
    s.run.typed("ArrayHolePolar");
    s.run.input(dn::Input::pickedEdge(id, edge, ON_3dPoint::UnsetPoint));
    CHECK(s.run.active() && s.run.prompt().text.find("cylinder's own axis") != std::string::npos);
    s.run.input(dn::Input::enter());  // the cylinder's axis
    s.run.typed("8");
    s.run.typed("360");
    CHECK(!s.run.active());
    // 8 holes: each blind hole has a wall and a bottom.
    CHECK(brep()->IsSolid());
    CHECK(brep()->m_F.Count() == facesBefore + 7 * 2);
    // One at 45 degrees (on the side at (14.1, 14.1)): a ray in from there meets the hole's bottom, 8 deep.
    int at45 = 0;
    for (int i = 0; i < brep()->m_E.Count(); ++i) {
        const ON_BrepEdge& e = brep()->m_E[i];
        const ON_3dPoint m = e.PointAt(e.Domain().Mid());
        const ON_3dPoint c(20 * std::cos(ON_PI / 4), 20 * std::sin(ON_PI / 4), 20);
        if (m.DistanceTo(c) < 3) ++at45;
    }
    CHECK(at45 > 0);
}

// Through holes across a shaft: the place half a turn round is the same hole, left out and said so. More than two meet at
// the axis, which the solid boolean cannot join: the answer says to use blind holes.
TEST(b30_array_hole_polar_through_holes)
{
    Session s;
    const double tol = s.doc.absoluteTolerance();
    std::unique_ptr<ON_Brep> shaft(ON_BrepCylinder(ON_Cylinder(ON_Circle(ON_xy_plane, 20), 40), true, true));
    dn::HoleResult h = dn::roundHole(*shaft, ON_3dPoint(0, 20, 20), ON_3dVector(0, -1, 0), 3, 0, tol);
    CHECK(h.brep != nullptr);
    const dn::ObjectId id = s.doc.add(*h.brep);
    auto brep = [&] { return ON_Brep::Cast(s.doc.find(id)->geometry.get()); };
    int edge = -1;
    for (int i = 0; i < brep()->m_E.Count() && edge < 0; ++i) {
        const ON_3dPoint m = brep()->m_E[i].PointAt(brep()->m_E[i].Domain().Mid());
        if (std::abs(std::hypot(m.x, m.y) - 20) < 0.01 && m.y > 15 && std::abs(m.z - 20) < 2) edge = i;
    }
    CHECK(edge >= 0);
    const int faces = brep()->m_F.Count();
    s.run.typed("ArrayHolePolar");
    s.run.input(dn::Input::pickedEdge(id, edge, ON_3dPoint::UnsetPoint));
    s.run.typed("0,0,0");  // a point on the axis
    s.run.typed("2");
    s.run.typed("360");
    CHECK(!s.run.active());
    CHECK(s.saidSomething("0 holes made") && s.saidSomething("1 place was left out"));
    CHECK(brep()->IsSolid() && brep()->m_F.Count() == faces);
    // 8: they would cross at the axis.
    s.said.clear();
    s.run.typed("ArrayHolePolar");
    s.run.input(dn::Input::pickedEdge(id, edge, ON_3dPoint::UnsetPoint));
    s.run.input(dn::Input::enter());
    s.run.typed("8");
    s.run.typed("360");
    if (s.run.active()) {
        CHECK(s.saidSomething("use blind holes"));
        s.run.input(dn::Input::escape());
    }
}

// ArrayHolePolar says why an edge is refused (the self-test only saw the prompt again).
TEST(b30_array_hole_polar_says_why)
{
    Session s;
    CHECK(s.line("Box 0,0,0 10,10,0 10"));
    const dn::ObjectId id = s.last().id;
    s.run.typed("ArrayHolePolar");
    s.said.clear();
    s.run.input(dn::Input::pickedEdge(id, 0, ON_3dPoint::UnsetPoint));
    CHECK(s.run.active() && s.saidSomething("not on a hole"));
    s.said.clear();
    s.run.input(dn::Input::pickedFace(id, 0, ON_3dPoint::UnsetPoint));
    CHECK(s.saidSomething("That is a face"));
    s.run.input(dn::Input::escape());
}

// Row 10: get_object gives a dimension's value, an SDF object's own kind, the layer's and the object's lock state, and a
// sublayer's full name (Make2D's lines say their view); why an object cannot be selected.
TEST(b30_object_details_and_selectable)
{
    Session s;
    CHECK(s.line("Dim 0,0,0 25,0,0 12,5,0"));
    {
        const dn::Info d = dn::objectDetails(s.doc, s.last());
        CHECK(text(d, "dimension") == "linear" || text(d, "dimension") == "aligned");
        CHECK(near(number(d, "value"), 25, 1e-6));
        CHECK(text(d, "shows").find("25") != std::string::npos);
        CHECK(!flag(d, "locked") && flag(d, "layer_on") && !flag(d, "layer_locked"));
    }
    CHECK(s.line("SDFNew Shape=Sphere 0,0,0 5"));
    {
        const dn::Info d = dn::objectDetails(s.doc, s.last());
        CHECK(text(d, "kind") == "SDF");
        CHECK(d.get("sdf") != nullptr);
        CHECK(dn::objectKindName(*s.last().geometry) == "SDF");
    }
    // A locked layer, a sublayer.
    dn::Layer roof = s.doc.newLayer();
    roof.name = "Roof";
    roof.locked = true;
    const int roofAt = s.doc.addLayer(roof);
    dn::Layer sub = s.doc.newLayer();
    sub.name = "Visible";
    sub.parent = roofAt;
    const int subAt = s.doc.addLayer(sub);
    CHECK(s.line("Box 0,0,0 10,10,0 5"));
    const dn::ObjectId box = s.last().id;
    CHECK(s.doc.setObjectLayer(box, roofAt));
    {
        const dn::Info d = dn::objectDetails(s.doc, *s.doc.find(box));
        CHECK(flag(d, "layer_locked") && flag(d, "layer_on") && !flag(d, "locked") && !flag(d, "hidden"));
        CHECK(dn::notSelectableWhy(s.doc, *s.doc.find(box)).find("layer Roof is locked") != std::string::npos);
    }
    CHECK(s.doc.setObjectLayer(box, subAt));
    {
        const dn::Info d = dn::objectDetails(s.doc, *s.doc.find(box));
        CHECK(text(d, "layer") == "Visible" && text(d, "layer_path") == "Roof::Visible");
        CHECK(flag(d, "layer_locked"));  // its parent is locked
    }
    // The object's own lock.
    CHECK(s.line("Box 20,0,0 30,10,0 5"));
    const dn::ObjectId own = s.last().id;
    CHECK(dn::notSelectableWhy(s.doc, *s.doc.find(own)).empty());
    s.selectOnly(own);
    CHECK(s.line("Lock"));
    {
        const dn::Info d = dn::objectDetails(s.doc, *s.doc.find(own));
        CHECK(flag(d, "locked"));
        CHECK(dn::notSelectableWhy(s.doc, *s.doc.find(own)).find("it is locked") != std::string::npos);
    }
}

// list_faces / list_edges: near and normal filter a polysurface's parts too (they were for meshes and SubD only).
TEST(b30_list_faces_filters_on_polysurfaces)
{
    Session s;
    CHECK(s.line("Box 0,0,0 10,20,0 5"));
    const dn::Object& o = s.last();
    dn::PartsFilter up;
    up.normal = ON_3dVector(0, 0, 1);
    dn::Info r = dn::listFaces(s.doc, o, 0, dn::kMaxRows, up);
    const dn::Info* faces = r.get("faces");
    CHECK(faces && faces->list.size() == 1);
    if (faces && faces->list.size() == 1) {
        const dn::Info* n = faces->list[0].get("normal");
        CHECK(n && near(n->list[2].number, 1));
    }
    CHECK(near(number(r, "matched"), 1) && !text(r, "filter").empty());
    // near: nearest first, count kept.
    dn::PartsFilter close;
    close.near = ON_3dPoint(10, 10, 2.5);
    close.count = 2;
    r = dn::listFaces(s.doc, o, 0, dn::kMaxRows, close);
    faces = r.get("faces");
    CHECK(faces && faces->list.size() == 2);
    if (faces && faces->list.size() == 2) {
        const dn::Info* p = faces->list[0].get("point");
        CHECK(p && near(p->list[0].number, 10));  // the +X side first
        CHECK(number(faces->list[0], "distance") <= number(faces->list[1], "distance"));
    }
    // Edges: the 4 on top face up (their faces' normals averaged: within 45 degrees of +Z).
    dn::PartsFilter top;
    top.normal = ON_3dVector(0, 0, 1);
    top.angle = 50;
    r = dn::listEdges(s.doc, o, 0, dn::kMaxRows, top);
    const dn::Info* edges = r.get("edges");
    CHECK(edges && edges->list.size() == 4);
    // A bad normal is an error; no filter lists them all as before.
    dn::PartsFilter bad;
    bad.normal = ON_3dVector(0, 0, 0);
    CHECK(dn::listFaces(s.doc, o, 0, dn::kMaxRows, bad).get("error") != nullptr);
    r = dn::listFaces(s.doc, o);
    CHECK(r.get("faces")->list.size() == 6 && r.get("matched") == nullptr);
}

// Found out: SubDCylinder radius 30 gave a box 66.5 across in get_scene: that was the control net's (its points stand off
// the surface so the surface runs through radius 30). The box is now the smooth surface's; get_object gives the net's apart.
TEST(b30_subd_box_is_the_surface)
{
    Session s;
    CHECK(s.line("SubDCylinder AroundFaces=8 VerticalFaces=2 Caps=Yes 0,0,0 30 40"));
    const dn::Object& o = s.last();
    CHECK(ON_SubD::Cast(o.geometry.get()) != nullptr);
    const ON_BoundingBox box = dn::objectBox(s.doc, o);
    const double across = box.m_max.x - box.m_min.x;
    std::printf("  SubDCylinder r30: surface %.3f across, control net %.3f\n", across,
                o.geometry->BoundingBox().m_max.x - o.geometry->BoundingBox().m_min.x);
    CHECK(near(across, 60, 0.3));
    CHECK(near(box.m_max.z - box.m_min.z, 40, 0.3));
    const dn::Info d = dn::objectDetails(s.doc, o);
    const dn::Info* net = d.get("control_net_box");
    CHECK(net && net->get("size") && near(net->get("size")->list[0].number, 66.5, 0.2));
}

// Found out: SketchStairU's rails are there by default (Rails=Yes): two on each flight, RailHeight 900 over the nosings,
// so the box reaches 900 above the top riser; Rails=No leaves them out.
TEST(b30_sketch_stair_u_rails_by_default)
{
    Session s;
    CHECK(s.line("SketchStairU Riser=187.5 Risers1=8 Risers2=8 0,0,0 1000,0,0 Enter"));
    const ON_BoundingBox with = dn::objectBox(s.doc, s.last());
    std::printf("  SketchStairU 16 x 187.5: box height %.1f (rails), ", with.m_max.z - with.m_min.z);
    CHECK(near(with.m_max.z, 3000 + 900, 1));
    CHECK(s.line("SketchStairU Rails=No Riser=187.5 Risers1=8 Risers2=8 0,5000,0 1000,5000,0 Enter"));
    const ON_BoundingBox without = dn::objectBox(s.doc, s.last());
    std::printf("%.1f (Rails=No)\n", without.m_max.z - without.m_min.z);
    CHECK(near(without.m_max.z, 3000, 1));
    // Options may be remembered: one more run with Rails=Yes puts it back for the tests after this one.
    CHECK(s.line("SketchStairU Rails=Yes Riser=170 0,9000,0 1000,9000,0 Enter"));
}
