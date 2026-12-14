// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Sketch objects (docs/commands/sketch_face_model.md and sketch_push_pull.md, section 5 of each).
#include <cmath>
#include <filesystem>
#include <memory>

#include "core/CommandRunner.h"
#include "core/DivideCreases.h"
#include "core/Document.h"
#include "core/Loft.h"
#include "core/File3dm.h"
#include "core/Picking.h"
#include "core/SketchModel.h"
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

// The brep a model writes.
std::unique_ptr<ON_Brep> brepOf(const dn::SketchModel& m)
{
    auto g = m.toGeometry();
    if (g.size() != 1 || !ON_Brep::Cast(g[0].get())) return nullptr;
    return std::unique_ptr<ON_Brep>(static_cast<ON_Brep*>(g[0].release()));
}
double volume(const dn::SketchModel& m)
{
    auto b = brepOf(m);
    return b ? std::abs(dn::meshVolume(*b)) : -1;
}
// The face of a model holding p, else the one whose centre is nearest p.
int faceNear(const dn::SketchModel& m, const ON_3dPoint& p)
{
    if (const int f = m.faceAt(p); f >= 0) return f;
    int best = -1;
    double bd = 1e300;
    for (int f = 0; f < int(m.faces().size()); ++f) {
        if (!m.faces()[size_t(f)].alive) continue;
        const double d = m.faceCenter(f).DistanceTo(p);
        if (d < bd) bd = d, best = f;
    }
    return best;
}
// The brep face index (as picking gives it) of the model face nearest p.
int brepFaceNear(const dn::SketchModel& m, const ON_3dPoint& p)
{
    const int f = faceNear(m, p);
    int k = 0;
    for (int i = 0; i < f; ++i)
        if (m.faces()[size_t(i)].alive) ++k;
    return k;
}
dn::SketchModel boxModel(double sx, double sy, double sz, const ON_3dPoint& at = P(0, 0))
{
    dn::SketchModel m(tol);
    m.addPolyline({at, at + ON_3dVector(sx, 0, 0), at + ON_3dVector(sx, sy, 0), at + ON_3dVector(0, sy, 0)}, true);
    m.pushPull(0, sz);
    return m;
}
int edgesAtHeight(const dn::SketchModel& m, double z)
{
    int n = 0;
    for (const auto& e : m.edges())
        if (e.alive && near(m.point(e.v[0]).z, z) && near(m.point(e.v[1]).z, z)) ++n;
    return n;
}
}  // namespace

// ---------------------------------------------------------------- the model

TEST(sketch_closed_loop_makes_face)
{
    dn::SketchModel m(tol);
    m.addEdge(P(0, 0), P(10, 0));
    m.addEdge(P(10, 0), P(10, 6));
    m.addEdge(P(10, 6), P(0, 6));
    CHECK(m.faceCount() == 0 && m.edgeCount() == 3);
    m.addEdge(P(0, 6), P(0, 0));
    CHECK(m.faceCount() == 1 && m.edgeCount() == 4);
    CHECK(near(m.faceArea(0), 60) && m.faces()[0].normal.z > 0.99);  // lying flat: faces up
    // A loop not in one plane makes no face.
    dn::SketchModel bent(tol);
    bent.addPolyline({P(0, 0), P(10, 0), P(10, 6, 3), P(0, 6)}, true);
    CHECK(bent.faceCount() == 0 && bent.edgeCount() == 4);
}

TEST(sketch_line_splits_and_delete_merges)
{
    dn::SketchModel m(tol);
    m.addPolyline({P(0, 0), P(10, 0), P(10, 6), P(0, 6)}, true);
    // 2: from the left side to the right: two faces, the sides broken where it meets them.
    m.addEdge(P(0, 3), P(10, 3));
    CHECK(m.faceCount() == 2 && m.edgeCount() == 7);
    CHECK(near(m.faceArea(faceNear(m, P(5, 1.5))), 30) && near(m.faceArea(faceNear(m, P(5, 4.5))), 30));
    // 3: deleting it: one face again, its broken sides whole again.
    const int line = m.findEdge(m.findVertex(P(0, 3)), m.findVertex(P(10, 3)));
    CHECK(line >= 0 && m.deleteEdge(line));
    CHECK(m.faceCount() == 1 && m.edgeCount() == 4 && near(m.faceArea(faceNear(m, P(5, 3))), 60));
    // A line crossing two others breaks them where they cross.
    dn::SketchModel x(tol);
    x.addPolyline({P(0, 0), P(10, 0), P(10, 10), P(0, 10)}, true);
    x.addEdge(P(5, 0), P(5, 10));
    x.addEdge(P(0, 5), P(10, 5));
    CHECK(x.faceCount() == 4 && x.findVertex(P(5, 5)) >= 0);
    // A loop inside a face: a hole in it and a face of its own.
    dn::SketchModel h(tol);
    h.addPolyline({P(0, 0), P(10, 0), P(10, 10), P(0, 10)}, true);
    h.addPolyline({P(3, 3), P(7, 3), P(7, 7), P(3, 7)}, true);
    CHECK(h.faceCount() == 2);
    const int outer = faceNear(h, P(1, 1)), inner = faceNear(h, P(5, 5));
    CHECK(h.faces()[size_t(outer)].holes.size() == 1 && near(h.faceArea(outer), 84) && near(h.faceArea(inner), 16));
    // Deleting a face leaves its edges.
    CHECK(h.deleteFace(inner) && h.faceCount() == 1 && h.edgeCount() == 8);
}

TEST(sketch_delete_edge_between_bent_faces)
{
    // 4: a box's upright edge: it and the two side faces go, the other lines stay.
    auto m = boxModel(10, 10, 10);
    CHECK(m.faceCount() == 6 && m.edgeCount() == 12);
    const int e = m.findEdge(m.findVertex(P(0, 0, 0)), m.findVertex(P(0, 0, 10)));
    CHECK(e >= 0 && m.deleteEdge(e));
    CHECK(m.faceCount() == 4 && m.edgeCount() == 11);
    CHECK(m.findVertex(P(0, 0, 0)) >= 0 && m.findVertex(P(0, 0, 10)) >= 0);
}

TEST(sketch_brep_round_trip)
{
    auto m = boxModel(10, 8, 6);
    m.addEdge(P(0, 4, 6), P(10, 4, 6));  // the top split in two
    m.addEdge(P(20, 0), P(25, 0));       // a loose line beside it
    auto g = m.toGeometry();
    CHECK(g.size() == 1);
    const ON_Brep* b = ON_Brep::Cast(g[0].get());
    CHECK(b && b->IsValid() && b->m_F.Count() == 7 && b->IsSolid() && dn::SketchModel::isSketch(*b));
    if (!b) return;
    // Its outside faces out: a positive volume when meshed as it is.
    CHECK(near(dn::meshVolume(*b), 480, 1e-4));
    dn::SketchModel back(tol);
    CHECK(back.fromGeometry(*b));
    CHECK(back.faceCount() == 7 && back.edgeCount() == m.edgeCount() && back.looseEdgeCount() == 1);
    // Drawn: the brep's edges and the loose line.
    CHECK(dn::wireCurves(*b).size() == size_t(back.edgeCount()));
    // Moved, the loose line goes with it.
    std::unique_ptr<ON_Brep> moved(b->Duplicate());
    moved->Transform(ON_Xform::TranslationTransformation(0, 0, 5));
    dn::SketchModel mv(tol);
    CHECK(mv.fromGeometry(*moved) && mv.findVertex(P(20, 0, 5)) >= 0);
    // No faces: a polyline per piece.
    dn::SketchModel lines(tol);
    lines.addPolyline({P(0, 0), P(5, 0), P(5, 5)}, false);
    lines.addEdge(P(5, 0), P(8, -2));  // a branch: gone along there and back
    auto lg = lines.toGeometry();
    CHECK(lg.size() == 1 && ON_PolylineCurve::Cast(lg[0].get()) && dn::SketchModel::isSketch(*lg[0]));
    dn::SketchModel lb(tol);
    CHECK(!lg.empty() && lb.fromGeometry(*lg[0]) && lb.edgeCount() == 3 && lb.faceCount() == 0);
    // An unmarked brep is not read unless asked.
    std::unique_ptr<ON_Brep> plain(m.toBrep());
    dn::SketchModel p(tol);
    CHECK(plain && !p.fromGeometry(*plain) && p.fromGeometry(*plain, false) && p.faceCount() == 7);
    // A curved face cannot be one.
    ON_Sphere s(P(0, 0), 3);
    std::unique_ptr<ON_Brep> sphere(ON_BrepSphere(s));
    std::string why;
    CHECK(!p.fromGeometry(*sphere, false, &why) && !why.empty());
}

TEST(sketch_file_and_reopen)
{
    // 5, 6: saved, it is one polysurface with the right faces; opened again it still merges faces.
    dn::Document doc;
    auto m = boxModel(10, 10, 10);
    m.addEdge(P(0, 5, 10), P(10, 5, 10));
    const auto ids = dn::storeSketch(doc, 0, m);
    CHECK(ids.size() == 1);
    const std::string path = tempFile("sketch_box.3dm");
    CHECK(dn::write3dm(doc, path));
    // As Rhino reads it: a plain model with one valid polysurface of 7 faces.
    ONX_Model model;
    CHECK(model.Read(path.c_str()));
    int breps = 0, faces = 0;
    ONX_ModelComponentIterator it(model, ON_ModelComponent::Type::ModelGeometry);
    for (const ON_ModelComponent* c = it.FirstComponent(); c; c = it.NextComponent()) {
        const auto* mg = ON_ModelGeometryComponent::Cast(c);
        const ON_Brep* b = mg ? ON_Brep::Cast(mg->Geometry(nullptr)) : nullptr;
        if (b && b->IsValid()) ++breps, faces = b->m_F.Count();
    }
    CHECK(breps == 1 && faces == 7);
    dn::Document again;
    CHECK(dn::read3dm(again, path));
    CHECK(again.objects().size() == 1);
    if (again.objects().empty()) return;
    const auto id = again.objects()[0].id;
    auto r = dn::sketchModelOf(again, id);
    CHECK(r && r->faceCount() == 7);
    if (!r) return;
    CHECK(r->deleteEdge(r->findEdge(r->findVertex(P(0, 5, 10)), r->findVertex(P(10, 5, 10)))));
    CHECK(r->faceCount() == 6 && r->edgeCount() == 12);
}

// ---------------------------------------------------------------- push / pull

TEST(sketch_push_pull_box)
{
    // 1: a rectangle on the ground pulled 10: a box of 6 faces.
    dn::SketchModel m(tol);
    m.addPolyline({P(0, 0), P(10, 0), P(10, 8), P(0, 8)}, true);
    const auto r = m.pushPull(0, 10);
    CHECK(r.ok && m.faceCount() == 6 && m.edgeCount() == 12 && near(volume(m), 800, 1e-4));
    auto b = brepOf(m);
    CHECK(b && b->IsSolid() && b->IsValid());
    // The top pulled again (no Ctrl): the box just grows, still 6 faces.
    CHECK(m.pushPull(faceNear(m, P(5, 4, 10)), 5).ok && m.faceCount() == 6 && near(volume(m), 1200, 1e-4));
    // Pushed back down to 0: the block is gone.
    CHECK(m.pushPull(faceNear(m, P(5, 4, 15)), -15).ok);
    CHECK(m.faceCount() == 0);
    // A rectangle pushed down (negative) grows below, faces outward.
    dn::SketchModel d(tol);
    d.addPolyline({P(0, 0), P(4, 0), P(4, 4), P(0, 4)}, true);
    CHECK(d.pushPull(0, -2).ok && d.faceCount() == 6 && near(volume(d), 32, 1e-4) && near(dn::meshVolume(*brepOf(d)), 32, 1e-4));
}

TEST(sketch_push_pull_hole_and_pocket)
{
    for (double depth : {10.0, 3.0, 25.0}) {
        auto m = boxModel(10, 10, 10);
        // A small rectangle on the top.
        m.addPolyline({P(3, 3, 10), P(7, 3, 10), P(7, 7, 10), P(3, 7, 10)}, true);
        CHECK(m.faceCount() == 7);
        const int inner = faceNear(m, P(5, 5, 10));
        CHECK(near(m.throughDistance(inner), 10));
        const auto r = m.pushPull(inner, -depth);
        CHECK(r.ok);
        auto b = brepOf(m);
        CHECK(b && b->IsValid() && b->IsSolid());
        if (depth >= 10) {
            // 2: down to the bottom (or further): through, a hole (the push stops at the far side).
            CHECK(r.through && near(r.distance, -10) && m.faceCount() == 10 && near(volume(m), 1000 - 160, 1e-4));
            CHECK(m.faceAt(P(5, 5, 0)) < 0 && m.faceAt(P(5, 5, 10)) < 0);
        } else {
            // 3: down 3: a pocket with a bottom.
            CHECK(!r.through && m.faceCount() == 11 && near(volume(m), 1000 - 48, 1e-4) && m.faceAt(P(5, 5, 7)) >= 0);
        }
    }
    // The pocket pulled back up flush: the top whole again.
    auto m = boxModel(10, 10, 10);
    m.addPolyline({P(3, 3, 10), P(7, 3, 10), P(7, 7, 10), P(3, 7, 10)}, true);
    m.pushPull(faceNear(m, P(5, 5, 10)), -3);
    CHECK(m.pushPull(faceNear(m, P(5, 5, 7)), 3).ok);
    CHECK(m.faceCount() == 6 && near(volume(m), 1000, 1e-4));
    // A boss pulled up and pushed back: flat again.
    auto boss = boxModel(10, 10, 10);
    boss.addPolyline({P(3, 3, 10), P(7, 3, 10), P(7, 7, 10), P(3, 7, 10)}, true);
    CHECK(boss.pushPull(faceNear(boss, P(5, 5, 10)), 4).ok && boss.faceCount() == 11 && near(volume(boss), 1064, 1e-4));
    CHECK(boss.pushPull(faceNear(boss, P(5, 5, 14)), -4).ok && boss.faceCount() == 6 && near(volume(boss), 1000, 1e-4));
}

TEST(sketch_push_pull_keep_start)
{
    // 4: Ctrl on the top, 5: the old top stays as a ring of edges round the sides, a new piece above.
    auto m = boxModel(10, 10, 10);
    CHECK(edgesAtHeight(m, 10) == 4);
    const auto r = m.pushPull(faceNear(m, P(5, 5, 10)), 5, true);
    CHECK(r.ok && m.faceCount() == 10 && edgesAtHeight(m, 10) == 4 && edgesAtHeight(m, 15) == 4);
    CHECK(m.faceAt(P(5, 5, 10)) < 0 && m.faceAt(P(5, 5, 15)) >= 0 && near(volume(m), 1500, 1e-4));
    auto b = brepOf(m);
    CHECK(b && b->IsSolid());
    // Without Ctrl the ring would not be there.
    auto plain = boxModel(10, 10, 10);
    plain.pushPull(faceNear(plain, P(5, 5, 10)), 5);
    CHECK(edgesAtHeight(plain, 10) == 0 && plain.faceCount() == 6);
}

TEST(sketch_push_pull_circle_sides_smooth)
{
    // A circle's face pushed: the walls between its pieces are smooth (no upright lines drawn).
    dn::SketchModel m(tol);
    const int c = m.newCurveId();
    std::vector<ON_3dPoint> pts;
    for (int i = 0; i < 24; ++i) pts.push_back(P(5 * std::cos(2 * ON_PI * i / 24), 5 * std::sin(2 * ON_PI * i / 24)));
    m.addPolyline(pts, true, c);
    CHECK(m.faceCount() == 1);
    CHECK(m.pushPull(0, 4).ok && m.faceCount() == 26);
    int soft = 0;
    for (const auto& e : m.edges())
        if (e.alive && e.soft) ++soft;
    CHECK(soft == 24);
    // Kept through the file's mark, and not drawn.
    auto g = m.toGeometry();
    dn::SketchModel back(tol);
    CHECK(g.size() == 1 && back.fromGeometry(*g[0]));
    int softBack = 0;
    for (const auto& e : back.edges())
        if (e.alive && e.soft) ++softBack;
    CHECK(softBack == 24 && dn::wireCurves(*g[0]).size() == 48);
}

// ---------------------------------------------------------------- commands

TEST(sketch_commands_line_rectangle_eraser)
{
    dn::Document doc;
    dn::CommandRunner run{doc};
    // face 1: four lines with SketchLine, back to the start: a face.
    run.typed("SketchLine");
    CHECK(run.active() && run.prompt().faceUnderCursor && run.prompt().pointOffFace);
    for (auto p : {P(0, 0), P(10, 0), P(10, 6), P(0, 6), P(0, 0)}) run.input(dn::Input::picked(p));
    CHECK(!run.active() && doc.objects().size() == 1);
    if (doc.objects().size() != 1) return;
    const auto id = doc.objects()[0].id;
    CHECK(dn::isSketchObject(doc.objects()[0]) && dn::sketchModelOf(doc, id)->faceCount() == 1);
    // face 2: a line drawn on the face from side to side: it goes into the same object and splits the face.
    run.typed("SketchLine");
    run.input(dn::Input::pickedFace(id, 0, P(0, 3)));
    run.input(dn::Input::pickedFace(id, 0, P(10, 3)));
    run.input(dn::Input::enter());
    CHECK(doc.objects().size() == 1 && dn::sketchModelOf(doc, id)->faceCount() == 2);
    // face 7: one undo per command.
    run.typed("Undo");
    CHECK(dn::sketchModelOf(doc, id)->faceCount() == 1);
    run.typed("Redo");
    CHECK(dn::sketchModelOf(doc, id)->faceCount() == 2);
    // face 3: SketchEraser on that line: one face again.
    const ON_Brep* b = ON_Brep::Cast(doc.find(id)->geometry.get());
    int line = -1;
    for (int i = 0; b && i < b->m_E.Count(); ++i)
        if (near(b->m_E[i].PointAtStart().y, 3) && near(b->m_E[i].PointAtEnd().y, 3)) line = i;
    CHECK(line >= 0);
    run.typed("SketchEraser");
    CHECK(run.prompt().pickEdges);
    run.input(dn::Input::pickedEdge(id, line, P(5, 3)));
    run.input(dn::Input::enter());
    CHECK(dn::sketchModelOf(doc, id)->faceCount() == 1 && dn::sketchModelOf(doc, id)->edgeCount() == 4);
    run.typed("Undo");
    CHECK(dn::sketchModelOf(doc, id)->faceCount() == 2);
    // A line on empty ground: a new object.
    run.typed("SketchLine");
    run.input(dn::Input::picked(P(30, 0)));
    run.input(dn::Input::picked(P(35, 0)));
    run.input(dn::Input::escape());
    CHECK(doc.objects().size() == 2 && ON_PolylineCurve::Cast(doc.objects()[1].geometry.get()) && dn::isSketchObject(doc.objects()[1]));
}

TEST(sketch_commands_push_pull)
{
    dn::Document doc;
    dn::CommandRunner run{doc};
    // push 1: SketchRectangle with Pull off, then SketchPushPull 10: a box.
    run.typed("SketchRectangle");
    run.typed("Pull");
    CHECK(run.prompt().options.size() == 1 && run.prompt().options[0].value == "No");
    run.input(dn::Input::picked(P(0, 0)));
    run.input(dn::Input::picked(P(10, 10)));
    CHECK(!run.active() && doc.objects().size() == 1);
    const auto id = doc.objects()[0].id;
    run.typed("SketchPushPull");
    CHECK(run.prompt().pickFaces);
    auto m = dn::sketchModelOf(doc, id);
    run.input(dn::Input::pickedFace(id, 0, P(5, 5)));
    CHECK(run.active() && run.prompt().constrainTo.has_value() && run.prompt().doubleClickEnter);
    run.typed("10");
    m = dn::sketchModelOf(doc, id);
    CHECK(!run.active() && m->faceCount() == 6 && near(volume(*m), 1000, 1e-4));
    // push 9 (undo): one step.
    run.typed("Undo");
    CHECK(dn::sketchModelOf(doc, id)->faceCount() == 1);
    run.typed("Redo");
    // push 5: a double click on another face (a second click where it was picked): the last distance again.
    m = dn::sketchModelOf(doc, id);
    run.typed("SketchPushPull");
    run.input(dn::Input::pickedFace(id, brepFaceNear(*m, P(10, 5, 5)), P(10, 5, 5)));
    run.input(dn::Input::picked(P(10, 5, 5)));
    m = dn::sketchModelOf(doc, id);
    CHECK(!run.active() && m->faceCount() == 6 && near(volume(*m), 2000, 1e-4) && m->findVertex(P(20, 0, 0)) >= 0);
    // push 4: Ctrl (held) on the top: a ring stays.
    bool ctrl = true;
    run.setKeepHeld([&] { return ctrl; });
    run.typed("SketchPushPull");
    run.input(dn::Input::pickedFace(id, brepFaceNear(*m, P(10, 5, 10)), P(10, 5, 10)));
    run.typed("5");
    m = dn::sketchModelOf(doc, id);
    CHECK(m->faceCount() == 10 && edgesAtHeight(*m, 10) == 4);
    ctrl = false;
    // push 2, 3: a small rectangle on the top, typed in, pushed 3 then to the bottom.
    run.typed("SketchRectangle");
    run.input(dn::Input::pickedFace(id, brepFaceNear(*m, P(10, 5, 15)), P(4, 4, 15)));
    run.typed("Pull");  // back on (it was turned off above, and is remembered)
    run.typed("4,2");
    CHECK(run.active() && run.prompt().constrainTo.has_value());  // pulling it straight away is offered
    run.input(dn::Input::escape());                                  // Esc: just the rectangle
    m = dn::sketchModelOf(doc, id);
    CHECK(!run.active() && m->faceCount() == 11 && doc.objects().size() == 1);
    run.typed("SketchPushPull");
    run.input(dn::Input::pickedFace(id, brepFaceNear(*m, P(6, 5, 15)), P(6, 5, 15)));
    run.typed("-3");
    m = dn::sketchModelOf(doc, id);
    CHECK(m->faceAt(P(6, 5, 12)) >= 0 && near(volume(*m), 3000 - 24, 1e-4));
    run.typed("SketchPushPull");
    run.input(dn::Input::pickedFace(id, brepFaceNear(*m, P(6, 5, 12)), P(6, 5, 12)));
    run.typed("-100");
    m = dn::sketchModelOf(doc, id);
    CHECK(m->faceAt(P(6, 5, 0)) < 0 && near(volume(*m), 3000 - 120, 1e-4) && brepOf(*m)->IsSolid());
}

TEST(sketch_commands_snap_and_one_gesture)
{
    dn::Document doc;
    dn::CommandRunner run{doc};
    // push 7: SketchRectangle, then the next click is the height: a box in one go.
    run.typed("SketchRectangle");
    run.input(dn::Input::picked(P(0, 0)));
    run.input(dn::Input::picked(P(10, 10)));
    CHECK(run.active());
    run.input(dn::Input::picked(P(5, 5, 10)));
    CHECK(!run.active() && doc.objects().size() == 1);
    const auto a = doc.objects()[0].id;
    CHECK(dn::sketchModelOf(doc, a)->faceCount() == 6);
    // push 6: a second box beside it, its top pushed to just above the first one's: caught at the same height.
    run.typed("SketchRectangle");
    run.input(dn::Input::picked(P(20, 0)));
    run.input(dn::Input::picked(P(30, 10)));
    run.input(dn::Input::picked(P(25, 5, 6)));
    CHECK(doc.objects().size() == 2);
    const auto b = doc.objects()[1].id;
    auto m = dn::sketchModelOf(doc, b);
    CHECK(m && m->findVertex(P(20, 0, 6)) >= 0);
    run.typed("SketchPushPull");
    run.input(dn::Input::pickedFace(b, brepFaceNear(*m, P(25, 5, 6)), P(25, 5, 6)));
    // The preview already shows it caught, with a guide from the point lined up with.
    const auto pv = run.preview(P(25, 5, 10.2));
    CHECK(!pv.guides.empty());
    run.input(dn::Input::picked(P(25, 5, 10.2)));
    m = dn::sketchModelOf(doc, b);
    CHECK(m->findVertex(P(20, 0, 10)) >= 0 && m->findVertex(P(20, 0, 10.2)) < 0);
    // The two boxes stay apart.
    CHECK(dn::sketchModelOf(doc, a)->faceCount() == 6 && dn::sketchModelOf(doc, b)->faceCount() == 6);
}

TEST(sketch_commands_convert)
{
    dn::Document doc;
    dn::CommandRunner run{doc};
    auto m = boxModel(10, 10, 10);
    m.addEdge(P(20, 0), P(25, 0));
    const auto id = dn::storeSketch(doc, 0, m)[0];
    // To a polysurface: plain (FilletEdge and Booleans can take it), the loose line a curve beside it.
    doc.select(id);
    run.typed("SketchToPolysurface");
    CHECK(!run.active() && doc.objects().size() == 2);
    const ON_Brep* b = ON_Brep::Cast(doc.find(id)->geometry.get());
    CHECK(b && b->IsSolid() && !dn::SketchModel::isSketch(*b) && b->m_F.Count() == 6);
    // And back.
    doc.clearSelection();
    doc.select(id);
    run.typed("SketchFromPolysurface");
    // Chosen first: the options shown, nothing changed yet; Enter runs it (the user, 2026-11-16).
    CHECK(!dn::isSketchObject(*doc.find(id)));
    run.input(dn::Input::enter());
    CHECK(dn::isSketchObject(*doc.find(id)) && dn::sketchModelOf(doc, id)->faceCount() == 6);
    // A NURBS box (ON_BrepBox) too; a sphere as flat facets (the user, 2026-11-15), the edges between them soft.
    ON_3dPoint c[8] = {P(0, 0, 0), P(4, 0, 0), P(4, 4, 0), P(0, 4, 0), P(0, 0, 4), P(4, 0, 4), P(4, 4, 4), P(0, 4, 4)};
    std::unique_ptr<ON_Brep> nb(ON_BrepBox(c));
    const auto boxId = doc.add(*nb);
    ON_Sphere s(P(50, 0), 3);
    std::unique_ptr<ON_Brep> sp(ON_BrepSphere(s));
    const auto sphereId = doc.add(*sp);
    doc.clearSelection();
    doc.select(boxId);
    doc.select(sphereId);
    run.start("SketchFromPolysurface", "Panels=Quads U=Auto V=Auto");  // options typed with it: runs at once
    CHECK(dn::isSketchObject(*doc.find(boxId)) && dn::isSketchObject(*doc.find(sphereId)));
    auto bm = dn::sketchModelOf(doc, boxId);
    CHECK(bm && bm->faceCount() == 6 && near(volume(*bm), 64, 1e-4));
    // Panels=Quads (the default): flat quad panels (the shape moved within the deviation), the rest two triangles with the
    // diagonal hidden.
    auto sm = dn::sketchModelOf(doc, sphereId);
    CHECK(sm && sm->faceCount() > 40);
    int quads = 0;
    for (const auto& f : sm->faces()) quads += f.alive && f.outer.size() == 4 ? 1 : 0;
    CHECK(quads > sm->faceCount() / 2);
    CHECK(std::abs(volume(*sm) - 4.0 / 3.0 * ON_PI * 27) < 0.1 * 4.0 / 3.0 * ON_PI * 27);  // close to the sphere's
    // Panels=Triangles: triangles only, the shape kept; an untrimmed surface as its u/v grid, each cell cut the same way,
    // every edge drawn (the user, 2026-11-16: triangles with clean structure lines).
    const auto sphere2 = doc.add(*sp);
    doc.clearSelection();
    doc.select(sphere2);
    run.start("SketchFromPolysurface", "Panels=Triangles");
    auto tm = dn::sketchModelOf(doc, sphere2);
    CHECK(tm && tm->faceCount() > 40);
    int triangles = 0, soft = 0, hard = 0;
    for (const auto& f : tm->faces()) triangles += f.alive && f.outer.size() == 3 ? 1 : 0;
    for (const auto& e : tm->edges())
        if (e.alive) (e.soft ? soft : hard)++;
    CHECK(tm && triangles == tm->faceCount());
    CHECK(soft == 0 && hard > 0);
    // A loft of twisted rectangles, divided at its corners (4 faces): Triangles U=6 V=4 gives each face its own grid, U and V
    // for the wide faces, the narrow ones fewer by their width (the user, 2026-11-16: clean triangles, panels of a size).
    {
        auto rect = [](double z, double turn) {
            ON_Polyline pl;
            for (const auto& [x, y] : {std::pair{-10.0, -4.0}, {10.0, -4.0}, {10.0, 4.0}, {-10.0, 4.0}, {-10.0, -4.0}}) {
                ON_3dPoint q(x, y, z);
                q.Rotate(turn, ON_3dVector::ZAxis, ON_3dPoint(0, 0, z));
                pl.Append(q);
            }
            return ON_PolylineCurve(pl);
        };
        const ON_PolylineCurve r0 = rect(0, 0), r1 = rect(20, 0.3);
        const dn::LoftResult lr = dn::loftCurves({&r0, &r1}, dn::LoftStyle::Normal, false, 0.001);
        CHECK(lr.brep != nullptr);
        if (lr.brep) {
            const dn::CreaseResult cr = dn::divideAlongCreases(*lr.brep, false, ON_PI / 180.0, 0.001);
            CHECK(cr.brep && cr.brep->m_F.Count() == 4);
            const auto loftId = doc.add(cr.brep ? *cr.brep : *lr.brep);
            doc.clearSelection();
            doc.select(loftId);
            run.start("SketchFromPolysurface", "Panels=Triangles U=6 V=4");
            auto lm = dn::sketchModelOf(doc, loftId);
            CHECK(lm && lm->faceCount() == 2 * 4 * (6 + 6 + 2 + 2));
            int tri = 0, softEdges = 0;
            if (lm) {
                for (const auto& f : lm->faces()) tri += f.alive && f.outer.size() == 3 ? 1 : 0;
                for (const auto& e : lm->edges()) softEdges += e.alive && (e.soft || e.hidden) ? 1 : 0;
                CHECK(tri == lm->faceCount() && softEdges == 0);
                // The rows meet across the corners point to point (the user, 2026-11-16): the only edges with one face are the
                // top and bottom outlines.
                int open = 0;
                for (int e = 0; e < int(lm->edges().size()); ++e)
                    if (lm->edges()[size_t(e)].alive && lm->facesOfEdge(e).size() == 1) ++open;
                CHECK(open == 2 * (6 + 6 + 2 + 2));
            }
        }
    }
    // Back as it was (the user, 2026-11-16): a surface turned into a Sketch object and, unchanged, back again is the same
    // surface (one face, a sphere), not its panels.
    {
        const auto ball = doc.add(*sp);
        doc.clearSelection();
        doc.select(ball);
        run.start("SketchFromPolysurface", "Panels=Triangles U=Auto V=Auto");
        CHECK(dn::isSketchObject(*doc.find(ball)));
        doc.clearSelection();
        doc.select(ball);
        run.typed("SketchToPolysurface");
        const auto* back = ON_Brep::Cast(doc.find(ball)->geometry.get());
        ON_Sphere again;
        CHECK(back && back->m_F.Count() == 1 && back->m_F[0].SurfaceOf() && back->m_F[0].SurfaceOf()->IsSphere(&again, 1e-6) &&
              std::abs(again.Radius() - 3) < 1e-6);
        CHECK(!dn::isSketchObject(*doc.find(ball)));
    }
    run.start("SketchFromPolysurface", "Panels=Quads U=Auto V=Auto");  // back to the default for later tests
    run.input(dn::Input::escape());
    // SketchToPolysurface: a quad face without holes is its own surface, its corners its control points (no box round it).
    doc.clearSelection();
    doc.select(boxId);
    run.typed("SketchToPolysurface");
    const auto* tb = ON_Brep::Cast(doc.find(boxId)->geometry.get());
    CHECK(tb && tb->m_F.Count() == 6 && tb->IsValid() && tb->IsSolid());
    bool corners = tb != nullptr;
    for (int f = 0; tb && f < tb->m_F.Count(); ++f) {
        const auto* ns = ON_NurbsSurface::Cast(tb->m_F[f].SurfaceOf());
        corners = corners && ns && ns->CVCount(0) == 2 && ns->CVCount(1) == 2;
    }
    CHECK(corners);
}
