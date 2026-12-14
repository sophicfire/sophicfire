// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card N-D of docs/commands/node_editor_gh.md (几何上的问题，节点和命令共用): a surface cut by closed curves inside it or
// by solids crossing it (holes), with the Split command and the nodes x.surface_split / x.split_brep alike; the loop a
// surface and a solid meet in comes out as one closed curve; bounding boxes of flat input; srf.eval's warning outside
// 0 to 1; Delete and ExtractSrf on faces picked beforehand (as MCP select_parts picks them).
#include <cmath>
#include <map>
#include <random>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/SurfaceTools.h"
#include "core/ToolsFiles.h"
#include "core/CommandSchema.h"
#include "core/Measure.h"
#include "core/PartsByIndex.h"
#include "core/nodes/Evaluator.h"
#include "core/nodes/NodeKinds.h"
#include "testing.h"

using namespace dn;
using namespace dn::nodes;

namespace {

Data N(double d) { return {Value::number(d)}; }
Data B(bool b) { return {Value::boolean(b)}; }
Data G(ON_Geometry* g) { return {Value::geometry(Value::Geometry(g))}; }
Data GS(const std::vector<ON_Geometry*>& gs)
{
    Data d;
    for (auto* g : gs) d.push_back(Value::geometry(Value::Geometry(g)));
    return d;
}

struct Run {
    std::unique_ptr<Graph> g;
    NodeId id = 0;
    const NodeState* s() const { return g->state(id); }
    const Data& out(size_t o) const { return s()->outputs[o]; }
    const ON_Geometry* geo(size_t o, size_t i = 0) const { return out(o)[i].asGeometry()->get(); }
    bool warned(const char* words) const
    {
        for (const auto& w : s()->warnings)
            if (w.find(words) != std::string::npos) return true;
        return false;
    }
};

Document& model()
{
    static Document d;
    return d;
}

Run run(const char* key, std::map<std::string, Data> set)
{
    Run r;
    r.g = std::make_unique<Graph>();
    Evaluator ev(*r.g);
    EvalContext ctx;
    ctx.model = &model();
    r.id = r.g->add(key);
    CHECK(r.id);
    for (auto& [n, d] : set) CHECK(r.g->setValue(r.id, n, d));
    ev.runAll(ctx);
    if (r.s() && !r.s()->error.empty()) std::printf("  %s: %s\n", key, r.s()->error.c_str());
    for (const auto& w : r.s()->warnings) std::printf("  %s warning: %s\n", key, w.c_str());
    return r;
}

bool near(double a, double b, double rel) { return std::abs(a - b) <= rel * std::max(1.0, std::abs(b)); }

// A gently curved surface 0..W x 0..H, z = A sin(x / 12) cos(y / 15): no face of it is flat.
const double W = 60, H = 40, A = 4;
double heightAt(double x, double y) { return A * std::sin(x / 12) * std::cos(y / 15); }
std::unique_ptr<ON_Brep> wavy()
{
    ON_NurbsSurface s(3, false, 4, 4, 13, 9);
    for (int i = 0; i < 13; ++i)
        for (int j = 0; j < 9; ++j) {
            const double x = W * i / 12, y = H * j / 8;
            s.SetCV(i, j, ON_3dPoint(x, y, heightAt(x, y)));
        }
    s.MakeClampedUniformKnotVector(0, 1);
    s.MakeClampedUniformKnotVector(1, 1);
    auto b = std::make_unique<ON_Brep>();
    ON_Surface* srf = new ON_NurbsSurface(s);
    b->Create(srf);
    return b;
}

// A closed curve lying on `face`: a polygon round (cx, cy) in the surface's own (u, v), each corner on the surface.
ON_Curve* loopOn(const ON_BrepFace& f, double cu, double cv, double r, int sides, double turn = 0)
{
    ON_3dPointArray pts;
    for (int k = 0; k <= sides; ++k) {
        const double a = turn + 2 * ON_PI * (k % sides) / sides;
        const double u = f.Domain(0).ParameterAt(cu + r * std::cos(a)), v = f.Domain(1).ParameterAt(cv + r * std::sin(a));
        pts.Append(f.PointAt(u, v));
    }
    return new ON_PolylineCurve(pts);
}

double area(const ON_Geometry* g)
{
    const ON_Brep* b = ON_Brep::Cast(g);
    return b ? brepArea(*b).value : 0;
}
int innerLoops(const ON_Brep& b)
{
    int n = 0;
    for (int i = 0; i < b.m_L.Count(); ++i) n += b.m_L[i].m_type == ON_BrepLoop::inner;
    return n;
}

// Voronoi-like cells: a jittered 6 x 5 grid of convex polygons in (u, v), shrunk so they do not touch.
std::vector<std::vector<ON_2dPoint>> cells(int nu, int nv, unsigned seed)
{
    std::mt19937 rng(seed);
    std::uniform_real_distribution<double> j(-0.18, 0.18), t(0, 2 * ON_PI);
    std::vector<std::vector<ON_2dPoint>> out;
    for (int i = 0; i < nu; ++i)
        for (int k = 0; k < nv; ++k) {
            const double cu = (i + 0.5 + j(rng) * 0.5) / nu, cv = (k + 0.5 + j(rng) * 0.5) / nv;
            const int sides = 5 + int(rng() % 3);
            const double turn = t(rng);
            std::vector<ON_2dPoint> poly;
            for (int s = 0; s < sides; ++s) {
                const double a = turn + 2 * ON_PI * s / sides;
                const double r = 0.3 * (1 + j(rng));
                poly.emplace_back(cu + r / nu * std::cos(a), cv + r / nv * std::sin(a));
            }
            out.push_back(poly);
        }
    return out;
}
ON_Curve* cellOn(const ON_BrepFace& f, const std::vector<ON_2dPoint>& poly)
{
    ON_3dPointArray pts;
    for (size_t k = 0; k <= poly.size(); ++k) {
        const ON_2dPoint& q = poly[k % poly.size()];
        pts.Append(f.PointAt(f.Domain(0).ParameterAt(q.x), f.Domain(1).ParameterAt(q.y)));
    }
    return new ON_PolylineCurve(pts);
}

struct Session {
    Document doc;
    CommandRunner run{doc};
    std::string said;
    CommandFilePlayer player{run};
    Session()
    {
        run.onMessage([this](const std::string& m) { said += m + "\n"; });
        run.onFinished([this](const std::string&) { player.commandEnded(true); });
        run.onCancelled([this](const std::string&) { player.commandEnded(false); });
    }
    // A line as a command file or MCP's run_command gives it: options written Name=Value after the name.
    void line(const std::string& text) { player.play(commandFileLines(text), "test"); }
    void type(std::initializer_list<const char*> in)
    {
        for (const char* t : in) run.typed(t);
    }
    std::vector<ObjectId> breps() const
    {
        std::vector<ObjectId> v;
        for (const auto& o : doc.objects())
            if (ON_Brep::Cast(o.geometry.get())) v.push_back(o.id);
        return v;
    }
};

}  // namespace

// ---- 1. Splitting a surface by closed curves inside it, and by solids crossing it

TEST(nd_split_1_curved_surface_by_closed_curves_command)
{
    Session s;
    auto srf = wavy();
    const ON_BrepFace& f = srf->m_F[0];
    const double before = brepArea(*srf).value;
    const ObjectId target = s.doc.add(*srf);
    std::vector<ObjectId> cutters;
    for (const auto& [u, v] : {std::pair{0.25, 0.3}, std::pair{0.6, 0.6}, std::pair{0.8, 0.25}}) {
        std::unique_ptr<ON_Curve> c(loopOn(f, u, v, 0.08, 7));
        cutters.push_back(s.doc.add(*c));
    }
    s.doc.setSelection({target});
    s.type({"Split"});
    s.doc.setSelection(cutters);
    s.type({""});
    const auto pieces = s.breps();
    if (pieces.size() != 4) std::printf("  split said: %s\n", s.said.c_str());
    CHECK(pieces.size() == 4);  // the surface with three holes, and the three discs
    double total = 0;
    int holes = 0;
    for (ObjectId id : pieces) {
        const auto* b = ON_Brep::Cast(s.doc.find(id)->geometry.get());
        CHECK(b && b->IsValid());
        total += area(b);
        holes += innerLoops(*b);
    }
    CHECK(holes == 3);
    CHECK(near(total, before, 1e-4));
}

TEST(nd_split_2_curved_surface_by_closed_curves_node)
{
    auto srf = wavy();
    const ON_BrepFace& f = srf->m_F[0];
    std::vector<ON_Geometry*> cs;
    for (const auto& [u, v] : {std::pair{0.25, 0.3}, std::pair{0.6, 0.6}}) cs.push_back(loopOn(f, u, v, 0.1, 9));
    const Run r = run("x.surface_split", {{"Surface", G(new ON_Brep(*srf))}, {"Curves", GS(cs)}});
    CHECK(r.out(0).size() == 3);
    double total = 0;
    for (size_t i = 0; i < r.out(0).size(); ++i) total += area(r.geo(0, i));
    CHECK(near(total, brepArea(*srf).value, 1e-4));
}

TEST(nd_split_3_surface_by_solids_command_and_node)
{
    // Upright prisms standing through the wavy surface: each cuts one hole.
    auto srf = wavy();
    std::vector<std::unique_ptr<ON_Brep>> solids;
    for (const auto& [x, y] : {std::pair{15.0, 12.0}, std::pair{40.0, 25.0}}) {
        ON_3dPointArray pts;
        for (int k = 0; k <= 6; ++k) {
            const double a = 2 * ON_PI * (k % 6) / 6;
            pts.Append(ON_3dPoint(x + 5 * std::cos(a), y + 5 * std::sin(a), -10));
        }
        ON_PolylineCurve hex(pts);
        std::string why;
        auto solid = extrudeCurve(hex, ON_3dVector(0, 0, 20), true, 0.001, why);
        CHECK(solid && solid->IsSolid());
        solids.push_back(std::move(solid));
    }
    // The command.
    {
        Session s;
        const ObjectId target = s.doc.add(*srf);
        std::vector<ObjectId> cutters;
        for (const auto& b : solids) cutters.push_back(s.doc.add(*b));
        s.doc.setSelection({target});
        s.type({"Split"});
        s.doc.setSelection(cutters);
        s.type({""});
        int holes = 0, pieces = 0;
        for (ObjectId id : s.breps()) {
            const auto* b = ON_Brep::Cast(s.doc.find(id)->geometry.get());
            if (b->IsSolid()) continue;  // the cutters stay
            ++pieces;
            holes += innerLoops(*b);
        }
        if (pieces != 3) std::printf("  split by solids said: %s\n", s.said.c_str());
        CHECK(pieces == 3 && holes == 2);
    }
    // The node.
    {
        std::vector<ON_Geometry*> cs;
        for (const auto& b : solids) cs.push_back(new ON_Brep(*b));
        const Run r = run("x.split_brep", {{"Polysurface", G(new ON_Brep(*srf))}, {"Cutters", GS(cs)}});
        CHECK(r.out(0).size() == 3);
        int holes = 0;
        for (size_t i = 0; i < r.out(0).size(); ++i) holes += innerLoops(*ON_Brep::Cast(r.geo(0, i)));
        CHECK(holes == 2);
    }
}

TEST(nd_split_4_brep_brep_loop_is_one_curve)
{
    // A surface and a solid meet in one closed loop: x.brep_brep gives it as one closed curve, not its pieces.
    auto srf = wavy();
    ON_3dPointArray pts;
    for (int k = 0; k <= 5; ++k) {
        const double a = 2 * ON_PI * (k % 5) / 5;
        pts.Append(ON_3dPoint(30 + 6 * std::cos(a), 20 + 6 * std::sin(a), -10));
    }
    ON_PolylineCurve pent(pts);
    std::string why;
    auto solid = extrudeCurve(pent, ON_3dVector(0, 0, 20), true, 0.001, why);
    const Run r = run("x.brep_brep", {{"A", G(new ON_Brep(*srf))}, {"B", G(solid.release())}});
    CHECK(r.out(0).size() == 1);
    const auto* c = r.out(0).empty() ? nullptr : ON_Curve::Cast(r.geo(0));
    CHECK(c && c->IsClosed());
}

TEST(nd_split_5_thirty_voronoi_holes)
{
    // Acceptance row 9: 30 Voronoi-like closed cells on a surface cut 30 holes (the node and the command).
    auto srf = wavy();
    const ON_BrepFace& f = srf->m_F[0];
    const auto polys = cells(6, 5, 7);
    CHECK(polys.size() == 30);
    std::vector<ON_Geometry*> cs;
    for (const auto& p : polys) cs.push_back(cellOn(f, p));
    const Run r = run("x.surface_split", {{"Surface", G(new ON_Brep(*srf))}, {"Curves", GS(cs)}});
    CHECK(r.out(0).size() == 31);
    int holes = 0;
    double total = 0;
    for (size_t i = 0; i < r.out(0).size(); ++i) {
        const auto* b = ON_Brep::Cast(r.geo(0, i));
        CHECK(b && b->IsValid());
        holes += innerLoops(*b);
        total += area(b);
    }
    CHECK(holes == 30);
    CHECK(near(total, brepArea(*srf).value, 1e-4));
}

// ---- 2. Bounding boxes of flat input

TEST(nd_bbox_1_flat_input_gives_a_rectangle)
{
    // Flat curves in the XY plane: srf.bbox gives each its rectangle; sf.bbox_plane one rectangle round them all.
    auto* a = new ON_ArcCurve(ON_Circle(ON_3dPoint(0, 0, 0), 2));
    auto* b = new ON_LineCurve(ON_3dPoint(5, 1, 0), ON_3dPoint(9, 4, 0));
    const Run one = run("srf.bbox", {{"Geometry", G(a)}});
    CHECK(one.out(0).size() == 1);
    const auto* r = one.out(0).empty() ? nullptr : ON_Curve::Cast(one.geo(0));
    CHECK(r && r->IsClosed() && std::abs(r->BoundingBox().Diagonal().Length() - std::sqrt(32.0)) < 1e-6);
    const Run all = run("sf.bbox_plane", {{"Content", GS({new ON_ArcCurve(ON_Circle(ON_3dPoint(0, 0, 0), 2)), b})}, {"Union", B(true)}});
    CHECK(all.out(0).size() == 1);
    const auto* u = all.out(0).empty() ? nullptr : ON_Curve::Cast(all.geo(0));
    CHECK(u && u->IsClosed());
    if (u) {
        const ON_BoundingBox bb = u->BoundingBox();
        CHECK(bb.m_min.DistanceTo(ON_3dPoint(-2, -2, 0)) < 1e-6 && bb.m_max.DistanceTo(ON_3dPoint(9, 4, 0)) < 1e-6);
    }
    // A flat surface standing upright (in XZ): its rectangle too, not nothing.
    ON_PlaneSurface ps(ON_Plane(ON_3dPoint(0, 3, 0), ON_3dVector::YAxis));
    ps.SetExtents(0, ON_Interval(0, 4), true);
    ps.SetExtents(1, ON_Interval(0, 2), true);
    const Run up = run("sf.bbox_plane", {{"Content", G(ps.BrepForm())}, {"Union", B(false)}});
    CHECK(up.out(0).size() == 1);
    // A solid still gives a box solid.
    const Run solid = run("sf.bbox_plane", {{"Content", G(ON_BrepSphere(ON_Sphere(ON_3dPoint::Origin, 1)))}});
    CHECK(solid.out(0).size() == 1 && ON_Brep::Cast(solid.geo(0)) && ON_Brep::Cast(solid.geo(0))->IsSolid());
}

// ---- 3. srf.eval outside 0 to 1

TEST(nd_eval_1_outside_the_surface_warns)
{
    auto srf = wavy();
    const Run inside = run("srf.eval", {{"Surface", G(new ON_Brep(*srf))}, {"U", N(0.3)}, {"V", N(1)}});
    CHECK(inside.s()->warnings.empty());
    const Run outside = run("srf.eval", {{"Surface", G(new ON_Brep(*srf))}, {"U", Data{Value::number(0.5), Value::number(1.2), Value::number(-0.1)}}});
    CHECK(outside.out(0).size() == 3);
    CHECK(outside.warned("extended past its edge"));
    size_t said = 0;
    for (const auto& w : outside.s()->warnings) said += w.find("extended past its edge") != std::string::npos;
    CHECK(said == 1);  // once, not per item
}

// ---- 4. Delete and ExtractSrf on faces picked beforehand (MCP select_parts)

TEST(nd_parts_1_delete_picked_faces)
{
    Session s;
    s.type({"Box", "0,0,0", "10,10,0", "5"});
    const ObjectId box = s.breps().at(0);
    CHECK(selectParts(s.doc, box, {0, 1}, true, "set").empty());
    s.type({"Delete"});
    const auto* b = ON_Brep::Cast(s.doc.find(box) ? s.doc.find(box)->geometry.get() : nullptr);
    CHECK(b && b->m_F.Count() == 4 && !b->IsSolid());
    CHECK(s.said.find("2 faces deleted") != std::string::npos);
    CHECK(s.doc.faceParts().empty() && s.breps().size() == 1);
}

TEST(nd_parts_2_extractsrf_uses_picked_faces)
{
    Session s;
    s.type({"Box", "0,0,0", "10,10,0", "5"});
    const ObjectId box = s.breps().at(0);
    CHECK(selectParts(s.doc, box, {2}, true, "set").empty());
    s.type({"ExtractSrf"});
    CHECK(!s.run.active());  // ran at once on the picked face
    CHECK(s.breps().size() == 2);
    CHECK(ON_Brep::Cast(s.doc.find(box)->geometry.get())->m_F.Count() == 5);
    // With an option typed after the name: Copy=Yes leaves the box whole.
    CHECK(selectParts(s.doc, box, {0}, true, "set").empty());
    s.line("ExtractSrf Copy=Yes");
    if (s.run.active() || s.breps().size() != 3) std::printf("  ExtractSrf Copy=Yes said: %s (prompt %s)\n", s.said.c_str(), s.run.promptLine().c_str());
    CHECK(!s.run.active());
    CHECK(s.breps().size() == 3 && ON_Brep::Cast(s.doc.find(box)->geometry.get())->m_F.Count() == 5);
}

// ---- 5. File commands that only read a file run at Full without asking

TEST(nd_files_1_reading_commands)
{
    for (const char* n : {"Open", "-Open", "Import", "_Import", "Insert", "ImportLayout", "ImportAnnotationStyles"}) CHECK(fileCommandOnlyReads(n));
    for (const char* n : {"Save", "SaveAs", "Export", "-Export", "ExportAll", "Print", "OptionsImport", "New", "Close"}) CHECK(!fileCommandOnlyReads(n));
}
