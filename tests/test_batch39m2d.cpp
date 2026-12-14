// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 39M2d (docs/commands/batch39_plan.md): the leftovers of 39M2. Points typed where a command asked for a click
// (EndBulge at a curve's end, PlaceCameraAndTarget / PlaceTarget, RemoveGuide), ZoomNaked ending in one call when an AI
// client drives it, the guides' clicks on a curve where an edge or a curve is asked for (SketchExtrudeAlong's path), and
// the structure counting a layer turned off and a block's new members as changes (OneLayerOff, AddObjectsToBlock).
#include <cmath>
#include <string>
#include <vector>

#include "core/Blocks.h"
#include "core/CommandRunner.h"
#include "core/CommandSchema.h"
#include "core/Document.h"
#include "core/GuidePlay.h"
#include "core/ToolsFiles.h"
#include "testing.h"

namespace {

struct Session39m2d {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::shared_ptr<void> standIn;
    std::vector<std::string> said;
    explicit Session39m2d(bool viewport = false)
    {
        if (viewport) standIn = dn::installStandInViewport(run);
        run.onMessage([this](const std::string& s) { said.push_back(s); });
    }
    std::string type(std::initializer_list<const char*> words)
    {
        said.clear();
        for (const char* w : words) run.typed(w);
        std::string all;
        for (const std::string& s : said) all += s + "\n";
        return all;
    }
};

bool has(const std::string& s, const std::string& part) { return s.find(part) != std::string::npos; }

}  // namespace

TEST(m2d_endbulge_typed_point_at_the_end)
{
    Session39m2d s;
    s.type({"InterpCrv", "0,0,0", "5,5,0", "10,0,0", "15,5,0", ""});
    CHECK(s.doc.objects().size() == 1);
    const dn::ObjectId id = s.doc.objects().front().id;
    const ON_Geometry* before = s.doc.find(id)->geometry.get();
    // The end typed (as MCP types its points): that curve, that end; then the ratio.
    const std::string t = s.type({"EndBulge", "15,5,0", "1.5"});
    CHECK(has(t, "End bulge x 1.5"));
    CHECK(!s.run.active());
    CHECK(s.doc.find(id)->geometry.get() != before);
    // A point far from every curve is not taken.
    s.type({"EndBulge", "100,100,0"});
    CHECK(s.run.active());
    s.run.input(dn::Input::escape());
}

TEST(m2d_camera_commands_take_typed_points)
{
    Session39m2d s(true);
    std::string t = s.type({"PlaceCameraAndTarget", "30,-40,20", "0,0,0"});
    CHECK(has(t, "Camera placed."));
    CHECK(!s.run.active());
    t = s.type({"PlaceTarget", "5,5,0"});
    CHECK(has(t, "Target placed."));
    CHECK(!s.run.active());
    // Words that are no point are not taken, and it says how to give one.
    t = s.type({"PlaceTarget", "here"});
    CHECK(s.run.active() && has(t, "type it (x,y,z)"));
    s.run.input(dn::Input::escape());
}

TEST(m2d_remove_guide_typed_point_ignores_the_mouse)
{
    Session39m2d s;
    s.type({"AddGuide", "0,0,0", "10,0,0", "0,20,0", "10,20,0", ""});
    CHECK(s.doc.guides().size() == 2);
    // The mouse is somewhere else (its line of sight near the other guide): a typed point still takes the guide near it.
    dn::Input moved = dn::Input::typed("5,20,0");
    s.run.start("RemoveGuide");
    CHECK(s.run.active());
    s.run.setCursorRay(ON_Line(ON_3dPoint(5, 0, 50), ON_3dPoint(5, 0, -50)), [](const ON_3dPoint&) { return 0.01; });
    s.run.input(moved);
    CHECK(s.doc.guides().size() == 1);
    CHECK(s.doc.guides().size() == 1 && std::abs(s.doc.guides()[0].from.y) < 1e-9);
    s.run.input(dn::Input::enter());
    CHECK(!s.run.active());
}

TEST(m2d_zoom_naked_one_call_when_scripted)
{
    Session39m2d s(true);  // driven as MCP drives it
    s.type({"Plane", "0,0,0", "10,10,0"});
    s.doc.setSelection({s.doc.objects().front().id});
    const std::string t = s.type({"ZoomNaked"});
    CHECK(has(t, "Naked edge 1 of 4"));
    CHECK(has(t, "ZoomNaked Next"));
    CHECK(!s.run.active());
    s.said.clear();
    s.run.start("ZoomNaked", "Next");
    CHECK(!s.said.empty() && has(s.said.back(), "Naked edge 2 of 4"));
    CHECK(!s.run.active());
}

TEST(m2d_guide_click_on_a_curve_where_an_edge_or_curve_is_asked)
{
    dn::Document doc;
    dn::CommandRunner run{doc};
    dn::CommandFilePlayer player{run};
    run.onFinished([&](const std::string&) { player.commandEnded(true); });
    run.onCancelled([&](const std::string&) { player.commandEnded(false); });
    // SketchLine closing a square (not SketchRectangle: its Pull option is remembered, and later tests rely on it).
    player.play(dn::commandFileLines("SketchLine 0,0,0 1000,0,0 1000,1000,0 0,1000,0 0,0,0\nLine 500,500,0 500,500,2000"), "test");
    CHECK(doc.objects().size() == 2);
    const dn::ObjectId sketch = doc.objects()[0].id, line = doc.objects()[1].id;
    dn::Prompt p;
    p.pickEdges = p.pickCurve = true;
    const dn::Input in = dn::guideClickAt(doc, p, ON_3dPoint(500, 500, 1000));
    CHECK(in.kind == dn::Input::Kind::Curve && in.object == line);
    // SketchExtrudeAlong with that path: a box, not "the path starts along the face's plane".
    std::string last;
    run.onMessage([&](const std::string& m) { last = m; });
    run.start("SketchExtrudeAlong");
    run.input(dn::Input::pickedFace(sketch, 0, ON_3dPoint(500, 500, 0)));
    run.input(in);
    CHECK(!run.active());
    CHECK(has(last, "Extruded along the path"));
}

TEST(m2d_block_content_mark_changes_with_the_block)
{
    Session39m2d s;
    s.type({"Box", "0,0,0", "10,10,0", "5"});
    s.doc.setSelection({s.doc.objects().front().id});
    s.type({"Block", "0,0,0", "Chair"});
    CHECK(s.doc.objects().size() == 1);
    const dn::ObjectId inst = s.doc.objects().front().id;
    const std::size_t before = dn::blockContentMark(s.doc, *s.doc.find(inst));
    CHECK(before != 0);
    s.type({"Sphere", "5,5,10", "2"});
    const dn::ObjectId sphere = s.doc.objects().back().id;
    s.run.start("AddObjectsToBlock");
    s.doc.setSelection({inst});
    s.run.input(dn::Input::enter());
    s.doc.setSelection({sphere});
    s.run.input(dn::Input::enter());
    CHECK(!s.run.active() && s.doc.objects().size() == 1);
    CHECK(dn::blockContentMark(s.doc, *s.doc.find(inst)) != before);
}

TEST(m2d_structure_counts_layer_off_and_block_members)
{
    dn::SchemaWalkSettings settings;
    settings.seconds = 30;
    settings.jobs = 1;
    const dn::CommandSchema off = dn::exportCommandSchema("OneLayerOff", "edit.one_layer_off", settings);
    CHECK(off.walkedToEnd);
    CHECK(off.madeInWalk == "changed 1");
    const dn::CommandSchema add = dn::exportCommandSchema("AddObjectsToBlock", "edit.add_objects_to_block", settings);
    CHECK(add.walkedToEnd);
    CHECK(add.madeInWalk == "removed 1, changed 1");
}
