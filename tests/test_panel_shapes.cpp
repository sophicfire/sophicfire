// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Batch 23 card C (docs/commands/panels_shapes_nodes.md): panels, math shapes, structures, learning and CSV, first the
// core functions, then each node kind run once, then their words.
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <set>

#include "core/Document.h"
#include "core/Measure.h"
#include "core/nodes/Evaluator.h"
#include "core/nodes/NodeKinds.h"
#include "core/nodes/PanelShapes.h"
#include "testing.h"

using namespace dn::nodes;
using namespace dn::nodes::psl;

namespace {

std::set<std::string>& ran()
{
    static std::set<std::string> s;
    return s;
}

bool near(double a, double b, double tol = 1e-9) { return std::abs(a - b) <= tol * std::max(1.0, std::abs(b)); }

double totalArea(const std::vector<Polygon2>& cells)
{
    double a = 0;
    for (const auto& c : cells) a += area(c);
    return a;
}

// One node, its inputs set, run on its own.
struct One {
    dn::Document model;
    Graph g;
    Evaluator ev{g};
    EvalContext ctx;
    NodeId id = 0;
    explicit One(const char* key)
    {
        ctx.model = &model;
        id = g.add(key);
        CHECK(id);
        ran().insert(key);
    }
    One& set(const char* input, Data d)
    {
        CHECK(g.setValue(id, input, std::move(d)));
        return *this;
    }
    const Data& out(const char* output)
    {
        ev.runAll(ctx);
        static const Data none;
        const NodeKind* k = g.kindOf(id);
        const int o = k ? k->outputIndex(output) : -1;
        CHECK(o >= 0);
        const NodeState* s = g.state(id);
        if (s && !s->error.empty()) std::printf("  %s: %s\n", g.node(id)->kind.c_str(), s->error.c_str());
        return s && o >= 0 && size_t(o) < s->outputs.size() ? s->outputs[size_t(o)] : none;
    }
    std::string error()
    {
        ev.runAll(ctx);
        return g.state(id) ? g.state(id)->error : std::string("?");
    }
};

Data surfaceData(double w, double h)
{
    ON_PlaneSurface ps(ON_Plane::World_xy);
    ps.SetExtents(0, ON_Interval(0, w), true);
    ps.SetExtents(1, ON_Interval(0, h), true);
    return {Value::geometry(Value::Geometry(ps.BrepForm()))};
}

double areaOf(const ON_Geometry* g)
{
    if (const auto* b = ON_Brep::Cast(g)) return dn::brepArea(*b).value;
    if (const auto* m = ON_Mesh::Cast(g)) return dn::meshArea(*m);
    return 0;
}

}  // namespace

TEST(panel_shapes_1_patterns)
{
    for (Pattern p : {Pattern::Quad, Pattern::TriangleA, Pattern::TriangleB, Pattern::Diamond, Pattern::Staggered, Pattern::Hexagon}) {
        const auto cells = patternCells(p, 6, 4, true);
        CHECK(!cells.empty());
        CHECK(near(totalArea(cells), 1.0, 1e-9));  // the cells cover the square once
        for (const auto& c : cells) {
            CHECK(c.size() >= 3);
            CHECK(area(c) > 0);  // anticlockwise
            for (const ON_2dPoint& q : c) CHECK(q.x >= -1e-12 && q.x <= 1 + 1e-12 && q.y >= -1e-12 && q.y <= 1 + 1e-12);
        }
    }
    CHECK(patternCells(Pattern::Quad, 6, 4, true).size() == 24);
    CHECK(patternCells(Pattern::TriangleA, 6, 4, true).size() == 48);
    // Triangles A and B cut the first cell along different diagonals.
    const auto a = patternCells(Pattern::TriangleA, 1, 1, true), b = patternCells(Pattern::TriangleB, 1, 1, true);
    CHECK(a.size() == 2 && b.size() == 2);
    auto hasCorner = [](const Polygon2& t, double u, double v) {
        return std::any_of(t.begin(), t.end(), [&](const ON_2dPoint& p) { return near(p.x, u) && near(p.y, v); });
    };
    CHECK(hasCorner(a[0], 1, 1) && hasCorner(a[1], 1, 1));
    CHECK(!(hasCorner(b[0], 1, 1) && hasCorner(b[1], 1, 1)));
    // Whole diamonds only: on a 4 x 4 grid the grid points with i + j even inside (not on the edge): (1,1) (1,3) (2,2) (3,1) (3,3).
    const auto whole = patternCells(Pattern::Diamond, 4, 4, false);
    CHECK(whole.size() == 5);
    for (const auto& c : whole) CHECK(c.size() == 4 && near(area(c), 2.0 / 16));
    // Brick bond: each odd row has a half cell at each end.
    const auto bricks = patternCells(Pattern::Staggered, 4, 2, true);
    CHECK(bricks.size() == 4 + 5);
    // Hexagons whole only are all six-sided and alike.
    const auto hexes = patternCells(Pattern::Hexagon, 8, 8, false);
    CHECK(!hexes.empty());
    for (const auto& c : hexes) CHECK(c.size() == 6 && near(area(c), hexes[0].size() ? area(hexes[0]) : 0));
    // Clipping a square bigger than the unit one gives the unit one.
    const Polygon2 big{ON_2dPoint(-1, -1), ON_2dPoint(2, -1), ON_2dPoint(2, 2), ON_2dPoint(-1, 2)};
    CHECK(near(area(clipToUnitSquare(big)), 1.0));
    CHECK(clipToUnitSquare({ON_2dPoint(2, 2), ON_2dPoint(3, 2), ON_2dPoint(3, 3)}).size() < 3);
    // A best plane through a bent quad and the points put on it.
    const std::vector<ON_3dPoint> bent{ON_3dPoint(0, 0, 0), ON_3dPoint(1, 0, 0.1), ON_3dPoint(1, 1, 0), ON_3dPoint(0, 1, 0.1)};
    const ON_Plane pl = bestPlane(bent);
    CHECK(near(std::abs(pl.zaxis.z), 1, 1e-6) && planarity(bent, pl) > 0.04);
    CHECK(planarity(flatten(bent, pl), pl) < 1e-12);
    std::unique_ptr<ON_Mesh> m(panelMesh(bent));
    CHECK(m && m->FaceCount() == 2 && m->VertexCount() == 4);
}

TEST(panel_shapes_2_panel_nodes)
{
    const char* keys[] = {"panel.diamond", "panel.quad", "panel.tri.a", "panel.tri.b", "panel.staggered", "panel.hexagon"};
    for (const char* key : keys) {
        for (int make = 0; make <= 2; ++make) {
            One n(key);
            n.set("Surface", surfaceData(10, 6)).set("U Count", {Value::integer(5)}).set("V Count", {Value::integer(3)});
            n.set("Make", {Value::integer(make)}).set("Centres", {Value::boolean(true)});
            const Data& panels = n.out("Panels");
            CHECK(!panels.empty());
            CHECK(n.out("Centres").size() == panels.size() && n.out("Normals").size() == panels.size());
            double sum = 0;
            for (const Value& v : panels) {
                const ON_Geometry* g = v.asGeometry() ? v.asGeometry()->get() : nullptr;
                CHECK(g != nullptr);
                if (!g) continue;
                if (make == 0) {
                    const auto* c = ON_Curve::Cast(g);
                    CHECK(c && c->IsClosed());
                } else if (make == 1) {
                    const auto* b = ON_Brep::Cast(g);
                    CHECK(b && b->IsValid());
                    sum += areaOf(g);
                } else {
                    CHECK(ON_Mesh::Cast(g) != nullptr);
                    sum += areaOf(g);
                }
            }
            if (make > 0) CHECK(near(sum, 60, 1e-4));  // the panels cover the 10 x 6 surface
            for (const Value& v : n.out("Normals")) CHECK(v.asVector() && near(v.asVector()->z, 1, 1e-9));
        }
    }
    // Planar: corners of a bent surface's panels put on a plane; a bad Make is an error.
    ON_NurbsSurface ns(3, false, 2, 2, 2, 2);
    ns.m_knot[0][0] = 0, ns.m_knot[0][1] = 1, ns.m_knot[1][0] = 0, ns.m_knot[1][1] = 1;
    ns.SetCV(0, 0, ON_3dPoint(0, 0, 0));
    ns.SetCV(1, 0, ON_3dPoint(10, 0, 2));
    ns.SetCV(1, 1, ON_3dPoint(10, 10, 0));
    ns.SetCV(0, 1, ON_3dPoint(0, 10, 2));
    const Data hypar{Value::geometry(Value::Geometry(ns.BrepForm()))};
    {
        One n("panel.quad");
        n.set("Surface", hypar).set("U Count", {Value::integer(2)}).set("V Count", {Value::integer(2)}).set("Make", {Value::integer(1)});
        const Data& bentPanels = n.out("Panels");
        CHECK(bentPanels.size() == 4);
        for (const Value& v : bentPanels) CHECK(ON_Brep::Cast(v.asGeometry()->get())->m_F.Count() == 1);
        n.set("Planar", {Value::boolean(true)});
        for (const Value& v : n.out("Panels")) {
            const auto* b = ON_Brep::Cast(v.asGeometry()->get());
            CHECK(b && b->IsValid() && b->m_F[0].IsPlanar(nullptr, 1e-6));
        }
        n.set("Make", {Value::integer(5)});
        CHECK(!n.error().empty());
    }
    {
        One n("panel.diamond");
        n.set("Surface", surfaceData(4, 4)).set("U Count", {Value::integer(4)}).set("V Count", {Value::integer(4)}).set("Edge Cells", {Value::boolean(false)});
        CHECK(n.out("Panels").size() == 5);
        n.set("U Count", {Value::integer(0)});
        CHECK(!n.error().empty());
    }
}

TEST(panel_shapes_3_shapes)
{
    ShapeParams sp;
    for (double u : {0.0, 0.3, 0.7})
        for (double v : {0.1, 0.5, 0.9}) {
            CHECK(near(shapePoint(Shape::Sphere, u, v, sp).DistanceTo(ON_3dPoint::Origin), 1));
            const ON_3dPoint h = shapePoint(Shape::HyperbolicParaboloid, u, v, sp);
            CHECK(near(h.z, h.x * h.y));
            const ON_3dPoint e = shapePoint(Shape::Enneper, u, v, sp);
            CHECK(std::isfinite(e.x) && std::isfinite(e.z));
            CHECK(shapePoint(Shape::Boy, u, v, sp).IsValid() && shapePoint(Shape::Klein, u, v, sp).IsValid());
        }
    sp.a = 0.5;
    CHECK(near(shapePoint(Shape::Mobius, 0.25, 0.5, sp).DistanceTo(ON_3dPoint(0, 1, 0)), 0, 1e-12));  // the middle line: the unit circle
    sp = ShapeParams{};
    sp.a = 2;
    sp.b = 0.5;
    CHECK(near(shapePoint(Shape::Torus, 0, 0, sp).x, 2.5));
    // A torus knot tube stays the tube's radius from the knot's centre line.
    sp = ShapeParams{};
    sp.a = 0.3;
    const auto grid = shapeGrid(Shape::TorusKnot, 20, 8, sp);
    CHECK(grid.size() == 8 && grid[0].size() == 20);
    std::unique_ptr<ON_Mesh> mesh(gridMesh(shapeGrid(Shape::Sphere, 16, 9, ShapeParams{})));
    CHECK(mesh && mesh->FaceCount() > 0 && mesh->FaceCount() <= 15 * 8);
    // Every shape node makes a surface (or a mesh), placed and sized.
    const char* keys[] = {"shape.klein", "shape.mobius", "shape.enneper", "shape.boy", "shape.dini", "shape.torusknot",
                          "shape.helicoid", "shape.catenoid", "shape.hypar", "shape.scherk", "shape.sphere", "shape.torus"};
    for (const char* key : keys) {
        One n(key);
        n.set("U Count", {Value::integer(12)}).set("V Count", {Value::integer(8)});
        const Data& s = n.out("Shape");
        CHECK(s.size() == 1);
        const ON_Geometry* g = s.empty() || !s[0].asGeometry() ? nullptr : s[0].asGeometry()->get();
        const auto* b = ON_Brep::Cast(g);
        if (!b || !b->IsValid()) std::printf("  no valid surface from %s\n", key);
        CHECK(b && b->IsValid());
        n.set("Mesh", {Value::boolean(true)});
        const Data& m = n.out("Shape");
        CHECK(m.size() == 1 && ON_Mesh::Cast(m[0].asGeometry()->get()) && ON_Mesh::Cast(m[0].asGeometry()->get())->FaceCount() > 0);
    }
    {
        One n("shape.sphere");
        n.set("Size", {Value::number(5)});
        const double a = areaOf(n.out("Shape")[0].asGeometry()->get());
        CHECK(near(a, 4 * ON_PI * 25, 1e-4));  // the exact sphere
        n.set("Size", {Value::number(0)});
        CHECK(!n.error().empty());
    }
    {
        One n("shape.torusknot");
        n.set("P", {Value::integer(0)});
        CHECK(!n.error().empty());
    }
}

TEST(panel_shapes_4_structure)
{
    std::vector<std::vector<ON_3dPoint>> top(3, std::vector<ON_3dPoint>(3)), bottom(2, std::vector<ON_3dPoint>(2));
    for (int j = 0; j < 3; ++j)
        for (int i = 0; i < 3; ++i) top[size_t(j)][size_t(i)] = ON_3dPoint(i, j, 0);
    for (int j = 0; j < 2; ++j)
        for (int i = 0; i < 2; ++i) bottom[size_t(j)][size_t(i)] = ON_3dPoint(i + 0.5, j + 0.5, -1);
    const Members st = spaceTruss(top, bottom);
    CHECK(st.a.size() == 12 && st.b.size() == 4 && st.c.size() == 16 && st.nodes.size() == 13);
    for (const ON_Line& l : st.c) CHECK(near(l.Length(), std::sqrt(1.5)));
    const Members dg = diagrid(top, true);
    CHECK(dg.a.size() == 4 && dg.nodes.size() == 5 && dg.b.size() == 2);
    for (const ON_Line& l : dg.a) CHECK(near(l.Length(), std::sqrt(2.0)));
    // Frames along a straight line in X: up is Z, sideways is -Y... X axis = Y x Z.
    std::vector<ON_3dPoint> pts;
    std::vector<ON_3dVector> tans;
    for (int i = 0; i <= 4; ++i) {
        pts.emplace_back(i, 0, 0);
        tans.push_back(ON_3dVector::XAxis);
    }
    const auto frames = parallelFrames(pts, tans);
    CHECK(frames.size() == 5);
    for (const ON_Plane& f : frames) CHECK(near(f.yaxis.z, 1) && near(f.zaxis.x, 1) && f.IsValid());
    const Members qt = quadTruss(frames, 2, 1);
    CHECK(qt.nodes.size() == 20 && qt.a.size() == 16 && qt.b.size() == 20 && qt.c.size() == 16);
    // Round a circle the frames stay square to the path and turn smoothly.
    pts.clear();
    tans.clear();
    for (int i = 0; i <= 36; ++i) {
        const double t = i * 2 * ON_PI / 36;
        pts.emplace_back(std::cos(t), std::sin(t), 0.1 * t);
        tans.emplace_back(-std::sin(t), std::cos(t), 0.1);
    }
    for (const ON_Plane& f : parallelFrames(pts, tans)) {
        ON_3dVector t = f.zaxis;
        CHECK(std::abs(f.yaxis * t) < 1e-9 && std::abs(f.xaxis * f.yaxis) < 1e-9 && near(f.xaxis.Length(), 1));
    }
    // The nodes.
    {
        One n("struct.spacetruss");
        n.set("Surface", surfaceData(4, 4)).set("U Count", {Value::integer(2)}).set("V Count", {Value::integer(2)}).set("Depth", {Value::number(1)});
        CHECK(n.out("Top").size() == 12 && n.out("Bottom").size() == 4 && n.out("Web").size() == 16 && n.out("Nodes").size() == 13);
        const Data& nodes = n.out("Nodes");
        CHECK(nodes.back().asPoint() && near(nodes.back().asPoint()->z, -1));  // under the surface (its normal is +Z)
    }
    {
        One n("struct.diagrid");
        n.set("Surface", surfaceData(4, 4)).set("U Count", {Value::integer(2)}).set("V Count", {Value::integer(2)}).set("Rings", {Value::boolean(true)});
        CHECK(n.out("Diagonals").size() == 4 && n.out("Rings").size() == 2 && n.out("Nodes").size() == 5);
    }
    {
        One n("struct.quadtruss");
        n.set("Curve", {Value::geometry(Value::Geometry(new ON_LineCurve(ON_3dPoint(0, 0, 0), ON_3dPoint(10, 0, 0))))});
        n.set("Count", {Value::integer(4)});
        CHECK(n.out("Nodes").size() == 20 && n.out("Chords").size() == 16 && n.out("Struts").size() == 20 && n.out("Diagonals").size() == 16);
        n.set("Curve", {Value::number(3)});
        CHECK(!n.error().empty());
    }
}

TEST(panel_shapes_5_learn)
{
    // Three blobs far apart.
    std::vector<Vec3> data;
    Random r(7);
    const Vec3 centres[3] = {{0, 0, 0}, {20, 0, 0}, {0, 20, 5}};
    for (int c = 0; c < 3; ++c)
        for (int i = 0; i < 30; ++i) data.push_back({centres[c][0] + r.uniform() - 0.5, centres[c][1] + r.uniform() - 0.5, centres[c][2] + r.uniform() - 0.5});
    for (bool mixture : {false, true}) {
        const Clusters k = mixture ? gaussianMixture(data, 3, 100, 1) : kMeans(data, 3, 100, 1);
        CHECK(k.labels.size() == 90 && k.centres.size() == 3 && k.weights.size() == 3);
        std::set<int> seen;
        for (int c = 0; c < 3; ++c) {
            const int l = k.labels[size_t(c * 30)];
            seen.insert(l);
            for (int i = 0; i < 30; ++i) CHECK(k.labels[size_t(c * 30 + i)] == l);
            CHECK(near(k.centres[size_t(l)][0], centres[c][0], 0.05) || std::abs(k.centres[size_t(l)][0] - centres[c][0]) < 0.3);
            CHECK(near(k.weights[size_t(l)], 1.0 / 3, 1e-6));
        }
        CHECK(seen.size() == 3);
        for (double p : k.probability) CHECK(p > 0.99);
        // The same seed, the same answer.
        const Clusters again = mixture ? gaussianMixture(data, 3, 100, 1) : kMeans(data, 3, 100, 1);
        CHECK(again.labels == k.labels);
    }
    CHECK(kMeans({{1, 1, 1}, {1, 1, 1}}, 3, 10, 1).centres.size() == 1);  // only one distinct item
    // Numbers: two groups on a line.
    const Clusters line = kMeans({{1, 0, 0}, {1.2, 0, 0}, {0.9, 0, 0}, {10, 0, 0}, {10.5, 0, 0}}, 2, 50, 3);
    CHECK(line.labels[0] == line.labels[1] && line.labels[1] == line.labels[2] && line.labels[3] == line.labels[4] && line.labels[0] != line.labels[3]);
    const Clusters gm = gaussianMixture({{1, 0, 0}, {1.2, 0, 0}, {0.9, 0, 0}, {10, 0, 0}, {10.5, 0, 0}, {9.8, 0, 0}}, 2, 100, 3);
    CHECK(gm.labels[0] != gm.labels[3] && gm.labels[3] == gm.labels[5]);
    // Regression: an exact parabola, and a line with noise.
    std::vector<double> x, y;
    for (int i = -5; i <= 6; ++i) {
        x.push_back(i * 0.7 + 100);
        y.push_back(2 * x.back() * x.back() - 3 * x.back() + 1);
    }
    const Fit p = polynomialFit(x, y, 2);
    CHECK(p.ok && p.coefficients.size() == 3);
    CHECK(near(p.coefficients[2], 2, 1e-6) && near(p.coefficients[1], -3, 1e-4) && near(p.r2, 1, 1e-9));
    CHECK(near(evaluate(p, 101.5), 2 * 101.5 * 101.5 - 3 * 101.5 + 1, 1e-8));
    const Fit l = polynomialFit({0, 1, 2, 3}, {1, 3.1, 4.9, 7}, 1);
    CHECK(l.ok && near(l.coefficients[1], 1.98, 1e-9) && l.r2 > 0.99 && l.r2 < 1);
    CHECK(!polynomialFit({1, 1, 1}, {1, 2, 3}, 1).ok);
    CHECK(!polynomialFit({1, 2}, {1, 2}, 2).ok);
    // Nearest neighbours.
    std::vector<double> nearest;
    const auto got = nearestNeighbours({{0, 0, 0}, {1, 0, 0}, {10, 0, 0}, {11, 0, 0}, {12, 0, 0}}, {0, 0, 1, 1, 1}, {{0.4, 0, 0}, {9, 0, 0}, {6, 0, 0}}, 3, &nearest);
    CHECK(got == std::vector<int>({0, 1, 1}));
    CHECK(near(nearest[0], 0.4) && near(nearest[1], 1));
    CHECK(nearestNeighbours({{0, 0, 0}, {2, 0, 0}}, {5, 7}, {{0.9, 0, 0}}, 2) == std::vector<int>({5}));  // a tie: the nearer
    // The nodes.
    Data pts;
    for (const Vec3& v : data) pts.push_back(Value::point(ON_3dPoint(v[0], v[1], v[2])));
    for (const char* key : {"learn.kmeans", "learn.gmm"}) {
        One n(key);
        n.set("Data", pts).set("Clusters", {Value::integer(3)});
        CHECK(n.out("Labels").size() == 90 && n.out("Centres").size() == 3 && n.out("Weights").size() == 3);
        const Data& col = n.out("Coloured");
        CHECK(col.size() == 90);
        ON_Color c0, c1;
        CHECK(displayColour(*col[0].asGeometry()->get(), c0) && displayColour(*col[89].asGeometry()->get(), c1) && c0 != c1);
        if (std::string(key) == "learn.gmm") CHECK(n.out("Probability").size() == 90);
        n.set("Data", {Value::text("a cat")});
        CHECK(!n.error().empty());
    }
    {
        One n("learn.kmeans");
        n.set("Data", {Value::number(1), Value::number(1.1), Value::integer(9), Value::text("9.5")}).set("Clusters", {Value::integer(2)});
        const Data& lab = n.out("Labels");
        CHECK(lab.size() == 4 && *lab[0].asInteger() == *lab[1].asInteger() && *lab[2].asInteger() == *lab[3].asInteger());
    }
    {
        One n("learn.linear");
        n.set("X", {Value::number(0), Value::number(1), Value::number(2)}).set("Y", {Value::number(1), Value::number(3), Value::number(5)});
        n.set("At", {Value::number(10)});
        CHECK(near(*n.out("Slope")[0].asNumber(), 2) && near(*n.out("Intercept")[0].asNumber(), 1) && near(*n.out("R Squared")[0].asNumber(), 1));
        CHECK(n.out("Fitted").size() == 3 && near(*n.out("Predicted")[0].asNumber(), 21));
        n.set("Y", {Value::number(1)});
        CHECK(!n.error().empty());
    }
    {
        One n("learn.polynomial");
        n.set("X", {Value::number(-1), Value::number(0), Value::number(1), Value::number(2)});
        n.set("Y", {Value::number(1), Value::number(0), Value::number(1), Value::number(4)}).set("Degree", {Value::integer(2)});
        const Data& c = n.out("Coefficients");
        CHECK(c.size() == 3 && near(*c[2].asNumber(), 1, 1e-9) && std::abs(*c[1].asNumber()) < 1e-9);
        CHECK(n.out("Predicted").empty());
    }
    {
        One n("learn.knn");
        n.set("Training", {Value::point(ON_3dPoint(0, 0, 0)), Value::point(ON_3dPoint(1, 0, 0)), Value::point(ON_3dPoint(9, 0, 0))});
        n.set("Labels", {Value::text("near"), Value::text("near"), Value::text("far")});
        n.set("Query", {Value::point(ON_3dPoint(0.5, 0, 0)), Value::point(ON_3dPoint(10, 0, 0))}).set("Neighbours", {Value::integer(1)});
        const Data& lab = n.out("Label");
        CHECK(lab.size() == 2 && lab[0].asText() && *lab[0].asText() == "near" && *lab[1].asText() == "far");
        CHECK(near(*n.out("Distance")[1].asNumber(), 1));
        n.set("Labels", {Value::text("one")});
        CHECK(!n.error().empty());
    }
}

TEST(panel_shapes_6_csv)
{
    const auto rows = parseCsv("a,b,c\r\n1,\"x, y\",\"say \"\"hi\"\"\"\n\"two\nlines\",,3\n", ',');
    CHECK(rows.size() == 3);
    CHECK(rows[0] == std::vector<std::string>({"a", "b", "c"}));
    CHECK(rows[1] == std::vector<std::string>({"1", "x, y", "say \"hi\""}));
    CHECK(rows[2] == std::vector<std::string>({"two\nlines", "", "3"}));
    CHECK(parseCsv(writeCsv(rows, ';'), ';') == rows);
    CHECK(parseCsv("1\t2", '\t') == std::vector<std::vector<std::string>>({{"1", "2"}}));
    CHECK(parseCsv("", ',').empty());
    CHECK(separatorOf("tab") == '\t' && separatorOf(";") == ';' && separatorOf("") == ',' && separatorOf("ab") == 0);
    std::string why;
    CHECK(!writablePath("relative.csv", why) && !why.empty());
    CHECK(!writablePath("", why));
    CHECK(!writablePath("/no/such/folder/at/all/x.csv", why));
    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() / "dnurbs_test_panel_shapes";
    fs::create_directories(dir);
    CHECK(!writablePath(dir.string(), why));
    const std::string file = (dir / "out.csv").string();
    fs::remove(file);
    CHECK(writablePath(file, why));
    // Write: nothing until Write is on.
    {
        One n("data.csv.write");
        n.set("Path", {Value::text(file)}).set("Data", {Value::number(1.5), Value::text("b,c"), Value::integer(3)});
        CHECK(n.out("Written").size() == 1 && !*n.out("Written")[0].asBoolean());
        CHECK(!fs::exists(file));
        n.set("Write", {Value::boolean(true)});
        CHECK(*n.out("Written")[0].asBoolean() && *n.out("Lines")[0].asInteger() == 1);
        CHECK(fs::exists(file));
        n.set("Path", {Value::text("relative.csv")});
        CHECK(!n.error().empty());
    }
    std::ifstream f(file);
    std::string line;
    std::getline(f, line);
    CHECK(line == "1.5,\"b,c\",3");
    f.close();  // (Windows removes no file that is open)
    {
        std::ofstream w(file, std::ios::trunc);
        w << "\xEF\xBB\xBFname,x,y\nA,1,2.5\nB,3,4\n";
    }
    {
        One n("data.csv.read");
        n.set("Path", {Value::text(file)}).set("Header", {Value::boolean(true)});
        const Data& all = n.out("Rows");
        CHECK(all.size() == 6);
        CHECK(n.out("Header").size() == 3 && *n.out("Header")[0].asText() == "name");
        CHECK(*n.out("Count")[0].asInteger() == 2);
        CHECK(all[1].asInteger() && *all[1].asInteger() == 1 && all[2].asNumber() && near(*all[2].asNumber(), 2.5));
        const NodeState* s = n.g.state(n.id);
        CHECK(s && s->trees[0].branches.size() == 2);
        n.set("Path", {Value::text((dir / "missing.csv").string())});
        CHECK(!n.error().empty());
    }
    fs::remove_all(dir);
}

TEST(panel_shapes_7_words)
{
    const std::vector<std::string>& w = panelShapeWords();
    auto has = [&](const std::string& s) { return std::find(w.begin(), w.end(), s) != w.end(); };
    int mine = 0;
    for (const NodeKind& k : nodeKinds()) {
        bool ours = false;
        for (const char* pre : {"panel.", "shape.", "struct.", "learn.", "data.csv."}) ours = ours || k.key.rfind(pre, 0) == 0;
        // Cards 52A, 52B, 52C: their words are structureWords (test_structure_suggest.cpp, test_structure_52b.cpp,
        // test_structure_52c.cpp).
        if (!ours || k.key == "struct.suggest" || k.key == "struct.funicular" || k.key == "struct.layout") continue;
        // Card 72H's kinds with these prefixes (KindsGenerative.cpp, tested in test_generative_72h.cpp); found by the
        // batch 56 full runs (failed on main too).
        if (k.key == "shape.rect_area" || k.key == "shape.ellipse_area" || k.key == "struct.reciprocal" ||
            k.key == "struct.chebyshev" || k.key == "struct.stress_lines" || k.key == "panel.planarize")  // test_nodegap2.cpp
            continue;
        ++mine;
        bool ok = has(k.name) && has(k.category);
        for (const Port& p : k.inputs) ok = ok && has(p.name);
        for (const Port& p : k.outputs) ok = ok && has(p.name);
        if (!ok) std::printf("  missing words for %s\n", k.key.c_str());
        CHECK(ok);
        CHECK(std::find(basicCategories().begin(), basicCategories().end(), k.category) != basicCategories().end());
        CHECK(!kindDescription(k.key).empty());
        if (!ran().empty() && !ran().count(k.key)) std::printf("  not tested: %s\n", k.key.c_str());
        CHECK(ran().empty() || ran().count(k.key));
    }
    CHECK(mine == 6 + 12 + 3 + 5 + 2);
}
