// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Sketch architectural tools, the commands (docs/commands/sketch_1001_*.md, section 5 of each card). The geometry's own
// tests are in test_sketch_1001_model.cpp.
#include <cmath>
#include <memory>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/SketchModel.h"
#include "core/SurfaceTools.h"
#include "core/commands/Sketch1001Common.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
const double tol = 0.001;
bool near(double a, double b, double e = 1e-6) { return std::abs(a - b) <= e * (1 + std::abs(b)); }

dn::SketchModel boxModel(double sx, double sy, double sz, const ON_3dPoint& at = P(0, 0))
{
    dn::SketchModel m(tol);
    m.addPolyline({at, at + ON_3dVector(sx, 0, 0), at + ON_3dVector(sx, sy, 0), at + ON_3dVector(0, sy, 0)}, true);
    m.pushPull(0, sz);
    return m;
}
dn::ObjectId store(dn::Document& doc, const dn::SketchModel& m)
{
    const auto ids = dn::storeSketch(doc, 0, m);
    return ids.empty() ? 0 : ids[0];
}
// The brep face index (as picking gives it) of the model face p lies on, else the one whose centre is nearest p (card
// SK-ROUND: since SK-PUSH a push through merges the pieces of a face, so a wall's face with a door in it is one U-shaped
// face whose centre can be nearer another face).
int brepFaceAt(const dn::Document& doc, dn::ObjectId id, const ON_3dPoint& p)
{
    const auto m = dn::sketchModelOf(doc, id);
    const int on = m->faceAt(p);
    int k = 0, bk = -1;
    double bd = 1e300;
    for (int f = 0; f < int(m->faces().size()); ++f) {
        if (!m->faces()[size_t(f)].alive) continue;
        if (f == on) return k;
        const double d = m->faceCenter(f).DistanceTo(p);
        if (d < bd) bd = d, bk = k;
        ++k;
    }
    return bk;
}
int brepEdgeBetween(const dn::Document& doc, dn::ObjectId id, const ON_3dPoint& a, const ON_3dPoint& b)
{
    const ON_Brep* br = ON_Brep::Cast(doc.find(id)->geometry.get());
    for (int i = 0; br && i < br->m_E.Count(); ++i) {
        const ON_3dPoint s = br->m_E[i].PointAtStart(), e = br->m_E[i].PointAtEnd();
        if ((s.DistanceTo(a) < 1e-6 && e.DistanceTo(b) < 1e-6) || (s.DistanceTo(b) < 1e-6 && e.DistanceTo(a) < 1e-6)) return i;
    }
    return -1;
}
dn::Input face(const dn::Document& doc, dn::ObjectId id, const ON_3dPoint& p) { return dn::Input::pickedFace(id, brepFaceAt(doc, id, p), p); }
bool closedSolid(const dn::SketchModel& m)
{
    for (int e = 0; e < int(m.edges().size()); ++e)
        if (m.edges()[size_t(e)].alive && m.facesOfEdge(e).size() != 2) return false;
    return m.faceCount() > 0;
}
double volumeOf(const dn::Document& doc, dn::ObjectId id)
{
    const ON_Brep* b = ON_Brep::Cast(doc.find(id)->geometry.get());
    return b ? std::abs(dn::meshVolume(*b)) : -1;
}
size_t count(const dn::Document& doc) { return doc.objects().size(); }
dn::ObjectId last(const dn::Document& doc) { return doc.objects().empty() ? 0 : doc.objects().back().id; }
// The standing face 0..w x 0..h at y = 0, facing -Y.
dn::ObjectId standingFace(dn::Document& doc, double w, double h)
{
    dn::SketchModel m(tol);
    m.addFaceRaw({P(0, 0, 0), P(w, 0, 0), P(w, 0, h), P(0, 0, h)}, {}, -ON_3dVector::YAxis);
    return store(doc, m);
}
}  // namespace

// ---------------------------------------------------------------- sketch_1001_setout.md

TEST(s1001_point_on_face_divide)
{
    dn::Document doc;
    dn::CommandRunner run{doc};
    const auto box = store(doc, boxModel(10, 10, 10));
    // 1: on the front, 3 across and 2 up from its lower left corner.
    run.typed("SketchPointOnFace");
    run.input(face(doc, box, P(5, 0, 5)));
    run.input(dn::Input::picked(P(0, 0, 0)));
    run.typed("3,2");
    run.input(dn::Input::enter());
    const ON_Point* pt = ON_Point::Cast(doc.find(last(doc))->geometry.get());
    CHECK(pt && pt->point.DistanceTo(P(3, 0, 2)) < 1e-9);
    // 9: one undo.
    run.typed("Undo");
    CHECK(count(doc) == 1);
    // 2: an edge 10 long in 4.
    dn::SketchModel l(tol);
    l.addEdge(P(0, 0), P(10, 0));
    const auto line = store(doc, l);
    run.start("SketchDivide", "Mode=Count Count=4 Arrange=Ends");
    run.input(dn::Input::pickedCurve(line, P(0.5, 0)));
    run.input(dn::Input::enter());
    auto m = dn::sketchModelOf(doc, line);
    CHECK(m->edgeCount() == 4 && m->findVertex(P(2.5, 0)) >= 0 && m->findVertex(P(7.5, 0)) >= 0);
    run.typed("Undo");
    // 3: every 3 from the middle.
    run.start("SketchDivide", "Mode=Distance Distance=3 From=Middle");
    run.input(dn::Input::pickedCurve(line, P(0.5, 0)));
    run.input(dn::Input::enter());
    m = dn::sketchModelOf(doc, line);
    CHECK(m->edgeCount() == 4 && m->findVertex(P(2, 0)) >= 0 && m->findVertex(P(5, 0)) >= 0 && m->findVertex(P(8, 0)) >= 0);
    run.typed("Undo");
    // 4: at most 3 a piece: 4 pieces; Points=Yes adds point objects too.
    const size_t before = count(doc);
    run.start("SketchDivide", "Mode=MaxLength MaxLength=3 Points=Yes");
    run.input(dn::Input::pickedCurve(line, P(0.5, 0)));
    run.input(dn::Input::enter());
    CHECK(dn::sketchModelOf(doc, line)->edgeCount() == 4 && count(doc) == before + 5);
}

TEST(s1001_align_perp_faces)
{
    dn::Document doc;
    dn::CommandRunner run{doc};
    // 5: three points onto three: turned a quarter and moved.
    const auto box = store(doc, boxModel(1, 1, 1));
    doc.select(box);
    run.typed("SketchAlign");
    for (const auto& p : {P(0, 0), P(1, 0), P(0, 1), P(5, 5), P(5, 6), P(4, 5)}) run.input(dn::Input::picked(p));
    CHECK(!run.active());
    auto m = dn::sketchModelOf(doc, box);
    CHECK(m->findVertex(P(5, 5)) >= 0 && m->findVertex(P(5, 6)) >= 0 && m->findVertex(P(4, 6)) >= 0 && m->findVertex(P(4, 6, 1)) >= 0);
    doc.clearSelection();
    run.typed("Undo");
    CHECK(dn::sketchModelOf(doc, box)->findVertex(P(0, 0)) >= 0);
    // 6: square to the top, 5 long, joined to the box.
    const auto b10 = store(doc, boxModel(10, 10, 10, P(20, 0)));
    run.typed("SketchPerpLine");
    run.input(face(doc, b10, P(25, 5, 10)));
    run.typed("5");
    m = dn::sketchModelOf(doc, b10);
    CHECK(m->findEdge(m->findVertex(P(25, 5, 10)), m->findVertex(P(25, 5, 15))) >= 0);
    // 7: a face on a sloping plane through three points.
    run.typed("SketchFaceOnPlane");
    for (const auto& p : {P(0, 20, 0), P(10, 20, 0), P(0, 30, 5)}) run.input(dn::Input::picked(p));
    for (const auto& p : {P(1, 21), P(5, 21), P(5, 25), P(1, 25)}) run.input(dn::Input::picked(p));
    run.input(dn::Input::enter());
    m = dn::sketchModelOf(doc, last(doc));
    CHECK(m && m->faceCount() == 1);
    ON_Plane slope;
    slope.CreateFromPoints(P(0, 20, 0), P(10, 20, 0), P(0, 30, 5));
    bool onPlane = true;
    for (const auto& v : m->vertices())
        if (v.alive) onPlane = onPlane && std::abs(slope.DistanceTo(v.p)) < 1e-9;
    CHECK(onPlane && m->findVertex(P(1, 21, 0.5)) >= 0);
    // 8: four points not quite flat: a face on the plane fitted to them.
    run.typed("SketchBestFitFace");
    for (const auto& p : {P(0, 40, 0), P(10, 40, 0.1), P(10, 50, 0), P(0, 50, 0.1)}) run.input(dn::Input::picked(p));
    run.input(dn::Input::enter());
    m = dn::sketchModelOf(doc, last(doc));
    CHECK(m && m->faceCount() == 1 && m->vertexCount() == 4);
    CHECK(m->findVertex(P(0, 40, 0.05)) >= 0 && m->findVertex(P(10, 40, 0.05)) >= 0);
}

// ---------------------------------------------------------------- sketch_1001_draw_edit.md

TEST(s1001_extrude_along_taper)
{
    dn::Document doc;
    dn::CommandRunner run{doc};
    dn::SketchModel sq(tol);
    sq.addPolyline({P(0, 0), P(1, 0), P(1, 1), P(0, 1)}, true);
    const auto prof = store(doc, sq);
    dn::SketchModel path(tol);
    path.addEdge(P(0.5, 0.5), P(5.5, 0.5, 5));
    const auto pathId = store(doc, path);
    // 1: along a slanting line, the square keeps level: an oblique prism.
    run.typed("SketchExtrudeAlong");
    run.input(dn::Input::pickedFace(prof, 0, P(0.5, 0.5)));
    run.input(dn::Input::pickedCurve(pathId, P(3, 0.5, 2.5)));
    CHECK(!run.active());
    auto m = dn::sketchModelOf(doc, prof);
    CHECK(m->faceCount() == 6 && closedSolid(*m) && near(volumeOf(doc, prof), 5, 1e-6));
    CHECK(m->findVertex(P(6, 1, 5)) >= 0);
    run.typed("Undo");
    CHECK(dn::sketchModelOf(doc, prof)->faceCount() == 1);
    // 2: 10 x 10 up 5 to a top 2 in from each side.
    dn::SketchModel big(tol);
    big.addPolyline({P(10, 0), P(20, 0), P(20, 10), P(10, 10)}, true);
    const auto bid = store(doc, big);
    run.start("SketchExtrudeTaper", "Height=5 Taper=Inset Inset=2");
    run.input(dn::Input::pickedFace(bid, 0, P(15, 5)));
    CHECK(!run.preview(P(0, 0)).shapes.empty());
    run.input(dn::Input::enter());
    m = dn::sketchModelOf(doc, bid);
    CHECK(m->faceCount() == 6 && closedSolid(*m) && near(m->faceArea(m->faceAt(P(15, 5, 5))), 36));
}

TEST(s1001_fillet_chamfer_extend_offset)
{
    dn::Document doc;
    dn::CommandRunner run{doc};
    dn::SketchModel r(tol);
    r.addPolyline({P(0, 0), P(10, 0), P(10, 6), P(0, 6)}, true);
    const auto id = store(doc, r);
    // 3: a corner rounded: every arc point 2 from the centre, still one face.
    run.start("SketchFillet", "Radius=2 Segments=6");
    run.input(dn::Input::pickedEdge(id, brepEdgeBetween(doc, id, P(10, 0), P(10, 6)), P(10, 5.5)));
    run.input(dn::Input::enter());
    auto m = dn::sketchModelOf(doc, id);
    CHECK(m->faceCount() == 1 && m->findVertex(P(10, 6)) < 0);
    bool onArc = true;
    int arcPts = 0;
    for (const auto& v : m->vertices())
        if (v.alive && v.p.x > 8 - 1e-9 && v.p.y > 4 - 1e-9) onArc = onArc && near(v.p.DistanceTo(P(8, 4)), 2, 1e-9), ++arcPts;
    CHECK(onArc && arcPts == 7);
    // 4: a corner cut 2 along the picked edge, 3 along the other: 5 edges... with the arc, more; check the cut.
    run.start("SketchChamfer", "Distance1=2 Distance2=3");
    run.input(dn::Input::pickedEdge(id, brepEdgeBetween(doc, id, P(0, 0), P(10, 0)), P(0.5, 0)));
    run.input(dn::Input::enter());
    m = dn::sketchModelOf(doc, id);
    CHECK(m->faceCount() == 1 && m->findVertex(P(2, 0)) >= 0 && m->findVertex(P(0, 3)) >= 0 && m->findVertex(P(0, 0)) < 0);
    // 10: one undo each.
    run.typed("Undo");
    CHECK(dn::sketchModelOf(doc, id)->findVertex(P(0, 0)) >= 0);
    // 5: a short line between two walls reaches the far one, which is cut there.
    dn::SketchModel u(tol);
    u.addPolyline({P(20, 10), P(20, 0), P(30, 0), P(30, 10)}, false);
    u.addEdge(P(20, 5), P(23, 5));
    const auto uid = store(doc, u);
    run.typed("SketchExtend");
    run.input(dn::Input::pickedCurve(uid, P(22.9, 5)));
    run.input(dn::Input::enter());
    m = dn::sketchModelOf(doc, uid);
    CHECK(m->findEdge(m->findVertex(P(23, 5)), m->findVertex(P(30, 5))) >= 0 && m->edgesAt(m->findVertex(P(30, 5))).size() == 3);
    // 6: an L of lines offset 1 to its inside: a parallel L, mitred.
    dn::SketchModel lch(tol);
    lch.addPolyline({P(40, 0), P(50, 0), P(50, 10)}, false);
    const auto lid = store(doc, lch);
    run.typed("SketchOffsetEdge");
    run.input(dn::Input::pickedCurve(lid, P(45, 0)));
    CHECK(run.preview(P(45, 1)).shapes.size() == 1);
    run.input(dn::Input::picked(P(45, 1)));
    m = dn::sketchModelOf(doc, last(doc));  // loose lines apart from the others are an object of their own
    CHECK(m->findVertex(P(40, 1)) >= 0 && m->findVertex(P(49, 1)) >= 0 && m->findVertex(P(49, 10)) >= 0);
}

TEST(s1001_slice_slope_revolve)
{
    dn::Document doc;
    dn::CommandRunner run{doc};
    // 7: a 10 high front sliced every 3: 3 lines, 4 pieces.
    const auto box = store(doc, boxModel(10, 10, 10));
    run.start("SketchSliceFaces", "Spacing=3 First=0");
    run.input(face(doc, box, P(5, 0, 5)));
    run.input(dn::Input::enter());
    auto m = dn::sketchModelOf(doc, box);
    int front = 0;
    for (int f = 0; f < int(m->faces().size()); ++f)
        if (m->faces()[size_t(f)].alive && std::abs(m->faceCenter(f).y) < 1e-9) ++front;
    CHECK(front == 4 && m->findVertex(P(0, 0, 3)) >= 0 && m->findVertex(P(10, 0, 9)) >= 0);
    // 8: a level line raised 1 at its far end.
    dn::SketchModel l(tol);
    l.addEdge(P(20, 0), P(30, 0));
    const auto lid = store(doc, l);
    run.start("SketchSlopeEdges", "By=Rise Rise=1 Mode=Move");
    run.input(dn::Input::pickedCurve(lid, P(20.5, 0)));
    run.input(dn::Input::enter());
    m = dn::sketchModelOf(doc, lid);
    CHECK(m->findVertex(P(30, 0, 1)) >= 0 && m->findVertex(P(20, 0)) >= 0);
    run.typed("Undo");
    run.start("SketchSlopeEdges", "By=Gradient Gradient=20 Mode=Draw");
    run.input(dn::Input::pickedCurve(lid, P(20.5, 0)));
    run.input(dn::Input::enter());
    m = dn::sketchModelOf(doc, lid);
    CHECK(m->findVertex(P(30, 0, 0.5)) >= 0 && m->findVertex(P(30, 0)) >= 0);
    // 9: a rectangle turned about its edge: a closed solid, its upright lines soft.
    dn::SketchModel pr(tol);
    pr.addFaceRaw({P(50, 0, 0), P(52, 0, 0), P(52, 0, 3), P(50, 0, 3)}, {}, -ON_3dVector::YAxis);
    const auto pid = store(doc, pr);
    run.start("SketchRevolve", "Angle=360 Segments=12 Scale=1");
    run.input(dn::Input::pickedFace(pid, 0, P(51, 0, 1)));
    run.input(dn::Input::pickedEdge(pid, brepEdgeBetween(doc, pid, P(50, 0, 0), P(50, 0, 3)), P(50, 0, 1)));
    CHECK(!run.preview(P(0, 0)).shapes.empty());
    run.input(dn::Input::enter());
    const auto rid = last(doc);
    CHECK(rid != pid);
    const ON_Brep* b = ON_Brep::Cast(doc.find(rid)->geometry.get());
    CHECK(b && b->IsValid() && b->IsSolid());
    m = dn::sketchModelOf(doc, rid);
    int soft = 0;
    for (const auto& e : m->edges()) soft += e.alive && e.soft;
    CHECK(soft == 12 && m->faceCount() == 14);
}

// ---------------------------------------------------------------- sketch_1001_arrays.md

TEST(s1001_arrays)
{
    dn::Document doc;
    dn::CommandRunner run{doc};
    const auto box = store(doc, boxModel(1, 1, 1));
    dn::SketchModel l(tol);
    l.addEdge(P(0, 0), P(20, 0));
    const auto path = store(doc, l);
    // 1: 5 in all along 20, ends included: 4 copies 5 apart.
    doc.select(box);
    run.start("SketchLinearArray", "Mode=Count Count=5 Arrange=Ends");
    run.input(dn::Input::pickedCurve(path, P(10, 0)));
    CHECK(!run.preview(P(0, 0)).shapes.empty());
    run.input(dn::Input::enter());
    CHECK(count(doc) == 2 + 4);
    CHECK(dn::sketchModelOf(doc, last(doc))->findVertex(P(20, 0)) >= 0);
    // 7: one undo takes them all.
    run.typed("Undo");
    CHECK(count(doc) == 2);
    // 2: every 6 from the middle: at 4, 10, 16.
    doc.select(box);
    run.start("SketchLinearArray", "Mode=Distance Distance=6 From=Middle");
    run.input(dn::Input::pickedCurve(path, P(10, 0)));
    run.input(dn::Input::enter());
    CHECK(count(doc) == 2 + 3 && dn::sketchModelOf(doc, last(doc))->findVertex(P(16, 0)) >= 0);
    run.typed("Undo");
    // 3: measured in plan along a bent path.
    dn::SketchModel bent(tol);
    bent.addPolyline({P(0, 10, 0), P(5, 10, 5), P(10, 10, 5)}, false);
    const auto bentId = store(doc, bent);
    dn::SketchModel b2 = boxModel(1, 1, 1, P(0, 10));
    const auto box2 = store(doc, b2);
    doc.clearSelection();
    doc.select(box2);
    run.start("SketchLinearArray", "Mode=Count Count=3 Arrange=Ends Horizontal=Yes");
    run.input(dn::Input::pickedCurve(bentId, P(8, 10, 5)));
    run.input(dn::Input::enter());
    CHECK(dn::sketchModelOf(doc, doc.objects()[doc.objects().size() - 2].id)->findVertex(P(5, 10, 5)) >= 0);
    run.typed("Undo");
    // 4: 3 columns x 2 rows, 4 and 6 apart.
    doc.clearSelection();
    doc.select(box);
    const size_t before = count(doc);
    run.start("SketchRectArray", "Columns=3 ColumnDistance=4 Rows=2 RowDistance=6");
    run.input(dn::Input::picked(P(0, 0)));
    run.input(dn::Input::enter());
    run.input(dn::Input::enter());
    CHECK(count(doc) == before + 5 && dn::sketchModelOf(doc, last(doc))->findVertex(P(8, 6)) >= 0);
    run.typed("Undo");
    // 5: 8 round a centre: each a further 45 degrees.
    doc.select(box);
    run.start("SketchPolarArray", "Angle=360 Count=8 Rise=0");
    run.input(dn::Input::picked(P(-4, 0)));
    run.input(dn::Input::enter());
    CHECK(count(doc) == before + 7);
    {
        // The one turned 180 degrees has its corner (0,0) at (-8, 0).
        bool found = false;
        for (const auto& o : doc.objects())
            if (auto m = dn::sketchModelOf(doc, o.id); m && m->findVertex(P(-8, 0)) >= 0 && m->findVertex(P(-9, -1)) >= 0) found = true;
        CHECK(found);
    }
    run.typed("Undo");
    // 6: rising 10 over 11: the last 10 up.
    doc.select(box);
    run.start("SketchPolarArray", "Angle=360 Count=11 Rise=10");
    run.input(dn::Input::picked(P(-4, 0)));
    run.input(dn::Input::enter());
    CHECK(count(doc) == before + 10 && near(dn::sketchModelOf(doc, last(doc))->boundingBox().m_min.z, 10));
}

// ---------------------------------------------------------------- sketch_1001_walls.md

TEST(s1001_walls_openings_grooves_cmd)
{
    dn::Document doc;
    dn::CommandRunner run{doc};
    dn::SketchModel l(tol);
    l.addPolyline({P(0, 0), P(10, 0), P(10, 6)}, false);
    const auto lid = store(doc, l);
    // 1: an L of walls on the line's middle (card 75D: Group given too; the later runs keep what this one set).
    run.start("SketchWall", "Align=Center Thickness=0.2 Height=3 Group=Yes");
    run.input(dn::Input::pickedCurve(lid, P(5, 0)));
    run.input(dn::Input::enter());
    const auto wid = last(doc);
    CHECK(wid != lid && dn::isSketchGroup(*doc.find(wid)));
    CHECK(closedSolid(*dn::sketchModelOf(doc, wid)) && near(volumeOf(doc, wid), 16 * 0.2 * 3, 1e-6));
    run.typed("Undo");
    // 3: left and right of the line, going along it.
    run.start("SketchWall", "Align=Left");
    run.input(dn::Input::pickedCurve(lid, P(5, 0)));
    run.input(dn::Input::enter());
    auto bb = dn::sketchModelOf(doc, last(doc))->boundingBox();
    CHECK(near(bb.m_min.y, 0) && near(bb.m_max.x, 10));
    run.typed("Undo");
    run.start("SketchWall", "Align=Right");
    run.input(dn::Input::pickedCurve(lid, P(5, 0)));
    run.input(dn::Input::enter());
    bb = dn::sketchModelOf(doc, last(doc))->boundingBox();
    CHECK(near(bb.m_min.y, -0.2) && near(bb.m_max.x, 10.2));
    run.typed("Undo");
    // Lines that branch (a T drawn with SketchLine; the user, 2026-12-07: refused): the stretch picked, branch to branch.
    {
        dn::SketchModel t(tol);
        t.addEdge(P(0, 20), P(10, 20));
        t.addEdge(P(10, 20), P(20, 20));
        t.addEdge(P(10, 20), P(10, 28));
        t.addEdge(P(10, 28), P(14, 28));
        const auto tid = store(doc, t);
        run.start("SketchWall", "Align=Center Thickness=0.2 Height=3");
        run.input(dn::Input::pickedCurve(tid, P(10, 24)));
        run.input(dn::Input::enter());
        CHECK(last(doc) != tid);
        bb = dn::sketchModelOf(doc, last(doc))->boundingBox();  // the stem and its foot: 10..14 x 20..28, not the bar
        CHECK(near(bb.m_min.x, 9.9) && near(bb.m_max.x, 14) && near(bb.m_min.y, 20) && near(bb.m_max.y, 28.1));
        run.typed("Undo");
    }
    // 2: a closed loop: a ring of walls, 10 faces.
    dn::SketchModel sq(tol);
    sq.addPolyline({P(20, 0), P(30, 0), P(30, 6), P(20, 6)}, true);
    const auto sid = store(doc, sq);
    run.start("SketchWall", "Align=Left Thickness=0.2 Height=3");
    run.input(dn::Input::pickedFace(sid, 0, P(25, 3)));
    run.input(dn::Input::enter());
    CHECK(dn::sketchModelOf(doc, last(doc))->faceCount() == 10 && closedSolid(*dn::sketchModelOf(doc, last(doc))));
    // Ordinary curves too (the user, 2026-11-16: a wall from a Rectangle was refused): a closed rectangle curve gives a
    // ring of walls; an open polyline its walls; chosen first, it is taken without a click.
    {
        ON_Polyline rect;
        for (const auto& q : {P(50, 0), P(60, 0), P(60, 6), P(50, 6), P(50, 0)}) rect.Append(q);
        const auto rid = doc.add(ON_PolylineCurve(rect));
        run.start("SketchWall", "Align=Left Thickness=0.2 Height=3");
        run.input(dn::Input::pickedCurve(rid, P(55, 0)));
        run.input(dn::Input::enter());
        CHECK(dn::isSketchGroup(*doc.find(last(doc))) && dn::sketchModelOf(doc, last(doc))->faceCount() == 10 &&
              closedSolid(*dn::sketchModelOf(doc, last(doc))));
        CHECK(doc.find(rid) != nullptr);  // the curve stays
        ON_Polyline el;
        for (const auto& q : {P(70, 0), P(80, 0), P(80, 6)}) el.Append(q);
        const auto eid = doc.add(ON_PolylineCurve(el));
        run.start("SketchWall", "Align=Center Thickness=0.2 Height=3");
        run.input(dn::Input::pickedCurve(eid, P(75, 0)));
        run.input(dn::Input::enter());
        CHECK(closedSolid(*dn::sketchModelOf(doc, last(doc))) && near(volumeOf(doc, last(doc)), 16 * 0.2 * 3, 1e-6));
        doc.clearSelection();
        doc.select(rid);
        run.start("SketchWall", "Align=Left Thickness=0.2 Height=3");
        run.input(dn::Input::enter());
        CHECK(dn::sketchModelOf(doc, last(doc))->faceCount() == 10);
        doc.clearSelection();
    }
    // 4: an opening 1 x 2 through a straight wall.
    dn::SketchModel s(tol);
    s.addEdge(P(0, 20), P(10, 20));
    const auto line = store(doc, s);
    run.start("SketchWall", "Align=Left Thickness=0.2 Height=3");
    run.input(dn::Input::pickedCurve(line, P(5, 20)));
    run.input(dn::Input::enter());
    const auto wall = last(doc);
    run.start("SketchOpening", "Width=1 Height=2");
    run.input(face(doc, wall, P(5, 20, 1.5)));
    run.input(dn::Input::pickedFace(wall, brepFaceAt(doc, wall, P(5, 20, 1.5)), P(5, 20, 0.5)));
    run.input(dn::Input::enter());
    CHECK(closedSolid(*dn::sketchModelOf(doc, wall)) && near(volumeOf(doc, wall), 10 * 0.2 * 3 - 0.4, 1e-6));
    CHECK(dn::isSketchGroup(*doc.find(wall)));
    // A door and a window straight through the wall, each with its frame (a group of its own) in the wall's middle (the
    // user, 2026-11-16): the door from the floor, the window from its sill.
    // Card 75D: every remembered option these rely on is given (Frame, Style, Attach, Type: test_components_50c's
    // millimetre runs before this one left Frame=No for SketchDoor, and the whole run failed here).
    {
        dn::SketchModel s2(tol);
        s2.addEdge(P(0, 60), P(10, 60));
        const auto l2 = store(doc, s2);
        run.start("SketchWall", "Align=Left Thickness=0.2 Height=3");
        run.input(dn::Input::pickedCurve(l2, P(5, 60)));
        run.input(dn::Input::enter());
        const auto w2 = last(doc);
        const size_t before = doc.objects().size();
        run.start("SketchDoor", "Type=sketch-door Width=1 Height=2 Frame=Yes Style=Plain FrameWidth=0.05 FrameDepth=0.1 Attach=Yes");
        run.input(dn::Input::pickedFace(w2, brepFaceAt(doc, w2, P(3, 60, 1.5)), P(3, 60, 1.2)));
        run.input(dn::Input::enter());
        CHECK(closedSolid(*dn::sketchModelOf(doc, w2)) && near(volumeOf(doc, w2), 10 * 0.2 * 3 - 1 * 2 * 0.2, 1e-6));
        CHECK(dn::sketchModelOf(doc, w2)->findVertex(P(2.5, 60, 0)) >= 0);  // from the floor
        CHECK(doc.objects().size() == before + 1 && dn::isSketchGroup(*doc.find(last(doc))));
        const auto frame = dn::sketchModelOf(doc, last(doc))->boundingBox();
        const auto wb = dn::sketchModelOf(doc, w2)->boundingBox();
        CHECK(near(frame.m_min.z, 0) && near(frame.m_max.z, 2) && near(frame.m_min.y + frame.m_max.y, wb.m_min.y + wb.m_max.y));  // mid-wall
        run.start("SketchWindow", "Type=sketch-window Width=1.2 Height=1 Sill=0.9 Frame=No Attach=Yes");
        run.input(dn::Input::pickedFace(w2, brepFaceAt(doc, w2, P(7, 60, 1.2)), P(7, 60, 2.5)));  // the wall face, not its top
        run.input(dn::Input::enter());
        CHECK(closedSolid(*dn::sketchModelOf(doc, w2)) && near(volumeOf(doc, w2), 10 * 0.2 * 3 - 0.4 - 1.2 * 1 * 0.2, 1e-6));
        CHECK(dn::sketchModelOf(doc, w2)->findVertex(P(6.4, 60, 0.9)) >= 0);  // the sill
        // No frame: card 50C attaches the window to its wall (Attach=Yes), its outline standing for it.
        CHECK(doc.objects().size() == before + 2 && ON_Curve::Cast(doc.objects().back().geometry.get()));
        // Placed exactly (the user, 2026-11-16): a clicked number option asks for its value; Left from the face's left end,
        // and for a window Sill above its bottom; a new click follows the click again.
        {
            dn::SketchModel s3(tol);
            s3.addEdge(P(0, 80), P(10, 80));
            const auto l3 = store(doc, s3);
            run.start("SketchWall", "Align=Left Thickness=0.2 Height=3");
            run.input(dn::Input::pickedCurve(l3, P(5, 80)));
            run.input(dn::Input::enter());
            const auto w3 = last(doc);
            run.start("SketchWindow", "Type=sketch-window Width=1 Height=1 Frame=No Attach=Yes");
            run.input(dn::Input::pickedFace(w3, brepFaceAt(doc, w3, P(5, 80, 1.2)), P(5, 80, 1.7)));
            run.typed("Sill");  // clicked: asks
            run.typed("0.5");
            run.typed("Left");
            run.typed("2");
            run.input(dn::Input::enter());
            auto m3 = dn::sketchModelOf(doc, w3);
            CHECK(near(volumeOf(doc, w3), 10 * 0.2 * 3 - 0.2, 1e-6));
            // The opening's bottom at 0.5, its left side 2 from one end and so 7 from the other.
            const auto& vs = m3->vertices();
            bool sillThere = false, leftThere = false;
            for (const auto& v : vs)
                if (v.alive && near(v.p.z, 0.5)) {
                    sillThere = true;
                    if (near(v.p.x, 2) || near(v.p.x, 8)) leftThere = true;
                }
            CHECK(sillThere && leftThere);
            // A door only moves across: Left typed, the bottom on the floor whatever the click.
            run.start("SketchDoor", "Type=sketch-door Width=1 Height=2 Frame=No Attach=Yes");
            run.input(dn::Input::pickedFace(w3, brepFaceAt(doc, w3, P(5, 80, 1.2)), P(5, 80, 2.5)));
            run.typed("Right=1");
            run.input(dn::Input::enter());
            CHECK(near(volumeOf(doc, w3), 10 * 0.2 * 3 - 0.2 - 0.4, 1e-6));
        }
    }
    // 5: three grooves across a box's front, narrower at the bottom.
    dn::SketchModel g(tol);
    g.addPolyline({P(0, 40), P(10, 40), P(10, 42), P(0, 42)}, true);
    g.pushPull(0, 10);
    const auto gid = store(doc, g);
    run.start("SketchGroove", "Outer=0.4 Inner=0.2 Depth=0.1 Spacing=2 Count=3");
    run.input(dn::Input::pickedFace(gid, brepFaceAt(doc, gid, P(5, 40, 5)), P(5, 40, 2)));
    run.input(dn::Input::enter());
    auto gm = dn::sketchModelOf(doc, gid);
    // Card SK-ROUND: since SK-PUSH a groove across the whole face is cut like a solid, its ends are part of the box's
    // sides (one notched face each, not a face per groove end): 5 sides, 4 front pieces, 3 faces in each groove.
    CHECK(closedSolid(*gm) && gm->faceCount() == 5 + 4 + 3 * 3 && gm->findVertex(P(0, 40.1, 6.1)) >= 0);
    // 6: one undo.
    run.typed("Undo");
    CHECK(dn::sketchModelOf(doc, gid)->faceCount() == 6);
}

// ---------------------------------------------------------------- sketch_1001_stairs.md

TEST(s1001_stairs_cmd)
{
    dn::Document doc;
    dn::CommandRunner run{doc};
    // 1: a solid flight, 10 risers.
    run.start("SketchStair", "Style=Solid Riser=0.17 Tread=0.28 Risers=10 Width=1.2 RailOffset=0.05 RailHeight=0.9");
    run.input(dn::Input::picked(P(0, 0)));
    CHECK(!run.preview(P(1, 0)).shapes.empty());
    run.input(dn::Input::picked(P(1, 0)));
    run.input(dn::Input::enter());
    auto id = last(doc);
    CHECK(dn::isSketchGroup(*doc.find(id)));
    CHECK(near(volumeOf(doc, id), 0.17 * 0.28 * 55 * 1.2, 1e-6));
    auto m = dn::sketchModelOf(doc, id);
    // 4: two rails, 0.05 in from the sides, 0.9 over the first nosing.
    CHECK(m->findVertex(P(0, -0.05, 1.07)) >= 0 && m->findVertex(P(0, -1.15, 1.07)) >= 0 && m->looseEdgeCount() >= 4);
    // 8: one undo.
    run.typed("Undo");
    CHECK(count(doc) == 0);
    // 2: on a slab.
    run.start("SketchStair", "Style=Slab Rails=No");
    run.input(dn::Input::picked(P(0, 0)));
    run.input(dn::Input::picked(P(1, 0)));
    run.input(dn::Input::enter());
    CHECK(closedSolid(*dn::sketchModelOf(doc, last(doc))));
    // 3: two stringers and ten treads.
    run.start("SketchStair", "Style=Stringers StringerWidth=0.05 StringerDepth=0.25 Slab=0.04");
    run.input(dn::Input::picked(P(0, 5)));
    run.input(dn::Input::picked(P(1, 5)));
    run.input(dn::Input::enter());
    m = dn::sketchModelOf(doc, last(doc));
    CHECK(m->faceCount() == 10 * 6 + 2 * 8);  // each stringer's outline has 6 corners
    // 5: two flights of 8, back beside each other, the landing at 8 risers.
    run.start("SketchStairU", "Style=Solid Risers1=8 Risers2=8 Riser=0.17 Tread=0.28 Width=1.2 Gap=0.1 Hand=Right Rails=No");
    run.input(dn::Input::picked(P(0, 10)));
    run.input(dn::Input::picked(P(1, 10)));
    run.input(dn::Input::enter());
    m = dn::sketchModelOf(doc, last(doc));
    CHECK(near(m->boundingBox().m_max.z, 16 * 0.17) && m->findVertex(P(8 * 0.28, 10, 8 * 0.17)) >= 0);
    CHECK(m->findVertex(P(0, 10 - 2.5, 16 * 0.17)) >= 0);  // the second flight's top, back at the start
    // 6: a spiral of 12 at 30 degrees.
    run.start("SketchSpiralStair", "Risers=12 Angle=30 Riser=0.18 Width=0.9 Pole=0.15 Thickness=0.05 RailHeight=0.9 Rails=No");
    run.input(dn::Input::picked(P(0, 20)));
    run.input(dn::Input::picked(P(1, 20)));
    run.input(dn::Input::enter());
    m = dn::sketchModelOf(doc, last(doc));
    CHECK(near(m->boundingBox().m_max.z, 12 * 0.18 + 0.9 * 1));
    int treadsTop = 0;
    for (int f = 0; f < int(m->faces().size()); ++f)
        if (m->faces()[size_t(f)].alive && m->faces()[size_t(f)].normal.z > 0.99 && m->faceArea(f) > 0.05) ++treadsTop;
    CHECK(treadsTop == 12);
    // 7: an escalator up 4500 (millimetres): steps at 30 degrees to 4500.
    run.start("SketchEscalator", "Width=1000 Side=100");
    run.input(dn::Input::picked(P(0, 30000)));
    run.input(dn::Input::picked(P(10000, 30000, 4500)));
    run.input(dn::Input::enter());
    m = dn::sketchModelOf(doc, last(doc));
    // The balustrades touch the steps' sides: one object, its parts sharing the points where they meet.
    const ON_Brep* eb = ON_Brep::Cast(doc.find(last(doc))->geometry.get());
    CHECK(eb && eb->IsValid() && near(m->boundingBox().m_max.z, 4500 + 900) && near(m->boundingBox().m_max.y, 30600));
    CHECK(m->findVertex(P(0, 30000 - 500, 0)) >= 0);
}

// ---------------------------------------------------------------- sketch_1001_windows_roofs.md

TEST(s1001_windows_roofs_cmd)
{
    dn::Document doc;
    dn::CommandRunner run{doc};
    const auto f = standingFace(doc, 2, 1);
    // 1, 2: a frame 0.1 wide, 0.2 deep, in front of the face.
    run.start("SketchWindowFrame", "Style=Plain Width=0.1 Depth=0.2 Location=Front");
    run.input(dn::Input::pickedFace(f, 0, P(1, 0, 0.5)));
    run.input(dn::Input::enter());
    auto id = last(doc);
    CHECK(dn::isSketchGroup(*doc.find(id)) && near(volumeOf(doc, id), (2 - 1.8 * 0.8) * 0.2, 1e-6));
    CHECK(near(dn::sketchModelOf(doc, id)->boundingBox().m_min.y, -0.2) && near(dn::sketchModelOf(doc, id)->boundingBox().m_max.y, 0));
    run.typed("Undo");
    run.start("SketchWindowFrame", "Location=Back");
    run.input(dn::Input::pickedFace(f, 0, P(1, 0, 0.5)));
    run.input(dn::Input::enter());
    CHECK(near(dn::sketchModelOf(doc, last(doc))->boundingBox().m_max.y, 0.2));
    run.typed("Undo");
    // 3: a door frame: three sides.
    run.start("SketchDoorFrame", "Style=Plain Width=0.1 Depth=0.2 Location=Front");
    run.input(dn::Input::pickedFace(f, 0, P(1, 0, 0.5)));
    run.input(dn::Input::enter());
    CHECK(closedSolid(*dn::sketchModelOf(doc, last(doc))) && near(volumeOf(doc, last(doc)), (2 - 1.8 * 0.9) * 0.2, 1e-6));
    run.typed("Undo");
    // 4: 2 rows x 3 columns: the frame, 2 upright bars and 3 pieces of a cross bar.
    run.start("SketchPanelDivide", "Style=Plain Width=0.1 Depth=0.2 Location=Front Rows=2 Columns=3 Divider=0.05");
    run.input(dn::Input::pickedFace(f, 0, P(1, 0, 0.5)));
    run.input(dn::Input::enter());
    CHECK(near(volumeOf(doc, last(doc)), (0.56 + 2 * 0.05 * 0.8 + (1.8 - 0.1) * 0.05) * 0.2, 1e-6));
    run.typed("Undo");
    const auto big = standingFace(doc, 4, 3);
    // 5: 12 holes.
    run.start("SketchScreen", "OpeningWidth=0.5 OpeningHeight=0.5 ColumnSpacing=1 RowSpacing=1 Angle=0 Thickness=0.05");
    run.input(dn::Input::pickedFace(big, 0, P(2, 0, 1.5)));
    run.input(dn::Input::enter());
    auto m = dn::sketchModelOf(doc, last(doc));
    CHECK(closedSolid(*m) && m->faceCount() == 2 + 4 + 12 * 4);
    // 6: slats every 0.5 up a face 3 high.
    run.start("SketchLouvres", "Direction=Horizontal Depth=0.2 Thickness=0.02 Spacing=0.5 Angle=30");
    run.input(dn::Input::pickedFace(big, 0, P(2, 0, 1.5)));
    run.input(dn::Input::enter());
    CHECK(dn::sketchModelOf(doc, last(doc))->faceCount() == 6 * 6);
    // 7: bars both ways; rings and spokes.
    run.start("SketchGrille", "Shape=Rectangular BarWidth=0.05 BarDepth=0.05 Spacing=1 SpacingY=1");
    run.input(dn::Input::pickedFace(big, 0, P(2, 0, 1.5)));
    run.input(dn::Input::enter());
    CHECK(dn::sketchModelOf(doc, last(doc))->faceCount() == (3 + 2 * 4) * 6);
    run.start("SketchGrille", "Shape=Circular Spacing=0.5 Spokes=8");
    run.input(dn::Input::pickedFace(big, 0, P(2, 0, 1.5)));
    run.input(dn::Input::enter());
    CHECK(dn::sketchModelOf(doc, last(doc))->faceCount() == 2 * (48 * 2 + 2) + 8 * 6);
    // 8, 9: rafters down a slope, then purlins across them.
    dn::SketchModel roof(tol);
    roof.addFaceRaw({P(0, 10, 0), P(4, 10, 0), P(4, 13, 2), P(0, 13, 2)}, {}, ON_3dVector(0, -2, 3));
    const auto rid = store(doc, roof);
    run.start("SketchRafters", "Width=0.05 Depth=0.15 Spacing=0.6");
    run.input(dn::Input::pickedFace(rid, 0, P(2, 11.5, 1)));
    run.input(dn::Input::enter());
    CHECK(dn::sketchModelOf(doc, last(doc))->faceCount() == 7 * 6);
    run.start("SketchRoofFrame", "Width=0.05 Depth=0.15 Spacing=0.6 PurlinWidth=0.04 PurlinDepth=0.03 PurlinSpacing=0.4 Purlins=Yes");
    run.input(dn::Input::pickedFace(rid, 0, P(2, 11.5, 1)));
    run.input(dn::Input::enter());
    CHECK(dn::sketchModelOf(doc, last(doc))->faceCount() == (7 + 9) * 6);
    // 10: a hip roof on 10 x 6: the ridge 4 long at 3 tan 30.
    dn::SketchModel base(tol);
    base.addPolyline({P(0, 20), P(10, 20), P(10, 26), P(0, 26)}, true);
    const auto bid = store(doc, base);
    run.start("SketchHipRoof", "Pitch=30 Overhang=0");
    run.input(dn::Input::pickedFace(bid, 0, P(5, 23)));
    run.input(dn::Input::enter());
    m = dn::sketchModelOf(doc, last(doc));
    const double h = 3 * std::tan(ON_PI / 6);
    CHECK(closedSolid(*m) && m->findVertex(P(3, 23, h)) >= 0 && m->findVertex(P(7, 23, h)) >= 0);
    // A square: a pyramid.
    dn::SketchModel sq(tol);
    sq.addPolyline({P(20, 20), P(26, 20), P(26, 26), P(20, 26)}, true);
    const auto sqid = store(doc, sq);
    run.start("SketchHipRoof", "Overhang=0");
    run.input(dn::Input::pickedFace(sqid, 0, P(23, 23)));
    run.input(dn::Input::enter());
    m = dn::sketchModelOf(doc, last(doc));
    CHECK(m->faceCount() == 5 && m->findVertex(P(23, 23, h)) >= 0);
    // 11: one undo.
    const size_t n = count(doc);
    run.typed("Undo");
    CHECK(count(doc) == n - 1);
}

// Card 75E: SketchRoof on an L-shaped face (Type=Gable): the wing ends stand as gables; a click near one takes it back.
// The roof carries its overhang, and SketchRoofFrame on it stops at the wall line, with wall plates and ties.
TEST(s1001_sketch_roof_cmd)
{
    dn::Document doc;
    dn::CommandRunner run{doc};
    dn::SketchModel L(tol);
    L.addPolyline({P(0, 0, 3), P(10, 0, 3), P(10, 4, 3), P(4, 4, 3), P(4, 9, 3), P(0, 9, 3)}, true);
    const auto lid = store(doc, L);
    run.start("SketchRoof", "Type=Gable Pitch=30 Overhang=0.5 Fascia=0");
    run.input(dn::Input::pickedFace(lid, 0, P(2, 2, 3)));
    run.input(dn::Input::picked(P(10, 2, 3)));  // edge 1 (x = 10): no gable now
    run.input(dn::Input::enter());
    const auto rid = last(doc);
    CHECK(rid != lid && dn::isSketchGroup(*doc.find(rid)));
    auto m = dn::sketchModelOf(doc, rid);
    CHECK(m && closedSolid(*m));
    int gables = 0, slope = -1;
    for (int f = 0; m && f < int(m->faces().size()); ++f) {
        if (!m->faces()[size_t(f)].alive) continue;
        if (std::abs(m->faces()[size_t(f)].normal.z) < 1e-6) ++gables;
        if (m->faces()[size_t(f)].normal.z > 0.05 && m->faces()[size_t(f)].normal.z < 0.999) slope = f;
    }
    CHECK(gables == 1);
    bool overhang = false;
    for (const auto& [k, v] : doc.find(rid)->userStrings) overhang = overhang || (k == "SketchRoof.Overhang" && near(std::atof(v.c_str()), 0.5));
    CHECK(overhang);
    // The frame: inside the walls (the L's outline), plates and ties.
    CHECK(slope >= 0);
    const ON_3dPoint c = m->faceCenter(slope);
    run.start("SketchRoofFrame", "Width=0.05 Depth=0.15 Spacing=0.6 Purlins=No RidgeWidth=0.05 RidgeDepth=0.2 WallPlate=Yes PlateWidth=0.1 PlateDepth=0.075 Ties=Yes");
    run.input(dn::Input::pickedFace(rid, brepFaceAt(doc, rid, c), c));
    run.input(dn::Input::enter());
    const auto fid = last(doc);
    CHECK(fid != rid);
    const auto fm = dn::sketchModelOf(doc, fid);
    // (stored, pieces that touch share their points, so the whole is not one closed solid; each piece is: the geometry test)
    CHECK(fm && fm->faceCount() > 100 && doc.find(fid)->geometry->IsValid());
    const auto b = fm->boundingBox();
    CHECK(b.m_min.x > -1e-6 && b.m_min.y > -1e-6 && b.m_max.x < 10 + 1e-6 && b.m_max.y < 9 + 1e-6);
    // 50 mm plates under the feet at the wall top: the lowest point is a plate's bottom, below the wall top
    CHECK(b.m_min.z < 3 && b.m_min.z > 3 - 0.5);
    const size_t n = count(doc);
    run.typed("Undo");
    CHECK(count(doc) == n - 1);
}

// ---------------------------------------------------------------- card SK-SIZE: sizes that follow the model

namespace {
struct SizeSession {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    explicit SizeSession(ON::LengthUnitSystem u = ON::LengthUnitSystem::Millimeters)
    {
        doc.setUnits(u);
        run.onMessage([this](const std::string& m) { said += m + "\n"; });
        for (const char* c : {"SketchChamfer", "SketchFillet", "SketchSliceFaces", "SketchExtrudeTaper", "SketchWall"})
            dn::s1001cmd::Options::forget(c);
    }
    std::string value(const std::string& name) const
    {
        for (const auto& o : run.prompt().options)
            if (o.name == name) return o.value;
        return "<none>";
    }
    dn::OptionState::Kind kind(const std::string& name) const
    {
        for (const auto& o : run.prompt().options)
            if (o.name == name) return o.kind;
        return dn::OptionState::Kind::Plain;
    }
    bool has(const std::string& s) const { return said.find(s) != std::string::npos; }
};
// A flat w x h rectangle at the origin.
dn::ObjectId flatRect(dn::Document& doc, double w, double h)
{
    dn::SketchModel r(doc.absoluteTolerance());
    r.addPolyline({P(0, 0), P(w, 0), P(w, h), P(0, h)}, true);
    return store(doc, r);
}
}  // namespace

TEST(s1001_size_chamfer_auto_limit_remembered)
{
    // 100 x 60 mm: nothing set, a quarter of the shorter edge (15 mm) along both, shown in the prompt; in metres the same.
    for (const auto& [u, s] : {std::pair{ON::LengthUnitSystem::Millimeters, 1.0}, std::pair{ON::LengthUnitSystem::Meters, 0.001}}) {
        SizeSession t(u);
        const auto id = flatRect(t.doc, 100 * s, 60 * s);
        t.run.start("SketchChamfer");
        CHECK(t.value("Distance1") == "Auto" && t.kind("Distance1") == dn::OptionState::Kind::Number);
        CHECK(t.run.prompt().text.find("flat shape") != std::string::npos);
        t.run.input(dn::Input::pickedEdge(id, brepEdgeBetween(t.doc, id, P(100 * s, 0), P(100 * s, 60 * s)), P(100 * s, 5 * s)));
        CHECK(t.value("Distance1") == (s == 1 ? "15 (auto)" : "0.015 (auto)"));
        t.run.input(dn::Input::enter());
        const auto m = dn::sketchModelOf(t.doc, id);
        CHECK(m->findVertex(P(100 * s, 15 * s)) >= 0 && m->findVertex(P(85 * s, 0)) >= 0 && m->findVertex(P(100 * s, 0)) < 0);
    }
    SizeSession t;
    const auto id = flatRect(t.doc, 100, 60);
    // Too big: the limit and how to change it.
    t.run.start("SketchChamfer", "Distance1=80");
    t.run.input(dn::Input::pickedEdge(id, brepEdgeBetween(t.doc, id, P(100, 0), P(100, 60)), P(100, 5)));
    CHECK(t.has("Too big for this corner: Distance1 is at most 60") && t.has("Type Distance1=") && t.has("click Distance1"));
    t.run.input(dn::Input::enter());
    CHECK(t.run.active() && dn::sketchModelOf(t.doc, id)->findVertex(P(100, 0)) >= 0);  // nothing made, still asking
    // A value given is remembered as it is; Auto puts it back to following the pick.
    t.run.typed("Distance1=10 Distance2=10");
    t.run.input(dn::Input::enter());
    CHECK(!t.run.active() && dn::sketchModelOf(t.doc, id)->findVertex(P(100, 10)) >= 0);
    t.run.start("SketchChamfer");
    CHECK(t.value("Distance1") == "10" && t.value("Distance2") == "10");
    t.run.typed("Distance1=Auto");
    CHECK(t.value("Distance1") == "Auto" && t.value("Distance2") == "10");
    t.run.input(dn::Input::escape());
    // A solid's corner (three edges): said for what it is, and the solid tools named.
    const auto box = store(t.doc, boxModel(100, 60, 50, P(300, 0)));
    t.run.start("SketchChamfer");
    t.run.input(dn::Input::pickedEdge(box, brepEdgeBetween(t.doc, box, P(400, 0, 50), P(400, 60, 50)), P(400, 2, 50)));
    CHECK(t.has("This corner has 3 edges (a solid's corner)") && t.has("ChamferEdge") && t.has("FilletEdge"));
    t.run.input(dn::Input::escape());
}

TEST(s1001_size_fillet_auto_limit)
{
    SizeSession t;
    const auto id = flatRect(t.doc, 100, 60);
    t.run.start("SketchFillet");
    t.run.input(dn::Input::pickedEdge(id, brepEdgeBetween(t.doc, id, P(100, 0), P(100, 60)), P(100, 55)));
    CHECK(t.value("Radius") == "15 (auto)");
    t.run.input(dn::Input::enter());
    const auto m = dn::sketchModelOf(t.doc, id);
    bool onArc = true;
    int n = 0;
    for (const auto& v : m->vertices())
        if (v.alive && v.p.x > 85 - 1e-9 && v.p.y > 45 - 1e-9) onArc = onArc && near(v.p.DistanceTo(P(85, 45)), 15, 1e-9), ++n;
    CHECK(onArc && n == 9);
    t.run.start("SketchFillet", "Radius=70");
    t.run.input(dn::Input::pickedEdge(id, brepEdgeBetween(t.doc, id, P(0, 0), P(100, 0)), P(2, 0)));
    CHECK(t.has("Too big for this corner: Radius is at most 60") && t.has("the shorter edge is 60") && t.has("Type Radius="));
    t.run.input(dn::Input::escape());
}

TEST(s1001_size_other_tools_small_and_large)
{
    // SketchSliceFaces: a quarter of the face's height apart (3 lines); at most a 3 m storey on a big one (6 lines in 20 m).
    for (const double h : {100.0, 20000.0}) {
        SizeSession t;
        const auto f = standingFace(t.doc, h / 2, h);
        t.run.start("SketchSliceFaces");
        t.run.input(dn::Input::pickedFace(f, 0, P(h / 4, 0, h / 2)));
        t.run.input(dn::Input::enter());
        CHECK(t.has(h < 1000 ? "3 level lines" : "6 level lines"));
    }
    // SketchExtrudeTaper on a 100 mm square: 50 high, 10 in; on a 10 m one the old 1000 and 200. Too big an inset: its limit.
    for (const double w : {100.0, 10000.0}) {
        SizeSession t;
        const auto id = flatRect(t.doc, w, w);
        t.run.start("SketchExtrudeTaper");
        t.run.input(dn::Input::pickedFace(id, 0, P(w / 2, w / 2)));
        t.run.input(dn::Input::enter());
        const auto m = dn::sketchModelOf(t.doc, id);
        const double hh = w < 1000 ? 50 : 1000, in = w < 1000 ? 10 : 200;
        CHECK(near(m->boundingBox().m_max.z, hh) && near(m->faceArea(m->faceAt(P(w / 2, w / 2, hh))), (w - 2 * in) * (w - 2 * in)));
        const auto id2 = flatRect(t.doc, w, w);
        t.run.start("SketchExtrudeTaper", "Inset=" + std::to_string(int(w)));
        t.run.input(dn::Input::pickedFace(id2, 0, P(w / 2, w / 2)));
        CHECK(t.has("Inset is under") && t.has("Type Inset="));
        t.run.input(dn::Input::escape());
    }
    // SketchWall inside a 200 mm square: 200 high, 10 thick; inside a 20 m one 3 m high and 200 mm thick.
    for (const double w : {200.0, 20000.0}) {
        SizeSession t;
        const auto id = flatRect(t.doc, w, w);
        t.run.start("SketchWall", "Align=Left");
        t.run.input(dn::Input::pickedFace(id, 0, P(w / 2, w / 2)));
        t.run.input(dn::Input::enter());
        const double h = w < 1000 ? 200 : 3000, th = w < 1000 ? 10 : 200;
        CHECK(near(volumeOf(t.doc, last(t.doc)), (w * w - (w - 2 * th) * (w - 2 * th)) * h, 1e-6));
    }
}
