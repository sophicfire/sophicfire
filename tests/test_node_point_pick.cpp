// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card NPICK (docs/commands/node_point_pick.md): Pick Points and Points by Region. Picks by index surviving a recompute;
// picks on a curve, a polysurface, a mesh and a SubD following a moved input; a pick whose point is gone taking the
// nearest one (and warning); picking on screen (a candidate, a curve, a face, a box); the region rules; the picks saved
// and read back with the graph; and the example graph: a grid's low points by region into Anchor and a Solver.
#include <cmath>
#include <memory>

#include "core/Document.h"
#include "core/nodes/Evaluator.h"
#include "core/nodes/NodeFile.h"
#include "core/nodes/NodeKinds.h"
#include "core/nodes/PointPick.h"
#include "testing.h"

using namespace dn::nodes;
namespace pk = dn::nodes::pick;

namespace {

bool nearPt(const ON_3dPoint& a, const ON_3dPoint& b, double tol = 1e-6) { return a.DistanceTo(b) <= tol; }
ON_3dPoint P(double x, double y, double z) { return ON_3dPoint(x, y, z); }

ON_3dPoint pointAt(const Data& d, size_t i) { return i < d.size() && d[i].asPoint() ? *d[i].asPoint() : ON_3dPoint::UnsetPoint; }

void run(Graph& g)
{
    static dn::Document model;
    EvalContext ctx;
    ctx.model = &model;
    Evaluator ev(g);
    ev.runAll(ctx);
}

Data pts(std::initializer_list<ON_3dPoint> ps)
{
    Data d;
    for (const auto& p : ps) d.push_back(Value::point(p));
    return d;
}

std::shared_ptr<ON_Mesh> quadMesh(double z)
{
    auto m = std::make_shared<ON_Mesh>(1, 4, false, false);
    m->SetVertex(0, ON_3dPoint(0, 0, z));
    m->SetVertex(1, ON_3dPoint(10, 0, z));
    m->SetVertex(2, ON_3dPoint(10, 10, z));
    m->SetVertex(3, ON_3dPoint(0, 10, z));
    m->SetQuad(0, 0, 1, 2, 3);
    return m;
}

std::shared_ptr<ON_Brep> plate(double z)
{
    auto b = std::make_shared<ON_Brep>();
    ON_3dPoint c[4] = {P(0, 0, z), P(10, 0, z), P(10, 10, z), P(0, 10, z)};
    ON_NurbsSurface s(3, false, 2, 2, 2, 2);
    s.MakeClampedUniformKnotVector(0, 1.0);
    s.MakeClampedUniformKnotVector(1, 1.0);
    s.SetCV(0, 0, c[0]);
    s.SetCV(1, 0, c[1]);
    s.SetCV(0, 1, c[3]);
    s.SetCV(1, 1, c[2]);
    ON_Surface* dup = s.DuplicateSurface();
    b->Create(dup);
    return b;
}

// Looking down at the XY plane: world (x, y) is at pixel (200 + 10x, 200 - 10y).
pk::ScreenPick topAt(double px, double py)
{
    pk::ScreenPick s;
    s.project = [](const ON_3dPoint& p) { return ON_2dPoint(200 + 10 * p.x, 200 - 10 * p.y); };
    const double x = (px - 200) / 10, y = (200 - py) / 10;
    s.ray = ON_Line(ON_3dPoint(x, y, 100), ON_3dPoint(x, y, -100));
    s.cursor = ON_2dPoint(px, py);
    s.tolerance = 6;
    return s;
}

}  // namespace

TEST(npick_kinds_registered)
{
    CHECK(findKind(pk::kPickKind) && findKind(pk::kRegionKind));
    CHECK(!kindDescription(pk::kPickKind).empty() && !kindDescription(pk::kRegionKind).empty());
    const NodeKind* k = findKind(pk::kPickKind);
    CHECK(k && k->wholeTree && k->outputs.size() == 3 && k->outputs[0].name == "Points" && k->outputs[1].name == "Rest" && k->outputs[2].name == "Indices");
}

TEST(npick_by_index_survives_recompute)
{
    Graph g;
    const NodeId src = g.add("geometry"), pick = g.add(pk::kPickKind);
    g.setValue(src, "Geometry", pts({P(0, 0, 0), P(1, 0, 0), P(2, 0, 3), P(3, 0, 0)}));
    CHECK(g.connect(src, "Geometry", pick, pk::kInput));
    run(g);
    // Nothing picked: no points, every point in Rest.
    CHECK(g.state(pick)->outputs[0].empty() && g.state(pick)->outputs[1].size() == 4);
    // Picks 2 and 0 (by index, as MCP gives them).
    int bad = 0;
    const auto picks = pk::picksFromIndices(g.inputTree(pick, pk::kInput), {2, 0, 9}, &bad);
    CHECK(picks.size() == 2 && bad == 1);
    g.setProp(pick, pk::kPicksProp, pk::writePicks(picks));
    run(g);
    const NodeState* s = g.state(pick);
    CHECK(s->error.empty() && s->warnings.empty());
    CHECK(s->outputs[0].size() == 2 && nearPt(pointAt(s->outputs[0], 0), P(2, 0, 3)) && nearPt(pointAt(s->outputs[0], 1), P(0, 0, 0)));
    CHECK(s->outputs[1].size() == 2 && nearPt(pointAt(s->outputs[1], 0), P(1, 0, 0)));
    CHECK(s->outputs[2].size() == 2 && *s->outputs[2][0].asInteger() == 2 && *s->outputs[2][1].asInteger() == 0);
    // The input moves: the picks follow by index.
    g.setValue(src, "Geometry", pts({P(0, 0, 5), P(1, 0, 5), P(2, 0, 8), P(3, 0, 5)}));
    run(g);
    s = g.state(pick);
    CHECK(s->warnings.empty() && nearPt(pointAt(s->outputs[0], 0), P(2, 0, 8)) && nearPt(pointAt(s->outputs[0], 1), P(0, 0, 5)));
}

TEST(npick_missing_index_takes_nearest_and_warns)
{
    Graph g;
    const NodeId src = g.add("geometry"), pick = g.add(pk::kPickKind);
    g.setValue(src, "Geometry", pts({P(0, 0, 0), P(1, 0, 0), P(2, 0, 0), P(3, 0, 0)}));
    g.connect(src, "Geometry", pick, pk::kInput);
    run(g);
    g.setProp(pick, pk::kPicksProp, pk::writePicks(pk::picksFromIndices(g.inputTree(pick, pk::kInput), {3})));
    run(g);
    CHECK(nearPt(pointAt(g.state(pick)->outputs[0], 0), P(3, 0, 0)));
    // Only two points now: the pick of the fourth takes the one nearest where it was.
    g.setValue(src, "Geometry", pts({P(0, 0, 0), P(2.5, 0, 0)}));
    run(g);
    const NodeState* s = g.state(pick);
    CHECK(s->error.empty() && s->warnings.size() == 1);
    CHECK(s->outputs[0].size() == 1 && nearPt(pointAt(s->outputs[0], 0), P(2.5, 0, 0)) && *s->outputs[2][0].asInteger() == 1);
}

TEST(npick_on_curve_brep_mesh_subd_follow_moved_input)
{
    // A curve: picked on screen between its ends (the Top view), then moved up.
    {
        Graph g;
        const NodeId src = g.add("geometry"), pick = g.add(pk::kPickKind);
        g.setValue(src, "Geometry", {Value::geometry(std::make_shared<ON_LineCurve>(ON_3dPoint(0, 0, 0), ON_3dPoint(10, 0, 0)))});
        g.connect(src, "Geometry", pick, pk::kInput);
        run(g);
        const Tree in = g.inputTree(pick, pk::kInput);
        // Near an end on screen: the end (a vertex).
        auto end = pk::pickAt(in, topAt(201, 201));
        CHECK(end && end->on == pk::On::Vertex && end->index == 0);
        // At x = 4 (3 px off the line): on the curve at t = 0.4.
        auto on = pk::pickAt(in, topAt(240, 203));
        CHECK(on && on->on == pk::On::Curve && std::abs(on->a - 0.4) < 1e-3 && nearPt(on->last, P(4, 0, 0), 1e-2));
        std::vector<pk::Pick> picks;
        CHECK(pk::addPick(picks, *on) && !pk::addPick(picks, *on));
        g.setProp(pick, pk::kPicksProp, pk::writePicks(picks));
        g.setValue(src, "Geometry", {Value::geometry(std::make_shared<ON_LineCurve>(ON_3dPoint(0, 0, 2), ON_3dPoint(20, 0, 2)))});
        run(g);
        CHECK(g.state(pick)->warnings.empty() && nearPt(pointAt(g.state(pick)->outputs[0], 0), P(8, 0, 2), 1e-2));
        CHECK(*g.state(pick)->outputs[2][0].asInteger() == -1);
    }
    // A plate (a one-face polysurface): the ray hits it; u, v follow it when it moves.
    {
        Graph g;
        const NodeId src = g.add("geometry"), pick = g.add(pk::kPickKind);
        g.setValue(src, "Geometry", {Value::geometry(plate(0))});
        g.connect(src, "Geometry", pick, pk::kInput);
        run(g);
        auto on = pk::pickAt(g.inputTree(pick, pk::kInput), topAt(230, 140));  // (3, 6)
        CHECK(on && on->on == pk::On::Face && on->index == 0 && nearPt(on->last, P(3, 6, 0), 1e-3));
        g.setProp(pick, pk::kPicksProp, pk::writePicks({*on}));
        g.setValue(src, "Geometry", {Value::geometry(plate(5))});
        run(g);
        CHECK(g.state(pick)->warnings.empty() && nearPt(pointAt(g.state(pick)->outputs[0], 0), P(3, 6, 5), 1e-3));
        // A vertex of it by a box round its corner (10, 10).
        const auto boxed = pk::picksInRect(g.inputTree(pick, pk::kInput), topAt(0, 0).project, ON_2dPoint(290, 90), ON_2dPoint(310, 110));
        CHECK(boxed.size() == 1 && boxed[0].on == pk::On::Vertex && nearPt(boxed[0].last, P(10, 10, 5)));
    }
    // A mesh: a point on its face by its corners' weights.
    {
        Graph g;
        const NodeId src = g.add("geometry"), pick = g.add(pk::kPickKind);
        g.setValue(src, "Geometry", {Value::geometry(quadMesh(0))});
        g.connect(src, "Geometry", pick, pk::kInput);
        run(g);
        auto on = pk::pickAt(g.inputTree(pick, pk::kInput), topAt(270, 180));  // (7, 2)
        CHECK(on && on->on == pk::On::MeshFace && on->index == 0 && nearPt(on->last, P(7, 2, 0), 1e-6));
        g.setProp(pick, pk::kPicksProp, pk::writePicks({*on}));
        g.setValue(src, "Geometry", {Value::geometry(quadMesh(-3))});
        run(g);
        CHECK(g.state(pick)->warnings.empty() && nearPt(pointAt(g.state(pick)->outputs[0], 0), P(7, 2, -3), 1e-6));
    }
    // A SubD: its vertices are candidates; a point on its drawn mesh follows it up.
    {
        ON_3dPoint corners[8] = {P(0, 0, 0), P(10, 0, 0), P(10, 10, 0), P(0, 10, 0), P(0, 0, 4), P(10, 0, 4), P(10, 10, 4), P(0, 10, 4)};
        auto box = [&](double dz) {
            ON_3dPoint c[8];
            for (int i = 0; i < 8; ++i) c[i] = corners[i] + ON_3dVector(0, 0, dz);
            return std::shared_ptr<ON_SubD>(ON_SubD::CreateSubDBox(c, ON_SubDEdgeTag::Smooth, 2, 2, 1, nullptr));
        };
        auto s0 = box(0);
        CHECK(s0 != nullptr);
        if (s0) {
            CHECK(pk::vertexPoints(*s0).size() > 8);
            Graph g;
            const NodeId src = g.add("geometry"), pick = g.add(pk::kPickKind);
            g.setValue(src, "Geometry", {Value::geometry(s0)});
            g.connect(src, "Geometry", pick, pk::kInput);
            run(g);
            auto on = pk::pickAt(g.inputTree(pick, pk::kInput), topAt(243, 163));  // (4.3, 3.7) from above: the top
            CHECK(on && on->on == pk::On::MeshFace && on->last.z > 2);
            if (on) {
                const ON_3dPoint was = on->last;
                g.setProp(pick, pk::kPicksProp, pk::writePicks({*on}));
                g.setValue(src, "Geometry", {Value::geometry(box(7))});
                run(g);
                CHECK(g.state(pick)->warnings.empty() && nearPt(pointAt(g.state(pick)->outputs[0], 0), was + ON_3dVector(0, 0, 7), 1e-6));
            }
        }
    }
}

TEST(npick_on_geometry_gone_takes_nearest_point_on_geometry)
{
    Graph g;
    const NodeId src = g.add("geometry"), pick = g.add(pk::kPickKind);
    g.setValue(src, "Geometry", {Value::geometry(quadMesh(0))});
    g.connect(src, "Geometry", pick, pk::kInput);
    run(g);
    auto on = pk::pickOnNearest(g.inputTree(pick, pk::kInput), P(4, 4, 3));
    CHECK(on && on->on == pk::On::MeshFace && nearPt(on->last, P(4, 4, 0), 1e-9));
    g.setProp(pick, pk::kPicksProp, pk::writePicks({*on}));
    // The mesh replaced by a line: the face is gone; the nearest point of the line to where the pick was.
    g.setValue(src, "Geometry", {Value::geometry(std::make_shared<ON_LineCurve>(ON_3dPoint(0, 0, 0), ON_3dPoint(10, 0, 0)))});
    run(g);
    CHECK(g.state(pick)->warnings.size() == 1 && nearPt(pointAt(g.state(pick)->outputs[0], 0), P(4, 0, 0), 1e-6));
}

TEST(npick_saved_and_read_back)
{
    Graph g;
    const NodeId src = g.add("geometry"), pick = g.add(pk::kPickKind);
    g.setValue(src, "Geometry", pts({P(0, 0, 0), P(1, 1, 1)}));
    g.connect(src, "Geometry", pick, pk::kInput);
    run(g);
    std::vector<pk::Pick> picks = pk::picksFromIndices(g.inputTree(pick, pk::kInput), {1});
    pk::Pick onCurve;
    onCurve.on = pk::On::Curve;
    onCurve.path = {0, 2};
    onCurve.item = 3;
    onCurve.a = 0.25;
    onCurve.last = ON_3dPoint(1, 2, 3);
    picks.push_back(onCurve);
    pk::Pick onMesh;
    onMesh.on = pk::On::MeshFace;
    onMesh.index = 7;
    onMesh.sub = 1;
    onMesh.a = 0.2, onMesh.b = 0.3, onMesh.c = 0.5;
    picks.push_back(onMesh);
    g.setProp(pick, pk::kPicksProp, pk::writePicks(picks));
    Graph back;
    CHECK(readGraph(writeGraph(g), back));
    const auto again = pk::readPicks(back.node(pick)->prop(pk::kPicksProp));
    CHECK(again.size() == 3);
    if (again.size() == 3) {
        CHECK(again[0].on == pk::On::Point && again[0].item == 1 && nearPt(again[0].last, P(1, 1, 1)));
        CHECK(again[1].on == pk::On::Curve && again[1].path == (Path{0, 2}) && again[1].item == 3 && again[1].a == 0.25 && nearPt(again[1].last, P(1, 2, 3)));
        CHECK(again[2].on == pk::On::MeshFace && again[2].index == 7 && again[2].sub == 1 && again[2].c == 0.5 && !again[2].last.IsValid());
        CHECK(pk::samePlace(again[1], onCurve) && !pk::samePlace(again[1], again[2]));
    }
    run(back);
    CHECK(back.state(pick)->outputs[0].size() >= 1 && nearPt(pointAt(back.state(pick)->outputs[0], 0), P(1, 1, 1)));
}

TEST(npick_region_modes)
{
    const std::vector<ON_3dPoint> p = {P(0, 0, 0), P(1, 0, 0.0005), P(2, 0, 1), P(3, 0, -2), P(4, 4, 5)};
    std::vector<int> out;
    std::string why;
    pk::Region r;
    r.mode = "BelowZ";
    r.z = 0;
    r.tolerance = 0.001;
    CHECK(pk::regionIndices(p, r, out, why) && out == (std::vector<int>{0, 1, 3}));
    r.mode = "InBox";
    CHECK(!pk::regionIndices(p, r, out, why) && !why.empty());
    r.box = ON_BoundingBox(ON_3dPoint(1, -1, -1), ON_3dPoint(5, 5, 6));
    CHECK(pk::regionIndices(p, r, out, why) && out == (std::vector<int>{1, 2, 4}));
    r.mode = "NearGeometry";
    CHECK(!pk::regionIndices(p, r, out, why));
    ON_LineCurve line(ON_3dPoint(0, 4, 5), ON_3dPoint(10, 4, 5));
    r.near = {&line};
    r.distance = 0.5;
    CHECK(pk::regionIndices(p, r, out, why) && out == (std::vector<int>{4}));
    r.near.clear();
    r.plane = ON_Plane(ON_3dPoint(0, 0, 1), ON_3dVector::ZAxis);
    r.distance = 0;
    CHECK(pk::regionIndices(p, r, out, why) && out == (std::vector<int>{2}));
    r.mode = "LowestN";
    r.count = 2;
    CHECK(pk::regionIndices(p, r, out, why) && out == (std::vector<int>{3, 0}));
    r.mode = "HighestN";
    r.count = 10;
    CHECK(pk::regionIndices(p, r, out, why) && out.size() == 5 && out[0] == 4);
    r.mode = "Sideways";
    CHECK(!pk::regionIndices(p, r, out, why));

    // Lines meeting at their ends give each end once.
    Data lines = {Value::geometry(std::make_shared<ON_LineCurve>(ON_3dPoint(0, 0, 0), ON_3dPoint(1, 0, 1))),
                  Value::geometry(std::make_shared<ON_LineCurve>(ON_3dPoint(1, 0, 1), ON_3dPoint(2, 0, 0))),
                  Value::geometry(std::make_shared<ON_LineCurve>(ON_3dPoint(2, 0, 0), ON_3dPoint(0, 0, 0)))};
    CHECK(pk::regionPoints(lines, 1e-6).size() == 3);

    // The node: BelowZ on the lines; the Mode error said on the node.
    Graph g;
    const NodeId src = g.add("geometry"), reg = g.add(pk::kRegionKind);
    g.setValue(src, "Geometry", lines);
    g.connect(src, "Geometry", reg, "Points");
    run(g);
    CHECK(g.state(reg)->error.empty() && g.state(reg)->outputs[0].size() == 2 && g.state(reg)->outputs[1].size() == 1);
    g.setValue(reg, "Mode", {Value::text("InBox")});
    g.setValue(reg, "Corner A", {Value::point(P(0.5, -1, -1))});
    g.setValue(reg, "Corner B", {Value::point(P(3, 1, 0.5))});
    run(g);
    CHECK(g.state(reg)->error.empty() && g.state(reg)->outputs[0].size() == 1 && nearPt(pointAt(g.state(reg)->outputs[0], 0), P(2, 0, 0)));
    g.setValue(reg, "Mode", {Value::text("Sideways")});
    run(g);
    CHECK(!g.state(reg)->error.empty());
}

// The example (docs/commands/node_point_pick.md): a grid of points, some low; Points by Region BelowZ into Anchor; the
// anchors hold those points and a Load pulls the others down.
TEST(npick_example_grid_low_points_to_anchor)
{
    Graph g;
    const NodeId src = g.add("geometry"), reg = g.add(pk::kRegionKind), anchor = g.add("phys.anchor"), load = g.add("phys.load"),
                 solver = g.add("phys.solver");
    CHECK(src && reg && anchor && load && solver);
    Data grid;
    for (int i = 0; i < 4; ++i)
        for (int j = 0; j < 4; ++j) grid.push_back(Value::point(ON_3dPoint(i, j, (i == 0 || i == 3) ? 0.0 : 2.0)));
    g.setValue(src, "Geometry", grid);
    g.connect(src, "Geometry", reg, "Points");
    g.setValue(reg, "Z", {Value::number(0.5)});
    g.connect(reg, "Points", anchor, "Point");
    g.connect(src, "Geometry", load, "Points");
    g.connect(anchor, "Goal", solver, "Goals");
    g.connect(load, "Goal", solver, "Goals 2");
    g.setValue(solver, "Iterations", {Value::integer(200)});
    run(g);
    CHECK(g.state(reg)->outputs[0].size() == 8 && g.state(reg)->outputs[1].size() == 8);
    CHECK(g.state(anchor)->error.empty() && g.state(anchor)->outputs[0].size() == 8);
    const NodeState* s = g.state(solver);
    CHECK(s && s->error.empty());
    // The anchored points stay at z = 0; the others fall below their start.
    int held = 0, fell = 0;
    for (const Value& v : s->outputs[4])
        if (const ON_3dPoint* p = v.asPoint()) {
            if ((std::abs(p->x) < 1e-6 || std::abs(p->x - 3) < 1e-6) && std::abs(p->z) < 1e-3) ++held;
            if (p->z < 2 - 1e-3 && std::abs(p->x - 1.5) < 0.6) ++fell;
        }
    CHECK(held == 8 && fell >= 1);
}
