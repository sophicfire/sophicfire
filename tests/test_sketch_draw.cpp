// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Sketch drawing and inference (docs/commands/sketch_draw_infer.md) and Sketch mode (sketch_menu_mode.md), section 5 of
// each. The menu and toolbar tab are checked in test_where_is.cpp (they need the registry), the axonometric / perspective
// switch on a real view in test_viewport.cpp.
#include <cmath>
#include <string>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/SketchInfer.h"
#include "core/SketchMode.h"
#include "core/SketchModel.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
const double tol = 0.001;
bool near(double a, double b, double e = 1e-6) { return std::abs(a - b) <= e * (1 + std::abs(b)); }
bool same(const ON_3dPoint& a, const ON_3dPoint& b) { return a.DistanceTo(b) <= 1e-6; }

dn::SketchModel boxModel(double sx, double sy, double sz)
{
    dn::SketchModel m(tol);
    m.addPolyline({P(0, 0), P(sx, 0), P(sx, sy), P(0, sy)}, true);
    m.pushPull(0, sz);
    return m;
}
// The brep face index (as picking gives it) of the model face holding p.
int brepFaceAt(const dn::SketchModel& m, const ON_3dPoint& p)
{
    const int f = m.faceAt(p);
    if (f < 0) return -1;
    int k = 0;
    for (int i = 0; i < f; ++i)
        if (m.faces()[size_t(i)].alive) ++k;
    return k;
}
bool sameColor(const ON_Color& a, const ON_Color& b) { return a.Red() == b.Red() && a.Green() == b.Green() && a.Blue() == b.Blue(); }
}  // namespace

// ---------------------------------------------------------------- sketch_draw_infer.md

TEST(sketch_draw_rectangle_on_front_face)
{
    // 1: SketchRectangle on a box's front face: drawn in that face, the cue says red-blue (XZ), the face is cut.
    dn::Document doc;
    const auto ids = dn::storeSketch(doc, 0, boxModel(10, 10, 10));
    CHECK(ids.size() == 1);
    const auto id = ids[0];
    auto m = dn::sketchModelOf(doc, id);
    const int front = brepFaceAt(*m, P(5, 0, 5));
    CHECK(front >= 0);
    dn::CommandRunner run{doc};
    run.typed("SketchRectangle");
    CHECK(run.prompt().sketchInfer && run.prompt().faceUnderCursor && run.prompt().pointOffFace);
    run.setFaceUnderCursor(std::make_pair(std::uint64_t(id), front));
    auto pv = run.preview(P(3, 0, 3));
    CHECK(pv.sketch && pv.sketch->axisPlane == 2);
    CHECK(pv.sketch && !pv.sketch->tint.empty());  // the front face tinted
    CHECK(pv.sketch && pv.sketch->marks.size() == 1 && pv.sketch->marks[0].shape == 3);  // on face
    run.input(dn::Input::pickedFace(id, front, P(2, 0, 2)));
    pv = run.preview(P(6, 0, 6));
    CHECK(pv.sketch && pv.sketch->axisPlane == 2);
    // sketch_menu_mode.md 6: width x depth beside the cursor.
    CHECK(pv.sketch && pv.sketch->dimension.find("×") != std::string::npos && pv.sketch->dimension.find("4.00") != std::string::npos);
    run.input(dn::Input::pickedFace(id, front, P(6, 0, 6)));
    run.input(dn::Input::enter());  // just the rectangle (no pulling)
    CHECK(!run.active() && doc.objects().size() == 1);
    m = dn::sketchModelOf(doc, id);
    CHECK(m && m->faceCount() == 7);
    const int cut = m ? m->faceAt(P(4, 0, 4)) : -1;
    CHECK(cut >= 0 && near(m->faceArea(cut), 16) && std::abs(m->faces()[size_t(cut)].normal.y + 1) < 1e-9);
    CHECK(m->findVertex(P(2, 0, 2)) >= 0 && m->findVertex(P(6, 0, 6)) >= 0);
}

TEST(sketch_draw_line_on_slanted_face)
{
    // 2: a line on a slanted face lies in its plane; no world plane shown.
    dn::Document doc;
    dn::SketchModel s(tol);
    s.addPolyline({P(0, 0, 0), P(10, 0, 0), P(10, 10, 10), P(0, 10, 10)}, true);
    const auto id = dn::storeSketch(doc, 0, s)[0];
    dn::CommandRunner run{doc};
    run.typed("SketchLine");
    run.setFaceUnderCursor(std::make_pair(std::uint64_t(id), 0));
    auto pv = run.preview(P(5, 3, 3));
    CHECK(pv.sketch && pv.sketch->axisPlane == 0 && pv.sketch->tint.empty());
    run.input(dn::Input::pickedFace(id, 0, P(0, 4, 4)));
    run.input(dn::Input::pickedFace(id, 0, P(10, 6, 6)));
    run.input(dn::Input::enter());
    auto m = dn::sketchModelOf(doc, id);
    CHECK(m && m->faceCount() == 2 && doc.objects().size() == 1);
    const int a = m->findVertex(P(0, 4, 4)), b = m->findVertex(P(10, 6, 6));
    CHECK(a >= 0 && b >= 0 && m->findEdge(a, b) >= 0);
}

TEST(sketch_draw_arrow_lock_and_typed_length)
{
    // 3: an arrow key (LockX) keeps the line on the X axis, drawn as a red dashed line.
    dn::Document doc;
    dn::CommandRunner run{doc};
    run.typed("SketchLine");
    run.input(dn::Input::picked(P(0, 0)));
    run.typed("LockX");
    auto pv = run.preview(P(5, 3));
    CHECK(pv.sketch && pv.sketch->lines.size() == 1);
    if (pv.sketch && !pv.sketch->lines.empty()) {
        const auto& l = pv.sketch->lines[0];
        CHECK(l.dashed && sameColor(l.color, ON_Color(220, 40, 40)));
        CHECK(std::abs(l.points.back().y) < 1e-9);
    }
    CHECK(pv.shapes.size() == 1 && same(pv.shapes[0].back(), P(5, 0)));
    run.input(dn::Input::picked(P(5, 3)));
    auto m = dn::sketchModelOf(doc, doc.objects()[0].id);
    CHECK(m && m->findVertex(P(5, 0)) >= 0 && m->findVertex(P(5, 3)) < 0);
    // The lock is gone after the point (as in SketchUp); LockY twice: off again.
    run.typed("LockY");
    run.typed("LockY");
    pv = run.preview(P(9, 4));
    CHECK(pv.shapes.size() == 1 && same(pv.shapes[0].back(), P(9, 4)));
    run.input(dn::Input::escape());

    // 4: typed 25 while drawing: that segment is exactly 25 long, the way the cursor points.
    run.typed("SketchLine");
    run.input(dn::Input::picked(P(0, 20)));
    run.preview(P(3, 24));
    run.typed("25");
    run.input(dn::Input::enter());
    CHECK(doc.objects().size() == 2);
    m = dn::sketchModelOf(doc, doc.objects()[1].id);
    CHECK(m && m->findVertex(P(15, 40)) >= 0);
    // Along the locked axis too.
    run.typed("SketchLine");
    run.input(dn::Input::picked(P(0, 60)));
    run.typed("LockZ");
    run.preview(P(1, 61));
    run.typed("12.5");
    run.input(dn::Input::enter());
    m = dn::sketchModelOf(doc, doc.objects().back().id);
    CHECK(m && m->findVertex(P(0, 60, 12.5)) >= 0);
}

TEST(sketch_draw_midpoint_and_crossing)
{
    dn::Document doc;
    dn::CommandRunner run{doc};
    run.typed("SketchLine");
    run.input(dn::Input::picked(P(0, 0)));
    run.input(dn::Input::picked(P(10, 0)));
    run.input(dn::Input::enter());
    const auto id = doc.objects()[0].id;
    // 5: starting near an edge's middle: a cyan diamond, and the start is the middle.
    run.typed("SketchLine");
    auto pv = run.preview(P(5.1, 0.05));
    CHECK(pv.sketch && pv.sketch->marks.size() == 1);
    if (pv.sketch && !pv.sketch->marks.empty()) {
        const auto& mk = pv.sketch->marks[0];
        CHECK(mk.shape == 1 && sameColor(mk.color, ON_Color(0, 175, 200)) && mk.name == "Midpoint" && same(mk.at, P(5, 0)));
    }
    run.input(dn::Input::picked(P(5.1, 0.05)));
    run.input(dn::Input::picked(P(5, 5)));
    run.input(dn::Input::enter());
    auto m = dn::sketchModelOf(doc, id);
    CHECK(doc.objects().size() == 1 && m && m->findEdge(m->findVertex(P(5, 0)), m->findVertex(P(5, 5))) >= 0);
    CHECK(m && m->edgeCount() == 3);
    // Endpoint: a green dot; on an edge: a red square.
    run.typed("SketchLine");
    pv = run.preview(P(10.05, 0.05));
    CHECK(pv.sketch && !pv.sketch->marks.empty() && pv.sketch->marks[0].shape == 0 && same(pv.sketch->marks[0].at, P(10, 0)));
    pv = run.preview(P(3.5, 0.1));
    CHECK(pv.sketch && !pv.sketch->marks.empty() && pv.sketch->marks[0].shape == 2 && same(pv.sketch->marks[0].at, P(3.5, 0)));
    // Shift held on that edge: the point stays on its line wherever the cursor goes.
    bool shift = true;
    run.setLockHeld([&] { return shift; });
    pv = run.preview(P(7, 3));
    CHECK(pv.sketch && !pv.sketch->marks.empty() && same(pv.sketch->marks[0].at, P(7, 0)));
    shift = false;
    pv = run.preview(P(7, 3));
    CHECK(pv.sketch && pv.sketch->marks.empty());
    run.input(dn::Input::escape());

    // 6: a line across another one: broken at the crossing and joined to it.
    dn::Document doc2;
    dn::CommandRunner run2{doc2};
    run2.typed("SketchLine");
    run2.input(dn::Input::picked(P(0, 5)));
    run2.input(dn::Input::picked(P(10, 5)));
    run2.input(dn::Input::enter());
    run2.typed("SketchLine");
    run2.input(dn::Input::picked(P(5, 0)));
    run2.input(dn::Input::picked(P(5, 10)));
    run2.input(dn::Input::enter());
    CHECK(doc2.objects().size() == 1);
    m = dn::sketchModelOf(doc2, doc2.objects()[0].id);
    CHECK(m && m->edgeCount() == 4);
    const int x = m ? m->findVertex(P(5, 5)) : -1;
    CHECK(x >= 0 && m->edgesAt(x).size() == 4);
}

TEST(sketch_draw_axis_inference_and_parallel)
{
    dn::Document doc;
    dn::CommandRunner run{doc};
    // A cursor close to the Y axis from the start: on the green axis.
    run.typed("SketchLine");
    run.input(dn::Input::picked(P(0, 0)));
    auto pv = run.preview(P(0.2, 30));
    CHECK(pv.sketch && pv.sketch->lines.size() == 1 && sameColor(pv.sketch->lines[0].color, ON_Color(40, 170, 60)));
    CHECK(pv.shapes.size() == 1 && same(pv.shapes[0].back(), P(0, 30)));
    run.input(dn::Input::escape());
    // Parallel to a slanted edge of the object drawn from: purple.
    run.typed("SketchLine");
    run.input(dn::Input::picked(P(0, 0)));
    run.input(dn::Input::picked(P(10, 10)));
    run.input(dn::Input::picked(P(20, 10)));
    pv = run.preview(P(30.3, 19.8));
    CHECK(pv.sketch && !pv.sketch->marks.empty() && pv.sketch->marks[0].name == "Parallel to Edge");
    CHECK(pv.shapes.size() == 1 && std::abs((pv.shapes[0].back() - P(20, 10)).x - (pv.shapes[0].back() - P(20, 10)).y) < 1e-9);
    run.input(dn::Input::escape());
}

TEST(sketch_draw_circle_polygon_arc)
{
    dn::Document doc;
    dn::CommandRunner run{doc};
    // SketchCircle: 24 sides, one face, the sides one circle; typed radius.
    run.typed("SketchCircle");
    CHECK(run.prompt().options.size() == 1 && run.prompt().options[0].value == "24");
    run.input(dn::Input::picked(P(0, 0)));
    run.preview(P(3, 0));
    run.typed("5");
    CHECK(!run.active() && doc.objects().size() == 1);
    auto m = dn::sketchModelOf(doc, doc.objects()[0].id);
    CHECK(m && m->vertexCount() == 24 && m->faceCount() == 1 && near(m->faceArea(0), 0.5 * 24 * 25 * std::sin(2 * ON_PI / 24), 1e-9));
    CHECK(m && m->findVertex(P(5, 0)) >= 0);
    int curve = -2;
    bool oneCurve = true;
    for (const auto& e : m->edges())
        if (e.alive) {
            if (curve == -2) curve = e.curve;
            oneCurve = oneCurve && e.curve == curve && e.curve >= 0;
        }
    CHECK(oneCurve);
    run.typed("Undo");
    CHECK(doc.objects().empty());
    // SketchPolygon with 8s, a corner clicked: 8 corners, one at the click.
    run.typed("SketchPolygon");
    CHECK(run.prompt().options[0].value == "6");
    run.typed("8s");
    CHECK(run.prompt().options[0].value == "8");
    run.input(dn::Input::picked(P(20, 0)));
    run.input(dn::Input::picked(P(20, 6)));
    m = dn::sketchModelOf(doc, doc.objects()[0].id);
    CHECK(m && m->vertexCount() == 8 && m->faceCount() == 1 && m->findVertex(P(20, 6)) >= 0);
    // SketchArc: two ends and a typed bulge: 12 pieces through the top.
    run.typed("SketchArc");
    run.input(dn::Input::picked(P(40, 0)));
    run.input(dn::Input::picked(P(50, 0)));
    run.typed("2");
    CHECK(!run.active() && doc.objects().size() == 2);
    m = dn::sketchModelOf(doc, doc.objects()[1].id);
    CHECK(m && m->edgeCount() == 12 && m->faceCount() == 0 && m->findVertex(P(45, 2)) >= 0);
    // The arc closing a loop with a line: a face (arc on a face edge).
    run.typed("SketchLine");
    run.input(dn::Input::picked(P(40, 0)));
    run.input(dn::Input::picked(P(50, 0)));
    run.input(dn::Input::enter());
    m = dn::sketchModelOf(doc, doc.objects()[1].id);
    CHECK(m && m->faceCount() == 1);
}

// ---------------------------------------------------------------- sketch_menu_mode.md

TEST(sketch_mode_keys)
{
    // 2: with the mode on, R is SketchRectangle (and starts it).
    CHECK(dn::sketchKeyCommand('R') == "SketchRectangle");
    CHECK(dn::sketchKeyIsTool(true, true, false));
    dn::Document doc;
    dn::CommandRunner run{doc};
    run.start(dn::sketchKeyCommand('R'), "");
    CHECK(run.active() && run.prompt().text == "First corner of rectangle");
    run.input(dn::Input::escape());
    // 3: with the mode off (or text on the command line, or Tab taken for typing), R is typed.
    CHECK(!dn::sketchKeyIsTool(false, true, false));
    CHECK(!dn::sketchKeyIsTool(true, false, false));
    CHECK(!dn::sketchKeyIsTool(true, true, true));
    // The whole table, as the card has it.
    const char* table[][2] = {{"L", "SketchLine"},     {"C", "SketchCircle"}, {"G", "SketchPolygon"}, {"A", "SketchArc"},
                              {"P", "SketchPushPull"}, {"M", "SketchMove"},   {"Q", "SketchRotate"},  {"F", "SketchOffset"},
                              {"E", "SketchEraser"},   {"B", "SketchPaint"},  {"K", "SketchCut"},     {"H", "SketchHole"},
                              {" ", "Select"},         {"I", "SketchProjection"}};
    for (auto& row : table) CHECK(dn::sketchKeyCommand(row[0][0]) == row[1]);
    CHECK(dn::sketchKeyCommand('X').empty() && dn::sketchKeyCommand('S').empty());
    // Every implemented tool key starts a command.
    for (char k : std::string("LRCGAPE")) CHECK(dn::createCommand(dn::sketchKeyCommand(k)) != nullptr);
}

TEST(sketch_mode_views_and_projection)
{
    // 4: the mode switches the view to the Sketch display and back to what it was.
    dn::SketchModeViews v;
    CHECK(v.turnOn(1, 1, 7) == 7 && v.switched(1));
    CHECK(v.turnOn(1, 7, 7) == 7);  // on again: the first mode is kept
    CHECK(v.turnOff(1, 7) == 1 && !v.switched(1));
    CHECK(v.turnOff(2, 3) == 3);  // a view the mode did not switch stays
    // SketchMode and SketchProjection (I) ask the window.
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::vector<std::pair<std::string, double>> asked;
    run.setViewActions([&](const std::string& op, double value) {
        asked.emplace_back(op, value);
        return true;
    });
    run.typed("SketchMode");
    run.start("SketchMode", "On");
    run.typed("SketchProjection");
    CHECK(asked.size() == 3 && asked[0] == std::make_pair(std::string("sketchmode"), -1.0) &&
          asked[1] == std::make_pair(std::string("sketchmode"), 1.0) && asked[2].first == "sketchprojection");
    CHECK(!run.active());
}

// The user, 2026-11-15: drawing a rectangle with SketchLine, the last corner is found where the axis from the last point
// meets the extension from the first (a dotted line from it); an extension alone is offered too, and a point the cursor
// rested on is remembered for later extensions.
TEST(sketch_infer_extension_closes_rectangle)
{
    dn::Document doc;
    dn::InferQuery q;
    q.from = ON_3dPoint(30, 20, 0);
    q.own = {ON_3dPoint(0, 0, 0), ON_3dPoint(30, 0, 0), ON_3dPoint(30, 20, 0)};
    q.tracked = q.own;
    q.cursor = ON_3dPoint(0.3, 20.2, 0);
    const dn::InferResult r = dn::sketchInfer(doc, q);
    CHECK(r.point.DistanceTo(ON_3dPoint(0, 20, 0)) < 1e-9);
    CHECK(r.kind == dn::InferKind::AxisX && r.axis == 0);
    CHECK(r.guide && r.guide->from.DistanceTo(ON_3dPoint(0, 0, 0)) < 1e-9 && r.guideAxis == 1);
    // Away from the last point's axes, on the first point's extension alone (level with it in x).
    q.cursor = ON_3dPoint(0.2, 10, 0);
    const dn::InferResult e = dn::sketchInfer(doc, q);
    CHECK(e.guide && e.guideAxis == 1 && std::abs(e.point.x) < 1e-9 && std::abs(e.point.y - 10) < 1e-9);
    // Through the command: SketchLine's state remembers its own points; a hovered point of another object too.
    dn::SketchInferState st;
    dn::CommandContext ctx{doc};
    const dn::InferResult s = st.infer(doc, ctx, ON_3dPoint(0.3, 20.2, 0), ON_3dPoint(30, 20, 0), q.own);
    CHECK(s.point.DistanceTo(ON_3dPoint(0, 20, 0)) < 1e-9 && s.guide);
}
