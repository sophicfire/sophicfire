// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card NODEGAP (docs/commands/gh_course_examples.md, section 2): the node gaps the course rebuilds found. Data trees
// (Relative Item's empty branch, the graft hint at the results limit), Boundary Surfaces with cells side by side,
// Bounding Box Union, Polygon Center on curves off a plane, the Image Sampler done in one go, Offset Surface's way out
// for a surface bending tighter than its distance, and the lookup words for the four-point surface and the three-point
// plane. Plane sections of a big form close, and pipes follow them (wd-4).
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

#include "core/Contour.h"
#include "core/Document.h"
#include "core/Pipe.h"
#include "core/PolyMesh.h"
#include "core/SurfaceTools.h"
#include "core/Unroll.h"
#include "core/NodeGuides.h"
#include "core/NodeKindLookup.h"
#include "core/nodes/DataTree.h"
#include "core/nodes/Evaluator.h"
#include "core/nodes/Limits.h"
#include "core/nodes/NodeFile.h"
#include "core/nodes/NodeKinds.h"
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
    const NodeState& st(NodeId id) const { return *g.state(id); }
    size_t count(NodeId id, size_t o = 0) const
    {
        const NodeState* s = g.state(id);
        return s && o < s->outputs.size() ? s->outputs[o].size() : 0;
    }
};

struct KeepLimits {
    RunLimits was = runLimits();
    ~KeepLimits()
    {
        RunLimits def;
        setRunLimits(def);
        setRunLimits(was);
    }
};

Data nums(const std::vector<double>& v)
{
    Data d;
    for (double x : v) d.push_back(Value::number(x));
    return d;
}

Value polyline(std::initializer_list<std::array<double, 3>> corners, bool close = true)
{
    ON_Polyline pl;
    for (const auto& p : corners) pl.Append(ON_3dPoint(p[0], p[1], p[2]));
    if (close) pl.Append(pl[0]);
    return Value::geometry(Value::Geometry(new ON_PolylineCurve(pl)));
}

bool anyWarning(const NodeState& s, const char* words)
{
    for (const std::string& w : s.warnings)
        if (w.find(words) != std::string::npos) return true;
    return false;
}

}  // namespace

TEST(nodegap_relative_item_no_empty_branch)
{
    // Nine numbers grafted (nine branches of one); offset {1}: each item with the item in the next branch. The last
    // branch has no next branch: it is left out, not given empty (an empty branch made Line warn downstream).
    Session s;
    const NodeId n = s.g.add("number");
    s.g.setValue(n, "Value", nums({1, 2, 3, 4, 5, 6, 7, 8, 9}));
    const NodeId rel = s.g.add("trees.relative");
    CHECK(s.g.connect(n, "Value", rel, "Tree"));
    CHECK(s.g.setModifiers(rel, false, "Tree", unsigned(ModGraft)));
    s.g.setValue(rel, "Offset", {Value::text("{1}")});
    s.run();
    CHECK(s.st(rel).error.empty());
    CHECK(s.st(rel).trees.size() == 2);
    if (s.st(rel).trees.size() == 2) {
        CHECK(s.st(rel).trees[0].branches.size() == 8);
        for (const Branch& b : s.st(rel).trees[0].branches) CHECK(b.items.size() == 1);
        CHECK(s.st(rel).trees[1].branches.size() == 8);
    }
}

TEST(nodegap_graft_hint_at_results_limit)
{
    // 30 circles each in a branch of its own against 30 factors in one plain list: every branch takes the whole list
    // (900 runs). Over the results limit, the node names the cause: Graft Factor.
    KeepLimits keep;
    RunLimits l = runLimits();
    l.runs = 500;
    setRunLimits(l);
    Session s;
    const NodeId r = s.g.add("number");
    std::vector<double> radii, factors;
    for (int i = 0; i < 30; ++i) radii.push_back(1 + i), factors.push_back(0.5 + 0.01 * i);
    s.g.setValue(r, "Value", nums(radii));
    const NodeId c = s.g.add("crv.circle");
    CHECK(s.g.connect(r, "Value", c, "Radius"));
    CHECK(s.g.setModifiers(c, false, "Radius", unsigned(ModGraft)));
    const NodeId f = s.g.add("number");
    s.g.setValue(f, "Value", nums(factors));
    const NodeId sc = s.g.add("xf.scale");
    CHECK(s.g.connect(c, "Circle", sc, "Geometry"));
    CHECK(s.g.connect(f, "Value", sc, "Factor"));
    s.run();
    const std::string& e = s.st(sc).error;
    CHECK(e.find("Would make 900 results") != std::string::npos);
    CHECK(e.find("Graft Factor so each branch takes its own item") != std::string::npos);
    if (e.find("Graft Factor") == std::string::npos) std::printf("    error: %s\n", e.c_str());
    // Grafted as the hint says: 30 runs, one circle each.
    CHECK(s.g.setModifiers(sc, false, "Factor", unsigned(ModGraft)));
    s.run();
    CHECK(s.st(sc).error.empty());
    CHECK(s.count(sc) == 30);
}

TEST(nodegap_boundary_cells_side_by_side)
{
    // A 3 x 3 grid of square cells sharing their edges, in one list: nine surfaces, no crossing warning (they used to
    // need grafting one by one). A square inside a cell (clear of its edges) is still a hole; one crossing an edge
    // still warns.
    Session s;
    Data cells;
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j)
            cells.push_back(polyline({{i * 10.0, j * 10.0, 0}, {i * 10.0 + 10, j * 10.0, 0}, {i * 10.0 + 10, j * 10.0 + 10, 0}, {i * 10.0, j * 10.0 + 10, 0}}));
    const NodeId in = s.g.add("geometry");
    s.g.setValue(in, "Geometry", cells);
    const NodeId b = s.g.add("sf.boundary");
    CHECK(s.g.connect(in, "Geometry", b, "Curves"));
    s.run();
    CHECK(s.st(b).error.empty());
    CHECK(s.st(b).warnings.empty());
    CHECK(s.count(b) == 9);
    for (const std::string& w : s.st(b).warnings) std::printf("    warning: %s\n", w.c_str());
    // Triangles side by side, as a Delaunay pattern's cells (shared corners and edges, slanted).
    Data tris{polyline({{0, 0, 0}, {10, 0, 0}, {4, 7, 0}}), polyline({{10, 0, 0}, {13, 8, 0}, {4, 7, 0}}), polyline({{4, 7, 0}, {13, 8, 0}, {6, 15, 0}}),
              polyline({{0, 0, 0}, {4, 7, 0}, {-3, 9, 0}})};
    s.g.setValue(in, "Geometry", tris);
    s.run();
    CHECK(s.st(b).warnings.empty());
    CHECK(s.count(b) == 4);
    // A hole clear of the cell's edges, and a square over the edge of another cell.
    Data mixed = cells;
    mixed.push_back(polyline({{12, 12, 0}, {18, 12, 0}, {18, 18, 0}, {12, 18, 0}}));
    s.g.setValue(in, "Geometry", mixed);
    s.run();
    CHECK(s.st(b).warnings.empty());
    CHECK(s.count(b) == 9);  // the middle cell has a hole
    mixed.push_back(polyline({{25, 25, 0}, {35, 25, 0}, {35, 35, 0}, {25, 35, 0}}));
    s.g.setValue(in, "Geometry", mixed);
    s.run();
    CHECK(anyWarning(s.st(b), "crosses another curve"));
}

TEST(nodegap_bounding_box_union)
{
    Session s;
    const NodeId p = s.g.add("point");
    s.g.setValue(p, "X", nums({0, 10, 3}));
    s.g.setValue(p, "Y", nums({0, 5, 8}));
    s.g.setValue(p, "Z", nums({0, 2, 1}));
    const NodeId bb = s.g.add("srf.bbox");
    CHECK(s.g.connect(p, "Point", bb, "Geometry"));
    s.run();
    // Points one by one: no box each (a warning), three corners.
    CHECK(s.count(bb, 1) == 3);
    CHECK(s.count(bb, 0) == 0);
    s.g.setValue(bb, "Union", {Value::boolean(true)});
    s.run();
    CHECK(s.st(bb).error.empty());
    CHECK(s.count(bb, 0) == 1);
    CHECK(s.count(bb, 1) == 1 && s.count(bb, 2) == 1);
    if (s.count(bb, 2) == 1) {
        const ON_3dPoint* mx = s.st(bb).outputs[2][0].asPoint();
        CHECK(mx && mx->DistanceTo(ON_3dPoint(10, 8, 2)) < 1e-9);
    }
    CHECK(s.st(bb).warnings.empty());
}

TEST(nodegap_polygon_center_off_plane)
{
    // A closed polyline that is not flat: the vertex and edge centres are there; Area Center warns only when it is used.
    Session s;
    const NodeId in = s.g.add("geometry");
    s.g.setValue(in, "Geometry", {polyline({{0, 0, 0}, {10, 0, 1}, {10, 10, 0}, {0, 10, 1}})});
    const NodeId pc = s.g.add("curve.polygon.center");
    CHECK(s.g.connect(in, "Geometry", pc, "Polyline"));
    s.run();
    CHECK(s.st(pc).error.empty());
    CHECK(s.st(pc).warnings.empty());
    CHECK(s.count(pc, 0) == 1 && s.count(pc, 1) == 1);
    const NodeId use = s.g.add("vec.deconstruct");
    CHECK(s.g.connect(pc, "Area Center", use, "Point"));
    s.g.setValue(in, "Geometry", {polyline({{0, 0, 0}, {10, 0, 1}, {10, 10, 0}, {0, 10, 2}})});  // computed again
    s.run();
    CHECK(anyWarning(s.st(pc), "Area Center needs a closed planar polyline"));
}

TEST(nodegap_image_sampler_batch)
{
    // A 64 x 32 picture written as a PPM; 4096 samples in one go, each the same as one sample on its own, and fast.
    namespace fs = std::filesystem;
    const fs::path file = fs::temp_directory_path() / "dn_nodegap_sampler.ppm";
    {
        std::ofstream f(file, std::ios::binary);
        f << "P6\n64 32\n255\n";
        for (int y = 0; y < 32; ++y)
            for (int x = 0; x < 64; ++x) {
                const unsigned char px[3] = {(unsigned char)(x * 4), (unsigned char)(y * 8), 128};
                f.write(reinterpret_cast<const char*>(px), 3);
            }
    }
    Session s;
    const NodeId uv = s.g.add("point");
    std::vector<double> us, vs;
    for (int i = 0; i < 64; ++i)
        for (int j = 0; j < 64; ++j) us.push_back((i + 0.5) / 64), vs.push_back((j + 0.5) / 64);
    s.g.setValue(uv, "X", nums(us));
    s.g.setValue(uv, "Y", nums(vs));
    s.g.setValue(uv, "Z", nums({0}));
    const NodeId sm = s.g.add("input.imagesampler");
    s.g.setValue(sm, "File", {Value::text(file.string())});
    s.g.setValue(sm, "Channel", {Value::text("Red")});
    CHECK(s.g.connect(uv, "Point", sm, "UV"));
    const auto t0 = std::chrono::steady_clock::now();
    s.run();
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    CHECK(s.st(sm).error.empty());
    CHECK(s.count(sm, 1) == 4096);
    std::printf("    4096 samples: %.1f ms (node %.1f ms)\n", ms, s.st(sm).ms);
    CHECK(s.st(sm).ms < 1000);
    // Sample 0: u 1/128 -> x 0, red 0; the last: u 127/128 -> x 63, red 252/255.
    if (s.count(sm, 1) == 4096) {
        CHECK(std::abs(*s.st(sm).outputs[1][0].asNumber()) < 1e-9);
        CHECK(std::abs(*s.st(sm).outputs[1][4095].asNumber() - 252.0 / 255.0) < 1e-9);
    }
    // One sample on its own gives the same.
    s.g.setValue(uv, "X", nums({us.back()}));
    s.g.setValue(uv, "Y", nums({vs.back()}));
    s.run();
    CHECK(s.count(sm, 1) == 1);
    if (s.count(sm, 1) == 1) CHECK(std::abs(*s.st(sm).outputs[1][0].asNumber() - 252.0 / 255.0) < 1e-9);
    // A picture that is not there fails each run with its message.
    s.g.setValue(sm, "File", {Value::text((fs::temp_directory_path() / "dn_nodegap_none.ppm").string())});
    s.g.setValue(uv, "X", nums({0.1, 0.2}));
    s.g.setValue(uv, "Y", nums({0.1, 0.2}));
    s.run();
    CHECK(!s.st(sm).error.empty() || !s.st(sm).warnings.empty());
    fs::remove(file);
}

TEST(nodegap_offset_surface_tighter_than_distance)
{
    // A cylinder of radius 2 offset inwards by 3 folds over: the error gives the bend radius and the ways out; Fit
    // Distance offsets it by a little less than the bend instead, with a warning.
    Session s;
    const NodeId cyl = s.g.add("geometry");
    ON_Cylinder c(ON_Circle(ON_Plane::World_xy, 2), 10);
    std::unique_ptr<ON_RevSurface> rs(c.RevSurfaceForm());
    s.g.setValue(cyl, "Geometry", {Value::geometry(Value::Geometry(rs->BrepForm()))});
    const NodeId off = s.g.add("sf.offset");
    CHECK(s.g.connect(cyl, "Geometry", off, "Surface"));
    s.g.setValue(off, "Distance", nums({-3}));
    s.run();
    const std::string e = s.st(off).error;
    if (e.empty()) {
        // The cylinder's normal may point inwards: try the other way.
        s.g.setValue(off, "Distance", nums({3}));
        s.run();
    }
    const std::string e2 = s.st(off).error;
    CHECK(e2.find("tightest bend radius is about 2") != std::string::npos);
    CHECK(e2.find("Fit Distance") != std::string::npos);
    if (e2.find("bend radius") == std::string::npos) std::printf("    error: %s\n", e2.c_str());
    s.g.setValue(off, "Fit Distance", {Value::boolean(true)});
    s.run();
    CHECK(s.st(off).error.empty());
    CHECK(s.count(off) == 1);
    CHECK(anyWarning(s.st(off), "is offset by 1.8 instead"));
    for (const std::string& w : s.st(off).warnings) std::printf("    warning: %s\n", w.c_str());
}

TEST(nodegap_lookup_words)
{
    // GHEX looked for a four-point surface and a three-point plane and missed them: the words name them now.
    CHECK(dn::kindForConcept("4 point surface") == "sf.four_point");
    CHECK(dn::kindForConcept("four point surface") == "sf.four_point");
    CHECK(dn::kindForConcept("plane through 3 points") == "pl.3pt");
    CHECK(dn::kindForConcept("three point plane") == "pl.3pt");
    const auto hits = dn::searchNodeKinds("4 point surface");
    CHECK(!hits.empty() && hits.front().kind->key == "sf.four_point");
}

// wd-4: plane sections of a capped wavy column 40 m tall, in metres and in millimetres. In millimetres the trace on a
// cap stopped at the cap's trim polygon (at most 4096 points a trim, 0.01-0.04 mm off the true edge), so the pieces
// did not join and the section stayed open; and a pipe along a section of 250 spans failed (both section counts
// started past their limits).
TEST(nodegap_plane_sections_close_in_m_and_mm)
{
    for (double unit : {1.0, 1000.0}) {
        const double tol = 0.001;
        std::vector<ON_3dPoint> cvs;
        for (int i = 0; i < 160; ++i) {
            const double a = 2 * ON_PI * i / 160, r = unit * (18 + 1.5 * std::sin(7 * a) + 0.6 * std::cos(19 * a));
            cvs.push_back(ON_3dPoint(r * std::cos(a), r * std::sin(a), -20 * unit));
        }
        ON_NurbsCurve wavy;
        CHECK(wavy.CreatePeriodicUniformNurbs(3, 4, int(cvs.size()), cvs.data()));
        std::string why;
        auto column = dn::extrudeCurve(wavy, ON_3dVector(0, 0, 40 * unit), true, tol, why);
        CHECK(column && column->IsSolid());
        if (!column) continue;
        int closed = 0, open = 0, piped = 0;
        for (int k = 0; k < 8; ++k) {
            // Tilted planes through the column, each crossing the bottom cap or the top one.
            const double tilt = 0.35 + 0.05 * k;
            ON_3dVector n(std::cos(0.7 * k), std::sin(0.7 * k), tilt * (k % 2 ? 1 : -1));
            n.Unitize();
            const ON_Plane pl(ON_3dPoint(0, 0, 0), n);
            dn::PlaneCut cut = dn::cutWithPlane({column.get()}, pl, tol);
            for (const auto& c : cut.curves) {
                (c->IsClosed() ? closed : open)++;
                if (!c->IsClosed()) continue;
                dn::PipeResult p = dn::makePipe(*c, {{c->PointAtStart(), 0.4 * unit}}, dn::PipeCap::Flat, tol);
                if (p.brep) ++piped;
            }
        }
        std::printf("    unit %g: %d closed, %d open, %d piped\n", unit, closed, open, piped);
        CHECK(closed == 8);
        CHECK(open == 0);
        CHECK(piped == 8);
    }
}

// 2-6: a wavy surface split by 200 small closed cells mapped onto it. Each new edge was measured against every cut
// (most of the time); now only cuts whose box holds the edge. 201 pieces, well within the node time limit.
TEST(nodegap_surface_split_many_cells)
{
    for (double unit : {1.0, 1000.0}) {
        ON_NurbsSurface wave(3, false, 4, 4, 8, 8);
        for (int i = 0; i < 8; ++i)
            for (int j = 0; j < 8; ++j)
                wave.SetCV(i, j, ON_3dPoint(unit * 40 * i / 7.0, unit * 30 * j / 7.0, unit * 3 * std::sin(i * 1.3) * std::cos(j * 0.9)));
        for (int d = 0; d < 2; ++d) {
            const int n = wave.KnotCount(d);
            for (int k = 0; k < n; ++k) wave.SetKnot(d, k, k < 3 ? 0.0 : (k >= n - 3 ? 5.0 : double(k - 2)));
        }
        CHECK(wave.IsValid());
        Session s;
        const NodeId src = s.g.add("geometry");
        s.g.setValue(src, "Geometry", {Value::geometry(Value::Geometry(new ON_NurbsSurface(wave)))});
        Data cells;
        const ON_Interval du = wave.Domain(0), dv = wave.Domain(1);
        for (int i = 0; i < 20; ++i)
            for (int j = 0; j < 10; ++j) {
                // A cell: a square in (u, v) a third of its grid step across, through points on the surface.
                ON_Polyline pl;
                const double u0 = (i + 0.33) / 20, u1 = (i + 0.67) / 20, v0 = (j + 0.33) / 10, v1 = (j + 0.67) / 10;
                const double us[] = {u0, u1, u1, u0, u0}, vs[] = {v0, v0, v1, v1, v0};
                for (int k = 0; k < 5; ++k) pl.Append(wave.PointAt(du.ParameterAt(us[k]), dv.ParameterAt(vs[k])));
                cells.push_back(Value::geometry(Value::Geometry(new ON_PolylineCurve(pl))));
            }
        const NodeId cs = s.g.add("geometry");
        s.g.setValue(cs, "Geometry", cells);
        const NodeId sp = s.g.add("x.surface_split");
        CHECK(s.g.connect(src, "Geometry", sp, "Surface"));
        CHECK(s.g.connect(cs, "Geometry", sp, "Curves"));
        const auto t0 = std::chrono::steady_clock::now();
        s.run();
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        std::printf("    unit %g: %zu pieces in %.0f ms\n", unit, s.count(sp), ms);
        CHECK(s.st(sp).error.empty());
        CHECK(s.count(sp) == 201);
        CHECK(ms < 10000);
    }
}

// 9-5: a pyramid unit lofted straight between a hexagon and a smaller one above it, capped: its sides are one face
// bending at six lines. Its grid was made finer to 256 x 256 (a second a unit, 150 units past the time limit) and
// still refused; now it is cut at its kinks into flat strips and laid out at once.
TEST(nodegap_unroll_lofted_unit)
{
    ON_NurbsSurface side(3, false, 2, 2, 7, 2);
    for (int i = 0; i < 7; ++i) {
        const double a = 2 * ON_PI * (i % 6) / 6;
        side.SetCV(i, 0, ON_3dPoint(10 * std::cos(a), 10 * std::sin(a), 0));
        side.SetCV(i, 1, ON_3dPoint(4 * std::cos(a), 4 * std::sin(a), 3));
    }
    for (int k = 0; k < side.KnotCount(0); ++k) side.SetKnot(0, k, double(k));  // 0 .. 6: a kink at each corner
    side.SetKnot(1, 0, 0);
    side.SetKnot(1, 1, 1);
    CHECK(side.IsValid());
    ON_Brep open;
    ON_Surface* raw = new ON_NurbsSurface(side);
    CHECK(open.Create(raw));
    dn::CapResult capped = dn::capPlanarHoles(open, 0.001);
    CHECK(capped.brep && capped.brep->IsSolid());
    if (!capped.brep) return;
    const auto t0 = std::chrono::steady_clock::now();
    dn::UnrollAllResult r = dn::unrollBrep(*capped.brep, {}, false, 0.001);
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    std::printf("    %zu pieces, %d refused, stretch %g, %.0f ms\n", r.pieces.size(), r.refused, r.stretch, ms);
    CHECK(r.refused == 0);
    CHECK(!r.pieces.empty());
    CHECK(r.stretch < 1e-3);
    CHECK(std::abs(r.areaAfter - r.areaBefore) < 1e-3 * r.areaBefore);
    CHECK(ms < 1000);
}

// wd-2, wd-3: a framed mesh smoothed has small faces folded right back onto their neighbour at the rims. There the faces'
// normals cancel, the point's direction lay in both faces, and the wall was near 0 whatever the distance.
TEST(nodegap_thicken_folded_rim)
{
    dn::PolyMesh pm;
    for (int i = 0; i <= 4; ++i) pm.v.push_back(ON_3dPoint(i, 0, 0)), pm.v.push_back(ON_3dPoint(i, 1, 0));
    for (int i = 0; i < 4; ++i) pm.f.push_back({2 * i, 2 * i + 2, 2 * i + 3, 2 * i + 1});
    // The rim at x = 4 turned back over the last face (a hair above it), then forward again (a Z fold).
    pm.v.push_back(ON_3dPoint(3.9, 0, 0.001));
    pm.v.push_back(ON_3dPoint(3.9, 1, 0.001));
    pm.v.push_back(ON_3dPoint(5, 0, 0.002));
    pm.v.push_back(ON_3dPoint(5, 1, 0.002));
    pm.f.push_back({8, 10, 11, 9});
    pm.f.push_back({10, 12, 13, 11});
    pm.resetParents();
    for (double dist : {0.2, 1.0}) {
        dn::ThickenReport r;
        const dn::PolyMesh out = dn::thicken(pm, {dist}, false, &r);
        std::printf("    distance %g: %d thin places (thinnest %g), %d points given their neighbours' direction\n", dist, r.thinPlaces, r.thinnestWall, r.refolded);
        CHECK(r.thinPlaces == 0);
        CHECK(r.refolded == 4);
        // The fold's points move up with the strip.
        CHECK(std::abs(out.v[8].z - out.v[pm.v.size() + 8].z) > 0.9 * dist);
    }
}

// 8-7 with curved guides (the course example's guides bent 3 to the side): ribs of the other group nearly meet where they
// cross an end rib, their slots lie nearly on top of each other, and the slivers between them were taken for the region
// cut in pieces. Now dropped: one region out for each in, no warning.
TEST(nodegap_region_slits_curved_guides)
{
    std::ifstream f(std::string(DNURBS_SOURCE_DIR) + "/data/node_examples/course_8_07_egg_crate_notches.dnnodes", std::ios::binary);
    std::stringstream text;
    text << f.rdbuf();
    Session s;
    std::string why;
    CHECK(readGraph(text.str(), s.g, &why));
    s.g.setValue(6, "Y", nums({0, 3, 3, 0}));
    s.g.setValue(8, "X", nums({0, 3, 3, 0}));
    s.run();
    const NodeState& sl = s.st(17);
    CHECK(sl.error.empty());
    CHECK(!anyWarning(sl, "cut in pieces"));
    CHECK(s.count(17, 0) == s.count(15) && s.count(17, 1) == s.count(16));
    std::printf("    %zu + %zu ribs slotted, %zu warnings\n", s.count(17, 0), s.count(17, 1), sl.warnings.size());
}
