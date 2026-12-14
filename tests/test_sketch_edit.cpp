// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Sketch edit tools, groups, components and paint (docs/commands/sketch_edit_tools.md and sketch_groups_paint.md,
// section 5 of each).
#include <cmath>
#include <filesystem>
#include <memory>

#include "core/Blocks.h"
#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/File3dm.h"
#include "core/SketchModel.h"
#include "core/SketchPalette.h"
#include "core/SketchPicking.h"
#include "core/SurfaceTools.h"
#include "testing.h"

namespace fs = std::filesystem;

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
const double tol = 0.001;
bool near(double a, double b, double e = 1e-6) { return std::abs(a - b) <= e * (1 + std::abs(b)); }

std::string tempFile(const char* name)
{
    // Card 56A: this test process's own temporary folder (the build folder was shared by runs at the same time).
    const fs::path dir = fs::temp_directory_path() / "test_files_sketch";
    std::error_code ec;
    fs::create_directories(dir, ec);
    return (dir / name).string();
}

dn::SketchModel boxModel(double sx, double sy, double sz, const ON_3dPoint& at = P(0, 0))
{
    dn::SketchModel m(tol);
    m.addPolyline({at, at + ON_3dVector(sx, 0, 0), at + ON_3dVector(sx, sy, 0), at + ON_3dVector(0, sy, 0)}, true);
    m.pushPull(0, sz);
    return m;
}
// The brep face index (as picking gives it) of the model face whose centre is nearest p.
int brepFaceAt(const dn::SketchModel& m, const ON_3dPoint& p)
{
    int best = -1, k = 0, bk = -1;
    double bd = 1e300;
    for (int f = 0; f < int(m.faces().size()); ++f) {
        if (!m.faces()[size_t(f)].alive) continue;
        const double d = m.faceCenter(f).DistanceTo(p);
        if (d < bd) bd = d, best = f, bk = k;
        ++k;
    }
    return best >= 0 ? bk : -1;
}
int brepFaceAt(const dn::Document& doc, dn::ObjectId id, const ON_3dPoint& p) { return brepFaceAt(*dn::sketchModelOf(doc, id), p); }
// The brep edge running between two points.
int brepEdgeBetween(const dn::Document& doc, dn::ObjectId id, const ON_3dPoint& a, const ON_3dPoint& b)
{
    const ON_Brep* br = ON_Brep::Cast(doc.find(id)->geometry.get());
    for (int i = 0; br && i < br->m_E.Count(); ++i) {
        const ON_3dPoint s = br->m_E[i].PointAtStart(), e = br->m_E[i].PointAtEnd();
        if ((s.DistanceTo(a) < 1e-6 && e.DistanceTo(b) < 1e-6) || (s.DistanceTo(b) < 1e-6 && e.DistanceTo(a) < 1e-6)) return i;
    }
    return -1;
}
double volumeOf(const dn::Document& doc, dn::ObjectId id)
{
    const ON_Brep* b = ON_Brep::Cast(doc.find(id)->geometry.get());
    return b ? std::abs(dn::meshVolume(*b)) : -1;
}
// Every edge used by exactly two faces: a closed solid.
bool closedSolid(const dn::SketchModel& m)
{
    for (int e = 0; e < int(m.edges().size()); ++e)
        if (m.edges()[size_t(e)].alive && m.facesOfEdge(e).size() != 2) return false;
    return m.faceCount() > 0;
}
dn::ObjectId addBox(dn::Document& doc, double sx, double sy, double sz, const ON_3dPoint& at = P(0, 0))
{
    const auto ids = dn::storeSketch(doc, 0, boxModel(sx, sy, sz, at));
    return ids.empty() ? 0 : ids[0];
}
}  // namespace

// ---------------------------------------------------------------- sketch_edit_tools.md

TEST(sketch_eraser_merges_hides_softens)
{
    dn::Document doc;
    dn::CommandRunner run{doc};
    unsigned held = 0;
    run.setHeldKeys([&] { return held; });
    dn::SketchModel m(tol);
    m.addPolyline({P(0, 0), P(10, 0), P(10, 6), P(0, 6)}, true);
    m.addEdge(P(5, 0), P(5, 6));
    const auto id = dn::storeSketch(doc, 0, m)[0];
    CHECK(dn::sketchModelOf(doc, id)->faceCount() == 2);
    // 1: the line between two coplanar faces erased: one face.
    run.typed("SketchEraser");
    CHECK(run.prompt().pickEdges && run.prompt().stroke == 2);
    run.input(dn::Input::pickedEdge(id, brepEdgeBetween(doc, id, P(5, 0), P(5, 6)), P(5, 3)));
    run.input(dn::Input::enter());
    CHECK(dn::sketchModelOf(doc, id)->faceCount() == 1 && dn::sketchModelOf(doc, id)->edgeCount() == 4);
    // 7: one undo.
    run.typed("Undo");
    CHECK(dn::sketchModelOf(doc, id)->faceCount() == 2);
    // A drag across it (a stroke): the same; Shift hides it instead (the faces stay two, the line is not drawn).
    run.typed("SketchEraser");
    dn::Input stroke;
    stroke.kind = dn::Input::Kind::Stroke;
    stroke.samples.push_back({id, P(5, 3), true});
    held = dn::CommandContext::HeldShift;
    run.input(stroke);
    held = 0;
    auto h = dn::sketchModelOf(doc, id);
    CHECK(h->faceCount() == 2);
    int hidden = 0;
    for (const auto& e : h->edges()) hidden += e.alive && e.hidden;
    CHECK(hidden == 1);
    CHECK(dn::sketchWireCurves(*doc.find(id)->geometry).size() == 6);  // 7 edges, the hidden one not drawn
    // Erase by drag merges; Ctrl softens.
    run.input(dn::Input::enter());
    run.typed("Undo");
    run.typed("SketchEraser");
    run.input(stroke);
    run.input(dn::Input::enter());
    CHECK(dn::sketchModelOf(doc, id)->faceCount() == 1);
    run.typed("Undo");
    run.typed("SketchEraser");
    held = dn::CommandContext::HeldControl;
    run.input(stroke);
    held = 0;
    run.input(dn::Input::enter());
    int soft = 0;
    const auto softened = dn::sketchModelOf(doc, id);
    for (const auto& e : softened->edges()) soft += e.alive && e.soft;
    CHECK(soft == 1 && dn::sketchModelOf(doc, id)->faceCount() == 2);
    // The sweep picks the edges a dragged path passes near (Top view, 1 pixel per unit).
    const dn::Projector top = [](const ON_3dPoint& p) { return ON_2dPoint(p.x, -p.y); };
    const auto swept = dn::sketchEdgesAlong(doc, top, {ON_2dPoint(4, -3), ON_2dPoint(6, -3.2)}, 2);
    CHECK(swept.size() == 1 && swept[0].object == id && near(swept[0].point.x, 5));
}

TEST(sketch_offset_face)
{
    // 2: a box's top offset 1: a ring of edges inside it, two faces there.
    dn::Document doc;
    dn::CommandRunner run{doc};
    const auto id = addBox(doc, 10, 10, 10);
    run.typed("SketchOffset");
    run.input(dn::Input::pickedFace(id, brepFaceAt(doc, id, P(5, 5, 10)), P(5, 5, 10)));
    CHECK(run.active());
    // The preview follows the cursor: 2 in from the side.
    const auto pv = run.preview(P(2, 5, 10));
    CHECK(pv.shapes.size() == 1 && pv.shapes[0].size() == 5 && near(pv.shapes[0][0].x, 2, 1e-9));
    run.typed("1");
    CHECK(!run.active());
    auto m = dn::sketchModelOf(doc, id);
    int top = 0;
    for (int f = 0; f < int(m->faces().size()); ++f)
        if (m->faces()[size_t(f)].alive && near(m->faceCenter(f).z, 10)) ++top;
    CHECK(top == 2 && m->faceCount() == 7);
    CHECK(m->findVertex(P(1, 1, 10)) >= 0 && m->findVertex(P(9, 9, 10)) >= 0);
    CHECK(near(m->faceArea(m->faceAt(P(5, 5, 10))), 64));
    // Too far: refused, nothing changes.
    dn::SketchModel b = boxModel(10, 10, 10);
    CHECK(b.offsetLoop(b.faceAt(P(5, 5, 10)), 6).empty());
    // 7: one undo.
    run.typed("Undo");
    CHECK(dn::sketchModelOf(doc, id)->faceCount() == 6);
}

TEST(sketch_follow_me_mitred_loop)
{
    // 3: an L-shaped profile swept round a rectangle: a closed ring, mitred at the corners.
    dn::Document doc;
    dn::CommandRunner run{doc};
    dn::SketchModel path(tol);
    path.addPolyline({P(0, 0), P(20, 0), P(20, 10), P(0, 10)}, true);
    const auto pathId = dn::storeSketch(doc, 0, path)[0];
    dn::SketchModel prof(tol);
    prof.addPolyline({P(10, 0, 0), P(10, 1, 0), P(10, 1, 0.3), P(10, 0.3, 0.3), P(10, 0.3, 3), P(10, 0, 3)}, true);
    CHECK(prof.faceCount() == 1);
    const auto profId = dn::storeSketch(doc, 0, prof)[0];
    run.typed("SketchFollowMe");
    run.input(dn::Input::pickedFace(profId, 0, P(10, 0.5, 0.2)));
    CHECK(run.active() && run.prompt().faceUnderCursor && run.prompt().curveUnderCursor);
    run.input(dn::Input::pickedFace(pathId, 0, P(5, 5)));
    CHECK(!run.active());
    auto m = dn::sketchModelOf(doc, profId);
    CHECK(m && m->faceCount() == 30);  // 6 sides x 5 runs (the start splits the first side), the profile gone inside
    CHECK(m && closedSolid(*m));
    // Mitred: the inner corner of the L's foot meets at 45 degrees.
    CHECK(m->findVertex(P(19, 1, 0)) >= 0 && m->findVertex(P(20, 0, 3)) >= 0 && m->findVertex(P(1, 9, 0)) >= 0);
    const ON_Brep* b = ON_Brep::Cast(doc.find(profId)->geometry.get());
    CHECK(b && b->IsValid() && b->IsSolid());
    // An open path: the profile at its start, an end face, 6 sides.
    dn::SketchModel o(tol);
    o.addPolyline({P(0, 0, 0), P(0, 1, 0), P(0, 1, 1), P(0, 0, 1)}, true);
    CHECK(o.followMe(0, {P(0, 0.5, 0.5), P(10, 0.5, 0.5), P(10, 10.5, 0.5)}, false) > 0);
    CHECK(o.faceCount() == 10 && closedSolid(o));
    // 7: one undo.
    run.typed("Undo");
    CHECK(dn::sketchModelOf(doc, profId)->faceCount() == 1);
}

TEST(sketch_move_points_and_edges)
{
    // 4: a line drawn along the middle of a box's top, moved up 5: a pitched roof, two sloping faces.
    dn::Document doc;
    dn::CommandRunner run{doc};
    unsigned held = 0;
    run.setHeldKeys([&] { return held; });
    auto box = boxModel(10, 10, 10);
    box.addEdge(P(5, 0, 10), P(5, 10, 10));
    const auto id = dn::storeSketch(doc, 0, box)[0];
    CHECK(dn::sketchModelOf(doc, id)->faceCount() == 7);
    // Esc puts it back (nothing changed).
    run.typed("SketchMove");
    CHECK(run.prompt().faceUnderCursor && run.prompt().curveUnderCursor);
    run.input(dn::Input::pickedEdge(id, brepEdgeBetween(doc, id, P(5, 0, 10), P(5, 10, 10)), P(5, 5, 10)));
    const auto pv = run.preview(P(5, 5, 13));
    CHECK(pv.highlight && !pv.shapes.empty() && pv.quiet.size() == 1);
    run.input(dn::Input::escape());
    CHECK(dn::sketchModelOf(doc, id)->findVertex(P(5, 0, 10)) >= 0);
    run.typed("SketchMove");
    run.input(dn::Input::pickedEdge(id, brepEdgeBetween(doc, id, P(5, 0, 10), P(5, 10, 10)), P(5, 5, 10)));
    run.input(dn::Input::picked(P(5, 5, 15)));
    CHECK(!run.active());
    auto m = dn::sketchModelOf(doc, id);
    int slopes = 0;
    for (const auto& f : m->faces())
        if (f.alive && std::abs(f.normal.x) > 0.3 && f.normal.z > 0.3) ++slopes;
    CHECK(slopes == 2 && m->faceCount() == 7);
    CHECK(m->findVertex(P(5, 0, 15)) >= 0 && m->findVertex(P(5, 10, 15)) >= 0);
    const ON_Brep* b = ON_Brep::Cast(doc.find(id)->geometry.get());
    CHECK(b && b->IsValid() && b->IsSolid() && near(volumeOf(doc, id), 1000 + 0.5 * 10 * 5 * 10, 1e-6));
    // 7: one undo.
    run.typed("Undo");
    CHECK(dn::sketchModelOf(doc, id)->findVertex(P(5, 0, 10)) >= 0);
    // One corner moved up: the top goes out of plane, so it folds into two flat faces.
    dn::SketchModel c = boxModel(10, 10, 10);
    CHECK(c.transformVertices({c.findVertex(P(10, 10, 10))}, ON_Xform::TranslationTransformation(0, 0, 3)));
    CHECK(c.faceCount() == 7 && closedSolid(c));
    for (int f = 0; f < int(c.faces().size()); ++f) {
        if (!c.faces()[size_t(f)].alive) continue;
        const ON_Plane pl = c.facePlane(f);
        for (int v : c.faces()[size_t(f)].outer) CHECK(std::abs(pl.DistanceTo(c.point(v))) < 1e-9);
    }
    // Ctrl copies: a whole selected object, twice as many afterwards.
    doc.select(id);
    run.typed("SketchMove");
    run.input(dn::Input::picked(P(0, 0)));
    held = dn::CommandContext::HeldControl;
    run.input(dn::Input::picked(P(20, 0)));
    held = 0;
    CHECK(doc.objects().size() == 2);
}

TEST(sketch_rotate_on_face)
{
    dn::Document doc;
    dn::CommandRunner run{doc};
    const auto id = addBox(doc, 10, 4, 2);
    doc.select(id);
    run.typed("SketchRotate");
    // The protractor lies on the face under the cursor (here a standing one: its normal is -y).
    run.input(dn::Input::pickedFace(id, brepFaceAt(doc, id, P(5, 0, 1)), P(0, 0, 0)));
    CHECK(run.active());
    run.input(dn::Input::picked(P(10, 0, 0)));
    run.input(dn::Input::typed("90"));
    CHECK(!run.active());
    const auto bb = dn::sketchModelOf(doc, id)->boundingBox();
    // Turned 90 degrees about -y through the origin: x goes to z (or -z).
    CHECK(near(bb.m_max.z - bb.m_min.z, 10, 1e-6) && near(bb.m_max.x - bb.m_min.x, 2, 1e-6));
    // Rounded to 15 degree steps within 3 degrees.
    run.typed("Undo");
    doc.select(id);
    run.typed("SketchRotate");
    run.input(dn::Input::picked(P(0, 0)));
    run.input(dn::Input::picked(P(10, 0)));
    const auto pv = run.preview(P(10, 10.0 * std::tan(44.0 * ON_PI / 180)));
    CHECK(pv.readout == "45.00°");
}

TEST(sketch_cut_in_two)
{
    // 5: SketchCut across the middle of a box: two objects.
    dn::Document doc;
    dn::CommandRunner run{doc};
    const auto id = addBox(doc, 10, 10, 10);
    run.typed("SketchCut");
    run.input(dn::Input::pickedFace(id, brepFaceAt(doc, id, P(5, 5, 10)), P(5, 5, 10)));
    // The section shows, see-through, as the cursor moves; near a side along y the cut goes across x.
    const auto pv = run.preview(P(5, 2, 10));
    CHECK(pv.fills.size() == 1 && pv.fills[0].size() == 1);
    run.input(dn::Input::picked(P(5, 2, 10)));
    CHECK(!run.active() && doc.objects().size() == 2);
    double total = 0;
    for (const auto& o : doc.objects()) {
        auto m = dn::sketchModelOf(doc, o.id);
        CHECK(m && m->faceCount() == 6 && closedSolid(*m));
        total += volumeOf(doc, o.id);
        CHECK(near(volumeOf(doc, o.id), 500, 1e-6));
    }
    CHECK(near(total, 1000, 1e-6));
    // A box with a hole through it cut across the hole: each half closed, its section a face with a notch (two loops).
    auto holed = boxModel(10, 10, 10);
    holed.addPolyline({P(3, 3, 10), P(7, 3, 10), P(7, 7, 10), P(3, 7, 10)}, true);
    holed.pushPull(holed.faceAt(P(5, 5, 10)), -10);
    dn::SketchModel f, k;
    CHECK(holed.splitByPlane(ON_Plane(P(0, 0, 5), ON_3dVector::ZAxis), f, k));
    CHECK(closedSolid(f) && closedSolid(k) && f.faceCount() == 10 && k.faceCount() == 10);
    // 7: one undo.
    run.typed("Undo");
    CHECK(doc.objects().size() == 1 && dn::sketchModelOf(doc, id)->faceCount() == 6);
}

TEST(sketch_hole_through_snap)
{
    // 6: a hole whose depth comes near the thickness: held at "through", it goes through.
    dn::Document doc;
    dn::CommandRunner run{doc};
    const auto id = addBox(doc, 10, 10, 10);
    run.typed("SketchHole");
    run.input(dn::Input::pickedFace(id, brepFaceAt(doc, id, P(5, 5, 10)), P(3, 3, 10)));
    CHECK(run.prompt().hoverFace.has_value());
    run.input(dn::Input::picked(P(7, 7, 10)));
    CHECK(run.prompt().constrainTo.has_value());
    const auto pv = run.preview(P(5, 5, 1.2));  // 8.8 deep: within 15% of 10
    CHECK(pv.readout.find("through") != std::string::npos);
    run.input(dn::Input::picked(P(5, 5, 1.2)));
    CHECK(!run.active());
    auto m = dn::sketchModelOf(doc, id);
    CHECK(m->faceCount() == 10 && closedSolid(*m));
    CHECK(near(volumeOf(doc, id), 1000 - 160, 1e-6));
    // A shallow one is a pocket; outwards it is a boss.
    run.typed("Undo");
    CHECK(dn::sketchModelOf(doc, id)->faceCount() == 6);
    run.typed("SketchHole");
    run.input(dn::Input::pickedFace(id, brepFaceAt(doc, id, P(5, 5, 10)), P(3, 3, 10)));
    run.input(dn::Input::picked(P(7, 7, 10)));
    run.typed("-2");
    CHECK(near(volumeOf(doc, id), 1000 + 32, 1e-6));
}

// ---------------------------------------------------------------- sketch_groups_paint.md

TEST(sketch_group_keeps_apart)
{
    dn::Document doc;
    dn::CommandRunner run{doc};
    // Without a group, a rectangle drawn from a box's corner joins the box.
    const auto plain = addBox(doc, 10, 10, 10);
    run.typed("SketchRectangle");
    run.input(dn::Input::picked(P(10, 0)));
    run.input(dn::Input::picked(P(20, 10)));
    run.input(dn::Input::escape());
    CHECK(doc.objects().size() == 1);
    run.typed("Undo");
    // 1: grouped first, the second box stays apart and the first keeps its 6 faces.
    doc.select(plain);
    run.typed("SketchMakeGroup");
    CHECK(!run.active() && dn::isSketchGroup(*doc.find(plain)));
    run.typed("SketchRectangle");
    run.input(dn::Input::picked(P(10, 0)));
    run.input(dn::Input::picked(P(20, 10)));
    run.typed("10");
    CHECK(doc.objects().size() == 2);
    CHECK(dn::sketchModelOf(doc, plain)->faceCount() == 6);
    // Edits keep it a group (storeSketch keeps the mark), and it is saved with the file.
    auto m = dn::sketchModelOf(doc, plain);
    m->pushPull(m->faceAt(P(5, 5, 10)), 2);
    dn::storeSketch(doc, plain, *m);
    CHECK(dn::isSketchGroup(*doc.find(plain)));
    const std::string path = tempFile("sketch_group.3dm");
    CHECK(dn::write3dm(doc, path));
    dn::Document again;
    CHECK(dn::read3dm(again, path));
    int groups = 0;
    for (const auto& o : again.objects()) groups += dn::isSketchGroup(o);
    CHECK(groups == 1);
    // Parts picked on their own grouped: they leave their object for a group of their own.
    dn::Document d2;
    dn::CommandRunner r2{d2};
    dn::SketchModel two(tol);
    two.addPolyline({P(0, 0), P(10, 0), P(10, 6), P(0, 6)}, true);
    two.addEdge(P(5, 0), P(5, 6));
    const auto tid = dn::storeSketch(d2, 0, two)[0];
    const auto tm = dn::sketchModelOf(d2, tid);
    d2.setSketchParts({{tid, 1, tm->faceAt(P(2, 3))}});
    r2.typed("SketchMakeGroup");
    CHECK(d2.objects().size() == 2 && dn::sketchModelOf(d2, tid)->faceCount() == 1);
}

TEST(sketch_edit_group_fades_the_rest)
{
    // 2: a group opened (a double click runs SketchEditGroup with its id): the rest faded and not pickable; drawing goes
    // into the group; Esc, a click outside or SketchEditGroup again closes it.
    dn::Document doc;
    dn::CommandRunner run{doc};
    const auto g = addBox(doc, 10, 10, 10);
    const auto other = addBox(doc, 5, 5, 5, P(30, 0));
    CHECK(dn::setSketchGroup(doc, g, true));
    run.start("SketchEditGroup", std::to_string(g));
    CHECK(doc.sketchGroupEdit() == g);
    CHECK(doc.fadedForBlockEdit(*doc.find(other)) && !doc.fadedForBlockEdit(*doc.find(g)));
    CHECK(!doc.isSelectable(*doc.find(other)) && doc.isSelectable(*doc.find(g)));
    run.typed("SketchLine");
    run.input(dn::Input::picked(P(50, 50)));
    run.input(dn::Input::picked(P(60, 50)));
    run.input(dn::Input::escape());
    CHECK(doc.objects().size() == 2 && dn::sketchModelOf(doc, g)->edgeCount() == 13);
    run.typed("SketchEditGroup");
    CHECK(doc.sketchGroupEdit() == 0 && !doc.fadedForBlockEdit(*doc.find(other)));
}

TEST(sketch_component_copies_change_together)
{
    // 3: a component copied three times; one edited: all four change.
    dn::Document doc;
    dn::CommandRunner run{doc};
    const auto id = addBox(doc, 4, 4, 4);
    doc.select(id);
    run.typed("SketchMakeComponent");
    CHECK(!run.active() && doc.objects().size() == 1 && doc.blocks().size() == 1);
    const auto inst = doc.objects()[0].id;
    CHECK(dn::instanceRef(*doc.find(inst)));
    for (int i = 1; i <= 3; ++i) {
        doc.setSelection({inst});
        run.typed("SketchMove");
        run.typed("Copy");
        run.input(dn::Input::picked(P(0, 0)));
        run.input(dn::Input::picked(P(10.0 * i, 0)));
    }
    CHECK(doc.objects().size() == 4);
    run.start("SketchEditGroup", std::to_string(doc.objects()[2].id));
    CHECK(doc.blockEdit().has_value());
    dn::ObjectId member = 0;
    for (const auto& o : doc.objects())
        if (doc.inBlockEdit(o) && dn::isSketchObject(o)) member = o.id;
    CHECK(member != 0);
    auto m = dn::sketchModelOf(doc, member);
    const auto top = m->boundingBox().m_max.z;
    m->pushPull(m->faceAt(m->boundingBox().Center() + ON_3dVector(0, 0, top / 2)), 3);
    dn::storeSketch(doc, member, *m);
    run.typed("BlockEditClose");
    CHECK(!doc.blockEdit());
    int tall = 0;
    for (const auto& o : doc.objects())
        if (const auto* r = dn::instanceRef(o)) {
            const auto bb = dn::blockBox(doc, r->m_instance_definition_uuid, r->m_xform);
            tall += std::abs(bb.m_max.z - bb.m_min.z - 7) < 0.5;  // a brep's box is padded a little
        }
    CHECK(tall == 4);
    // Exploded, a component's Sketch faces are plain again and join what they touch.
    doc.setSelection({doc.objects()[0].id});
    run.typed("SketchExplode");
    int sketches = 0;
    for (const auto& o : doc.objects()) sketches += dn::isSketchObject(o) && !dn::isSketchGroup(o);
    CHECK(sketches == 1 && doc.objects().size() == 4);
}

TEST(sketch_click_selection)
{
    // 4: one click a face, two the face and its edges, three everything joined to it (not what lies apart).
    dn::Document doc;
    auto box = boxModel(10, 10, 10);
    box.addPolyline({P(30, 0), P(40, 0), P(40, 10), P(30, 10)}, true);  // apart, in the same object
    const auto id = dn::storeSketch(doc, 0, box)[0];
    const dn::Projector top = [](const ON_3dPoint& p) { return ON_2dPoint(p.x, -p.y); };
    const auto depth = [](const ON_3dPoint& p) { return 100 - p.z; };
    const auto pick = dn::sketchPartAt(doc, top, depth, ON_2dPoint(5, -5), 4);
    CHECK(pick && pick.kind == 1);
    auto m = dn::sketchModelOf(doc, id);
    CHECK(near(m->faceCenter(pick.index).z, 10));  // the top, not the bottom behind it
    CHECK(dn::sketchClickParts(*m, pick, 1).size() == 1);
    CHECK(dn::sketchClickParts(*m, pick, 2).size() == 5);
    const auto all = dn::sketchClickParts(*m, pick, 3);
    CHECK(all.size() == 6 + 12);
    const auto edge = dn::sketchPartAt(doc, top, depth, ON_2dPoint(10.5, -5), 4);
    CHECK(edge && edge.kind == 0);
    CHECK(dn::sketchClickParts(*m, edge, 2).size() == 3);  // the edge and its two faces
    // A view without depth (wireframe: no faces hide anything) gives no distance function: a click on a face still picks
    // it, it does not crash (the user, 2026-11-16: DNURBS quit on a click).
    const auto flat = dn::sketchPartAt(doc, top, {}, ON_2dPoint(5, -5), 4);
    CHECK(flat && flat.kind == 1);
    // Picked parts are kept until the object changes, and drawn.
    doc.setSketchParts(all);
    CHECK(doc.sketchParts().size() == 18 && !dn::sketchPartFills(doc).empty() && !dn::sketchPartMarks(doc).empty());
    const auto sel = dn::sketchSelection(doc);
    CHECK(sel.parts.size() == 1 && sel.parts.at(id).first.size() == 6);
    dn::storeSketch(doc, id, *m);
    CHECK(doc.sketchParts().empty());
    // Groups are picked whole, not by part.
    dn::setSketchGroup(doc, id, true);
    CHECK(!dn::sketchPartAt(doc, top, depth, ON_2dPoint(5, -5), 4));
}

TEST(sketch_paint_faces)
{
    // 5: one face painted: only it changes colour; saved, the polysurface's face colour is there for Rhino.
    dn::Document doc;
    dn::CommandRunner run{doc};
    unsigned held = 0;
    run.setHeldKeys([&] { return held; });
    const auto id = addBox(doc, 10, 10, 10);
    run.typed("SketchPaint");
    run.typed("Brick");
    run.input(dn::Input::pickedFace(id, brepFaceAt(doc, id, P(5, 5, 10)), P(5, 5, 10)));
    run.input(dn::Input::enter());
    const ON_Color brick(0xc8, 0x55, 0x3a);
    auto m = dn::sketchModelOf(doc, id);
    int painted = 0;
    for (const auto& f : m->faces()) painted += f.alive && f.color == brick;
    CHECK(painted == 1 && m->faces()[size_t(m->faceAt(P(5, 5, 10)))].color == brick);
    const std::string path = tempFile("sketch_paint.3dm");
    CHECK(dn::write3dm(doc, path));
    ONX_Model model;
    CHECK(model.Read(path.c_str()));
    int coloured = 0, faces = 0;
    ONX_ModelComponentIterator it(model, ON_ModelComponent::Type::ModelGeometry);
    for (const ON_ModelComponent* c = it.FirstComponent(); c; c = it.NextComponent()) {
        const auto* mg = ON_ModelGeometryComponent::Cast(c);
        const ON_Brep* b = mg ? ON_Brep::Cast(mg->Geometry(nullptr)) : nullptr;
        for (int i = 0; b && i < b->m_F.Count(); ++i, ++faces)
            if (b->m_F[i].PerFaceColor() == brick) ++coloured;
    }
    CHECK(coloured == 1 && faces == 6);
    // 7: one undo.
    run.typed("Undo");
    painted = 0;
    const auto undone = dn::sketchModelOf(doc, id);
    for (const auto& f : undone->faces()) painted += f.alive && f.color == brick;
    CHECK(painted == 0);
    run.typed("Redo");
    // Option takes a face's colour; Shift paints every joined face of that colour.
    run.typed("SketchPaint");
    run.typed("Sky");
    held = dn::CommandContext::HeldOption;
    run.input(dn::Input::pickedFace(id, brepFaceAt(doc, id, P(5, 5, 10)), P(5, 5, 10)));
    CHECK(run.prompt().options.size() == 1 && run.prompt().options[0].value == "Brick");
    run.typed("GreyBlue");
    held = dn::CommandContext::HeldShift;
    run.input(dn::Input::pickedFace(id, brepFaceAt(doc, id, P(5, 0, 5)), P(5, 0, 5)));
    held = 0;
    run.input(dn::Input::enter());
    painted = 0;
    const auto joined = dn::sketchModelOf(doc, id);
    for (const auto& f : joined->faces()) painted += f.alive && f.color == ON_Color(0x4a, 0x7c, 0x8a);
    CHECK(painted == 5);
    CHECK(dn::paletteIndexNamed("#102030") >= 0 && dn::sketchPalette()[size_t(dn::paletteIndexNamed("#102030"))].color == ON_Color(16, 32, 48));
}

// Card 58E: SketchHole and SketchMove take typed points as well as clicks on a face.
TEST(sketch_hole_move_typed_points)
{
    dn::Document doc;
    dn::CommandRunner run{doc};
    const auto id = addBox(doc, 10, 10, 10);
    doc.clearSelection();
    run.typed("SketchHole");
    run.typed("3,3,10");
    CHECK(run.active() && run.prompt().hoverFace.has_value());
    run.typed("7,7,10");
    run.typed("-2");
    CHECK(!run.active());
    CHECK(near(volumeOf(doc, id), 1000 + 32, 1e-6));
    run.typed("Undo");
    // A point off every face is refused, the command still waiting.
    run.typed("SketchHole");
    run.typed("50,50,50");
    CHECK(run.active());
    run.input(dn::Input::escape());
    // SketchMove: the top face named by a typed point on it, moved up 5.
    doc.clearSelection();
    run.typed("SketchMove");
    run.typed("5,5,10");
    CHECK(run.active());
    run.typed("5,5,15");
    CHECK(!run.active());
    CHECK(near(volumeOf(doc, id), 1500, 1e-6));
}
