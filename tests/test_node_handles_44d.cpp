// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 44D (docs/commands/nodes_handles.md): node handles in the viewports. The handle model without a viewport: which
// inputs get which handle (declared per kind, any point or plane input, extra arrows), where a drag writes (the node's
// own value, or the slider / number / point node feeding it, through reroutes), the drag from view rays to a value
// (arrow, ring, angle past a half turn, point, vector, grid and snap), slider ranges and whole numbers, one undo step per
// drag, picking on screen, and the graph computing the dragged value.
#include <cmath>
#include <fstream>
#include <sstream>

#include "core/Document.h"
#include "core/nodes/CommandNodes.h"
#include "core/nodes/Evaluator.h"
#include "core/nodes/Handles.h"
#include "core/nodes/NodeFile.h"
#include "testing.h"

using namespace dn::nodes;
namespace hd = dn::nodes::handles;

namespace {

void ensureCommands44d()
{
    static const bool done = [] {
        std::ifstream f(std::string(DNURBS_SOURCE_DIR) + "/registry/commands.json");
        std::stringstream s;
        s << f.rdbuf();
        return registerCommandNodes(readRegistry(s.str())) > 100;
    }();
    CHECK(done);
}

const hd::Handle* find(const std::vector<hd::Handle>& hs, const std::string& id)
{
    for (const auto& h : hs)
        if (h.id == id) return &h;
    return nullptr;
}

// A ray straight down onto (x, y) from above (the Top view).
ON_Line down(double x, double y) { return ON_Line(ON_3dPoint(x, y, 100), ON_3dPoint(x, y, 0)); }
// A ray looking along +Y through (x, z) (the Front view).
ON_Line front(double x, double z) { return ON_Line(ON_3dPoint(x, -100, z), ON_3dPoint(x, 0, z)); }

bool near(double a, double b, double tol = 1e-6) { return std::abs(a - b) <= tol; }
bool near(const ON_3dPoint& a, const ON_3dPoint& b, double tol = 1e-6) { return a.DistanceTo(b) <= tol; }

double numberOut(const Graph& g, NodeId id, const std::string& input)
{
    const Data d = g.inputData(id, input);
    if (d.empty()) return NAN;
    if (const double* x = d[0].asNumber()) return *x;
    if (const long long* i = d[0].asInteger()) return double(*i);
    return NAN;
}

}  // namespace

TEST(handles_44d_declared_per_kind)
{
    ensureCommands44d();
    Graph g;
    const NodeId circle = g.add("crv.circle");
    g.setValue(circle, "Radius", {Value::number(4)});
    auto hs = hd::handlesOf(g, circle);
    const hd::Handle* r = find(hs, "Radius");
    CHECK(r && r->shape == hd::Shape::Ring && r->editable && near(r->value.number, 4));
    CHECK(r && r->target.node == circle && r->target.inputs == std::vector<std::string>{"Radius"});
    CHECK(r && near(r->grip(), ON_3dPoint(4, 0, 0)));
    // The plane input gets a dot (its origin).
    const hd::Handle* p = find(hs, "Plane");
    CHECK(p && p->shape == hd::Shape::Plane && p->editable && p->target.write == hd::Target::Write::Plane);

    const NodeId box = g.add("sf.center_box");
    g.setValue(box, "X", {Value::number(2)});
    g.setValue(box, "Z", {Value::number(5)});
    hs = hd::handlesOf(g, box);
    CHECK(find(hs, "X") && find(hs, "Y") && find(hs, "Z"));
    CHECK(near(find(hs, "X")->grip(), ON_3dPoint(2, 0, 0)) && near(find(hs, "Z")->grip(), ON_3dPoint(0, 0, 5)));

    // Command nodes: Circle (a ring round its Center), ExtrudeCrv (an arrow for Distance), Move (a vector), Rotate.
    const NodeId cc = g.add("cmd:curve.circle");
    CHECK(cc != 0);
    hs = hd::handlesOf(g, cc);
    CHECK(find(hs, "Radius") && find(hs, "Radius")->shape == hd::Shape::Ring);
    CHECK(find(hs, "Center") && find(hs, "Center")->shape == hd::Shape::Point);
    const NodeId ex = g.add("cmd:surface.extrude_crv");
    CHECK(find(hd::handlesOf(g, ex), "Distance") && find(hd::handlesOf(g, ex), "Distance")->shape == hd::Shape::Arrow);
    const NodeId mv = g.add("xf.move");
    CHECK(find(hd::handlesOf(g, mv), "Motion") && find(hd::handlesOf(g, mv), "Motion")->shape == hd::Shape::Vector);
    const NodeId rot = g.add("xf.rotate");
    CHECK(find(hd::handlesOf(g, rot), "Angle") && find(hd::handlesOf(g, rot), "Angle")->shape == hd::Shape::Angle);
    // A point node: one dot for X, Y, Z.
    const NodeId pt = g.add("point");
    g.setValue(pt, "X", {Value::number(3)});
    hs = hd::handlesOf(g, pt);
    CHECK(hs.size() == 1 && hs[0].shape == hd::Shape::Point && hs[0].target.write == hd::Target::Write::XYZ && near(hs[0].grip(), ON_3dPoint(3, 0, 0)));
    // A kind with nothing declared and no point inputs: none.
    CHECK(hd::handlesOf(g, g.add("number")).empty());
    CHECK(!hd::kindsWithHandles().empty());
}

TEST(handles_44d_targets_follow_links)
{
    Graph g;
    Evaluator ev{g};
    dn::Document model;
    EvalContext ctx;
    ctx.model = &model;
    const NodeId slider = g.add("slider");
    g.setValue(slider, "Min", {Value::number(1)});
    g.setValue(slider, "Max", {Value::number(20)});
    g.setValue(slider, "Value", {Value::number(6)});
    const NodeId rr = g.add("reroute");
    const NodeId circle = g.add("crv.circle");
    CHECK(g.connect(slider, "Value", rr, "In"));
    CHECK(g.connect(rr, "Out", circle, "Radius"));
    ev.runAll(ctx);
    auto hs = hd::handlesOf(g, circle);
    const hd::Handle* r = find(hs, "Radius");
    CHECK(r && r->editable && r->target.node == slider && r->target.inputs == std::vector<std::string>{"Value"});
    CHECK(r && r->target.min && near(*r->target.min, 1) && r->target.max && near(*r->target.max, 20));
    CHECK(r && near(r->value.number, 6));
    // Selecting the slider shows the circle's ring (it drives it).
    auto shown = hd::shownHandles(g, {slider});
    CHECK(shown.size() == 1 && shown[0].node == circle && shown[0].id == "Radius");
    // A slider's range keeps a dragged value in it.
    hd::HandleValue v;
    v.number = 50;
    CHECK(near(hd::fitted(*r, v).number, 20));
    v.number = -3;
    CHECK(near(hd::fitted(*r, v).number, 1));

    // Linked from a computed node: shown, not draggable, with why.
    const NodeId expr = g.add("expression");
    const NodeId c2 = g.add("crv.circle");
    CHECK(g.connect(expr, "Result", c2, "Radius") || g.connect(expr, g.kindOf(expr)->outputs[0].name, c2, "Radius"));
    const auto hs_r2 = hd::handlesOf(g, c2);
    const hd::Handle* r2 = find(hs_r2, "Radius");
    CHECK(r2 && !r2->editable && r2->why.find("linked from") == 0);

    // A Number set to whole numbers, an Integer node: whole values.
    const NodeId n = g.add("integer");
    const NodeId box = g.add("sf.center_box");
    CHECK(g.connect(n, "Value", box, "Z"));
    const auto hs_z = hd::handlesOf(g, box);
    const hd::Handle* z = find(hs_z, "Z");
    CHECK(z && z->editable && z->target.integer);
    v.number = 2.6;
    CHECK(near(hd::fitted(*z, v).number, 3));

    // A point node feeding a command Circle's Center: the dot writes the point node's X, Y, Z.
    ensureCommands44d();
    const NodeId pt = g.add("point");
    const NodeId cc = g.add("cmd:curve.circle");
    CHECK(g.connect(pt, "Point", cc, "Center"));
    const auto hs_c = hd::handlesOf(g, cc);
    const hd::Handle* c = find(hs_c, "Center");
    CHECK(c && c->editable && c->target.node == pt && c->target.write == hd::Target::Write::XYZ);
    // The point node and the circle's centre are one value: shown once.
    shown = hd::shownHandles(g, {pt, cc});
    int dots = 0;
    for (const auto& h : shown) dots += h.target.node == pt;
    CHECK(dots == 1);
}

TEST(handles_44d_drag_mapping)
{
    Graph g;
    // Arrow (Center Box Z) seen from the front: the cursor 3 up from where it was pressed adds 3.
    const NodeId box = g.add("sf.center_box");
    g.setValue(box, "Z", {Value::number(5)});
    hd::Handle z = *find(hd::handlesOf(g, box), "Z");
    hd::Drag d(z, front(0, 5));
    auto v = d.update(front(0, 8));
    CHECK(v && near(v->number, 8));
    v = d.update(front(2, 6.5));  // sideways movement does nothing
    CHECK(v && near(v->number, 6.5));
    // Grid: steps of 1.
    hd::DragOptions grid;
    grid.gridStep = 1;
    v = d.update(front(0, 7.3), grid);
    CHECK(v && near(v->number, 7));
    // A snap point: projected onto the arrow.
    hd::DragOptions snap;
    snap.snap = ON_3dPoint(9, 9, 12);
    v = d.update(front(0, 0), snap);
    CHECK(v && near(v->number, 12));
    // Looking straight down the arrow: nothing to read.
    CHECK(!d.update(down(0, 0)));
    CHECK(d.moved());

    // Ring (circle radius 4) from the top: pressed on the ring at (4,0), dragged to (0,7): radius 7.
    const NodeId circle = g.add("crv.circle");
    g.setValue(circle, "Radius", {Value::number(4)});
    hd::Handle ring = *find(hd::handlesOf(g, circle), "Radius");
    hd::Drag dr(ring, down(4, 0));
    v = dr.update(down(0, 7));
    CHECK(v && near(v->number, 7));
    // Pressed off the ring (at 5): it moves by what the cursor moves (no jump).
    hd::Drag dr2(ring, down(5, 0));
    v = dr2.update(down(6, 0));
    CHECK(v && near(v->number, 5));
    v = dr2.update(down(0.5, 0));  // never below zero
    CHECK(v && near(v->number, 0));

    // Angle (Rotate, 30 degrees) round Z: a full turn and a quarter, step by step, counts 450 degrees past the start.
    const NodeId rot = g.add("xf.rotate");
    g.setValue(rot, "Angle", {Value::number(30)});
    hd::Handle ang = *find(hd::handlesOf(g, rot), "Angle");
    hd::Drag da(ang, down(1, 0));
    for (int i = 1; i <= 90; ++i) {
        const double a = i * 5.0 * ON_PI / 180;
        v = da.update(down(std::cos(a), std::sin(a)));
    }
    CHECK(v && near(v->number, 30 + 450, 1e-6));
    hd::DragOptions step;
    step.angleStep = 15;
    hd::Drag da2(ang, down(1, 0));
    v = da2.update(down(std::cos(0.2), std::sin(0.2)), step);  // 11.46 degrees -> 30 + 11.46 = 41.46 -> 45
    CHECK(v && near(v->number, 45));

    // Point (a point node at 1,2,0) from the top: moves with the cursor in the construction plane; grid; vertical.
    const NodeId pt = g.add("point");
    g.setValue(pt, "X", {Value::number(1)});
    g.setValue(pt, "Y", {Value::number(2)});
    hd::Handle ph = hd::handlesOf(g, pt)[0];
    hd::Drag dp(ph, down(1, 2));
    v = dp.update(down(4, -1));
    CHECK(v && near(v->point, ON_3dPoint(4, -1, 0)));
    v = dp.update(down(4.4, -1.2), grid);
    CHECK(v && near(v->point, ON_3dPoint(4, -1, 0)));
    hd::DragOptions up;
    up.vertical = true;
    hd::Drag dv(ph, front(1, 0));
    v = dv.update(front(1, 3), up);
    CHECK(v && near(v->point, ON_3dPoint(1, 2, 3)));
    // Seen edge-on (the Front view), a plain point drag moves in the view's plane.
    hd::Drag de(ph, front(1, 0));
    v = de.update(front(2, 3));
    CHECK(v && near(v->point, ON_3dPoint(2, 2, 3)));

    // Vector (Move's Motion 0,0,10 from the geometry's middle at the origin): the tip dragged from the top.
    const NodeId mv = g.add("xf.move");
    g.setValue(mv, "Motion", {Value::vector(ON_3dVector(5, 0, 0))});
    hd::Handle vec = *find(hd::handlesOf(g, mv), "Motion");
    CHECK(near(vec.grip(), ON_3dPoint(5, 0, 0)));
    hd::Drag dvec(vec, down(5, 0));
    v = dvec.update(down(5, 3));
    CHECK(v && near(v->point, ON_3dPoint(5, 3, 0)));

    // Typed values.
    CHECK(hd::readTyped(z, "12.5") && near(hd::readTyped(z, "12.5")->number, 12.5));
    CHECK(!hd::readTyped(z, "abc"));
    CHECK(hd::readTyped(ph, "1,2,3") && near(hd::readTyped(ph, "1,2,3")->point, ON_3dPoint(1, 2, 3)));
    CHECK(hd::label(ring, ring.value) == "Radius 4");
}

TEST(handles_44d_apply_undo_and_compute)
{
    Graph g;
    Evaluator ev{g};
    dn::Document model;
    EvalContext ctx;
    ctx.model = &model;
    const NodeId slider = g.add("slider");
    g.setValue(slider, "Max", {Value::number(100)});
    g.setValue(slider, "Value", {Value::number(6)});
    const NodeId circle = g.add("crv.circle");
    CHECK(g.connect(slider, "Value", circle, "Radius"));
    ev.runAll(ctx);
    GraphUndo undo;
    const std::string before = writeGraph(g);
    hd::Handle r = *find(hd::handlesOf(g, circle), "Radius");
    // A drag: one undo step recorded before the first change, then every move written without one.
    hd::Drag d(r, down(6, 0));
    bool recorded = false;
    for (int i = 1; i <= 10; ++i) {
        const auto v = d.update(down(6 + i, 0));
        CHECK(v);
        if (!recorded) undo.record(g, "Drag Handle"), recorded = true;
        CHECK(hd::apply(g, r, *v));
    }
    CHECK(near(numberOut(g, slider, "Value"), 16));
    ev.runAll(ctx);
    // The circle computed with the dragged radius.
    const Data out = g.state(circle)->outputs[0];
    CHECK(out.size() == 1);
    if (!out.empty() && out[0].asGeometry()) {
        ON_BoundingBox b;
        (*out[0].asGeometry())->GetBoundingBox(b);
        CHECK(near(b.Diagonal().x, 32, 1e-6));
    }
    CHECK(undo.canUndo() && undo.undoName() == "Drag Handle");
    CHECK(undo.undo(g));
    CHECK(writeGraph(g) == before);
    CHECK(!undo.canUndo());
    CHECK(near(numberOut(g, slider, "Value"), 6));

    // Own values: a plane's origin moved keeps its axes; a vector; a point node's X, Y, Z.
    const NodeId c2 = g.add("crv.circle");
    ON_Plane tilted(ON_3dPoint(0, 0, 0), ON_3dVector(1, 0, 0), ON_3dVector(0, 0, 1));
    g.setValue(c2, "Plane", {Value::plane(tilted)});
    hd::Handle pl = *find(hd::handlesOf(g, c2), "Plane");
    hd::HandleValue to;
    to.point = ON_3dPoint(3, 4, 5);
    CHECK(hd::apply(g, pl, to));
    const Data pd = g.inputData(c2, "Plane");
    CHECK(!pd.empty() && pd[0].asPlane() && near(pd[0].asPlane()->origin, ON_3dPoint(3, 4, 5)) &&
          near(ON_3dPoint(pd[0].asPlane()->zaxis), ON_3dPoint(tilted.zaxis)));
    const NodeId pt = g.add("point");
    hd::Handle ph = hd::handlesOf(g, pt)[0];
    CHECK(hd::apply(g, ph, to));
    CHECK(near(numberOut(g, pt, "X"), 3) && near(numberOut(g, pt, "Y"), 4) && near(numberOut(g, pt, "Z"), 5));
    // Not editable: nothing written.
    hd::Handle ro = ph;
    ro.editable = false;
    CHECK(!hd::apply(g, ro, to));
}

TEST(handles_44d_extra_arrows_pin_and_pick)
{
    Graph g;
    // "handles.arrows": an arrow for any number input, along the axis named.
    auto arrows = hd::readExtraArrows("Height:z; Count : -x ; Bad:w; Lean:1,1,0");
    CHECK(arrows.size() == 3);
    CHECK(arrows.size() == 3 && arrows[0].input == "Height" && near(ON_3dPoint(arrows[0].axis), ON_3dPoint(0, 0, 1)));
    CHECK(arrows.size() == 3 && arrows[1].input == "Count" && near(ON_3dPoint(arrows[1].axis), ON_3dPoint(-1, 0, 0)));
    CHECK(arrows.size() == 3 && near(arrows[2].axis.Length(), 1));
    CHECK(hd::writeExtraArrows({arrows[0], arrows[1]}) == "Height:z; Count:-x");
    const NodeId rect = g.add("crv.circle");
    const NodeId bx = g.add("sf.box_rect");
    CHECK(g.connect(rect, "Circle", bx, "Rectangle"));
    const NodeId expr = g.add("number");
    CHECK(hd::handlesOf(g, expr).empty());
    // A Number node with an arrow for its own Value along X.
    CHECK(g.setProp(expr, hd::kArrowsProp, "Value:x", false));
    g.setValue(expr, "Value", {Value::number(3)});
    auto hs = hd::handlesOf(g, expr);
    CHECK(hs.size() == 1 && hs[0].id == "arrow:Value" && hs[0].editable && near(hs[0].grip(), ON_3dPoint(3, 0, 0)));
    // Pinned nodes show whatever is selected.
    CHECK(hd::shownHandles(g, {}).empty());
    CHECK(g.setProp(bx, hd::kPinProp, "1", false));
    auto shown = hd::shownHandles(g, {});
    CHECK(shown.size() == 1 && shown[0].node == bx && shown[0].id == "Height");

    // Picking: a projector looking down (x, -y) in pixels of 10 per unit: the dot first, then lines.
    dn::Projector top = [](const ON_3dPoint& p) { return ON_2dPoint(100 + 10 * p.x, 100 - 10 * p.y); };
    const NodeId circle = g.add("crv.circle");
    g.setValue(circle, "Radius", {Value::number(4)});
    hs = hd::handlesOf(g, circle);  // Radius ring, Plane dot at the origin
    const int ri = int(find(hs, "Radius") - hs.data()), pi = int(find(hs, "Plane") - hs.data());
    CHECK(hd::pick(hs, top, ON_2dPoint(140, 100)) == ri);  // the ring's grip
    CHECK(hd::pick(hs, top, ON_2dPoint(100, 140 + 3)) == ri);  // on the ring, near the bottom
    CHECK(hd::pick(hs, top, ON_2dPoint(101, 101)) == pi);  // the plane's dot
    CHECK(hd::pick(hs, top, ON_2dPoint(120, 120)) == -1);  // inside, on nothing
}

TEST(handles_44d_old_graphs_unchanged)
{
    // Handles add nothing to a graph unless asked: a graph written, read and written again is the same text, and asking
    // for handles changes nothing.
    Graph g;
    const NodeId s = g.add("slider");
    const NodeId c = g.add("crv.circle");
    CHECK(g.connect(s, "Value", c, "Radius"));
    const std::string a = writeGraph(g);
    (void)hd::shownHandles(g, {s, c});
    (void)hd::handlesOf(g, c);
    CHECK(writeGraph(g) == a);
    Graph back;
    std::string why;
    CHECK(readGraph(a, back, &why));
    CHECK(writeGraph(back) == a);
}
