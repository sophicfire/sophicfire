// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Symmetry editing and SubDMirrorCopy (docs/commands/subd_symmetry_edit.md, section 5).
#include <cmath>
#include <cstdio>
#include <functional>
#include <initializer_list>
#include <string>

#include "core/CommandRunner.h"
#include "core/SubD.h"
#include "core/SubDEdit.h"
#include "core/SubDMirrorEdit.h"
#include "core/SubDNet.h"
#include "core/SubDPicking.h"
#include "core/SubDView.h"
#include "core/commands/SubDCommands.h"
#include "testing.h"

namespace {

ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
bool near(double a, double b, double tol = 1e-9) { return std::abs(a - b) < tol; }

struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    Session()
    {
        run.onMessage([this](const std::string& m) { said += m + "\n"; });
        dn::setMirrorEdit({});
    }
    ~Session() { dn::setMirrorEdit({}); }
    void type(std::initializer_list<const char*> words)
    {
        for (const char* w : words) run.typed(w);
    }
    dn::ObjectId box(const char* a, const char* b, int n = 1)
    {
        dn::SubDFaceCounts c;
        c.x = c.y = c.z = n;
        dn::SubDPrimitiveCommand::remembered(dn::PrimitiveShape::Kind::Box) = c;
        type({"SubDBox", a, b, "4"});
        dn::SubDPrimitiveCommand::remembered(dn::PrimitiveShape::Kind::Box) = dn::SubDFaceCounts{};
        doc.clearSelection();  // parts are picked on their own
        return doc.objects().back().id;
    }
    const ON_SubD* subd(dn::ObjectId id) const
    {
        const dn::Object* o = doc.find(id);
        return o ? ON_SubD::Cast(o->geometry.get()) : nullptr;
    }
    std::vector<ON_3dPoint> pts(dn::ObjectId id) const { return dn::subdControlPoints(*subd(id)); }
    bool has(dn::ObjectId id, const ON_3dPoint& p) const
    {
        for (const auto& q : pts(id))
            if (q.DistanceTo(p) < 1e-9) return true;
        return false;
    }
    void pickPoint(dn::ObjectId id, const ON_3dPoint& p)
    {
        const auto all = pts(id);
        const auto x = dn::subdIndex(*subd(id));
        for (size_t i = 0; i < all.size(); ++i)
            if (all[i].DistanceTo(p) < 1e-9) doc.selectSubDPart({id, dn::SubDPartVertex, x.vertexIds[i]});
    }
    void pickFaces(dn::ObjectId id, const std::function<bool(const ON_3dPoint&, const ON_3dVector&)>& take)
    {
        const dn::SubDNet net = dn::subdNet(*subd(id));
        const dn::SubDIndex x = dn::subdIndex(*subd(id));
        for (size_t f = 0; f < net.faces.size(); ++f)
            if (take(net.center(int(f)), net.normal(int(f)))) doc.selectSubDPart({id, dn::SubDPartFace, x.faceIds[f]});
    }
};

}  // namespace

TEST(subd_symmetry_edit_1_point_follows)
{
    // Symmetry X (World): a point on the left dragged out, its partner on the right follows mirrored; one undo step.
    Session s;
    const dn::ObjectId id = s.box("-2,-2,0", "2,2,0", 2);
    s.type({"Symmetry", "X"});
    s.run.input(dn::Input::enter());
    CHECK(dn::mirrorEdit().on() && dn::mirrorEdit().axis == dn::MirrorAxis::X && !dn::mirrorEdit().local);
    s.pickPoint(id, P(-2, -2, 4));
    s.type({"Move", "0,0,0", "-1,0.5,0"});
    CHECK(s.has(id, P(-3, -1.5, 4)) && s.has(id, P(3, -1.5, 4)));
    CHECK(!s.has(id, P(2, -2, 4)));
    CHECK(s.doc.undo());
    CHECK(s.has(id, P(-2, -2, 4)) && s.has(id, P(2, -2, 4)));
}

TEST(subd_symmetry_edit_2_two_objects_extrude)
{
    // Two SubDs, one each side: extruding the left one's top face extrudes the right one's too.
    Session s;
    const dn::ObjectId left = s.box("-6,0,0", "-2,4,0"), right = s.box("2,0,0", "6,4,0");
    s.type({"Symmetry", "Axis=X"});
    s.run.input(dn::Input::enter());
    s.pickFaces(left, [](const ON_3dPoint&, const ON_3dVector& n) { return n.z > 0.9; });
    s.type({"ExtrudeSubD", "2"});
    CHECK(s.subd(left)->FaceCount() == 10 && s.subd(right)->FaceCount() == 10);
    CHECK(s.has(left, P(-6, 0, 6)) && s.has(right, P(6, 0, 6)));
    // Delete takes the partner too.
    s.doc.clearPointSelection();
    s.pickFaces(left, [](const ON_3dPoint& c, const ON_3dVector& n) { return n.z > 0.9 && c.z > 5; });
    s.type({"Delete"});
    CHECK(s.subd(left)->FaceCount() == 9 && s.subd(right)->FaceCount() == 9);
    // Partner search: a face with no partner is counted.
    dn::setMirrorEdit({dn::MirrorAxis::Y, false});
    const auto x = dn::subdIndex(*s.subd(left));
    const dn::MirrorFound f = dn::mirrorPartners(s.doc, {{left, dn::SubDPartFace, x.faceIds[0]}}, dn::mirrorEdit());
    CHECK(f.partners.empty() && f.missing == 1);
}

TEST(subd_symmetry_edit_3_on_plane)
{
    // A point on the mirror plane moved off it stays on the plane.
    Session s;
    const dn::ObjectId id = s.box("-2,-2,0", "2,2,0", 2);
    s.type({"Symmetry", "X"});
    s.run.input(dn::Input::enter());
    s.pickPoint(id, P(0, -2, 4));
    s.type({"Move", "0,0,0", "1,0,1"});
    CHECK(s.has(id, P(0, -2, 5)));
    // Local frame: the plane through the object's middle, here x = 10.
    const dn::ObjectId far = s.box("8,0,0", "12,4,0", 2);
    s.type({"Symmetry", "Frame=Local"});
    s.run.input(dn::Input::enter());
    CHECK(dn::mirrorEdit().local);
    s.doc.clearPointSelection();
    s.pickPoint(far, P(8, 0, 4));
    s.type({"Move", "0,0,0", "0,0,1"});
    CHECK(s.has(far, P(8, 0, 5)) && s.has(far, P(12, 0, 5)));
    // Off: nothing follows.
    s.type({"Symmetry", "Off"});
    s.run.input(dn::Input::enter());
    s.doc.clearPointSelection();
    s.pickPoint(far, P(8, 4, 4));
    s.type({"Move", "0,0,0", "0,0,1"});
    CHECK(s.has(far, P(8, 4, 5)) && s.has(far, P(12, 4, 4)));
}

TEST(subd_symmetry_edit_4_mirror_copy)
{
    Session s;
    const dn::ObjectId id = s.box("2,0,0", "6,4,0");
    s.doc.setObjectName(id, "Half");
    s.doc.setSelection({id});
    s.type({"SubDMirrorCopy", "X"});
    s.run.input(dn::Input::enter());
    CHECK(s.doc.objects().size() == 2);
    const dn::Object& copy = s.doc.objects().back();
    const auto* c = ON_SubD::Cast(copy.geometry.get());
    CHECK(c && c->IsValid() && c->IsSolid() && copy.name == "Half_mirror");
    CHECK(s.has(copy.id, P(-6, 0, 0)) && s.has(copy.id, P(-2, 4, 4)));
    CHECK(s.doc.selected().size() == 1 && s.doc.selected().front() == copy.id);
    CHECK(dn::rememberedOption("SubDMirrorCopy", "Axis") == "X" && dn::rememberedOption("SubDMirrorCopy", "Frame") == "World");
    // Faces face out: the copy's volume is positive like the original's.
    const ON_Mesh m = dn::subdSurfaceMesh(*c);
    double vol = 0;
    for (int i = 0; i < m.FaceCount(); ++i) {
        const ON_MeshFace& f = m.m_F[i];
        const ON_3dVector a(m.Vertex(f.vi[0])), b(m.Vertex(f.vi[1])), d(m.Vertex(f.vi[2])), e(m.Vertex(f.vi[3]));
        vol += ON_TripleProduct(a, b, d) / 6;
        if (f.IsQuad()) vol += ON_TripleProduct(a, d, e) / 6;
    }
    CHECK(vol > 0);
    CHECK(s.doc.undo() && s.doc.objects().size() == 1);
}

TEST(subd_symmetry_edit_5_reflect_still_works)
{
    // The ON_Symmetry kept by Reflect still carries points across with symmetry editing off.
    Session s;
    const dn::ObjectId id = s.box("-2,-2,0", "2,2,0", 2);
    s.doc.setSelection({id});
    s.type({"Reflect", "0,0,0", "0,1,0"});
    s.doc.clearSelection();
    s.pickPoint(id, P(-2, -2, 4));
    s.type({"Move", "0,0,0", "0,0,1"});
    CHECK(s.has(id, P(-2, -2, 5)) && s.has(id, P(2, -2, 5)));
}

// Card 39Z (the chair rebuilt in card 39X: Symmetry Axis=X on, ExtrudeSubD mirrored, but Scale and Move on the picked
// faces did not, and the chair came out lopsided): Move, Scale and Rotate on picked SubD faces and vertices move the
// partners across the mirror too, in one undo step.
TEST(subd_symmetry_edit_c39z_scale_move_rotate_faces)
{
    auto symmetric = [](const std::vector<ON_3dPoint>& pts) {
        for (const auto& p : pts) {
            bool found = false;
            for (const auto& q : pts) found = found || q.DistanceTo(P(-p.x, p.y, p.z)) < 1e-6;
            if (!found) return false;
        }
        return true;
    };
    for (const char* op : {"Move", "Scale", "Rotate", "MoveVertex"}) {
        Session s;
        const dn::ObjectId id = s.box("-2,-2,0", "2,2,0", 2);
        // As run_command gives it: "Symmetry Axis=X", the option typed with the name. It finishes at once (it waited
        // for Enter, and the next command cancelled it: symmetry editing never came on).
        s.run.holdOptions({{"Axis", "X"}});
        s.run.start("Symmetry");
        CHECK(!s.run.active() && dn::mirrorEdit().axis == dn::MirrorAxis::X);
        // The right side's upper back face extruded (its mirror on the left too), then the new end face picked on the
        // right only.
        s.pickFaces(id, [](const ON_3dPoint& c, const ON_3dVector& n) { return n.x > 0.9 && c.y > 0 && c.z > 2; });
        s.type({"ExtrudeSubD", "2"});
        CHECK(symmetric(s.pts(id)));
        s.doc.clearPointSelection();
        s.doc.clearSelection();
        s.pickFaces(id, [](const ON_3dPoint& c, const ON_3dVector& n) { return n.x > 0.9 && c.x > 3; });
        const std::string name = op;
        if (name == "Move") s.type({"Move", "0,0,0", "0.5,0.3,0.7"});
        else if (name == "Scale") s.type({"Scale", "4,1,3", "0.5"});
        else if (name == "Rotate") s.type({"Rotate", "4,1,3", "20"});
        else {  // a vertex: one corner of the end face
            s.doc.clearPointSelection();
            s.pickPoint(id, P(4, 2, 4));
            s.type({"Move", "0,0,0", "0.4,0.2,-0.3"});
        }
        const bool ok = symmetric(s.pts(id));
        CHECK(ok);
        if (!ok) std::printf("  %s: not mirrored\n%s\n", op, s.said.c_str());
        CHECK(s.doc.undo());
        CHECK(symmetric(s.pts(id)));
    }
}
