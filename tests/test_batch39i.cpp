// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 39I (docs/commands/callout.md): callouts, notes put in the scene that are not objects. Here the core: the JSON
// kept in the file read back the same, a 3dm saved and opened again keeps them (and they are not objects), a scope
// found again by find_again after FilletEdge changed the model (and said missing when its edge went), the regions
// (an L-shaped prism's inside, a cage with its middle point pulled out, a sphere turned into points, fold detection,
// points inserted and deleted), the Callout command's scopes, and one undo step for each change.
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <string>

#include "core/Callouts.h"
#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/File3dm.h"
#include "core/FilletEdge.h"
#include "core/ToolsFiles.h"
#include "testing.h"

namespace {

struct Session39i {
    dn::Document doc;
    dn::CommandRunner run{doc};
    dn::CommandFilePlayer player{run};
    std::vector<std::string> said;
    Session39i()
    {
        run.onMessage([this](const std::string& m) { said.push_back(m); });
        player.onMessage([this](const std::string& m) { said.push_back(m); });
        run.onFinished([this](const std::string&) { player.commandEnded(true); });
        run.onCancelled([this](const std::string&) { player.commandEnded(false); });
    }
    bool line(const std::string& text)
    {
        said.clear();
        player.play(dn::commandFileLines(text), "test");
        return !player.playing() && player.stoppedAt() == -1 && !run.active();
    }
};

dn::ObjectId addBox(dn::Document& doc, double x0, double y0, double z0, double x1, double y1, double z1)
{
    ON_3dPoint c[8] = {ON_3dPoint(x0, y0, z0), ON_3dPoint(x1, y0, z0), ON_3dPoint(x1, y1, z0), ON_3dPoint(x0, y1, z0),
                      ON_3dPoint(x0, y0, z1), ON_3dPoint(x1, y0, z1), ON_3dPoint(x1, y1, z1), ON_3dPoint(x0, y1, z1)};
    std::unique_ptr<ON_Brep> b(ON_BrepBox(c));
    return doc.add(*b);
}

// The face of a box lying in z = h (its index), -1 for none.
int faceAtZ(const ON_Brep& b, double h)
{
    for (int i = 0; i < b.m_F.Count(); ++i) {
        ON_BoundingBox bb = b.m_F[i].BoundingBox();
        if (std::abs(bb.m_min.z - h) < 1e-6 && std::abs(bb.m_max.z - h) < 1e-6) return i;
    }
    return -1;
}

// An L shape in plan (10 x 10 with the 5 x 5 corner at +x +y cut away), 4 high.
dn::Polyhedron lShape()
{
    const std::vector<ON_3dPoint> outline = {ON_3dPoint(0, 0, 0), ON_3dPoint(10, 0, 0), ON_3dPoint(10, 5, 0),
                                            ON_3dPoint(5, 5, 0),  ON_3dPoint(5, 10, 0), ON_3dPoint(0, 10, 0)};
    return dn::prismPolyhedron(ON_xy_plane, outline, 4);
}

}  // namespace

TEST(callout39i_json_round_trip)
{
    dn::CalloutSet set;
    dn::Callout a;
    a.number = 1;
    a.kind = dn::CalloutKind::Keep;
    a.text = "leave this 圆角 alone";
    a.anchor = ON_3dPoint(1, 2, 3);
    a.scope = dn::CalloutScope::Region;
    a.region.shape = dn::CalloutRegion::Shape::Sphere;
    a.region.centre = ON_3dPoint(1, 2, 3);
    a.region.radius = 4.5;
    a.replies.push_back({"ai", "ok"});
    a.bubbleDx = 12;
    a.bubbleDy = -7;
    dn::Callout b;
    b.number = 3;
    b.kind = dn::CalloutKind::Ask;
    b.done = true;
    b.author = "ai";
    b.scope = dn::CalloutScope::Region;
    b.region.shape = dn::CalloutRegion::Shape::Polyhedron;
    b.region.poly = lShape();
    dn::Callout c;
    c.number = 4;
    c.scope = dn::CalloutScope::Region;
    const int n[3] = {3, 2, 2};
    c.region = dn::cageRegion(ON_xy_plane, 0, 6, 0, 4, 0, 2, n, 1);
    set.items = {a, b, c};
    set.nextNumber = 5;
    const std::string text = dn::calloutsText(set);
    const dn::CalloutSet back = dn::calloutsFromText(text, nullptr);
    CHECK(back.items.size() == 3);
    CHECK(back.nextNumber == 5);
    if (back.items.size() == 3) {
        CHECK(back.items[0].kind == dn::CalloutKind::Keep);
        CHECK(back.items[0].text == a.text);
        CHECK(back.items[0].region == a.region);
        CHECK(back.items[0].replies.size() == 1 && back.items[0].replies[0].author == "ai");
        CHECK(back.items[0].bubbleDx == 12 && back.items[0].bubbleDy == -7);
        CHECK(back.items[1].done && back.items[1].author == "ai" && back.items[1].kind == dn::CalloutKind::Ask);
        CHECK(back.items[1].region == b.region);
        CHECK(back.items[2].region.shape == dn::CalloutRegion::Shape::Cage);
        CHECK(back.items[2].region.cagePoints.size() == 12);
        CHECK(back.items[2].region == c.region);
    }
    CHECK(dn::calloutsText(back) == text);
}

TEST(callout39i_file_keeps_them_not_objects)
{
    dn::Document doc;
    const dn::ObjectId box = addBox(doc, 0, 0, 0, 10, 10, 10);
    const auto* b = ON_Brep::Cast(doc.find(box)->geometry.get());
    const int top = faceAtZ(*b, 10);
    CHECK(top >= 0);
    dn::CalloutSet set;
    dn::Callout c;
    c.number = set.nextNumber++;
    c.scope = dn::CalloutScope::Faces;
    c.object = box;
    c.objectUuid = doc.find(box)->uuid;
    c.parts.push_back(dn::calloutPartOf(doc, box, dn::CalloutScope::Faces, top));
    c.text = "taller";
    c.anchor = ON_3dPoint(5, 5, 10);
    set.items.push_back(c);
    doc.changeCallouts(set, "Callout");
    const size_t objects = doc.objects().size();
    CHECK(objects == 1);
    const std::string path = (std::filesystem::temp_directory_path() / "dnurbs_39i_callouts.3dm").string();
    std::string why;
    CHECK(dn::write3dm(doc, path, &why));
    dn::Document again;
    CHECK(dn::read3dm(again, path, &why));
    CHECK(again.objects().size() == 1);  // the callout is not an object
    CHECK(again.callouts().items.size() == 1);
    if (!again.callouts().items.empty() && !again.objects().empty()) {
        const dn::Callout& r = again.callouts().items[0];
        CHECK(r.text == "taller");
        CHECK(r.object == again.objects()[0].id);  // found again by its lasting id
        const dn::ResolvedScope s = dn::resolveScope(again, r);
        CHECK(s.indices.size() == 1 && s.indices[0] == top);
    }
    CHECK(again.callouts().nextNumber == 2);
    std::filesystem::remove(path);
}

TEST(callout39i_scope_found_again_after_fillet)
{
    dn::Document doc;
    const dn::ObjectId box = addBox(doc, 0, 0, 0, 10, 10, 10);
    const auto* b = ON_Brep::Cast(doc.find(box)->geometry.get());
    const int top = faceAtZ(*b, 10);
    // An edge of the top face (to be rounded away) and the top face itself.
    int topEdge = -1;
    for (int i = 0; i < b->m_E.Count(); ++i) {
        const ON_BrepEdge& e = b->m_E[i];
        if (std::abs(e.PointAtStart().z - 10) < 1e-9 && std::abs(e.PointAtEnd().z - 10) < 1e-9) topEdge = i;
    }
    CHECK(topEdge >= 0);
    dn::Callout face;
    face.number = 1;
    face.scope = dn::CalloutScope::Faces;
    face.object = box;
    face.parts.push_back(dn::calloutPartOf(doc, box, dn::CalloutScope::Faces, top));
    CHECK(!face.parts[0].where.isNull());
    dn::Callout edge = face;
    edge.number = 2;
    edge.scope = dn::CalloutScope::Edges;
    edge.parts = {dn::calloutPartOf(doc, box, dn::CalloutScope::Edges, topEdge)};
    // Round the bottom edges: the faces are renumbered, the top face stays.
    std::vector<int> bottom;
    for (int i = 0; i < b->m_E.Count(); ++i)
        if (std::abs(b->m_E[i].PointAtStart().z) < 1e-9 && std::abs(b->m_E[i].PointAtEnd().z) < 1e-9) bottom.push_back(i);
    bottom.push_back(topEdge);
    dn::FilletResult f = dn::filletEdges(*b, bottom, 1.0, doc.absoluteTolerance());
    CHECK(f.brep != nullptr);
    if (!f.brep) return;
    doc.replace(box, *f.brep);
    const auto* nb = ON_Brep::Cast(doc.find(box)->geometry.get());
    const int topNow = faceAtZ(*nb, 10);
    const dn::ResolvedScope rf = dn::resolveScope(doc, face);
    CHECK(rf.missing.empty());
    CHECK(rf.indices.size() == 1 && rf.indices[0] == topNow);
    // The rounded edge itself is gone: said so.
    const dn::ResolvedScope re = dn::resolveScope(doc, edge);
    CHECK(re.indices.empty());
    CHECK(re.missing.size() == 1);
    // And list says it in words.
    const std::string info = dn::json::write(dn::calloutInfo(doc, edge));
    CHECK(info.find("no longer there") != std::string::npos);
}

TEST(callout39i_l_shape_inside)
{
    dn::Polyhedron l = lShape();
    CHECK(dn::polyhedronClosed(l));
    CHECK(!dn::polyhedronFolded(l));
    dn::CalloutRegion r;
    r.shape = dn::CalloutRegion::Shape::Polyhedron;
    r.poly = l;
    CHECK(dn::regionContains(r, ON_3dPoint(2, 2, 2)));
    CHECK(dn::regionContains(r, ON_3dPoint(8, 2, 2)));
    CHECK(dn::regionContains(r, ON_3dPoint(2, 8, 2)));
    CHECK(!dn::regionContains(r, ON_3dPoint(8, 8, 2)));  // the cut-away corner
    CHECK(!dn::regionContains(r, ON_3dPoint(2, 2, 5)));
    // What lies in it: of two small boxes, the one in the arm (wholly), not the one in the cut-away corner.
    dn::Document doc;
    const dn::ObjectId in = addBox(doc, 1, 6, 1, 3, 8, 3);
    const dn::ObjectId out = addBox(doc, 7, 7, 1, 9, 9, 3);
    const dn::ObjectId half = addBox(doc, 4, 1, 1, 12, 3, 3);
    const auto contents = dn::regionContents(doc, r);
    bool sawIn = false, sawOut = false, sawHalf = false;
    for (const auto& c : contents) {
        if (c.object == in) sawIn = c.whole && c.faces.size() == 6;
        if (c.object == out) sawOut = true;
        if (c.object == half) sawHalf = !c.whole && !c.faces.empty();
    }
    CHECK(sawIn);
    CHECK(!sawOut);
    CHECK(sawHalf);
}

TEST(callout39i_cage_pulled_point)
{
    const int n[3] = {3, 3, 3};
    dn::CalloutRegion r = dn::cageRegion(ON_xy_plane, 0, 10, 0, 10, 0, 10, n, 1);
    CHECK(r.shape == dn::CalloutRegion::Shape::Cage);
    CHECK(r.cagePoints.size() == 27);
    CHECK(dn::regionContains(r, ON_3dPoint(5, 5, 5)));
    const ON_3dPoint nearBulge(5, 5, 13);
    CHECK(!dn::regionContains(r, nearBulge));
    // The middle point of the top layer (i 1, j 1, k 2) pulled up 8.
    const int top = (1 * 3 + 1) * 3 + 2;
    CHECK(std::abs(r.cagePoints[size_t(top)].z - 10) < 1e-9);
    r.cagePoints[size_t(top)].z += 8;
    CHECK(dn::regionContains(r, nearBulge));
    CHECK(!dn::regionContains(r, ON_3dPoint(1, 1, 12)));  // the corners did not move
    CHECK(!dn::polyhedronFolded(dn::cageBoundary(r, 4)));
    // Degree 3: smooth, still inside near the middle.
    dn::CalloutRegion s = dn::cageRegion(ON_xy_plane, 0, 10, 0, 10, 0, 10, n, 3);
    s.cagePoints[size_t(top)].z += 8;
    CHECK(dn::regionContains(s, ON_3dPoint(5, 5, 11)));
}

TEST(callout39i_sphere_points_fold_insert_delete)
{
    dn::Polyhedron s = dn::spherePolyhedron(ON_3dPoint(0, 0, 0), 5);
    CHECK(s.points.size() == 26);
    CHECK(dn::polyhedronClosed(s));
    CHECK(!dn::polyhedronFolded(s));
    dn::CalloutRegion r;
    r.shape = dn::CalloutRegion::Shape::Polyhedron;
    r.poly = s;
    CHECK(dn::regionContains(r, ON_3dPoint(0, 0, 0)));
    CHECK(!dn::regionContains(r, ON_3dPoint(0, 0, 6)));
    // The top pole pulled up: the shape reaches higher.
    r.poly.points.back().z = 12;
    CHECK(dn::regionContains(r, ON_3dPoint(0, 0, 8)));
    // Pulled through to below the bottom: it folds, and says so.
    dn::Polyhedron folded = s;
    folded.points.back() = ON_3dPoint(0.7, 0.4, -9);  // (off the axis: not exactly along the bottom cap's edges)
    CHECK(dn::polyhedronFolded(folded));
    // A point put on an edge, then taken away again.
    dn::Polyhedron box = dn::boxPolyhedron(ON_xy_plane, 0, 4, 0, 4, 0, 4);
    const auto edges = dn::polyhedronEdges(box);
    int added = -1;
    CHECK(dn::polyhedronInsertPoint(box, edges[0].first, edges[0].second, &added));
    CHECK(added == 8 && box.points.size() == 9);
    CHECK(dn::polyhedronClosed(box));
    CHECK(dn::polyhedronDeletePoint(box, 8));
    CHECK(box.points.size() == 8 && dn::polyhedronClosed(box));
    // A corner deleted: 7 points, still closed.
    CHECK(dn::polyhedronDeletePoint(box, 0));
    CHECK(box.points.size() == 7 && dn::polyhedronClosed(box));
    // A tetrahedron cannot lose a point.
    dn::Polyhedron tet;
    tet.points = {ON_3dPoint(0, 0, 0), ON_3dPoint(1, 0, 0), ON_3dPoint(0, 1, 0), ON_3dPoint(0, 0, 1)};
    tet.faces = {{0, 2, 1}, {0, 1, 3}, {1, 2, 3}, {0, 3, 2}};
    CHECK(dn::polyhedronClosed(tet));
    CHECK(!dn::polyhedronDeletePoint(tet, 0));
    // JSON forms.
    std::string why;
    auto j = dn::json::parse(R"({"min":[0,0,0],"max":[2,3,4]})");
    auto boxR = dn::regionFromJson("box", *j, &why);
    CHECK(boxR && boxR->shape == dn::CalloutRegion::Shape::Polyhedron && dn::regionContains(*boxR, ON_3dPoint(1, 1, 1)));
    auto bad = dn::json::parse(R"({"points":[[0,0,0],[1,0,0],[0,1,0]],"faces":[[0,1,2]]})");
    CHECK(!dn::regionFromJson("polyhedron", *bad, &why));
    auto cage = dn::json::parse(R"({"size":[4,4,4],"points":[2,2,3],"degree":1})");
    auto cageR = dn::regionFromJson("cage", *cage, &why);
    CHECK(cageR && cageR->cagePoints.size() == 12);
}

TEST(callout39i_command_and_undo)
{
    Session39i s;
    CHECK(s.line("Callout Scope=Sphere 0,0,0 5 round_here"));
    CHECK(s.doc.callouts().items.size() == 1);
    if (!s.doc.callouts().items.empty()) {
        const dn::Callout& c = s.doc.callouts().items[0];
        CHECK(c.number == 1 && c.region.shape == dn::CalloutRegion::Shape::Sphere && std::abs(c.region.radius - 5) < 1e-9);
        CHECK(c.text == "round_here");
    }
    CHECK(s.line("Callout Kind=Keep Scope=Box Points=3 0,0,0 10,10 4 keep_this"));
    CHECK(s.doc.callouts().items.size() == 2);
    if (s.doc.callouts().items.size() == 2) {
        const dn::Callout& c = s.doc.callouts().items[1];
        CHECK(c.number == 2 && c.kind == dn::CalloutKind::Keep);
        CHECK(c.region.shape == dn::CalloutRegion::Shape::Cage && c.region.cagePoints.size() == 27);
        CHECK(dn::regionContains(c.region, ON_3dPoint(5, 5, 2)));
    }
    CHECK(s.line("Callout Scope=Prism 0,0,0 10,0 10,5 5,5 5,10 0,10 Enter 3 L"));
    CHECK(s.doc.callouts().items.size() == 3);
    if (s.doc.callouts().items.size() == 3) {
        const dn::Callout& c = s.doc.callouts().items[2];
        CHECK(c.region.shape == dn::CalloutRegion::Shape::Polyhedron && c.region.poly.points.size() == 12);
        CHECK(!dn::regionContains(c.region, ON_3dPoint(8, 8, 1)));
        CHECK(dn::regionContains(c.region, ON_3dPoint(8, 2, 1)));
    }
    // Each add one step; then text, kind, done, a point dragged, delete: one step each.
    const size_t steps = s.doc.undoCount();
    auto change = [&](auto f, const char* name) {
        dn::CalloutSet set = s.doc.callouts();
        f(set);
        s.doc.changeCallouts(set, name);
    };
    change([](dn::CalloutSet& set) { set.find(1)->text = "rounder"; }, "Callout text");
    change([](dn::CalloutSet& set) { set.find(1)->kind = dn::CalloutKind::Ask; }, "Callout kind");
    change([](dn::CalloutSet& set) { set.find(1)->done = true; }, "Callout done");
    change([](dn::CalloutSet& set) { set.find(2)->region.cagePoints[13].z += 3; }, "Callout region");
    change([](dn::CalloutSet& set) { set.items.erase(set.items.begin()); }, "Callout delete");
    CHECK(s.doc.undoCount() == steps + 5);
    CHECK(s.doc.callouts().items.size() == 2);
    CHECK(s.doc.undo());  // the delete
    CHECK(s.doc.callouts().items.size() == 3 && s.doc.callouts().find(1)->done);
    CHECK(s.doc.undo());  // the drag
    CHECK(std::abs(s.doc.callouts().find(2)->region.cagePoints[13].z - 2) < 1e-9);
    CHECK(s.doc.undo());  // done
    CHECK(!s.doc.callouts().find(1)->done);
    CHECK(s.doc.undo());  // kind
    CHECK(s.doc.callouts().find(1)->kind == dn::CalloutKind::Change);
    CHECK(s.doc.undo());  // text
    CHECK(s.doc.callouts().find(1)->text == "round_here");
    CHECK(s.doc.redo());
    CHECK(s.doc.callouts().find(1)->text == "rounder");
    CHECK(s.doc.undo());
    CHECK(s.doc.undo());  // the prism's add
    CHECK(s.doc.callouts().items.size() == 2);
    // Numbers are not used again: a new one after the undo still gets 3 (the next number came back with the undo).
    CHECK(s.doc.callouts().nextNumber == 3);
    CHECK(s.doc.objects().empty());  // none of this made an object
    // Escape gives the whole callout up.
    s.run.typed("Callout");
    s.run.typed("Scope=Sphere");
    s.run.input(dn::Input::picked(ON_3dPoint(1, 1, 1)));
    s.run.input(dn::Input::escape());
    CHECK(s.doc.callouts().items.size() == 2);
}
