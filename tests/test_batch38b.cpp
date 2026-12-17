// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 38B (docs/commands/batch38_nodes_from_gh.md): geometry nodes and performance found missing when the user's own
// Grasshopper definitions were built again with DNURBS's nodes. Arc-length division no longer quadratic in the curve's
// spans (and its results the same to the last bit), Closest Point on Surface for many points, Points in Region, Divide
// Triangles, the Geometry container, e as a variable in Evaluate, bake to a chosen layer and colour, and the Load's rise
// proportional to the load with springs of rest length 0.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <functional>
#include <memory>

#include "core/CurveMath.h"
#include "core/Document.h"
#include "core/Interrupt.h"
#include "core/PointsFromObjects.h"
#include "core/nodes/Bake.h"
#include "core/nodes/Evaluator.h"
#include "core/nodes/Expression.h"
#include "core/nodes/KindsMathsSets.h"
#include "core/nodes/ModelContent.h"
#include "testing.h"
#include "timing.h"

using namespace dn::nodes;

namespace {

Data N(double v) { return {Value::number(v)}; }
Data I(long long v) { return {Value::integer(v)}; }
Data G(ON_Geometry* g) { return {Value::geometry(Value::Geometry(g))}; }
Data Pts(const std::vector<ON_3dPoint>& p)
{
    Data d;
    for (const auto& x : p) d.push_back(Value::point(x));
    return d;
}

// One node of a kind, its inputs set, run on its own.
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
        return s && o >= 0 && size_t(o) < s->outputs.size() ? s->outputs[size_t(o)] : none;
    }
    std::string error()
    {
        ev.runAll(ctx);
        const NodeState* s = g.state(id);
        return s ? s->error : std::string();
    }
};

// A curve of many spans, wavy in 3D (as a curve fitted through a wall's points is).
ON_NurbsCurve wavy(int spans)
{
    ON_NurbsCurve c(3, false, 4, spans + 3);
    for (int i = 0; i < c.KnotCount(); ++i) c.SetKnot(i, double(std::clamp(i - 2, 0, spans)));
    for (int i = 0; i < c.CVCount(); ++i)
        c.SetCV(i, ON_3dPoint(10.0 * i, 3 * std::sin(0.7 * i), 1.5 * std::cos(0.3 * i)));
    return c;
}

// parametersAtLengths as it was before card 38B (every length measured with arcLength, which samples the whole curve).
std::vector<double> oldParametersAtLengths(const ON_Curve& c, const std::vector<double>& lengths)
{
    const ON_Interval d = c.Domain();
    std::vector<double> ts;
    {
        const int spans = c.SpanCount();
        std::vector<double> knots(size_t(std::max(spans, 0) + 1));
        if (spans > 0 && c.GetSpanVector(knots.data())) {
            ts.push_back(knots[0]);
            for (int s = 0; s < spans; ++s)
                for (int i = 1; i <= 8; ++i) ts.push_back(knots[size_t(s)] + (knots[size_t(s) + 1] - knots[size_t(s)]) * i / 8);
        }
    }
    if (ts.empty() || ts.front() > d.Min()) ts.insert(ts.begin(), d.Min());
    if (ts.back() < d.Max()) ts.push_back(d.Max());
    std::vector<double> acc = {0};
    for (size_t i = 1; i < ts.size(); ++i) acc.push_back(acc.back() + dn::arcLength(c, ts[i - 1], ts[i]));
    const double total = acc.back();
    std::vector<double> out;
    for (double want : lengths) {
        if (want <= 0) {
            out.push_back(d.Min());
            continue;
        }
        if (want >= total) {
            out.push_back(d.Max());
            continue;
        }
        const size_t k = size_t(std::upper_bound(acc.begin(), acc.end(), want) - acc.begin());
        const double a = ts[k - 1], b = ts[k], base = acc[k - 1];
        double lo = a, hi = b;
        for (int it = 0; it < 20; ++it) {
            const double m = 0.5 * (lo + hi);
            if (base + dn::arcLength(c, a, m) < want) lo = m;
            else hi = m;
        }
        double t = 0.5 * (lo + hi);
        for (int it = 0; it < 6; ++it) {
            const double speed = c.DerivativeAt(t).Length();
            if (!(speed > 0)) break;
            const double next = std::clamp(t - (base + dn::arcLength(c, a, t) - want) / speed, a, b);
            if (std::abs(next - t) <= 1e-15 * std::max(1.0, std::abs(t))) break;
            t = next;
        }
        out.push_back(t);
    }
    return out;
}

double msOf(const std::function<void()>& f)
{
    const auto t0 = std::chrono::steady_clock::now();
    f();
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
}

}  // namespace

// The arc-length fix: the same parameters to the last bit as before, and no longer quadratic in the spans.
TEST(batch38b_arc_length_same_and_linear)
{
    const ON_NurbsCurve c = wavy(300);
    const double total = dn::arcLength(c, c.Domain().Min(), c.Domain().Max());
    std::vector<double> want;
    for (int i = 0; i <= 300; ++i) want.push_back(total * i / 300.0);
    std::vector<double> now, before;
    double tNew = 1e300, tOld = 1e300;  // the best of three each: a shared machine's moments of other work left out
    for (int k = 0; k < 3; ++k) {
        tNew = std::min(tNew, msOf([&] { now = dn::parametersAtLengths(c, want); }));
        tOld = std::min(tOld, msOf([&] { before = oldParametersAtLengths(c, want); }));
    }
    CHECK(now.size() == before.size());
    bool same = now.size() == before.size();
    for (size_t i = 0; same && i < now.size(); ++i) same = now[i] == before[i];
    CHECK(same);
    // Each parameter lies at its length.
    double worst = 0;
    for (size_t i = 1; i + 1 < now.size(); i += 37) worst = std::max(worst, std::abs(dn::arcLength(c, c.Domain().Min(), now[i]) - want[i]));
    CHECK(worst < 1e-6 * total);
    std::printf("  300 spans, 301 lengths: %.1f ms now, %.1f ms before\n", tNew, tOld);
    CHECK(tNew * 4 < tOld);  // about ten times; the old way's time varies from run to run with the machine
    // Doubling the spans (and the lengths) about doubles the time, not four times it.
    const ON_NurbsCurve c2 = wavy(1200), c4 = wavy(2400);
    auto timed = [](const ON_NurbsCurve& k) {
        const double len = dn::arcLength(k, k.Domain().Min(), k.Domain().Max());
        std::vector<double> w;
        for (int i = 0; i <= k.SpanCount(); ++i) w.push_back(len * i / k.SpanCount());
        double best = 1e300;
        for (int r = 0; r < 3; ++r) best = std::min(best, msOf([&] { (void)dn::parametersAtLengths(k, w); }));
        return best;
    };
    const double a = timed(c2), b = timed(c4);
    std::printf("  1200 spans %.1f ms, 2400 spans %.1f ms (ratio %.2f)\n", a, b, b / a);
    CHECK(b < 3.0 * a);
}

// Point along Curve (crv.eval.length) on a long fitted curve, as the brick wall graph uses it: quick now.
TEST(batch38b_point_along_curve_nodes)
{
    One e("crv.eval.length");
    std::vector<double> ls;
    Data lengths;
    for (int i = 0; i < 1000; ++i) lengths.push_back(Value::number(i / 999.0));
    e.set("Curve", G(new ON_NurbsCurve(wavy(400))));
    e.set("Length", lengths);
    const double ms = msOf([&] { (void)e.out("Point"); });
    std::printf("  Point along Curve, 1000 lengths on 400 spans: %.0f ms\n", ms);
    CHECK(e.out("Point").size() == 1000);
    CHECK(ms < testing::loadScaled(3000));
}

// Closest Point on Surface for 15,500 points: every one computed, the same as one at a time, without memory growing.
TEST(batch38b_closest_point_many)
{
    // A doubly curved surface (as the leaning wall is).
    ON_NurbsSurface s(3, false, 4, 4, 8, 8);
    for (int i = 0; i < 10; ++i) s.SetKnot(0, i, std::clamp(i - 2, 0, 5)), s.SetKnot(1, i, std::clamp(i - 2, 0, 5));
    for (int i = 0; i < 8; ++i)
        for (int j = 0; j < 8; ++j) s.SetCV(i, j, ON_3dPoint(1000.0 * i, 1000.0 * j, 300 * std::sin(0.9 * i) * std::cos(0.7 * j)));
    std::unique_ptr<ON_Brep> b(ON_Brep::New());
    ON_Surface* srf = new ON_NurbsSurface(s);
    b->Create(srf);
    std::vector<ON_3dPoint> pts;
    for (int i = 0; i < 155; ++i)
        for (int j = 0; j < 100; ++j) pts.push_back(ON_3dPoint(7000.0 * i / 154, 7000.0 * j / 99, 200 * std::sin(i * 0.37 + j * 0.11)));
    One c("srf.closest");
    c.set("Point", Pts(pts)).set("Surface", G(new ON_Brep(*b)));
    const double before = dn::processMemoryMB();
    const Data& q = c.out("Point");
    const double grown = dn::processMemoryMB() - before;
    std::printf("  15,500 closest points: memory grew %.0f MB\n", grown);
    CHECK(c.error().empty());
    CHECK(q.size() == pts.size());
    CHECK(grown < 200);
    bool same = q.size() == pts.size();
    for (size_t i = 0; same && i < pts.size(); i += 97) {
        ON_3dPoint one;
        same = dn::closestPointOn(*b, pts[i], one) && q[i].asPoint() && q[i].asPoint()->DistanceTo(one) == 0;
    }
    CHECK(same);
    // The case that failed (2 GB): DNURBS's memory grew while the node ran, for reasons not its own (the editor drew the
    // last results, another thread worked). Its runs hold a few values each, so it is not stopped "at this rate".
    {
        One d("srf.closest");
        d.set("Point", Pts(pts)).set("Surface", G(new ON_Brep(*b)));
        int steps = 0;
        std::vector<char> elsewhere;
        while (d.ev.step(d.ctx)) {
            if (++steps == 20) {
                elsewhere.assign(size_t(300) << 20, 1);  // 300 MB taken by someone else, early in the node's runs
                for (size_t i = 0; i < elsewhere.size(); i += 4096) elsewhere[i] = char(i);
            }
        }
        const NodeState* s = d.g.state(d.id);
        if (s && !s->error.empty()) std::printf("  %s\n", s->error.c_str());
        CHECK(s && s->error.empty() && !s->outputs.empty() && s->outputs[0].size() == pts.size());
    }
}

// What a node's runs hold still stops it early when it would go past the limit: a copy of a big mesh each run.
TEST(batch38b_memory_rate_still_stops_copies)
{
    ON_Mesh big(200000, 100002, false, false);
    for (int i = 0; i < 100002; ++i) big.SetVertex(i, ON_3dPoint(i, i % 7, 0));
    for (int i = 0; i < 100000; ++i) big.SetTriangle(i, i, i + 1, i + 2);
    One c("xf.move");
    Data motions;
    for (int i = 0; i < 2000; ++i) motions.push_back(Value::vector(ON_3dVector(0, 0, i)));
    c.set("Geometry", G(new ON_Mesh(big))).set("Motion", motions);
    const std::string e = c.error();
    std::printf("  %s\n", e.substr(0, 90).c_str());
    CHECK(e.find("at this rate") != std::string::npos || e.find("above the limit") != std::string::npos);
}

TEST(batch38b_points_in_region)
{
    // A closed square curve 0..10 in XY, a box 20..30, an open line along y = 50.
    ON_Polyline sq;
    for (auto p : {ON_3dPoint(0, 0, 0), ON_3dPoint(10, 0, 0), ON_3dPoint(10, 10, 0), ON_3dPoint(0, 10, 0), ON_3dPoint(0, 0, 0)}) sq.Append(p);
    ON_3dPoint corners[8] = {ON_3dPoint(20, 0, -5), ON_3dPoint(30, 0, -5), ON_3dPoint(30, 10, -5), ON_3dPoint(20, 10, -5),
                             ON_3dPoint(20, 0, 5),  ON_3dPoint(30, 0, 5),  ON_3dPoint(30, 10, 5),  ON_3dPoint(20, 10, 5)};
    const std::vector<ON_3dPoint> pts = {ON_3dPoint(5, 5, 3),  ON_3dPoint(15, 5, 0), ON_3dPoint(25, 5, 0), ON_3dPoint(25, 5, 9),
                                         ON_3dPoint(5, 51, 0), ON_3dPoint(5, 55, 0), ON_3dPoint(10.5, 5, 0)};
    auto regions = [&] {
        Data d = G(new ON_PolylineCurve(sq));
        d.push_back(Value::geometry(Value::Geometry(ON_BrepBox(corners))));
        d.push_back(Value::geometry(Value::Geometry(new ON_LineCurve(ON_3dPoint(0, 50, 0), ON_3dPoint(10, 50, 0)))));
        return d;
    };
    {
        One f("pt.in.region");
        f.set("Points", Pts(pts)).set("Regions", regions()).set("Distance", N(2));
        // Inside the square (in its plane, whatever z), inside the box, near the line, near the square's edge.
        const Data& idx = f.out("Indices");
        std::string got;
        for (const Value& v : idx) got += toText(v) + " ";
        CHECK(got == "0 2 4 6 ");
        CHECK(f.out("Outside").size() == 3 && f.out("Pattern").size() == pts.size());
    }
    {
        One f("pt.in.region");
        f.set("Points", Pts(pts)).set("Regions", regions()).set("Distance", N(2)).set("Mode", I(1));  // inside only
        CHECK(f.out("Inside").size() == 2);
        One g("pt.in.region");
        g.set("Points", Pts(pts)).set("Regions", regions()).set("Distance", N(2)).set("Mode", I(2));  // near only
        CHECK(g.out("Inside").size() == 2);  // near the line and the square's edge; (25,5,0) is 5 from the box's faces
    }
    {
        One f("pt.in.region");
        f.set("Points", Pts(pts)).set("Regions", G(new ON_LineCurve(ON_3dPoint(0, 50, 0), ON_3dPoint(10, 50, 0)))).set("Mode", I(1));
        CHECK(!f.error().empty());
    }
}

TEST(batch38b_divide_triangles)
{
    // A 2 x 2 grid of quads: each cut into two triangles, every edge into 3.
    ON_Mesh m(4, 9, false, false);
    for (int j = 0; j < 3; ++j)
        for (int i = 0; i < 3; ++i) m.SetVertex(j * 3 + i, ON_3dPoint(i, j, 0));
    int f = 0;
    for (int j = 0; j < 2; ++j)
        for (int i = 0; i < 2; ++i) m.SetQuad(f++, j * 3 + i, j * 3 + i + 1, (j + 1) * 3 + i + 1, (j + 1) * 3 + i);
    One d("mesh.divide_triangles");
    d.set("Mesh", G(new ON_Mesh(m))).set("Count", I(3));
    const Data& out = d.out("Mesh");
    CHECK(d.error().empty() && out.size() == 1);
    const auto* r = out.empty() ? nullptr : ON_Mesh::Cast(out[0].asGeometry()->get());
    CHECK(r != nullptr);
    if (!r) return;
    // 8 triangles x 9; points: 9 corners + 16 edges x 2 + 8 triangles x 1 inside.
    CHECK(r->FaceCount() == 72);
    CHECK(r->VertexCount() == 9 + 16 * 2 + 8);
    CHECK(d.out("Parents").size() == 72);
    double area = 0;
    for (int i = 0; i < r->FaceCount(); ++i) {
        const ON_MeshFace& F = r->m_F[i];
        area += 0.5 * ON_CrossProduct(ON_3dPoint(r->Vertex(F.vi[1])) - ON_3dPoint(r->Vertex(F.vi[0])),
                                      ON_3dPoint(r->Vertex(F.vi[2])) - ON_3dPoint(r->Vertex(F.vi[0])))
                          .z;
    }
    CHECK(std::abs(area - 4) < 1e-9);  // same area, all facing +z
    CHECK(!One("mesh.divide_triangles").set("Mesh", G(new ON_Mesh(m))).set("Count", I(0)).error().empty());
}

TEST(batch38b_geometry_container)
{
    dn::Document model;
    Graph g;
    Evaluator ev(g);
    EvalContext ctx;
    ctx.model = &model;
    const NodeId circle = g.add("crv.circle"), div = g.add("crv.divide"), box = g.add("geometry");
    CHECK(box);
    g.setValue(div, "Count", {Value::integer(4)});
    CHECK(g.connect(circle, "Circle", div, "Curve"));
    CHECK(g.connect(div, "Points", box, "Geometry"));
    ev.runAll(ctx);
    const NodeState* s = g.state(box);
    CHECK(s && s->error.empty() && s->outputs.size() == 1 && s->outputs[0].size() == 4);
    CHECK(s && s->outputs[0].size() == 4 && s->outputs[0][1].asPoint() != nullptr);
}

TEST(batch38b_expression_e)
{
    // e is a variable of Evaluate; the constant is euler; without a variable e, e is still the constant.
    const auto v = expressionVariables("a*e + euler + pi");
    CHECK((v == std::vector<std::string>{"a", "e"}));
    CHECK(std::abs(*evaluateExpression("e*2", {{"e", 3.0}}) - 6) < 1e-12);
    CHECK(std::abs(*evaluateExpression("euler", {{"e", 3.0}}) - std::exp(1.0)) < 1e-15);
    CHECK(std::abs(*evaluateExpression("e", {}) - std::exp(1.0)) < 1e-15);
    One n("maths.evaluate");
    n.set("Expression", {Value::text("a*e")});
    const NodeKind* k = n.g.kindOf(n.id);
    CHECK(k && k->inputs.size() == 3 && k->inputs[2].name == "e");
    n.set("a", N(2)).set("e", N(5));
    CHECK(n.out("Result").size() == 1 && *n.out("Result")[0].asNumber() == 10);
}

TEST(batch38b_bake_layer_colour)
{
    dn::Document model;
    Graph g;
    Evaluator ev(g);
    EvalContext ctx;
    ctx.model = &model;
    const NodeId circle = g.add("crv.circle");
    ev.runAll(ctx);
    BakePlace place;
    place.layer = "Bricks::Cut";
    place.colour = ON_Color(200, 100, 50);
    const auto r = bakeLinked(g, {circle}, model, {}, false, place);
    CHECK(r.ids.size() == 1);
    const dn::Object* o = r.ids.empty() ? nullptr : model.find(r.ids[0]);
    CHECK(o != nullptr);
    if (!o) return;
    CHECK(model::layerPath(model, o->layer) == "Bricks::Cut");
    CHECK(o->color == ON_Color(200, 100, 50));
    // Without them: the current layer, by layer.
    const auto r2 = bakeLinked(g, {circle}, model, {}, false, {});
    const dn::Object* o2 = r2.ids.empty() ? nullptr : model.find(r2.ids[0]);
    CHECK(o2 && o2->layer == model.currentLayer() && o2->color == ON_Color::UnsetColor);
    // One undo takes the bake and the layer it made away.
    const size_t layers = model.layers().size();
    model.undo();
    model.undo();
    CHECK(model.layers().size() < layers);
}

// The Load's notes: with springs of rest length 0 the rise is proportional to the load.
TEST(batch38b_load_rise_linear)
{
    auto rise = [](double force) {
        dn::Document model;
        Graph g;
        Evaluator ev(g);
        EvalContext ctx;
        ctx.model = &model;
        const NodeId m = g.add("mesh.plane"), sp = g.add("phys.meshsprings"), an = g.add("phys.anchor"), ld = g.add("phys.load"),
                     s = g.add("phys.solver");
        g.setValue(m, "Width Count", {Value::integer(6)});
        g.setValue(m, "Height Count", {Value::integer(6)});
        g.setValue(sp, "Factor", {Value::number(0)});
        g.setValue(ld, "Force", {Value::vector(ON_3dVector(0, 0, force))});
        g.setValue(s, "Iterations", {Value::integer(100000)});
        g.setValue(s, "Threshold", {Value::number(1e-12)});
        g.connect(m, "Mesh", sp, "Mesh");
        g.connect(sp, "Naked", an, "Point");
        g.connect(m, "Mesh", ld, "Points");
        g.connect(sp, "Goals", s, "Goals");
        g.connect(an, "Goal", s, "Goals 2");
        g.connect(ld, "Goal", s, "Goals 3");
        ev.runAll(ctx);
        const NodeState* st = g.state(s);
        double top = 0;
        if (st && !st->outputs.empty())
            for (const Value& v : st->outputs[0])
                if (const auto* gp = v.asGeometry(); gp && *gp)
                    if (const auto* mesh = ON_Mesh::Cast(gp->get())) top = std::max(top, mesh->BoundingBox().m_max.z);
        return top;
    };
    const double a = rise(0.01), b = rise(0.02);
    std::printf("  rise at load 0.01: %.6f, at 0.02: %.6f (ratio %.4f)\n", a, b, b / a);
    CHECK(a > 0);
    CHECK(std::abs(b / a - 2) < 0.01);
}
