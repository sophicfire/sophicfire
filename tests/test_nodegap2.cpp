// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card NODEGAP2 (docs/commands/gh_course_examples.md, section 5): what card NODEGAP left of the course gaps. Plane
// sections that stayed open near a grazing cut (wd-4, seeds 6 and 8), faces that are not developable laid out
// approximately with their stretch said (9-5's twisted lofted unit), panels made flat together (3-5's hexagons),
// Thicken Mesh's thin places in one line with the distance that keeps them full (wd-3, 5-8), a free graph mapper
// curve, packing a step into a subnet, a mesh pyramid, zero-size rectangles made quietly, and Unroll Surface carrying
// the lines drawn on a shape (9-8).
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>

#include "core/Document.h"
#include "core/PolyMesh.h"
#include "core/SurfaceTools.h"
#include "core/Unroll.h"
#include "core/nodes/DataTree.h"
#include "core/nodes/Evaluator.h"
#include "core/nodes/NodeFile.h"
#include "core/nodes/NodeKinds.h"
#include "core/nodes/SpecialInputs.h"
#include "core/nodes/Subnet.h"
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
    std::vector<const ON_Geometry*> geometry(NodeId id, size_t o = 0) const
    {
        std::vector<const ON_Geometry*> out;
        const NodeState* s = g.state(id);
        if (!s || o >= s->outputs.size()) return out;
        for (const Value& v : s->outputs[o])
            if (const auto* gg = v.asGeometry(); gg && *gg) out.push_back(gg->get());
        return out;
    }
    std::vector<double> numbers(NodeId id, size_t o = 0) const
    {
        std::vector<double> out;
        const NodeState* s = g.state(id);
        if (!s || o >= s->outputs.size()) return out;
        for (const Value& v : s->outputs[o])
            if (const auto n = convert(v, Type::Number); n && n->asNumber()) out.push_back(*n->asNumber());
        return out;
    }
};

Data nums(const std::vector<double>& v)
{
    Data d;
    for (double x : v) d.push_back(Value::number(x));
    return d;
}

bool loadExample(Session& s, const char* key)
{
    std::ifstream f(std::string(DNURBS_SOURCE_DIR) + "/data/node_examples/" + key + ".dnnodes", std::ios::binary);
    std::stringstream text;
    text << f.rdbuf();
    std::string why;
    const bool ok = readGraph(text.str(), s.g, &why);
    if (!ok) std::printf("    %s: %s\n", key, why.c_str());
    return ok;
}

bool anyWarning(const NodeState& s, const char* words)
{
    for (const std::string& w : s.warnings)
        if (w.find(words) != std::string::npos) return true;
    return false;
}

}  // namespace

// wd-4: a capped loft of three ellipses cut by 46 planes through the centre in random directions. NODEGAP closed all
// but one section each at seeds 6 and 8 (metres and millimetres alike): a trace stopped early near a grazing cut. Every
// section of seeds 1-20 closes now, in both sizes.
TEST(nodegap2_plane_sections_all_seeds)
{
    for (double unit : {1.0, 1000.0}) {
        int closed = 0, open = 0;
        std::string openAt;
        const auto t0 = std::chrono::steady_clock::now();
        for (int seed = 1; seed <= 20; ++seed) {
            Session s;
            if (!loadExample(s, "course_wd_04_random_plane_sections")) return;
            s.g.remove(16);  // the pipes: not what is measured here
            s.g.setValue(1, "Z", nums({-20 * unit, 0, 20 * unit}));
            s.g.setValue(3, "Radius 1", nums({18 * unit, 30 * unit, 14 * unit}));
            s.g.setValue(3, "Radius 2", nums({12 * unit, 22 * unit, 10 * unit}));
            s.g.setValue(8, "Max", nums({100 * unit}));
            s.g.setValue(8, "Value", nums({75 * unit}));
            s.g.setValue(11, "Seed", {Value::integer(seed)});
            s.run();
            CHECK(s.st(14).error.empty());
            int here = 0;
            for (const ON_Geometry* g : s.geometry(14)) {
                const ON_Curve* c = ON_Curve::Cast(g);
                if (c && c->IsClosed()) ++closed;
                else ++open, ++here;
            }
            if (here) openAt += " seed " + std::to_string(seed) + " (" + std::to_string(here) + ")";
        }
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        std::printf("    unit %g: %d closed, %d open%s, %.0f ms\n", unit, closed, open, openAt.c_str(), ms);
        CHECK(open == 0);
        CHECK(closed >= 20 * 40);
    }
}

// 9-5: a unit lofted straight between a hexagon and a smaller one turned against it, capped: its sides twist, and no
// layout keeps their lengths. They were left out ("3 faces could not be unrolled"); now each is cut into strips that lay
// out nearly unstretched, and the stretch is said.
TEST(nodegap2_unroll_twisted_unit)
{
    for (double turn : {25.0, 45.0}) {
        ON_NurbsSurface side(3, false, 2, 2, 7, 2);
        for (int i = 0; i < 7; ++i) {
            const double a = 2 * ON_PI * (i % 6) / 6, b = a + turn * ON_PI / 180;
            side.SetCV(i, 0, ON_3dPoint(10 * std::cos(a), 10 * std::sin(a), 0));
            side.SetCV(i, 1, ON_3dPoint(4 * std::cos(b), 4 * std::sin(b), 3));
        }
        for (int k = 0; k < side.KnotCount(0); ++k) side.SetKnot(0, k, double(k));
        side.SetKnot(1, 0, 0);
        side.SetKnot(1, 1, 1);
        CHECK(side.IsValid());
        ON_Brep open;
        ON_Surface* srf = new ON_NurbsSurface(side);
        CHECK(open.Create(srf));
        dn::CapResult capped = dn::capPlanarHoles(open, 0.001);
        CHECK(capped.brep && capped.brep->IsSolid());
        if (!capped.brep) return;
        const auto t0 = std::chrono::steady_clock::now();
        dn::UnrollAllResult r = dn::unrollBrep(*capped.brep, {}, false, 0.001, true);
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        std::printf("    turned %g: %zu pieces, %d refused, %d faces cut into %d strips, %d squished, stretch %.4f, %.0f ms\n", turn,
                    r.pieces.size(), r.refused, r.cutFaces, r.strips, r.squished, r.approxStretch, ms);
        CHECK(r.refused == 0);
        CHECK(!r.pieces.empty());
        if (turn > 40) CHECK(r.cutFaces + r.squished > 0);  // at 25 degrees each side still lays out within 0.1 % (no cut)
        CHECK(r.approxStretch < 0.01);
        CHECK(std::abs(r.areaAfter - r.areaBefore) < 0.02 * r.areaBefore);
        CHECK(ms < 60000);  // within a node's time limit (about 4 s alone)
    }
}

// The node says it: pieces, and one warning with the stretch measured.
TEST(nodegap2_unroll_node_warns_stretch)
{
    ON_NurbsSurface hypar(3, false, 2, 2, 2, 2);
    hypar.SetCV(0, 0, ON_3dPoint(0, 0, 0));
    hypar.SetCV(1, 0, ON_3dPoint(10, 0, 0));
    hypar.SetCV(0, 1, ON_3dPoint(0, 10, 0));
    hypar.SetCV(1, 1, ON_3dPoint(10, 10, 8));
    for (int d = 0; d < 2; ++d) hypar.SetKnot(d, 0, 0), hypar.SetKnot(d, 1, 1);
    Session s;
    const NodeId un = s.g.add("flat.unroll");
    s.g.setValue(un, "Shape", {Value::geometry(Value::Geometry(new ON_NurbsSurface(hypar)))});
    s.run();
    for (const std::string& w : s.st(un).warnings) std::printf("    warning: %s\n", w.c_str());
    CHECK(s.st(un).error.empty());
    CHECK(s.count(un) >= 1);
    CHECK(anyWarning(s.st(un), "not developable"));
    CHECK(!anyWarning(s.st(un), "left out"));
}

// 9-8: lines drawn on a shape are laid out with it (Unroll Surface's Curves), and follow their piece through Lay Out
// Flat (Orient from From to To).
TEST(nodegap2_unroll_curves_and_layout_follow)
{
    // A box 10 x 6 x 4 with a line across its top and one down a side.
    const ON_3dPoint corners[8] = {ON_3dPoint(0, 0, 0), ON_3dPoint(10, 0, 0), ON_3dPoint(10, 6, 0), ON_3dPoint(0, 6, 0),
                                   ON_3dPoint(0, 0, 4), ON_3dPoint(10, 0, 4), ON_3dPoint(10, 6, 4), ON_3dPoint(0, 6, 4)};
    std::unique_ptr<ON_Brep> box(ON_BrepBox(corners));
    CHECK(box != nullptr);
    if (!box) return;
    Session s;
    const NodeId un = s.g.add("flat.unroll");
    s.g.setValue(un, "Shape", {Value::geometry(Value::Geometry(box->Duplicate()))});
    s.g.setValue(un, "Curves", {Value::geometry(Value::Geometry(new ON_LineCurve(ON_3dPoint(2, 1, 4), ON_3dPoint(8, 5, 4)))),
                                Value::geometry(Value::Geometry(new ON_LineCurve(ON_3dPoint(3, 0, 1), ON_3dPoint(7, 0, 3))))});
    const NodeId lay = s.g.add("flat.layout");
    CHECK(s.g.connect(un, "Pieces", lay, "Pieces"));
    s.g.setValue(lay, "Plane", {Value::plane(ON_Plane(ON_3dPoint(100, 50, 0), ON_3dVector(0, 1, 0), ON_3dVector(-1, 0, 0)))});
    const NodeId follow = s.g.add("xf.orient");
    CHECK(s.g.connect(un, "Curves", follow, "Geometry"));
    CHECK(s.g.connect(lay, "From", follow, "From"));
    CHECK(s.g.connect(lay, "To", follow, "To"));
    s.run();
    CHECK(s.st(un).error.empty());
    CHECK(s.count(un, 2) == 2);
    // Each laid-out line lies inside the laid-out piece's box, on the sheet's plane.
    const auto pieces = s.geometry(lay), moved = s.geometry(follow);
    CHECK(pieces.size() == 1 && moved.size() == 2);
    if (pieces.size() != 1 || moved.size() != 2) return;
    ON_BoundingBox pb = pieces[0]->BoundingBox();
    pb.m_min -= ON_3dVector(1e-6, 1e-6, 1e-6), pb.m_max += ON_3dVector(1e-6, 1e-6, 1e-6);
    for (const ON_Geometry* g : moved) {
        const ON_BoundingBox lb = g->BoundingBox();
        std::printf("    line laid from (%g, %g, %g) to (%g, %g, %g); piece box (%g, %g) .. (%g, %g)\n", lb.m_min.x, lb.m_min.y, lb.m_min.z,
                    lb.m_max.x, lb.m_max.y, lb.m_max.z, pb.m_min.x, pb.m_min.y, pb.m_max.x, pb.m_max.y);
        CHECK(pb.Includes(lb));
        CHECK(std::abs(lb.m_min.z) < 1e-6 && std::abs(lb.m_max.z) < 1e-6);
        const ON_Curve* c = ON_Curve::Cast(g);
        CHECK(c && std::abs(c->PointAtStart().DistanceTo(c->PointAtEnd()) - (c == ON_Curve::Cast(moved[0]) ? std::sqrt(52.0) : std::sqrt(20.0))) < 1e-3);
    }
}

// 3-5: hexagon cells on a curved surface are not flat. Planarize Panels moves their shared corners together until each
// is flat, and says how flat and how far they moved.
TEST(nodegap2_planarize_hexagons)
{
    Session s;
    if (!loadExample(s, "course_3_05_diamond_and_hexagon_panels")) return;
    NodeId flat = 0;
    for (const Node& n : s.g.nodes())
        if (n.kind == "panel.planarize") flat = n.id;
    CHECK(flat != 0);
    if (!flat) return;
    s.run();
    const NodeState& st = s.st(flat);
    for (const std::string& w : st.warnings) std::printf("    warning: %s\n", w.c_str());
    CHECK(st.error.empty());
    const auto dev = s.numbers(flat, 2), moved = s.numbers(flat, 3), worst = s.numbers(flat, 4);
    double most = 0, went = 0;
    for (double d : dev) most = std::max(most, d);
    for (double d : moved) went = std::max(went, d);
    std::printf("    %zu panels, %zu surfaces; flat to %g, corners moved up to %g\n", s.count(flat, 0), s.geometry(flat, 1).size(), most, went);
    CHECK(s.count(flat, 0) == 116);
    CHECK(s.geometry(flat, 1).size() == 116);
    CHECK(worst.size() == 1 && worst[0] <= 0.01);
    CHECK(went > 0 && went < 3);
}

// wd-3, 5-8: Thicken Mesh on frames of narrow members with sharp folds: one line with the count, the thinnest and the
// distance that keeps the held-back places full.
TEST(nodegap2_thicken_one_line)
{
    Session s;
    if (!loadExample(s, "course_5_08_subd_frame_triangle")) return;
    s.g.setValue(11, "Value", nums({1}));
    s.run();
    const NodeState& st = s.st(12);
    for (const std::string& w : st.warnings) std::printf("    warning: %s\n", w.c_str());
    CHECK(st.error.empty());
    int thin = 0;
    for (const std::string& w : st.warnings) thin += w.find("thin places") != std::string::npos;
    CHECK(thin == 1);
    CHECK(anyWarning(st, "at most"));
}

// 1-5: a graph mapper curve through points a person places.
TEST(nodegap2_graph_mapper_free)
{
    namespace sp = dn::nodes::special;
    const std::vector<double> p = {0, 0, 0.5, 1, 1, 0.2};
    CHECK(std::abs(sp::graphValue("free", p, 0) - 0) < 1e-9);
    CHECK(std::abs(sp::graphValue("free", p, 0.5) - 1) < 1e-9);
    CHECK(std::abs(sp::graphValue("free", p, 1) - 0.2) < 1e-9);
    // No swinging past the points (monotone between them).
    for (int i = 0; i <= 100; ++i) {
        const double y = sp::graphValue("free", p, i / 100.0);
        CHECK(y >= -1e-9 && y <= 1 + 1e-9);
    }
    std::vector<double> out;
    std::string why;
    CHECK(sp::graphFromPoints("free", {}, "0,0; 0.3,0.8; 0.7,0.6; 1,1", out, why));
    CHECK(out.size() == 8);
    CHECK(sp::readParams("free", sp::paramsText(out)).size() == 8);
    CHECK(sp::addGraphPoint(out, 0.5, 0.5).size() == 10);
    CHECK(sp::removeGraphPoint(out, 1).size() == 6);
    CHECK(sp::graphHandles("free", out).size() == 4);
    Session s;
    const NodeId gm = s.g.add("input.graphmapper");
    s.g.setProp(gm, "graph.type", "free");
    s.g.setProp(gm, "graph.params", "0,0,0.5,1,1,0.2");
    s.g.setValue(gm, "Values", nums({0.25, 0.5, 0.75}));
    s.run();
    CHECK(s.st(gm).error.empty());
    const auto ys = s.numbers(gm);
    CHECK(ys.size() == 3 && std::abs(ys[1] - 1) < 1e-9 && ys[0] > 0 && ys[0] < 1);
}

// 5-1: a pyramid mesh in one node.
TEST(nodegap2_mesh_pyramid)
{
    for (bool base : {false, true}) {
        Session s;
        const NodeId py = s.g.add("mesh.pyramid");
        s.g.setValue(py, "Sides", {Value::integer(6)});
        s.g.setValue(py, "Base", {Value::boolean(base)});
        s.run();
        CHECK(s.st(py).error.empty());
        const auto g = s.geometry(py);
        const ON_Mesh* m = g.empty() ? nullptr : ON_Mesh::Cast(g[0]);
        CHECK(m != nullptr);
        if (!m) continue;
        std::printf("    base %d: %d points, %d faces, closed %d\n", int(base), m->VertexCount(), m->FaceCount(), int(m->IsClosed()));
        CHECK(m->FaceCount() == (base ? 12 : 6));  // the hexagon base as six triangles round its middle
        CHECK(m->IsClosed() == base);
    }
}

// 1-10, 1-11: an attractor right on a grid point gives a rectangle of size 0: nothing there, quietly.
TEST(nodegap2_zero_rectangle_quiet)
{
    Session s;
    const NodeId r = s.g.add("curve.rect");
    s.g.setValue(r, "X Size", nums({1, 0, 2}));
    s.g.setValue(r, "Y Size", nums({1, 1, 0}));
    s.run();
    for (const std::string& w : s.st(r).warnings) std::printf("    warning: %s\n", w.c_str());
    CHECK(s.st(r).error.empty());
    CHECK(s.st(r).warnings.empty());
    CHECK(s.geometry(r).size() == 1);
    CHECK(s.count(r) == 3);  // the empty items keep the list in step
    Session t;
    const NodeId q = t.g.add("curve.rect");
    t.g.setValue(q, "X Size", nums({-1}));
    t.run();
    CHECK(!t.st(q).error.empty() || !t.st(q).warnings.empty());
}
