// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Batch 31C (docs/commands/ai_native_plan_check.md): what the first real score (docs/commands/ai_native_schema.md,
// section 6) found in the program. Commands that ask in a window work from their options when driven by an AI client or
// played lines (ReduceMesh), SDF Box and Cylinder parts centred on the point and listed by get_object, ChangeLayer New
// making missing parents, BooleanDifference uniting several cutters first, Bridge refusing two faces side by side, a
// text's real extent, and words left after a finished command told apart from a failure.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <string>
#include <vector>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/LayerNames.h"
#include "core/Make2D.h"
#include "core/MeshReduce.h"
#include "core/ObjectInfo.h"
#include "core/Sdf.h"
#include "core/SubD.h"
#include "core/SubDNet.h"
#include "core/SubDPicking.h"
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
        if (std::getenv("DN_DEBUG_B31"))
            for (const auto& m : said) std::printf("    said: %s\n", m.c_str());
        return !player.playing() && player.stoppedAt() == -1 && !run.active();
    }
    bool saidSomething(const std::string& part) const
    {
        return std::any_of(said.begin(), said.end(), [&](const std::string& s) { return s.find(part) != std::string::npos; });
    }
    const dn::Object& last() const { return doc.objects().back(); }
    void selectOnly(std::vector<dn::ObjectId> ids)
    {
        doc.clearSelection();
        doc.setSelection(ids);
    }
};

bool near(double a, double b, double tol = 1e-6) { return std::abs(a - b) <= tol; }

const dn::Info* sdfParts(const dn::Document& doc, const dn::Object& o)
{
    static dn::Info keep;
    keep = dn::objectDetails(doc, o);
    return keep.get("sdf_parts");
}

}  // namespace

// Row 8: ReduceMesh driven by an AI client (or played lines) opens no window: Percent= is used and Enter reduces.
TEST(b31_reduce_mesh_scripted_no_window)
{
    Session s;
    int windows = 0;
    s.run.setReduceAsker([&](const dn::ReduceRequest&, long, std::function<void(const dn::ReduceRequest&)>) {
        ++windows;
        return std::optional<dn::ReduceRequest>();  // the user's window: cancelled
    });
    s.run.setScriptedCheck([] { return true; });
    CHECK(s.line("MeshSphere VerticalFaces=20 AroundFaces=40 0,0,0 10"));
    const dn::ObjectId id = s.last().id;
    const int before = ON_Mesh::Cast(s.last().geometry.get())->FaceCount();
    s.selectOnly({id});
    CHECK(s.line("ReduceMesh Percent=25 Enter"));
    CHECK(windows == 0);
    const ON_Mesh* m = ON_Mesh::Cast(s.doc.find(id)->geometry.get());
    std::printf("    faces %d -> %d\n", before, m->FaceCount());
    CHECK(m->FaceCount() < before / 3 && m->FaceCount() > before / 6);
    CHECK(!s.run.active());
    // Typed by the user (not scripted), the window is asked.
    s.run.setScriptedCheck([] { return false; });
    s.selectOnly({id});
    s.run.start("ReduceMesh");
    CHECK(windows == 1 && !s.run.active());
}

// Row 9: SDF Box and Cylinder parts are centred on the point (as Sphere is); get_object lists the parts.
TEST(b31_sdf_box_cylinder_centred)
{
    Session s;
    CHECK(s.line("SDFNew Shape=Box Op=Union Blend=0 0,0,0 20"));
    const dn::ObjectId id = s.last().id;
    const ON_BoundingBox b = dn::objectBox(s.doc, *s.doc.find(id));
    std::printf("    box %g %g %g .. %g %g %g\n", b.m_min.x, b.m_min.y, b.m_min.z, b.m_max.x, b.m_max.y, b.m_max.z);
    CHECK(near(b.m_min.z, -10, 0.3) && near(b.m_max.z, 10, 0.3) && near(b.m_min.x, -10, 0.3));
    s.selectOnly({id});
    CHECK(s.line("SDFAdd Shape=Cylinder Op=Union Blend=0 0,0,-15 4"));
    const dn::Info* parts = sdfParts(s.doc, *s.doc.find(id));
    CHECK(parts && parts->list.size() == 2);
    if (parts && parts->list.size() == 2) {
        const dn::Info& box = parts->list[0];
        const dn::Info& cyl = parts->list[1];
        CHECK(box.get("shape") && box.get("shape")->text == "Box");
        CHECK(box.get("centre") && near(box.get("centre")->list[2].number, 0, 1e-6));
        CHECK(box.get("size") && near(box.get("size")->list[0].number, 20, 1e-6));
        CHECK(cyl.get("shape") && cyl.get("shape")->text == "Cylinder");
        CHECK(cyl.get("operation") && cyl.get("operation")->text == "Union");
        CHECK(cyl.get("centre") && near(cyl.get("centre")->list[2].number, -15, 1e-6));
        CHECK(cyl.get("radius") && near(cyl.get("radius")->number, 4) && cyl.get("height") && near(cyl.get("height")->number, 8));
        CHECK(cyl.get("part") && cyl.get("part")->text == "1");
    }
}

// Row 11: ChangeLayer New Parent::Child with no Parent makes both, and the object goes onto the child.
TEST(b31_change_layer_new_makes_parent)
{
    Session s;
    CHECK(s.line("Box 0,0,0 10,10,0 5"));
    const dn::ObjectId id = s.last().id;
    s.selectOnly({id});
    CHECK(s.line("ChangeLayer New Building::Floor1"));
    const int floor = dn::findLayer(s.doc, "Building::Floor1");
    CHECK(floor >= 0 && s.doc.find(id)->layer == floor);
    CHECK(dn::findLayer(s.doc, "Building") >= 0);
    CHECK(s.saidSomething("New parent layer Building"));
    // One undo takes back the move and both layers.
    CHECK(s.doc.undo());
    CHECK(dn::findLayer(s.doc, "Building") < 0);
    // Deeper: two missing levels.
    s.selectOnly({id});
    CHECK(s.line("ChangeLayer New Site::BlockA::Level2"));
    CHECK(dn::findLayer(s.doc, "Site::BlockA::Level2") >= 0);
}

// Row 10: three cutters that touch each other (a slot: a box and two cylinders tangent to its sides) cut at once.
TEST(b31_boolean_difference_tangent_cutters)
{
    Session s;
    CHECK(s.line("Box 0,0,0 100,40,0 8"));
    const dn::ObjectId plate = s.last().id;
    CHECK(s.line("Box 35,15,-1 65,25,-1 10"));
    const dn::ObjectId a = s.last().id;
    CHECK(s.line("Cylinder 35,20,-1 5 10"));
    const dn::ObjectId b = s.last().id;
    CHECK(s.line("Cylinder 65,20,-1 5 10"));
    const dn::ObjectId c = s.last().id;
    s.selectOnly({plate});
    s.run.start("BooleanDifference");
    s.selectOnly({a, b, c});
    s.run.input(dn::Input::enter());
    for (const auto& m : s.said) std::printf("    said: %s\n", m.c_str());
    CHECK(!s.run.active() && s.doc.objects().size() == 1);
    const ON_Brep* r = ON_Brep::Cast(s.doc.objects().front().geometry.get());
    CHECK(r && r->IsSolid());
    if (r) {
        const dn::Info info = dn::objectDetails(s.doc, s.doc.objects().front());
        const double v = info.get("volume") ? info.get("volume")->number : 0;
        const double want = 100 * 40 * 8 - (30 * 10 + ON_PI * 25) * 8;
        std::printf("    volume %g (want %g)\n", v, want);
        CHECK(near(v, want, 1));
    }
}

// The cutters together reach out of the solid though one alone lies wholly inside (a room's inside with a door that
// goes through the wall): cut at once, not refused as a hollow.
TEST(b31_boolean_difference_cutters_together_reach_out)
{
    Session s;
    CHECK(s.line("Box 0,0,0 100,80,0 50"));
    const dn::ObjectId walls = s.last().id;
    CHECK(s.line("Box 10,10,10 90,70,10 30"));  // inside, wholly
    const dn::ObjectId room = s.last().id;
    CHECK(s.line("Box 40,-5,10 60,15,10 20"));  // a door through the front wall into the room
    const dn::ObjectId door = s.last().id;
    s.selectOnly({walls});
    s.run.start("BooleanDifference");
    s.selectOnly({room, door});
    s.run.input(dn::Input::enter());
    for (const auto& m : s.said) std::printf("    said: %s\n", m.c_str());
    CHECK(!s.run.active() && s.doc.objects().size() == 1);
    const ON_Brep* r = ON_Brep::Cast(s.doc.objects().front().geometry.get());
    CHECK(r && r->IsSolid());
    if (r) {
        const dn::Info info = dn::objectDetails(s.doc, s.doc.objects().front());
        const double v = info.get("volume") ? info.get("volume")->number : 0;
        const double want = 100 * 80 * 50 - 80 * 60 * 30 - 20 * 10 * 20;
        std::printf("    volume %g (want %g)\n", v, want);
        CHECK(near(v, want, 1));
    }
}

// Bridge refuses two faces lying side by side in one plane, facing the same way, and says why.
TEST(b31_bridge_refuses_side_by_side_faces)
{
    Session s;
    CHECK(s.line("SubDBox XFaces=3 YFaces=1 ZFaces=1 0,0,0 30,10,0 10"));
    const dn::ObjectId id = s.last().id;
    const ON_SubD* sd = ON_SubD::Cast(s.doc.find(id)->geometry.get());
    CHECK(sd);
    if (!sd) return;
    const dn::SubDNet net = dn::subdNet(*sd);
    const dn::SubDIndex x = dn::subdIndex(*sd);
    s.doc.clearSelection();
    int picked = 0;
    for (size_t f = 0; f < net.faces.size(); ++f) {
        const ON_3dPoint c = net.center(int(f));
        if (net.normal(int(f)).z > 0.9 && (c.x < 10 || c.x > 20)) {
            s.doc.selectSubDPart({id, dn::SubDPartFace, x.faceIds[f]});
            ++picked;
        }
    }
    CHECK(picked == 2);
    const int faces = sd->FaceCount();
    s.run.start("Bridge");
    for (const auto& m : s.said) std::printf("    said: %s\n", m.c_str());
    CHECK(!s.run.active());
    CHECK(s.saidSomething("side by side facing the same way"));
    CHECK(ON_SubD::Cast(s.doc.find(id)->geometry.get())->FaceCount() == faces);
}

// A text's box is its words' extent, not the point it hangs from.
TEST(b31_text_box_is_its_words)
{
    Session s;
    CHECK(s.line("Text SingleLine=Yes 0,0,0 DNURBS"));
    const ON_BoundingBox b = dn::objectBox(s.doc, s.last());
    std::printf("    text box %g %g .. %g %g\n", b.m_min.x, b.m_min.y, b.m_max.x, b.m_max.y);
    CHECK(b.IsValid() && b.m_max.x - b.m_min.x > 5 && b.m_max.y - b.m_min.y > 1);
    CHECK(b.m_min.x > -1 && b.m_min.y > -1.5);
}

// Words given after a command finished (Polyline closing itself, then Enter): not a failure; told as a note.
TEST(b31_words_after_finished_command_are_a_note)
{
    Session s;
    CHECK(s.line("Polyline 0,0,0 6000,0,0 6000,0,500 0,0,0 Enter"));
    CHECK(s.player.stopReason().empty());
    CHECK(s.player.note().find("Polyline had finished before \"Enter\"") != std::string::npos);
    CHECK(s.doc.objects().size() == 1);
    // The line after it still runs.
    CHECK(s.line("Polyline 0,0,0 10,0,0 10,10,0 0,0,0 Enter\nCircle 0,0,0 3"));
    CHECK(s.doc.objects().size() == 3);
    // A cancelled command still stops the lines.
    CHECK(!s.line("BooleanUnion Enter\nCircle 0,0,0 3"));
    CHECK(s.doc.objects().size() == 3);
}

// Make2D of a plate with a hole through it: the hole's hidden outlines in the Front and Right views leave no short
// stubs past the plate's top and bottom, so the drawing is exactly the plate's height.
TEST(b31_make2d_no_stubs_from_hidden_hole_outlines)
{
    Session s;
    CHECK(s.line("Box 0,0,0 60,40,0 20"));
    const dn::ObjectId plate = s.last().id;
    CHECK(s.line("Cylinder 30,20,-5 5 30"));
    const dn::ObjectId cutter = s.last().id;
    s.selectOnly({plate});
    s.run.start("BooleanDifference");
    s.selectOnly({cutter});
    s.run.input(dn::Input::enter());
    CHECK(s.doc.objects().size() == 1);
    const std::vector<std::shared_ptr<const ON_Geometry>> objs{s.doc.objects().front().geometry};
    for (const char* name : {"Front", "Right"}) {
        dn::Make2DOptions o;
        const dn::Make2DResult r = dn::make2D(objs, dn::Make2DView::standard(name), o, s.doc.absoluteTolerance());
        double shortest = 1e9;
        for (const auto& c : r.visible) shortest = std::min(shortest, c->PointAtStart().DistanceTo(c->PointAtEnd()) + (c->IsClosed() ? 1e9 : 0));
        const double tall = r.box.m_max.y - r.box.m_min.y;
        std::printf("    %s: %d visible, shortest %g, height %g\n", name, int(r.visible.size()), shortest, tall);
        CHECK(shortest > 1);
        CHECK(near(tall, 20, 1e-3));
    }
}
