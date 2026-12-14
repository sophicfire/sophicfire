// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card N-C of docs/commands/node_editor_gh.md (补节点): the new nodes and the changed ones. Acceptance rows 6-8 (a doubly
// curved surface cut into 100 flat panels laid out and numbered; lines -> mesh -> subdivide -> frame -> thicken; stellate
// heights per face from an attractor), then each node on its own.
#include <cmath>
#include <cstdio>
#include <fstream>
#include <set>

#include "core/Document.h"
#include "core/FlatLayout.h"
#include "core/MeshNets.h"
#include "core/nodes/Evaluator.h"
#include "core/nodes/KindsCommon.h"
#include "core/nodes/SpecialInputs.h"
#include "testing.h"

using namespace dn::nodes;

namespace {

struct Session {
    dn::Document model;
    Graph g;
    Evaluator ev{g};
    EvalContext ctx;
    Session() { ctx.model = &model; }
    void run() { ev.runAll(ctx); }
    const NodeState* st(NodeId id) { return g.state(id); }
    Data out(NodeId id, size_t o = 0)
    {
        const NodeState* s = g.state(id);
        return s && o < s->outputs.size() ? s->outputs[o] : Data{};
    }
    std::string error(NodeId id)
    {
        const NodeState* s = g.state(id);
        return s ? s->error : std::string("no state");
    }
};

Data nums(std::initializer_list<double> v)
{
    Data d;
    for (double x : v) d.push_back(Value::number(x));
    return d;
}

Data one(Value v) { return Data{std::move(v)}; }

// A List node holding the values given (how a test hands geometry to a graph).
NodeId given(Session& s, Data values)
{
    const NodeId n = s.g.add("list");
    s.g.setValue(n, "A", std::move(values));
    return n;
}

ON_Line L(double a, double b, double c, double d, double e, double f) { return ON_Line(ON_3dPoint(a, b, c), ON_3dPoint(d, e, f)); }

Value geo(ON_Geometry* g) { return Value::geometry(Value::Geometry(g)); }

const ON_Geometry* geomOf(const Value& v)
{
    const auto* g = v.asGeometry();
    return g ? g->get() : nullptr;
}

// A dome: a bicubic surface 100 x 100 with its middle raised (doubly curved).
ON_Brep* dome()
{
    ON_NurbsSurface ns(3, false, 4, 4, 4, 4);
    for (int i = 0; i < 4; ++i)
        for (int j = 0; j < 4; ++j) {
            const double x = i * 100.0 / 3, y = j * 100.0 / 3;
            const double z = (i == 1 || i == 2) && (j == 1 || j == 2) ? 30 : 0;
            ns.SetCV(i, j, ON_3dPoint(x, y, z));
        }
    for (int d = 0; d < 2; ++d)
        for (int k = 0; k < 6; ++k) ns.SetKnot(d, k, k < 3 ? 0 : 1);
    return ns.BrepForm();
}

Value line(double x0, double y0, double x1, double y1, double z0 = 0, double z1 = 0)
{
    return geo(new ON_LineCurve(ON_3dPoint(x0, y0, z0), ON_3dPoint(x1, y1, z1)));
}

// The lines of an n x n grid of unit squares (n + 1 lines each way, each cell edge its own line), slightly domed.
Data gridLines(int n)
{
    Data d;
    auto z = [&](int i, int j) { return 0.05 * (n * n / 4.0 - (i - n / 2.0) * (i - n / 2.0) - (j - n / 2.0) * (j - n / 2.0)); };
    for (int i = 0; i <= n; ++i)
        for (int j = 0; j < n; ++j) {
            d.push_back(line(i, j, i, j + 1, z(i, j), z(i, j + 1)));
            d.push_back(line(j, i, j + 1, i, z(j, i), z(j + 1, i)));
        }
    return d;
}

const ON_Mesh* meshAt(Session& s, NodeId id, size_t o = 0, size_t i = 0)
{
    const Data d = s.out(id, o);
    return i < d.size() ? ON_Mesh::Cast(geomOf(d[i])) : nullptr;
}

bool oriented(const ON_Mesh& m)
{
    bool isOriented = false, hasBoundary = false;
    m.IsManifold(true, &isOriented, &hasBoundary);
    return isOriented;
}

bool warned(const NodeState* s, const char* words)
{
    if (!s) return false;
    for (const std::string& w : s->warnings)
        if (w.find(words) != std::string::npos) return true;
    return false;
}

}  // namespace

// ---------------------------------------------------------------- acceptance

TEST(nc_row6_dome_cut_into_100_flat_panels_laid_out_and_numbered)
{
    Session s;
    const NodeId srf = given(s, one(geo(dome())));
    const NodeId panels = s.g.add("panel.quad");
    s.g.setValue(panels, "U Count", {Value::integer(10)});
    s.g.setValue(panels, "V Count", {Value::integer(10)});
    s.g.setValue(panels, "Make", {Value::integer(1)});
    s.g.setValue(panels, "Planar", {Value::boolean(true)});
    s.g.connect(srf, "List", panels, "Surface");
    const NodeId lay = s.g.add("flat.layout");
    s.g.setValue(lay, "Spacing", nums({2}));
    s.g.connect(panels, "Panels", lay, "Pieces");
    s.run();
    CHECK(s.error(lay).empty());
    const Data pieces = s.out(lay, 0), numbers = s.out(lay, 3), warp = s.out(lay, 6), labels = s.out(lay, 1);
    CHECK(pieces.size() == 100);
    CHECK(labels.size() == 100);
    CHECK(numbers.size() == 100);
    std::set<std::string> distinct;
    for (const Value& v : numbers) distinct.insert(toText(v));
    CHECK(distinct.size() == 100 && distinct.count("1") && distinct.count("100"));
    double mostWarp = 0;
    for (const Value& v : warp) mostWarp = std::max(mostWarp, std::abs(kindlib::number(Data{v})));
    CHECK(mostWarp < 1e-6);
    // Flat on the XY plane and no two pieces' boxes overlap.
    std::vector<ON_BoundingBox> boxes;
    for (const Value& v : pieces) {
        const ON_Geometry* g = geomOf(v);
        CHECK(g != nullptr);
        if (!g) continue;
        const ON_BoundingBox b = g->BoundingBox();
        CHECK(std::abs(b.m_max.z) < 1e-6 && std::abs(b.m_min.z) < 1e-6);
        boxes.push_back(b);
    }
    int overlaps = 0;
    for (size_t i = 0; i < boxes.size(); ++i)
        for (size_t j = i + 1; j < boxes.size(); ++j) {
            const ON_BoundingBox& a = boxes[i];
            const ON_BoundingBox& b = boxes[j];
            if (a.m_min.x < b.m_max.x - 1e-6 && b.m_min.x < a.m_max.x - 1e-6 && a.m_min.y < b.m_max.y - 1e-6 && b.m_min.y < a.m_max.y - 1e-6) ++overlaps;
        }
    CHECK(overlaps == 0);
    CHECK(!s.out(lay, 4).empty());  // the sheet's outline
}

TEST(nc_row7_lines_mesh_subdivide_frame_thicken)
{
    Session s;
    const NodeId lines = given(s, gridLines(4));
    const NodeId mesh = s.g.add("mesh.from_lines");
    s.g.connect(lines, "List", mesh, "Lines");
    const NodeId cc = s.g.add("mesh.catmull_clark");
    s.g.connect(mesh, "Mesh", cc, "Mesh");
    const NodeId frame = s.g.add("mesh.frame");
    s.g.connect(cc, "Mesh", frame, "Mesh");
    const NodeId thick = s.g.add("mesh.thicken");
    s.g.setValue(thick, "Distance", nums({0.1}));
    s.g.connect(frame, "Mesh", thick, "Mesh");
    s.run();
    const ON_Mesh* m0 = meshAt(s, mesh);
    CHECK(m0 && m0->m_F.Count() == 16);
    CHECK(s.out(mesh, 1).size() == 16);
    if (m0) CHECK(oriented(*m0));
    const ON_Mesh* m1 = meshAt(s, cc);
    CHECK(m1 && m1->m_F.Count() == 64);
    const ON_Mesh* m2 = meshAt(s, frame);
    CHECK(m2 && m2->m_F.Count() == 256);
    const ON_Mesh* m3 = meshAt(s, thick);
    CHECK(m3 && m3->m_F.Count() > 512);
    CHECK(s.error(thick).empty());
    // Faces of the dome point up.
    if (m0) {
        ON_3dVector n;
        m0->m_F[0].ComputeFaceNormal(m0->m_V.Array(), n);
        CHECK(n.z > 0);
    }
}

TEST(nc_row8_stellate_heights_per_face_from_an_attractor)
{
    Session s;
    const NodeId lines = given(s, gridLines(4));
    const NodeId mesh = s.g.add("mesh.from_lines");
    s.g.connect(lines, "List", mesh, "Lines");
    const NodeId props = s.g.add("mesh.face_props");
    s.g.connect(mesh, "Mesh", props, "Mesh");
    const NodeId att = s.g.add("attractor.value");
    s.g.setValue(att, "Attractors", one(Value::point(ON_3dPoint(0, 0, 0))));
    s.g.setValue(att, "Range", nums({6}));
    s.g.setValue(att, "Min", nums({0.2}));
    s.g.setValue(att, "Max", nums({2}));
    s.g.connect(props, "Centres", att, "Point");
    const NodeId st = s.g.add("mesh.stellate");
    s.g.connect(mesh, "Mesh", st, "Mesh");
    s.g.connect(att, "Value", st, "Heights");
    s.run();
    CHECK(s.error(st).empty());
    CHECK(s.out(st, 0).size() == 1);  // one mesh, not one per height
    const ON_Mesh* m = meshAt(s, st);
    CHECK(m && m->m_F.Count() == 64);
    // The apexes (the points past the base mesh's 25) stand at different heights above their faces.
    std::set<long long> heights;
    const ON_Mesh* base = meshAt(s, mesh);
    if (m && base)
        for (int v = base->m_V.Count(); v < m->m_V.Count(); ++v) heights.insert(std::llround(m->m_V[v].z * 1000));
    CHECK(heights.size() > 3);
}

// ---------------------------------------------------------------- layout

TEST(nc_layout_turns_pieces_square_and_starts_new_rows_and_sheets)
{
    // Squares of side 10 turned 30 degrees lie square after the turn: 10 wide.
    std::vector<std::vector<ON_2dPoint>> pieces;
    for (int k = 0; k < 6; ++k) {
        std::vector<ON_2dPoint> p;
        for (const auto& [x, y] : {std::pair{0.0, 0.0}, {10.0, 0.0}, {10.0, 10.0}, {0.0, 10.0}}) {
            const double a = ON_PI / 6;
            p.push_back(ON_2dPoint(x * std::cos(a) - y * std::sin(a), x * std::sin(a) + y * std::cos(a)));
        }
        pieces.push_back(p);
    }
    dn::LayoutSettings ls;
    ls.spacing = 1, ls.sheetWidth = 35, ls.sheetHeight = 25;
    const dn::LayoutResult r = dn::layoutFlat(pieces, ls);
    CHECK(r.places.size() == 6);
    CHECK(std::abs(r.places[0].width - 10) < 1e-6 && std::abs(r.places[0].height - 10) < 1e-6);
    // 3 a row (1 + 10 + 1 + 10 + 1 + 10 + 1 = 34 <= 35); 2 rows a sheet (1 + 10 + 1 + 10 + 1 = 23 <= 25) -> one sheet.
    CHECK(r.places[3].centre.y > r.places[0].centre.y);
    CHECK(r.sheets.size() == 1);
    ls.sheetHeight = 15;  // one row a sheet -> two sheets
    const dn::LayoutResult r2 = dn::layoutFlat(pieces, ls);
    CHECK(r2.sheets.size() == 2);
    CHECK(r2.places[5].sheet == 1);
    CHECK(r2.places[3].centre.x > 35);
}

// ---------------------------------------------------------------- meshes

TEST(nc_mesh_from_lines_loops_and_loose_ends)
{
    // Two squares side by side (7 lines) and one loose line: 2 faces, 1 loose.
    std::vector<ON_Line> l = {L(0, 0, 0, 1, 0, 0), L(1, 0, 0, 1, 1, 0), L(1, 1, 0, 0, 1, 0), L(0, 1, 0, 0, 0, 0),
                              L(1, 0, 0, 2, 0, 0), L(2, 0, 0, 2, 1, 0), L(2, 1, 0, 1, 1, 0), L(2, 1, 0, 3, 2, 0),
                              L(1, 1, 0, 0, 1, 0)};  // the last repeats an earlier line
    const dn::LineMeshResult r = dn::meshFromLines(l, 1e-6, 6);
    CHECK(r.mesh.f.size() == 2);
    CHECK(r.dangling == 1);
    CHECK(r.loops.size() == 2);
    // A triangle and a hexagon outside it with Max Sides 4: only the triangle.
    std::vector<ON_Line> t = {L(0, 0, 0, 4, 0, 0), L(4, 0, 0, 2, 3, 0), L(2, 3, 0, 0, 0, 0)};
    CHECK(dn::meshFromLines(t, 1e-6, 4).mesh.f.size() == 1);
}

TEST(nc_bevel_points_and_edges)
{
    dn::PolyMesh quad;
    quad.v = {ON_3dPoint(0, 0, 0), ON_3dPoint(1, 0, 0), ON_3dPoint(1, 1, 0), ON_3dPoint(0, 1, 0)};
    quad.f = {{0, 1, 2, 3}};
    quad.resetParents();
    const dn::PolyMesh bp = dn::bevelPoints(quad, 0.25);
    CHECK(bp.f.size() == 5);  // the octagon and four corner triangles
    CHECK(oriented(dn::meshFromPoly(bp)));
    // A 2 x 2 grid: 4 shrunk faces, 12 edge strips, 4 triangles at the edges' middle points, 1 face in the middle.
    dn::PolyMesh grid;
    for (int j = 0; j <= 2; ++j)
        for (int i = 0; i <= 2; ++i) grid.v.push_back(ON_3dPoint(i, j, 0));
    for (int j = 0; j < 2; ++j)
        for (int i = 0; i < 2; ++i) grid.f.push_back({j * 3 + i, j * 3 + i + 1, (j + 1) * 3 + i + 1, (j + 1) * 3 + i});
    grid.resetParents();
    const dn::PolyMesh be = dn::bevelEdges(grid, 0.2);
    CHECK(be.f.size() == 21);
    CHECK(oriented(dn::meshFromPoly(be)));
    const dn::PolyMesh bp2 = dn::bevelPoints(grid, 0.3);
    CHECK(bp2.f.size() == 4 + 9);
    CHECK(oriented(dn::meshFromPoly(bp2)));
}

TEST(nc_unique_lines)
{
    std::vector<ON_Line> l = {L(0, 0, 0, 1, 0, 0), L(1, 0, 0, 0, 0, 0), L(0, 0, 0, 1, 0.0005, 0), L(0, 0, 0, 0, 1, 0)};
    CHECK(dn::uniqueLines(l, 0.001).size() == 2);
    CHECK(dn::uniqueLines(l, 0.0001).size() == 3);
    Session s;
    const NodeId in = given(s, Data{line(0, 0, 1, 0), line(1, 0, 0, 0), line(0, 0, 0, 1)});
    const NodeId u = s.g.add("lines.unique");
    s.g.connect(in, "List", u, "Lines");
    s.run();
    CHECK(s.out(u, 0).size() == 2);
    CHECK(s.out(u, 2).size() == 1 && toText(s.out(u, 2)[0]) == "1");
}

TEST(nc_per_face_and_per_point_values)
{
    Session s;
    const NodeId lines = given(s, gridLines(2));
    const NodeId mesh = s.g.add("mesh.from_lines");
    s.g.connect(lines, "List", mesh, "Lines");
    const NodeId off = s.g.add("mesh.offset");
    s.g.setValue(off, "Distances", nums({0, 1, 2, 3, 4, 5, 6, 7, 8}));
    s.g.connect(mesh, "Mesh", off, "Mesh");
    const NodeId fr = s.g.add("mesh.frame");
    s.g.setValue(fr, "Widths", nums({0.1, 0.2, 0.3}));  // fewer than faces: the last repeats, with a warning
    s.g.connect(mesh, "Mesh", fr, "Mesh");
    const NodeId th = s.g.add("mesh.thicken");
    s.g.setValue(th, "Distances", nums({0.5, 1}));
    s.g.connect(mesh, "Mesh", th, "Mesh");
    s.run();
    CHECK(s.error(off).empty() && s.error(fr).empty() && s.error(th).empty());
    CHECK(s.out(off, 0).size() == 1 && s.out(fr, 0).size() == 1 && s.out(th, 0).size() == 1);
    CHECK(warned(s.st(fr), "the last value is used"));
    // The offset points moved by different amounts: their heights differ.
    std::set<long long> zs;
    if (const ON_Mesh* m = meshAt(s, off))
        for (int i = 0; i < m->m_V.Count(); ++i) zs.insert(std::llround(m->m_V[i].z * 100));
    CHECK(zs.size() > 4);
    // Without the list, one value as before.
    const NodeId st = s.g.add("mesh.stellate");
    s.g.connect(mesh, "Mesh", st, "Mesh");
    s.run();
    CHECK(s.error(st).empty() && s.out(st, 0).size() == 1);
}

// ---------------------------------------------------------------- panels, attractor, points

TEST(nc_cell_corners_structure_random_quads)
{
    Session s;
    const NodeId srf = given(s, one(geo(dome())));
    const NodeId cells = s.g.add("cells.corners");
    s.g.setValue(cells, "U Count", {Value::integer(4)});
    s.g.setValue(cells, "V Count", {Value::integer(3)});
    s.g.connect(srf, "List", cells, "Surface");
    const NodeId dia = s.g.add("cells.corners");
    s.g.setValue(dia, "U Count", {Value::integer(4)});
    s.g.setValue(dia, "V Count", {Value::integer(4)});
    s.g.setValue(dia, "Diamond", {Value::boolean(true)});
    s.g.connect(srf, "List", dia, "Surface");
    const NodeId str = s.g.add("cells.structure");
    s.g.setValue(str, "U Count", {Value::integer(2)});
    s.g.setValue(str, "V Count", {Value::integer(2)});
    s.g.connect(srf, "List", str, "Surface");
    const NodeId rq = s.g.add("cells.random_quads");
    s.g.setValue(rq, "Seed", {Value::integer(7)});
    s.g.connect(srf, "List", rq, "Surface");
    s.run();
    for (size_t o = 0; o < 6; ++o) CHECK(s.out(cells, o).size() == 12);
    CHECK(s.out(dia, 0).size() > 0);
    CHECK(s.out(str, 0).size() == 12 && s.out(str, 1).size() == 9);
    // Random quads cover the 10 x 10 grid exactly once.
    int covered = 0;
    for (const Value& v : s.out(rq, 2)) {
        int w = 0, h = 0;
        std::sscanf(toText(v).c_str(), "%dx%d", &w, &h);
        CHECK(w >= 1 && w <= 3 && h >= 1 && h <= 3);
        covered += w * h;
    }
    CHECK(covered == 100);
    CHECK(s.out(rq, 0).size() == s.out(rq, 2).size());
    const std::string first = toText(s.out(rq, 2)[0]);
    s.g.setValue(rq, "Seed", {Value::integer(7)});
    s.run();
    CHECK(toText(s.out(rq, 2)[0]) == first);  // the same seed, the same panels
}

TEST(nc_attractor_and_unit_square)
{
    Session s;
    const NodeId att = s.g.add("attractor.value");
    s.g.setValue(att, "Point", Data{Value::point(ON_3dPoint(5, 0, 0)), Value::point(ON_3dPoint(0, 0, 0)), Value::point(ON_3dPoint(20, 0, 0))});
    s.g.setValue(att, "Attractors", one(Value::point(ON_3dPoint(0, 0, 0))));
    s.run();
    const Data v = s.out(att, 0);
    CHECK(v.size() == 3);
    if (v.size() == 3) {
        CHECK(std::abs(kindlib::number(Data{v[0]}) - 0.5) < 1e-9);
        CHECK(std::abs(kindlib::number(Data{v[1]}) - 1) < 1e-9);
        CHECK(std::abs(kindlib::number(Data{v[2]})) < 1e-9);
    }
    const NodeId us = s.g.add("uv.unit_square");
    s.g.setValue(us, "Points", Data{Value::point(ON_3dPoint(2, 3, 0)), Value::point(ON_3dPoint(4, 7, 1)), Value::point(ON_3dPoint(3, 5, 0))});
    s.run();
    const Data uv = s.out(us, 0);
    CHECK(uv.size() == 3);
    if (uv.size() == 3) {
        CHECK(kindlib::pointOf(Data{uv[0]}).DistanceTo(ON_3dPoint(0, 0, 0)) < 1e-9);
        CHECK(kindlib::pointOf(Data{uv[1]}).DistanceTo(ON_3dPoint(1, 1, 0)) < 1e-9);
        CHECK(kindlib::pointOf(Data{uv[2]}).DistanceTo(ON_3dPoint(0.5, 0.5, 0)) < 1e-9);
    }
}

TEST(nc_overall_bounds_flat_and_solid)
{
    Session s;
    const NodeId flat = given(s, Data{line(0, 0, 10, 0), line(0, 0, 0, 5), Value::point(ON_3dPoint(3, 7, 0))});
    const NodeId b = s.g.add("flat.bounds");
    s.g.connect(flat, "List", b, "Geometry");
    s.run();
    CHECK(s.error(b).empty());
    CHECK(toText(s.out(b, 2)[0]) == "true" || toText(s.out(b, 2)[0]) == "True" || kindlib::yes(Data{s.out(b, 2)[0]}));
    const ON_Brep* box = ON_Brep::Cast(geomOf(s.out(b, 0)[0]));
    CHECK(box && box->m_F.Count() == 1);
    CHECK(s.out(b, 1).size() == 1);
    const NodeId solid = given(s, Data{line(0, 0, 10, 0, 0, 3)});
    const NodeId b2 = s.g.add("flat.bounds");
    s.g.connect(solid, "List", b2, "Geometry");
    s.run();
    const ON_Brep* box2 = s.out(b2, 0).empty() ? nullptr : ON_Brep::Cast(geomOf(s.out(b2, 0)[0]));
    CHECK(!box2);  // along a line across the plane: no box (it has no width)
    const NodeId solid3 = given(s, Data{line(0, 0, 10, 4, 0, 3)});
    const NodeId b3 = s.g.add("flat.bounds");
    s.g.connect(solid3, "List", b3, "Geometry");
    s.run();
    const ON_Brep* box3 = s.out(b3, 0).empty() ? nullptr : ON_Brep::Cast(geomOf(s.out(b3, 0)[0]));
    CHECK(box3 && box3->m_F.Count() == 6);
    CHECK(!kindlib::yes(Data{s.out(b3, 2)[0]}));
}

TEST(nc_unroll_and_segment_labels)
{
    Session s;
    // A cylinder piece: unrolls with no stretch.
    ON_Cylinder cyl(ON_Circle(ON_Plane::World_xy, 10), 20);
    ON_RevSurface* rs = cyl.RevSurfaceForm();
    rs->SetAngleRadians(0, ON_PI / 2);
    const NodeId c = given(s, one(geo(ON_BrepRevSurface(rs, false, false))));
    const NodeId u = s.g.add("flat.unroll");
    s.g.connect(c, "List", u, "Shape");
    s.run();
    CHECK(s.error(u).empty());
    CHECK(s.out(u, 0).size() == 1);
    if (!s.out(u, 1).empty()) CHECK(kindlib::number(Data{s.out(u, 1)[0]}) < 1e-3);
    if (!s.out(u, 0).empty()) {
        const ON_BoundingBox b = geomOf(s.out(u, 0)[0])->BoundingBox();
        CHECK(std::abs(b.Diagonal().z) < 1e-6);
    }
    // Segment Labels on a polyline of 3 segments: 3 planes and labels (no outlines without the window's fonts).
    ON_3dPointArray pts;
    for (const auto& [x, y] : {std::pair{0.0, 0.0}, {10.0, 0.0}, {10.0, 10.0}, {0.0, 10.0}}) pts.Append(ON_3dPoint(x, y, 0));
    const NodeId pl = given(s, one(geo(new ON_PolylineCurve(pts))));
    const NodeId lab = s.g.add("label.segments");
    s.g.connect(pl, "List", lab, "Curve");
    s.run();
    CHECK(s.out(lab, 1).size() == 3 && s.out(lab, 2).size() == 3 && s.out(lab, 3).size() == 3);
    if (s.out(lab, 1).size() == 3) {
        // The first label sits beside the first segment's middle (5,0), Offset 1 to its left (inside the square).
        const ON_Plane p = kindlib::planeOf(Data{s.out(lab, 1)[0]});
        CHECK(p.origin.DistanceTo(ON_3dPoint(5, 1, 0)) < 1e-9);
        CHECK(toText(s.out(lab, 2)[2]) == "3");
    }
    // Text Along Curve without the window (card 77H): Sophicfire's own single-line letters, outlined, along the curve.
    const NodeId ta = s.g.add("label.along_curve");
    s.g.connect(pl, "List", ta, "Curve");
    s.run();
    CHECK(s.error(ta).empty() && !s.out(ta, 0).empty());
}

// ---------------------------------------------------------------- SDF

TEST(nc_tpms_and_expression_sdfs_mesh)
{
    Session s;
    const NodeId t = s.g.add("sdf.tpms");
    s.g.setValue(t, "Size", Data{Value::vector(ON_3dVector(20, 20, 20))});
    s.g.setValue(t, "Resolution", {Value::integer(24)});
    const NodeId m = s.g.add("sdf.mesh");
    s.g.setValue(m, "Resolution", {Value::integer(40)});
    s.g.connect(t, "SDF", m, "SDF");
    const NodeId e = s.g.add("sdf.expression");
    s.g.setValue(e, "Size", Data{Value::vector(ON_3dVector(30, 30, 30))});
    s.g.setValue(e, "Resolution", {Value::integer(24)});
    const NodeId m2 = s.g.add("sdf.mesh");
    s.g.setValue(m2, "Resolution", {Value::integer(40)});
    s.g.connect(e, "SDF", m2, "SDF");
    const NodeId bad = s.g.add("sdf.tpms");
    s.g.setValue(bad, "Type", {Value::text("klein")});
    s.run();
    CHECK(s.error(t).empty() && s.error(m).empty());
    const ON_Mesh* gm = meshAt(s, m);
    CHECK(gm && gm->m_F.Count() > 100);
    if (gm) {
        const ON_BoundingBox b = gm->BoundingBox();
        CHECK(b.Diagonal().x < 21 && b.Diagonal().x > 18);  // cut to the box
    }
    const ON_Mesh* sm = meshAt(s, m2);
    CHECK(sm && sm->m_F.Count() > 50);
    if (sm) {
        const ON_BoundingBox b = sm->BoundingBox();
        CHECK(std::abs(b.Diagonal().x - 20) < 1.5);  // x*x + y*y + z*z - 100: radius 10
    }
    CHECK(!s.error(bad).empty());
}

// ---------------------------------------------------------------- region slits

TEST(nc_region_slits_one_out_for_one_in_and_groups)
{
    // Three ribs along x (in planes y = 0, 10, 20; 40 long, 10 high) and three along y (taller: 16 high).
    auto rect = [](const ON_Plane& p, double w, double h) {
        ON_3dPointArray a;
        for (const auto& [x, y] : {std::pair{0.0, 0.0}, {w, 0.0}, {w, h}, {0.0, h}, {0.0, 0.0}}) a.Append(p.PointAt(x, y));
        return geo(new ON_PolylineCurve(a));
    };
    Data xs, ys;
    for (int i = 0; i < 3; ++i) {
        xs.push_back(rect(ON_Plane(ON_3dPoint(-5, 10.0 * i, 0), ON_3dVector::XAxis, ON_3dVector::ZAxis), 40, 10));
        ys.push_back(rect(ON_Plane(ON_3dPoint(5 + 10.0 * i, -5, 0), ON_3dVector::YAxis, ON_3dVector::ZAxis), 30, 16));
    }
    Session s;
    const NodeId a = given(s, xs), b = given(s, ys);
    const NodeId sl = s.g.add("x.region_slits");
    s.g.setValue(sl, "Width", nums({1}));
    s.g.connect(a, "List", sl, "Regions");
    s.g.connect(b, "List", sl, "Others");
    s.run();
    CHECK(s.error(sl).empty());
    CHECK(s.out(sl, 0).size() == 3);
    CHECK(s.out(sl, 1).size() == 3);
    // Each slit region is one closed curve, its slots open to its own edge: the x ribs from the bottom (lowest point of
    // the slot at z 0), the y ribs from the top.
    for (size_t o = 0; o < 2; ++o)
        for (const Value& v : s.out(sl, o)) {
            const ON_Curve* c = ON_Curve::Cast(geomOf(v));
            CHECK(c && c->IsClosed());
        }
    // All six as one list (no Others): still six out.
    const NodeId all = given(s, Data{xs[0], xs[1], xs[2], ys[0], ys[1], ys[2]});
    const NodeId sl2 = s.g.add("x.region_slits");
    s.g.setValue(sl2, "Width", nums({1}));
    s.g.connect(all, "List", sl2, "Regions");
    s.run();
    CHECK(s.out(sl2, 0).size() == 6);
}

// ---------------------------------------------------------------- physics

TEST(nc_physics_zero_rest_wind_converged_points_lone_anchor)
{
    Session s;
    auto lineEnds = [&](NodeId solver, size_t i = 0) {
        const Data d = s.out(solver, 0);
        const ON_Curve* c = i < d.size() ? ON_Curve::Cast(geomOf(d[i])) : nullptr;
        return c ? c->PointAtStart().DistanceTo(c->PointAtEnd()) : -1.0;
    };
    // A line with Rest 0: its ends meet.
    const NodeId l = given(s, one(line(0, 0, 10, 0)));
    const NodeId len = s.g.add("phys.length");
    s.g.setValue(len, "Rest", nums({0}));
    s.g.connect(l, "List", len, "Line");
    const NodeId anchor = s.g.add("phys.anchor");
    s.g.setValue(anchor, "Point", one(Value::point(ON_3dPoint(0, 0, 0))));
    const NodeId lone = s.g.add("phys.anchor");
    s.g.setValue(lone, "Point", one(Value::point(ON_3dPoint(55, 55, 0))));  // matches no point of the line
    const NodeId solver = s.g.add("phys.solver");
    s.g.connect(len, "Goal", solver, "Goals");
    s.g.connect(anchor, "Goal", solver, "Goals 2");
    s.g.connect(lone, "Goal", solver, "Goals 3");
    s.run();
    CHECK(s.error(solver).empty());
    CHECK(s.out(solver, 0).size() == 1);
    const double d0 = lineEnds(solver);
    CHECK(d0 >= 0 && d0 < 1e-3);
    CHECK(!s.out(solver, 3).empty() && kindlib::yes(Data{s.out(solver, 3)[0]}));  // converged
    CHECK(s.out(solver, 4).empty());  // the line comes back as itself: its points are not given twice
    CHECK(warned(s.st(solver), "hold nothing"));
    // Rest left empty keeps the length.
    const NodeId len2 = s.g.add("phys.length");
    s.g.connect(l, "List", len2, "Line");
    const NodeId sol2 = s.g.add("phys.solver");
    s.g.connect(len2, "Goal", sol2, "Goals");
    s.run();
    CHECK(std::abs(lineEnds(sol2) - 10) < 1e-6);
    // Goals through two inputs, each with a shape: a branch for each input.
    const NodeId l2 = given(s, one(line(0, 5, 10, 5)));
    const NodeId len3 = s.g.add("phys.length");
    s.g.connect(l2, "List", len3, "Line");
    const NodeId sol5 = s.g.add("phys.solver");
    s.g.connect(len2, "Goal", sol5, "Goals");
    s.g.connect(len3, "Goal", sol5, "Goals 2");
    s.run();
    const NodeState* st5 = s.st(sol5);
    CHECK(st5 && !st5->trees.empty() && st5->trees[0].branches.size() == 2);
    // Particles alone (an anchor pulling a point to a target): they come out of Points.
    const NodeId pull = s.g.add("phys.anchor");
    s.g.setValue(pull, "Point", one(Value::point(ON_3dPoint(0, 0, 0))));
    s.g.setValue(pull, "Target", one(Value::point(ON_3dPoint(5, 0, 0))));
    const NodeId sol6 = s.g.add("phys.solver");
    s.g.connect(pull, "Goal", sol6, "Goals");
    s.run();
    const Data p6 = s.out(sol6, 4);
    CHECK(p6.size() == 1 && s.out(sol6, 0).empty());
    if (p6.size() == 1) CHECK(kindlib::pointOf(Data{p6[0]}).DistanceTo(ON_3dPoint(5, 0, 0)) < 1e-6);
    // Wind on a square mesh standing in the YZ plane, blowing along x: it moves along x.
    ON_Mesh* m = new ON_Mesh(1, 4, false, false);
    m->m_V.Append(ON_3fPoint(0, 0, 0));
    m->m_V.Append(ON_3fPoint(0, 1, 0));
    m->m_V.Append(ON_3fPoint(0, 1, 1));
    m->m_V.Append(ON_3fPoint(0, 0, 1));
    m->SetQuad(0, 0, 1, 2, 3);
    const NodeId mn = given(s, one(geo(m)));
    const NodeId wind = s.g.add("phys.wind");
    s.g.setValue(wind, "Wind", Data{Value::vector(ON_3dVector(1, 0, 0))});
    s.g.connect(mn, "List", wind, "Mesh");
    const NodeId sol3 = s.g.add("phys.solver");
    s.g.setValue(sol3, "Iterations", {Value::integer(5)});
    s.g.connect(wind, "Goals", sol3, "Goals");
    s.run();
    CHECK(s.error(sol3).empty());
    const ON_Mesh* blown = meshAt(s, sol3);
    CHECK(blown && std::abs(blown->m_V[0].x) > 1e-3);
    // Mesh Springs with Factor 0: rest lengths of 0, the square shrinks to a point.
    const NodeId ms = s.g.add("phys.meshsprings");
    s.g.setValue(ms, "Factor", nums({0}));
    s.g.connect(mn, "List", ms, "Mesh");
    const NodeId sol4 = s.g.add("phys.solver");
    s.g.connect(ms, "Goals", sol4, "Goals");
    s.run();
    const ON_Mesh* shrunk = meshAt(s, sol4);
    CHECK(shrunk && shrunk->BoundingBox().Diagonal().Length() < 1e-3);
}

// ---------------------------------------------------------------- radians, graph mapper

TEST(nc_radians_switch_on_angle_nodes)
{
    Session s;
    const NodeId deg = s.g.add("xf.rotate");
    s.g.setValue(deg, "Geometry", one(Value::point(ON_3dPoint(1, 0, 0))));
    s.g.setValue(deg, "Angle", nums({90}));
    const NodeId rad = s.g.add("xf.rotate");
    s.g.setValue(rad, "Geometry", one(Value::point(ON_3dPoint(1, 0, 0))));
    s.g.setValue(rad, "Angle", nums({ON_PI / 2}));
    s.g.setValue(rad, "Radians", {Value::boolean(true)});
    s.run();
    CHECK(kindlib::pointOf(s.out(deg, 0)).DistanceTo(ON_3dPoint(0, 1, 0)) < 1e-9);
    CHECK(kindlib::pointOf(s.out(rad, 0)).DistanceTo(ON_3dPoint(0, 1, 0)) < 1e-9);
    // Every listed kind has the switch, last and off.
    for (const std::string& key : kindlib::radiansKinds()) {
        const NodeKind* k = findKind(key);
        CHECK(k != nullptr);
        if (!k) continue;
        CHECK(!k->inputs.empty() && k->inputs.back().name == "Radians");
        CHECK(!k->inputs.back().defaults.empty() && !kindlib::yes(k->inputs.back().defaults));
    }
    // Polar Array in radians: pi over 2 copies.
    const NodeId pa = s.g.add("xf.array.polar");
    s.g.setValue(pa, "Geometry", one(Value::point(ON_3dPoint(1, 0, 0))));
    s.g.setValue(pa, "Count", {Value::integer(2)});
    s.g.setValue(pa, "Angle", nums({ON_PI / 2}));
    s.g.setValue(pa, "Radians", {Value::boolean(true)});
    s.run();
    const Data pp = s.out(pa, 0);
    CHECK(pp.size() == 2);
    if (pp.size() == 2) CHECK(kindlib::pointOf(Data{pp[1]}).DistanceTo(ON_3dPoint(0, 1, 0)) < 1e-9);
}

TEST(nc_graph_mapper_points_and_names)
{
    namespace sp = dn::nodes::special;
    std::vector<double> p;
    std::string why;
    CHECK(sp::graphFromPoints("linear", {}, "0,0.2;1,0.8", p, why));
    CHECK(p.size() == 2 && std::abs(p[0] - 0.2) < 1e-12 && std::abs(p[1] - 0.8) < 1e-12);
    CHECK(sp::graphFromPoints("bezier", {}, "0,0; 0.2,0.9; 0.8,0.1; 1,1", p, why));
    CHECK(p.size() == 6 && std::abs(p[1] - 0.2) < 1e-12 && std::abs(p[2] - 0.9) < 1e-12);
    CHECK(!sp::graphFromPoints("bezier", {}, "0,0;1,1;0,0;1,1;1,1", p, why));  // five points for four handles
    CHECK(!sp::graphFromPoints("wiggle", {}, "0,0", p, why));
    CHECK(!sp::graphFromPoints("sqrt", {}, "0,0", p, why));  // no handles
    CHECK(sp::graphParamNames("sine").size() == 4);
    // The node computes with them.
    Session s;
    const NodeId gm = s.g.add("input.graphmapper");
    s.g.setProp(gm, "graph.type", "linear");
    s.g.setProp(gm, "graph.params", sp::paramsText({0.2, 0.8}));
    s.g.setValue(gm, "Values", nums({0.5}));
    s.run();
    CHECK(std::abs(kindlib::number(s.out(gm, 0)) - 0.5) < 1e-12);
    s.g.setValue(gm, "Values", nums({0}));
    s.run();
    CHECK(std::abs(kindlib::number(s.out(gm, 0)) - 0.2) < 1e-12);
}

TEST(nc_image_preview_colours_a_mesh)
{
    // A 2 x 1 picture (binary PPM): red on the left, blue on the right.
    const std::string path = "nc_preview_test.ppm";
    {
        std::ofstream f(path, std::ios::binary);
        f << "P6\n2 1\n255\n";
        const unsigned char px[] = {255, 0, 0, 0, 0, 255};
        f.write(reinterpret_cast<const char*>(px), sizeof px);
    }
    Session s;
    const NodeId ip = s.g.add("input.imagepreview");
    s.g.setValue(ip, "File", {Value::text(path)});
    s.g.setValue(ip, "Resolution", {Value::integer(4)});
    s.run();
    CHECK(s.error(ip).empty());
    const ON_Mesh* m = meshAt(s, ip);
    CHECK(m && m->m_C.Count() == m->m_V.Count() && m->m_V.Count() > 0);
    if (m && m->m_C.Count() > 0) {
        CHECK(m->m_C[0].Red() == 255 && m->m_C[0].Blue() == 0);
        CHECK(m->m_C[3].Blue() == 255);
    }
    CHECK(std::abs(kindlib::number(s.out(ip, 1)) - 5) < 1e-9);  // half as high as wide
    std::remove(path.c_str());
}
