// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// SubD editing commands (docs/commands/subd_edit.md, section 5).
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <initializer_list>
#include <string>

#include "core/CommandRunner.h"
#include "core/File3dm.h"
#include "core/SubD.h"
#include "core/SubDEdit.h"
#include "core/SubDMirrorEdit.h"
#include "core/SubDSymmetry.h"
#include "core/SubDView.h"
#include "core/SubDNet.h"
#include "core/SubDPicking.h"
#include "core/commands/SubDCommands.h"
#include "testing.h"

namespace {

ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }

struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    Session()
    {
        run.onMessage([this](const std::string& m) { said += m + "\n"; });
        dn::SubDPrimitiveCommand::remembered(dn::PrimitiveShape::Kind::Box) = dn::SubDFaceCounts{};
        // Card 77N: Bridge and Bevel remember their Segments between runs, so a test run before (subd_organic's, a mug
        // handle's "Bridge 3") left its count to the bridges here: each test starts from one segment.
        for (const char* command : {"Bridge", "Bevel"}) {
            run.typed(command);
            if (run.active()) run.typed("Segments=1");
            if (run.active()) run.input(dn::Input::escape());
        }
        said.clear();
    }
    void type(std::initializer_list<const char*> words)
    {
        for (const char* w : words) run.typed(w);
    }
    dn::ObjectId box(int n = 1)
    {
        dn::SubDFaceCounts c;
        c.x = c.y = c.z = n;
        dn::SubDPrimitiveCommand::remembered(dn::PrimitiveShape::Kind::Box) = c;
        type({"SubDBox", "0,0,0", "4,4,0", "4"});
        return doc.objects().back().id;
    }
    const ON_SubD* subd(dn::ObjectId id) const
    {
        const dn::Object* o = doc.find(id);
        return o ? ON_SubD::Cast(o->geometry.get()) : nullptr;
    }
    // Picks the SubD's edges (or faces) whose two ends (or centre) pass the test.
    void pickEdges(dn::ObjectId id, const std::function<bool(const ON_3dPoint&, const ON_3dPoint&)>& take)
    {
        const ON_SubD* s = subd(id);
        const auto pts = dn::subdControlPoints(*s);
        for (const auto& [eid, ab] : dn::subdIndex(*s).edges)
            if (take(pts[size_t(ab.first)], pts[size_t(ab.second)])) doc.selectSubDPart({id, dn::SubDPartEdge, eid});
    }
    void pickFaces(dn::ObjectId id, const std::function<bool(const ON_3dPoint&, const ON_3dVector&)>& take)
    {
        const ON_SubD* s = subd(id);
        const dn::SubDNet net = dn::subdNet(*s);
        const dn::SubDIndex x = dn::subdIndex(*s);
        for (size_t f = 0; f < net.faces.size(); ++f)
            if (take(net.center(int(f)), net.normal(int(f)))) doc.selectSubDPart({id, dn::SubDPartFace, x.faceIds[f]});
    }
};

bool near(double a, double b) { return std::abs(a - b) < 1e-9; }
bool vertical(const ON_3dPoint& a, const ON_3dPoint& b) { return near(a.x, b.x) && near(a.y, b.y); }

}  // namespace

TEST(subd_edit_1_insert_edge)
{
    Session s;
    const dn::ObjectId id = s.box(1);
    const ON_SubD* sd = s.subd(id);
    const double before = dn::subdSurfaceMesh(*sd).BoundingBox().m_max.x;
    // A click halfway up a vertical edge: a ring of edges round the four sides.
    unsigned edge = 0;
    const auto pts = dn::subdControlPoints(*sd);
    for (const auto& [eid, ab] : dn::subdIndex(*sd).edges)
        if (vertical(pts[size_t(ab.first)], pts[size_t(ab.second)])) edge = eid;
    s.type({"InsertEdge"});
    CHECK(s.run.active() && s.run.prompt().subdParts == dn::SubDPickEdges);
    s.run.input(dn::Input::pickedEdge(id, int(edge), P(0, 0, 2)));
    s.run.input(dn::Input::enter());
    sd = s.subd(id);
    CHECK(sd && sd->FaceCount() == 10 && sd->IsSolid() && sd->IsValid());
    // "Harder": the smooth surface reaches further out toward the net.
    CHECK(dn::subdSurfaceMesh(*sd).BoundingBox().m_max.x > before + 1e-3);
    CHECK(s.doc.undo() && s.subd(id)->FaceCount() == 6);
    // InsertPoint: one more point on that edge, the faces either side five-sided.
    s.type({"InsertPoint"});
    s.run.input(dn::Input::pickedEdge(id, int(edge), P(0, 0, 1)));
    s.run.input(dn::Input::enter());
    CHECK(s.subd(id)->VertexCount() == 9 && s.subd(id)->IsValid());
    // InsertEdgering / InsertEdgeloop from picked edges.
    s.doc.undo();
    s.doc.selectSubDPart({id, dn::SubDPartEdge, edge});
    s.type({"InsertEdgering"});
    CHECK(s.subd(id)->FaceCount() == 10 && s.subd(id)->IsSolid());
}

TEST(subd_edit_2_extrude_face)
{
    Session s;
    const dn::ObjectId id = s.box(1);
    s.pickFaces(id, [](const ON_3dPoint&, const ON_3dVector& n) { return n.z > 0.9; });
    s.type({"ExtrudeSubD"});
    CHECK(s.run.active() && s.run.prompt().constrainTo);  // the handle along the face's normal
    s.type({"10"});
    const ON_SubD* sd = s.subd(id);
    CHECK(sd && sd->FaceCount() == 6 + 4 && sd->IsSolid() && sd->IsValid());
    CHECK(dn::subdSurfaceMesh(*sd).BoundingBox().m_max.z > 12);
    // The moved face stays picked; one undo step back.
    CHECK(s.doc.hasSubDParts());
    CHECK(s.doc.undo() && s.subd(id)->FaceCount() == 6);
}

TEST(subd_edit_3_bevel_edge)
{
    Session s;
    const dn::ObjectId id = s.box(2);
    // The edge across the top along x = 2 from the middle to the side y = 0.
    s.pickEdges(id, [](const ON_3dPoint& a, const ON_3dPoint& b) {
        return near(a.z, 4) && near(b.z, 4) && near(a.x, 2) && near(b.x, 2) && std::min(a.y, b.y) < 1e-9;
    });
    const int faces = s.subd(id)->FaceCount();
    s.type({"Bevel", "0.4"});
    const ON_SubD* sd = s.subd(id);
    CHECK(sd && sd->IsValid() && sd->IsSolid() && sd->FaceCount() > faces);
    // The rest is as it was: the bottom face's points did not move.
    int low = 0;
    for (const auto& p : dn::subdControlPoints(*sd)) low += near(p.z, 0);
    CHECK(low == 9);
}

TEST(subd_edit_4_bridge_tubes)
{
    // Two SubD tubes, one over the other, their facing open ends bridged: one closed... one tube.
    auto tube = [](double z0) {
        dn::SubDNet n;
        for (int k = 0; k < 2; ++k)
            for (int i = 0; i < 8; ++i) n.pts.push_back(P(3 * std::cos(i * ON_PI / 4), 3 * std::sin(i * ON_PI / 4), z0 + 2 * k));
        for (int i = 0; i < 8; ++i) n.faces.push_back({i, (i + 1) % 8, 8 + (i + 1) % 8, 8 + i});
        return dn::subdOfNet(n);
    };
    Session s;
    const dn::ObjectId a = s.doc.add(*tube(0)), b = s.doc.add(*tube(5));
    s.pickEdges(a, [](const ON_3dPoint& p, const ON_3dPoint& q) { return near(p.z, 2) && near(q.z, 2); });
    s.pickEdges(b, [](const ON_3dPoint& p, const ON_3dPoint& q) { return near(p.z, 5) && near(q.z, 5); });
    s.type({"Bridge", ""});  // then Enter at the segments step
    CHECK(s.doc.objects().size() == 1);
    const ON_SubD* sd = s.subd(a);
    CHECK(sd && sd->IsValid() && sd->FaceCount() == 24);
    // One tube: its only open edges are the two far ends.
    int open = 0;
    ON_SubDEdgeIterator eit(*sd);
    for (const ON_SubDEdge* e = eit.FirstEdge(); e; e = eit.NextEdge()) open += e->FaceCount() == 1;
    CHECK(open == 16);
    // Fill both ends: closed.
    s.doc.clearPointSelection();
    s.pickEdges(a, [](const ON_3dPoint& p, const ON_3dPoint& q) { return (near(p.z, 0) && near(q.z, 0)) || (near(p.z, 7) && near(q.z, 7)); });
    s.type({"Fill"});
    sd = s.subd(a);
    CHECK(sd && sd->IsValid() && sd->IsSolid());
    CHECK(s.doc.undo() && !s.subd(a)->IsSolid());
}

TEST(subd_edit_6_crease)
{
    Session s;
    const dn::ObjectId id = s.box(2);
    // The loop round the top's edge made creases: sharper (the surface reaches higher at the rim).
    const double before = dn::meshFacesArea(dn::subdSurfaceMesh(*s.subd(id)));
    s.pickEdges(id, [](const ON_3dPoint& a, const ON_3dPoint& b) {
        return near(a.z, 4) && near(b.z, 4) && (near(a.x, b.x) ? (near(a.x, 0) || near(a.x, 4)) : (near(a.y, 0) || near(a.y, 4)));
    });
    CHECK(dn::partsByObject(s.doc, dn::SubDPickEdges)[id].size() == 8);
    s.type({"Crease"});
    const ON_SubD* sd = s.subd(id);
    int creases = 0;
    ON_SubDEdgeIterator eit(*sd);
    for (const ON_SubDEdge* e = eit.FirstEdge(); e; e = eit.NextEdge()) creases += e->IsCrease();
    CHECK(creases == 8 && sd->IsValid());
    CHECK(dn::meshFacesArea(dn::subdSurfaceMesh(*sd)) > before + 0.1);
    // RemoveCrease on the same edges: smooth again, as before.
    s.type({"RemoveCrease"});
    sd = s.subd(id);
    creases = 0;
    ON_SubDEdgeIterator e2(*sd);
    for (const ON_SubDEdge* e = e2.FirstEdge(); e; e = e2.NextEdge()) creases += e->IsCrease();
    CHECK(creases == 0 && std::abs(dn::meshFacesArea(dn::subdSurfaceMesh(*sd)) - before) < 1e-9);
}

TEST(subd_edit_7_more_commands)
{
    Session s;
    const dn::ObjectId id = s.box(2);
    // MergeFaces: the top's four faces into one.
    s.pickFaces(id, [](const ON_3dPoint& c, const ON_3dVector&) { return c.z > 3.9; });
    s.type({"MergeFaces"});
    CHECK(s.subd(id)->FaceCount() == 21 && s.subd(id)->IsSolid());
    s.doc.undo();
    // subdivide the whole object: four times the faces, the same smooth surface.
    const ON_Mesh limit = dn::subdSurfaceMesh(*s.subd(id), 3);
    s.doc.clearPointSelection();
    s.doc.setSelection({id});
    s.type({"subdivide"});
    CHECK(s.subd(id)->FaceCount() == 96);
    const ON_Mesh limit2 = dn::subdSurfaceMesh(*s.subd(id), 2);
    CHECK(std::abs(limit.BoundingBox().m_max.z - limit2.BoundingBox().m_max.z) < 1e-6);
    s.doc.undo();
    // SubDExpandEdges: a narrow loop either side of the middle loop.
    s.doc.clearSelection();
    s.pickEdges(id, [](const ON_3dPoint& a, const ON_3dPoint& b) { return near(a.z, 2) && near(b.z, 2); });
    s.type({"SubDExpandEdges"});
    CHECK(s.subd(id)->FaceCount() == 24 + 16 && s.subd(id)->IsSolid());
    s.doc.undo();
    // AlignVertices: three points of the top put on a line.
    s.doc.clearPointSelection();
    const ON_SubD* sd = s.subd(id);
    const auto pts = dn::subdControlPoints(*sd);
    const dn::SubDIndex x = dn::subdIndex(*sd);
    for (size_t i = 0; i < pts.size(); ++i)
        if (near(pts[i].z, 4) && near(pts[i].y, 2)) s.doc.selectSubDPart({id, dn::SubDPartVertex, x.vertexIds[i]});
    s.type({"AlignVertices", "Target=Line"});
    CHECK(s.subd(id)->IsValid());
    // OffsetSubD Solid: a new object, a shell of two layers.
    s.doc.clearPointSelection();
    s.doc.setSelection({id});
    s.type({"OffsetSubD", "Solid=Yes", "0.5"});
    CHECK(s.doc.objects().size() == 2);
    const ON_SubD* shell = s.subd(s.doc.objects().back().id);
    CHECK(shell && shell->FaceCount() == 48 && shell->IsValid());
    // SingleSubDface: one face from four points.
    s.type({"SingleSubDface", "10,0,0", "14,0,0", "14,4,0", "10,4,0"});
    s.run.input(dn::Input::enter());
    const ON_SubD* face = s.subd(s.doc.objects().back().id);
    CHECK(face && face->FaceCount() == 1 && face->IsValid());
    // AppendtoSubD: the face joined into the box's SubD.
    const dn::ObjectId faceId = s.doc.objects().back().id;
    s.doc.setSelection({id});  // picked first: the one added to
    s.doc.select(faceId);
    s.type({"AppendtoSubD"});
    CHECK(!s.doc.find(faceId) && s.subd(id)->FaceCount() == 25);
    // RepairSubD on a healthy SubD: nothing to repair.
    s.doc.setSelection({id});
    s.said.clear();
    s.type({"RepairSubD"});
    if (s.said.find("nothing to repair") == std::string::npos) std::printf("  repair said: %s\n", s.said.c_str());
    CHECK(s.said.find("nothing to repair") != std::string::npos);
    // Stitch: two open tubes end to end become one.
    auto tube = [](double z0) {
        dn::SubDNet n;
        for (int k = 0; k < 2; ++k)
            for (int i = 0; i < 4; ++i) n.pts.push_back(P(20 + std::cos(i * ON_PI / 2), std::sin(i * ON_PI / 2), z0 + k));
        for (int i = 0; i < 4; ++i) n.faces.push_back({i, (i + 1) % 4, 4 + (i + 1) % 4, 4 + i});
        return dn::subdOfNet(n);
    };
    const dn::ObjectId t1 = s.doc.add(*tube(0)), t2 = s.doc.add(*tube(1.01));
    s.doc.clearSelection();
    s.pickEdges(t1, [](const ON_3dPoint& p, const ON_3dPoint& q) { return near(p.z, 1) && near(q.z, 1); });
    s.pickEdges(t2, [](const ON_3dPoint& p, const ON_3dPoint& q) { return near(p.z, 1.01) && near(q.z, 1.01); });
    s.type({"Stitch"});
    if (s.doc.find(t2)) std::printf("  stitch said: %s\n", s.said.c_str());
    CHECK(!s.doc.find(t2) && s.subd(t1) && s.subd(t1)->FaceCount() == 8 && s.subd(t1)->VertexCount() == 12);
}

TEST(subd_edit_8_save_round_trip)
{
    Session s;
    const dn::ObjectId id = s.box(1);
    s.pickFaces(id, [](const ON_3dPoint&, const ON_3dVector& n) { return n.z > 0.9; });
    s.type({"ExtrudeSubD", "3"});
    const auto pts = dn::subdControlPoints(*s.subd(id));
    const std::string path = (std::filesystem::temp_directory_path() / "dnurbs_subd_edit.3dm").string();
    CHECK(dn::write3dm(s.doc, path));
    dn::Document back;
    CHECK(dn::read3dm(back, path));
    const ON_SubD* r = back.objects().size() == 1 ? ON_SubD::Cast(back.objects().front().geometry.get()) : nullptr;
    CHECK(r && r->FaceCount() == 10 && r->IsSolid() && dn::subdControlPoints(*r) == pts);
    std::filesystem::remove(path);
}

// The user (2026-11-14): closed SubD boxes have no open edges; Bridge takes a face on each. The faces are taken out and
// the two openings joined: one closed SubD.
TEST(subd_edit_bridge_two_faces_of_two_boxes)
{
    Session s;
    const dn::ObjectId a = s.box(1);
    s.type({"SubDBox", "10,0,0", "14,4,0", "4"});
    const dn::ObjectId b = s.doc.objects().back().id;
    s.doc.clearSelection();
    s.pickFaces(a, [](const ON_3dPoint& c, const ON_3dVector& n) { return near(c.x, 4) && n.x > 0.9; });
    s.pickFaces(b, [](const ON_3dPoint& c, const ON_3dVector& n) { return near(c.x, 10) && n.x < -0.9; });
    s.type({"Bridge", ""});  // then Enter at the segments step
    std::printf("    said: %s", s.said.c_str());
    CHECK(s.doc.objects().size() == 1);
    const ON_SubD* sd = s.subd(a);
    CHECK(sd && sd->IsValid() && sd->IsSolid() && sd->FaceCount() == 14);
    CHECK(s.doc.undo() && s.doc.objects().size() == 2);
    (void)b;
}

// Two faces of one box (top and bottom): a hole through it.
TEST(subd_edit_bridge_two_faces_of_one_box)
{
    Session s;
    const dn::ObjectId a = s.box(3);
    s.doc.clearSelection();
    s.pickFaces(a, [](const ON_3dPoint& c, const ON_3dVector& n) { return near(c.x, 2) && near(c.y, 2) && std::abs(n.z) > 0.9; });
    s.type({"Bridge", ""});  // then Enter at the segments step
    const ON_SubD* sd = s.subd(a);
    CHECK(sd && sd->IsValid() && sd->IsSolid() && sd->FaceCount() == 54 - 2 + 4);
}

// The user (2026-11-14): Bridge with segments. After picking, a number sets the segments (with a preview) and Enter makes
// it: two boxes' facing faces bridged with 3 segments give 3 rings of 4 faces.
TEST(subd_edit_bridge_segments_step)
{
    Session s;
    const dn::ObjectId a = s.box(1);
    s.type({"SubDBox", "10,0,0", "14,4,0", "4"});
    s.doc.clearSelection();
    s.pickFaces(a, [](const ON_3dPoint& c, const ON_3dVector& n) { return near(c.x, 4) && n.x > 0.9; });
    s.pickFaces(s.doc.objects().back().id, [](const ON_3dPoint& c, const ON_3dVector& n) { return near(c.x, 10) && n.x < -0.9; });
    s.type({"Bridge"});
    CHECK(s.run.active());                              // waiting for the segments
    CHECK(!s.run.preview(ON_3dPoint::UnsetPoint).shapes.empty());  // the bridge shows
    s.type({"3", ""});
    CHECK(!s.run.active() && s.doc.objects().size() == 1);
    const ON_SubD* sd = s.subd(a);
    CHECK(sd && sd->IsSolid() && sd->FaceCount() == 10 + 12);
    s.type({"Bridge", "Segments=1"});  // put back for the other tests
    s.run.input(dn::Input::escape());
}

// The user (2026-11-14): InsertEdgeloop at some places dropped a Reflect symmetry ("the change broke its symmetry"). The
// loop's side is now chosen before the mirror copies are added, so the copy is cut on the mirrored side. Every edge on
// the box's side face at x = 0 tried in turn: the symmetry is kept each time.
TEST(subd_edit_insert_edgeloop_keeps_reflect)
{
    for (int pick = 0;; ++pick) {
        Session s;
        const dn::ObjectId id = s.box(2);
        s.doc.setSelection({id});
        s.type({"Reflect", "2,0,0", "2,1,0"});  // the plane x = 2
        CHECK(dn::subdSymmetry(*s.subd(id)).IsSet());
        s.doc.clearSelection();
        // A top face on one side extruded (its mirror twin with it): the walls round the twin are made in the other
        // turning order, which is what put the old side choice wrong.
        s.pickFaces(id, [](const ON_3dPoint& c, const ON_3dVector& n) { return near(c.x, 1) && near(c.y, 1) && n.z > 0.9; });
        s.type({"ExtrudeSubD", "Mode=Individual", "2"});
        CHECK(dn::subdSymmetry(*s.subd(id)).IsSet());
        s.doc.clearSelection();
        s.doc.clearPointSelection();
        s.doc.setSubDParts({});
        int k = 0;
        bool picked = false;
        s.pickEdges(id, [&](const ON_3dPoint& a, const ON_3dPoint& b) {
            // The walls' upright edges on this side.
            const bool take = a.x < 1.99 && b.x < 1.99 && near(a.x, b.x) && near(a.y, b.y) && a.z > 3.9 && b.z > 3.9 &&
                              k++ == pick;
            picked = picked || take;
            return take;
        });
        if (!picked) break;
        s.said.clear();
        s.type({"InsertEdgeloop"});
        const ON_SubD* sd = s.subd(id);
        CHECK(sd && sd->IsValid());
        CHECK(s.said.find("broke its symmetry") == std::string::npos);
        CHECK(dn::subdSymmetry(*sd).IsSet());
        if (s.said.find("broke") != std::string::npos) std::printf("    edge %d: %s", pick, s.said.c_str());
    }
}

// Symmetry editing (Sym X) and InsertEdge: the partner edge across x = 0 is cut at the mirrored place.
TEST(subd_edit_insert_edge_mirror_edit)
{
    Session s;
    s.type({"SubDBox", "-4,-2,0", "4,2,0", "4"});
    const dn::ObjectId id = s.doc.objects().back().id;
    dn::MirrorEditState st = dn::mirrorEdit();
    const dn::MirrorEditState was = st;
    st.axis = dn::MirrorAxis::X;
    dn::setMirrorEdit(st);
    // The top edge along x on the -x half, cut at a quarter from its outer end.
    const ON_SubD* sd = s.subd(id);
    const auto pts = dn::subdControlPoints(*sd);
    unsigned edge = 0;
    ON_3dPoint a, b;
    for (const auto& [eid, ab] : dn::subdIndex(*sd).edges) {
        const ON_3dPoint p = pts[size_t(ab.first)], q = pts[size_t(ab.second)];
        if (near(p.z, 4) && near(q.z, 4) && near(p.y, -2) && near(q.y, -2) && p.x < 0.1 && q.x < 0.1) edge = eid, a = p, b = q;
    }
    CHECK(edge != 0);
    s.type({"InsertEdge", "Type=Single"});
    dn::Input in = dn::Input::pickedEdge(id, int(edge), ON_3dPoint(-3, -2, 4));
    s.run.input(in);
    s.run.input(dn::Input::enter());
    // A point at x = -3 and its twin at x = 3 on the front top edge.
    bool left = false, right = false;
    for (const ON_3dPoint& p : dn::subdControlPoints(*s.subd(id))) {
        if (std::abs(p.x + 3) < 1e-6 && near(p.y, -2) && near(p.z, 4)) left = true;
        if (std::abs(p.x - 3) < 1e-6 && near(p.y, -2) && near(p.z, 4)) right = true;
    }
    CHECK(left && right);
    dn::setMirrorEdit(was);
    (void)a, (void)b;
}

// 2026-12-01 (the user: SubD Tools' Inset did nothing on a SubD): faces picked in face mode, then Inset and a width,
// get a ring of faces round them, the SubD stays closed, one undo step back. Two regions are inset apart.
TEST(subd_edit_inset_picked_faces)
{
    Session s;
    const dn::ObjectId id = s.box(1);
    s.pickFaces(id, [](const ON_3dPoint&, const ON_3dVector& n) { return n.z > 0.9; });
    s.type({"Inset"});
    CHECK(s.run.active() && s.run.prompt().text.find("SubD") != std::string::npos);
    s.type({"1"});
    CHECK(!s.run.active());
    const ON_SubD* sd = s.subd(id);
    CHECK(sd && sd->FaceCount() == 6 + 4 && sd->IsSolid() && sd->IsValid());
    CHECK(s.said.find("inset in 1 region") != std::string::npos);
    CHECK(s.doc.undo() && s.subd(id)->FaceCount() == 6);

    // Top and bottom: two regions, a ring each.
    Session t;
    const dn::ObjectId id2 = t.box(1);
    t.pickFaces(id2, [](const ON_3dPoint&, const ON_3dVector& n) { return std::fabs(n.z) > 0.9; });
    t.type({"Inset", "0.5"});
    CHECK(t.subd(id2) && t.subd(id2)->FaceCount() == 6 + 8 && t.subd(id2)->IsSolid());

    // No faces picked on a SubD: Inset asks for polysurface faces or a SubD's (card 77P: clicked here, no mode to change).
    Session u;
    const dn::ObjectId id3 = u.box(1);
    u.doc.select(id3);
    u.type({"Inset"});
    CHECK(u.run.active() && u.run.prompt().pickFaces && u.run.prompt().subdParts == dn::SubDPickFaces);
    u.run.input(dn::Input::picked(ON_3dPoint(2, 2, 4)));
    CHECK(u.said.find("face of a SubD") != std::string::npos);
}

// 2026-12-01 (the user: the SubD panel's Extrude Individual still extruded adjacent faces as one region): the panel's
// choices go into the shared option store (rememberOption); ExtrudeSubD and SubDSplit / SubDLoopCut read them.
TEST(subd_edit_panel_options_reach_the_commands)
{
    auto twoTopFaces = [](const ON_3dPoint& c, const ON_3dVector& n) { return n.z > 0.9 && c.y < 2; };
    {
        Session s;
        const dn::ObjectId id = s.box(2);
        dn::rememberOption("ExtrudeSubD", "Mode", "Individual");  // what the panel's Individual button does
        s.pickFaces(id, twoTopFaces);
        s.type({"ExtrudeSubD", "1"});
        CHECK(s.subd(id) && s.subd(id)->FaceCount() == 24 + 8 && s.subd(id)->IsSolid());  // each face its own four sides
        CHECK(s.said.find("faces joined edge to edge go together") == std::string::npos);
    }
    {
        Session s;
        const dn::ObjectId id = s.box(2);
        dn::rememberOption("ExtrudeSubD", "Mode", "Region");
        s.pickFaces(id, twoTopFaces);
        s.type({"ExtrudeSubD", "1"});
        CHECK(s.subd(id) && s.subd(id)->FaceCount() == 24 + 6);  // the two together: one ring of six sides
    }
    {
        Session s;
        s.box(2);
        dn::rememberOption("SubDSplit", "Direction", "Vertical");
        s.type({"SubDSplit"});
        bool vertical = false;
        for (const auto& o : s.run.prompt().options) vertical = vertical || (o.name == "Direction" && o.value == "Vertical");
        CHECK(vertical);
        s.run.input(dn::Input::escape());
        dn::rememberOption("SubDSplit", "Direction", "Auto");
        dn::rememberOption("SubDLoopCut", "Direction", "Auto");
    }
    // Typed in the command, the choice goes back to the panel's store.
    {
        Session s;
        s.box(1);
        s.type({"ExtrudeSubD", "Mode=Individual"});
        CHECK(dn::rememberedOption("ExtrudeSubD", "Mode") == "Individual");
        s.run.input(dn::Input::escape());
        s.type({"ExtrudeSubD", "Mode=Region"});
        s.run.input(dn::Input::escape());
        CHECK(dn::rememberedOption("ExtrudeSubD", "Mode") == "Region");
    }
}

// The user, 2026-12-13: changing an edge's direction was a chore. The mouse pulls it out past the edge or up.
TEST(subd_edit_open_edges_follow_the_mouse)
{
    auto flat = [](Session& s) {
        s.type({"SubDPlane", "0,0,0", "4,4,0"});
        CHECK(!s.run.active());
        const dn::ObjectId id = s.doc.objects().back().id;
        s.doc.clearSelection();
        s.pickEdges(id, [](const ON_3dPoint& a, const ON_3dPoint& b) { return a.x > 3.99 && b.x > 3.99; });
        s.type({"ExtrudeSubD"});
        return id;
    };
    auto box = [](Session& s, dn::ObjectId id) {
        ON_BoundingBox b;
        for (const auto& p : dn::subdNet(*s.subd(id)).pts) b.Set(p, true);
        return b;
    };
    {  // a number alone: up, as ever
        Session s;
        const auto id = flat(s);
        CHECK(s.run.prompt().constrainTo && s.run.prompt().constrainOr.size() == 1 && s.run.prompt().tabTyped == "Direction=Normal");
        s.type({"3"});
        CHECK(std::abs(std::abs(box(s, id).Diagonal().z) - 3) < 1e-9 && std::abs(box(s, id).m_max.x - 4) < 1e-9);
    }
    {  // pulled outwards, then a number; and a click
        Session s;
        const auto id = flat(s);
        s.run.preview(P(6, 2, 0));
        s.type({"3"});
        CHECK(std::abs(box(s, id).m_max.x - 7) < 1e-9 && box(s, id).Diagonal().z < 1e-9);
        Session t;
        const auto id2 = flat(t);
        t.run.input(dn::Input::picked(P(6, 2, 0)));
        CHECK(std::abs(box(t, id2).m_max.x - 6) < 1e-9 && box(t, id2).Diagonal().z < 1e-9);
    }
    {  // pulled down: a number goes down
        Session s;
        const auto id = flat(s);
        s.run.preview(P(4, 2, -2));
        s.type({"3"});
        CHECK(std::abs(box(s, id).m_min.z + 3) < 1e-9);
    }
    for (const char* d : {"Outward", "X"}) {
        Session s;
        const auto id = flat(s);
        s.type({(std::string("Direction=") + d).c_str(), "2"});
        CHECK(std::abs(box(s, id).m_max.x - 6) < 1e-9 && box(s, id).Diagonal().z < 1e-9);
    }
    Session s;  // Tab goes round; and back to Auto for who runs next
    flat(s);
    for (const char* d : {"Normal", "Outward", "X", "Y", "Z", "Free", "Auto"}) {
        s.run.typed(s.run.prompt().tabTyped);
        for (const auto& o : s.run.prompt().options)
            if (o.name == "Direction") CHECK(o.value == d);
    }
    s.run.input(dn::Input::escape());
}

// The user, 2026-12-13: a polygon with corners that turn inwards was filled past its own edge there.
TEST(subd_edit_polygon_turning_inwards)
{
    auto area = [](const ON_Mesh& m) {
        double a = 0;
        for (int f = 0; f < m.FaceCount(); ++f) {
            const auto& F = m.m_F[f];
            a += 0.5 * ON_CrossProduct(m.Vertex(F.vi[1]) - m.Vertex(F.vi[0]), m.Vertex(F.vi[2]) - m.Vertex(F.vi[0])).Length();
            if (F.IsQuad()) a += 0.5 * ON_CrossProduct(m.Vertex(F.vi[2]) - m.Vertex(F.vi[0]), m.Vertex(F.vi[3]) - m.Vertex(F.vi[0])).Length();
        }
        return a;
    };
    const std::vector<std::vector<ON_3dPoint>> shapes = {
        {P(0, 0), P(10, 0), P(10, 10), P(8, 1), P(0, 10)},                  // a deep notch
        {P(0, 0), P(10, 0), P(2, 2), P(0, 10)},                             // four corners, one inwards
        {P(0, 10), P(2, 2), P(10, 0), P(0, 0)},                             // the other way round
        {P(0, 0), P(4, 3), P(8, 0), P(12, 3), P(16, 0), P(16, 10), P(0, 10)}};  // two notches
    for (const auto& q : shapes) {
        double want = 0;
        for (size_t i = 0; i < q.size(); ++i) want += 0.5 * (q[i].x * q[(i + 1) % q.size()].y - q[(i + 1) % q.size()].x * q[i].y);
        want = std::abs(want);
        Session s;
        s.type({"SingleSubDface", "Corners=Sharp"});
        for (const auto& p : q) s.run.input(dn::Input::picked(p));
        s.run.input(dn::Input::enter());
        const ON_SubD* sd = ON_SubD::Cast(s.doc.objects().back().geometry.get());
        CHECK(sd && sd->IsValid() && sd->FaceCount() > 1);
        if (!sd) continue;
        CHECK(std::abs(area(dn::subdControlNetMesh(*sd)) - want) < 1e-6 * want && std::abs(area(dn::subdSurfaceMesh(*sd)) - want) < 1e-3 * want);
        // Round corners (the user, 2026-12-14: the smooth form looked the same): smaller, nowhere folded over.
        s.type({"SingleSubDface", "Corners=Round"});
        for (const auto& p : q) s.run.input(dn::Input::picked(p));
        s.run.input(dn::Input::enter());
        const ON_SubD* round = ON_SubD::Cast(s.doc.objects().back().geometry.get());
        CHECK(round && round->IsValid());
        if (round) {
            const ON_Mesh m = dn::subdSurfaceMesh(*round);
            double up = 0;
            for (int f = 0; f < m.FaceCount(); ++f) {
                const auto& F = m.m_F[f];
                up += 0.5 * ON_CrossProduct(m.Vertex(F.vi[1]) - m.Vertex(F.vi[0]), m.Vertex(F.vi[2]) - m.Vertex(F.vi[0])).z;
                if (F.IsQuad()) up += 0.5 * ON_CrossProduct(m.Vertex(F.vi[2]) - m.Vertex(F.vi[0]), m.Vertex(F.vi[3]) - m.Vertex(F.vi[0])).z;
            }
            CHECK(std::abs(area(dn::subdControlNetMesh(*round)) - want) < 1e-6 * want && area(m) < 0.97 * want);
            CHECK(area(m) - std::abs(up) < 1e-3 * want);
        }
        // One face of them all (made before, or by Merge): drawn right in the box form too.
        dn::SubDNet net;
        net.pts = q;
        net.faces.emplace_back();
        for (size_t i = 0; i < q.size(); ++i) net.faces[0].push_back(int(i)), net.corners.insert(int(i));
        const auto one = dn::subdOfNet(net, nullptr, nullptr);
        CHECK(one && std::abs(area(dn::subdControlNetMesh(*one)) - want) < 1e-6 * want);
    }
}

// The user, 2026-12-14: with the SubD panel's level at 0 (kept from an earlier day) Tab said "shown smooth" and all stayed boxes.
TEST(subd_edit_toggle_at_level_0_shows_smooth)
{
    const dn::SubDView before = dn::subdView();
    for (bool flat : {false, true}) {
        dn::setSubDView({});
        Session s;
        s.type({"SubDBox", "0,0,0", "10,10,0", "10"});
        if (flat) s.type({"SubDDisplayToggle"});
        dn::SubDView v;
        v.level = 0;
        dn::setSubDView(v);
        auto drawn = [&] { return dn::subdDrawnSmooth(*ON_SubD::Cast(s.doc.objects().back().geometry.get())); };
        CHECK(!drawn());
        s.type({"SubDDisplayToggle"});
        CHECK(drawn() && dn::subdView().level == -1);
        s.type({"SubDDisplayToggle"});
        CHECK(!drawn());
        s.type({"SubDDisplayToggle"});
        CHECK(drawn());
    }
    dn::setSubDView(before);
}

// The user, 2026-12-14: a cylinder's side bridged to a box, its caps drawn out: the caps' creases stayed behind as hard lines.
TEST(subd_edit_creases_go_along_and_bridges_are_smooth)
{
    auto at = [](const dn::SubDNet& n) {  // creases by height
        std::map<int, int> z;
        for (const auto& [a, b] : n.creases) {
            const double za = n.pts[size_t(a)].z, zb = n.pts[size_t(b)].z;
            ++z[std::abs(za - zb) < 1e-9 ? int(std::lround(za)) : -1];
        }
        return z;
    };
    dn::PrimitiveShape c;
    c.kind = dn::PrimitiveShape::Kind::Cylinder;
    c.circle = ON_Circle(ON_xy_plane, 10);
    c.height = 20;
    dn::SubDFaceCounts n;
    n.vertical = 2;
    const auto s = dn::subdForShape(c, n);
    CHECK(s != nullptr);
    if (!s) return;
    const dn::SubDNet net = dn::subdNet(*s);
    std::vector<int> cap, side;
    for (size_t f = 0; f < net.faces.size(); ++f) {
        if (net.normal(int(f)).z > 0.9) cap.push_back(int(f));
        if (net.normal(int(f)).x > 0.9) side.push_back(int(f));
    }
    CHECK(at(net)[20] == 8 && at(net)[0] == 8);
    auto drawn = net;  // the cap up: its crease with it
    dn::extrudeFaces(drawn, cap, 5, ON_3dVector(0, 0, 15), nullptr);
    auto z = at(drawn);
    CHECK(z[35] == 8 && z[20] == 0 && z[0] == 8 && z[-1] == 0 && dn::subdOfNet(drawn));
    auto in = net;  // pushed in: a crease at both
    dn::extrudeFaces(in, cap, 5, ON_3dVector(0, 0, -5), nullptr);
    z = at(in);
    CHECK(z[15] == 8 && z[20] == 8);
    // A box with every edge a crease stays one, longer.
    dn::SubDNet box;
    for (int i = 0; i < 8; ++i) box.pts.push_back(P((i & 1) ? 10 : 0, (i & 2) ? 10 : 0, (i & 4) ? 10 : 0));
    box.faces = {{0, 2, 3, 1}, {4, 5, 7, 6}, {0, 1, 5, 4}, {2, 6, 7, 3}, {0, 4, 6, 2}, {1, 3, 7, 5}};
    for (const auto& [e, k] : box.edges()) box.creases.insert(e);
    for (int i = 0; i < 8; ++i) box.corners.insert(i);
    dn::extrudeFaces(box, {1}, 5, ON_3dVector(0, 0, 5), nullptr);
    const auto longer = dn::subdOfNet(box);
    CHECK(box.creases.size() == 16 && box.corners.size() == 8 && longer);
    if (longer) {
        const ON_Mesh m = dn::subdSurfaceMesh(*longer);
        CHECK(std::abs(dn::meshFacesArea(m) - 800) < 1e-6 * 800);
    }
    // The bridge: no crease along either opening.
    Session t;
    t.type({"SubDCylinder", "AroundFaces=8", "VerticalFaces=2", "Caps=Yes", "0,0,0", "10", "20"});
    t.type({"SubDCylinder", "AroundFaces=8", "VerticalFaces=2", "Caps=Yes", "50,0,0", "10", "20"});
    CHECK(t.doc.objects().size() == 2);
    dn::SubDNet a = dn::subdNet(*ON_SubD::Cast(t.doc.objects()[0].geometry.get()));
    const int off = a.append(dn::subdNet(*ON_SubD::Cast(t.doc.objects()[1].geometry.get())));
    std::vector<dn::EdgeChain> loops;
    for (const bool second : {false, true}) {
        std::vector<int> f2;
        double best = -2;
        for (size_t f = 0; f < a.faces.size(); ++f) {
            if ((a.faces[f][0] >= off) != second) continue;
            const double x = (second ? -1 : 1) * (a.normal(int(f)) * ON_3dVector(1, 0.3, 0));
            if (x > best + 1e-9) best = x, f2 = {int(f)};
            else if (x > best - 1e-9) f2.push_back(int(f));
        }
        CHECK(f2.size() == 2);
        std::vector<std::vector<int>> kept;
        std::vector<std::pair<int, int>> round;
        std::map<std::pair<int, int>, int> uses;
        for (int f : f2)
            for (size_t i = 0; i < a.faces[size_t(f)].size(); ++i) ++uses[dn::SubDNet::key(a.faces[size_t(f)][i], a.faces[size_t(f)][(i + 1) % 4])];
        for (const auto& [e, k] : uses)
            if (k == 1) round.push_back(e);
        for (size_t f = 0; f < a.faces.size(); ++f)
            if (int(f) != f2[0] && int(f) != f2.back()) kept.push_back(a.faces[f]);
        a.faces = kept;
        for (const auto& l : dn::openEdgeChains(a, round)) loops.push_back(l);
    }
    CHECK(loops.size() == 2 && a.creases.size() == 32);
    if (loops.size() != 2) return;
    CHECK(dn::bridgeChains(a, loops[0], loops[1], 1).size() == 6 && a.creases.size() == 28);
    for (const auto& l : loops)
        for (size_t i = 0; i < l.pts.size(); ++i) CHECK(!a.isCrease(l.pts[i], l.pts[(i + 1) % l.pts.size()]));
    CHECK(dn::subdOfNet(a) != nullptr);
}

// The user, 2026-12-14: shown flat, the face under the mouse was not the one picked: a face turning inwards is drawn in
// several pieces, and the list of which face each piece is of went on as if it were one.
TEST(subd_edit_flat_faces_are_picked_where_they_are_drawn)
{
    using namespace dn;
    SubDNet net;
    for (const auto& p : {ON_3dPoint(0, 0, 0), ON_3dPoint(10, 0, 0), ON_3dPoint(3, 3, 0), ON_3dPoint(0, 10, 0), ON_3dPoint(20, 0, 0), ON_3dPoint(20, 10, 0), ON_3dPoint(10, 10, 0)}) net.pts.push_back(p);
    net.faces = {{0, 1, 2, 3}, {1, 4, 5, 6}};  // the first turns inwards at its third corner
    std::string why;
    std::shared_ptr<ON_SubD> s = subdOfNet(net, nullptr, &why);
    CHECK(s);
    if (!s) return;
    s->SetSubDAppearance(ON_SubDComponentLocation::ControlNet);
    const auto shown = cachedSubDShown(std::shared_ptr<const ON_Geometry>(s));
    CHECK(shown && shown->mesh.FaceCount() == 3 && shown->faceOwner.size() == 3);
    if (!shown || shown->faceOwner.size() != 3) return;
    for (int i = 0; i < 3; ++i) {
        const ON_MeshFace& F = shown->mesh.m_F[i];
        const ON_3dPoint c = (ON_3dPoint(shown->mesh.m_V[F.vi[0]]) + ON_3dPoint(shown->mesh.m_V[F.vi[1]]) + ON_3dPoint(shown->mesh.m_V[F.vi[2]])) / 3;
        const ON_SubDFace* f = s->FaceFromId(shown->faceOwner[size_t(i)]);
        double right = 0;
        for (unsigned k = 0; f && k < 4; ++k) right = std::max(right, f->Vertex(k)->ControlNetPoint().x);
        CHECK(f && (c.x > 10) == (right > 15));
    }
}
