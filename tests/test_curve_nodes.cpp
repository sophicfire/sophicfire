// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Batch 24 card I (docs/commands/curve_nodes.md): the curve nodes that cover Grasshopper's Curve tab. Every "curve."
// kind is run at least once with a numeric check; the chain points -> interpolate -> divide by distance -> perp frames
// -> circles -> Loft (the command node) is run end to end; the last test checks every kind has its words, sentence and
// sub-group, and was run here.
#include <algorithm>
#include <cmath>
#include <fstream>
#include <set>
#include <sstream>

#include "core/CurveMath.h"
#include "core/Document.h"
#include "core/nodes/CommandNodes.h"
#include "core/nodes/Evaluator.h"
#include "core/nodes/KindsCurveMore.h"
#include "testing.h"

using namespace dn::nodes;

namespace {

std::set<std::string>& ran()
{
    static std::set<std::string> s;
    return s;
}

struct One {
    dn::Document model;
    Graph g;
    Evaluator ev{g};
    EvalContext ctx;
    NodeId id = 0;
    bool done = false;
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
        done = false;
        return *this;
    }
    void run()
    {
        if (!done) ev.runAll(ctx);
        done = true;
    }
    const Data& out(const char* output)
    {
        run();
        static const Data none;
        const NodeKind* k = g.kindOf(id);
        const int o = k ? k->outputIndex(output) : -1;
        if (o < 0) std::printf("  no output %s\n", output);
        CHECK(o >= 0);
        const NodeState* s = g.state(id);
        return s && o >= 0 && size_t(o) < s->outputs.size() ? s->outputs[size_t(o)] : none;
    }
    double num(const char* output, size_t i = 0)
    {
        const Data& d = out(output);
        if (i >= d.size()) return NAN;
        const auto c = convert(d[i], Type::Number);
        return c ? *c->asNumber() : NAN;
    }
    ON_3dPoint pt(const char* output, size_t i = 0)
    {
        const Data& d = out(output);
        if (i >= d.size()) return ON_3dPoint::UnsetPoint;
        const auto c = convert(d[i], Type::Point);
        return c ? *c->asPoint() : ON_3dPoint::UnsetPoint;
    }
    ON_Plane plane(const char* output, size_t i = 0)
    {
        const Data& d = out(output);
        return i < d.size() && d[i].asPlane() ? *d[i].asPlane() : ON_Plane::UnsetPlane;
    }
    const ON_Curve* crv(const char* output, size_t i = 0)
    {
        const Data& d = out(output);
        if (i >= d.size()) return nullptr;
        const auto* g2 = d[i].asGeometry();
        return g2 && *g2 ? ON_Curve::Cast(g2->get()) : nullptr;
    }
    double len(const char* output, size_t i = 0)
    {
        const ON_Curve* c = crv(output, i);
        double l = NAN;
        if (c) l = dn::arcLength(*c, c->Domain()[0], c->Domain()[1]);
        return l;
    }
    size_t count(const char* output) { return out(output).size(); }
    std::string error()
    {
        run();
        const NodeState* s = g.state(id);
        return s ? s->error : std::string();
    }
};

// A point written {x, y, z} in the checks below.
struct Pt {
    double x = 0, y = 0, z = 0;
    Pt(double x_, double y_, double z_ = 0) : x(x_), y(y_), z(z_) {}
    Pt(const ON_3dPoint& p) : x(p.x), y(p.y), z(p.z) {}
    operator ON_3dPoint() const { return ON_3dPoint(x, y, z); }
};

Data N(double v) { return {Value::number(v)}; }
Data I(long long v) { return {Value::integer(v)}; }
Data B(bool v) { return {Value::boolean(v)}; }
Data P(double x, double y, double z = 0) { return {Value::point(ON_3dPoint(x, y, z))}; }
Data V(double x, double y, double z = 0) { return {Value::vector(ON_3dVector(x, y, z))}; }
Data PL(const ON_Plane& p) { return {Value::plane(p)}; }
Data Ns(std::initializer_list<double> l)
{
    Data d;
    for (double v : l) d.push_back(Value::number(v));
    return d;
}
Data Ps(std::initializer_list<Pt> l)
{
    Data d;
    for (const auto& p : l) d.push_back(Value::point(ON_3dPoint(p)));
    return d;
}
Data G(ON_Geometry* g) { return {Value::geometry(Value::Geometry(g))}; }
Data circle(double r, Pt c = Pt(0, 0, 0)) { return G(new ON_ArcCurve(ON_Circle(ON_Plane(ON_3dPoint(c), ON_3dVector::ZAxis), r))); }
Data line(Pt a, Pt b) { return G(new ON_LineCurve(ON_3dPoint(a), ON_3dPoint(b))); }
Data polyline(std::initializer_list<Pt> l, bool closed = false)
{
    ON_Polyline pl;
    for (const auto& p : l) pl.Append(ON_3dPoint(p));
    if (closed) pl.Append(ON_3dPoint(*l.begin()));
    return G(new ON_PolylineCurve(pl));
}
Data square(double s) { return polyline({{0, 0, 0}, {s, 0, 0}, {s, s, 0}, {0, s, 0}}, true); }
Data planeSurface(double s)
{
    ON_PlaneSurface* ps = new ON_PlaneSurface(ON_Plane::World_xy);
    ps->SetExtents(0, ON_Interval(0, s), true);
    ps->SetExtents(1, ON_Interval(0, s), true);
    return G(ps);
}
// A smooth wavy curve through points (for frames, curvature and division).
Data wave()
{
    const ON_3dPoint p[5] = {ON_3dPoint(0, 0, 0), ON_3dPoint(3, 2, 0), ON_3dPoint(6, 0, 1), ON_3dPoint(9, -2, 0), ON_3dPoint(12, 0, 0)};
    ON_NurbsCurve* c = ON_NurbsCurve::New(3, false, 4, 5);
    const double k[] = {0, 0, 0, 1, 2, 2, 2};
    for (int i = 0; i < 7; ++i) c->m_knot[i] = k[i];
    for (int i = 0; i < 5; ++i) c->SetCV(i, p[i]);
    return G(c);
}

bool near(double a, double b, double e = 1e-6) { return std::abs(a - b) <= e; }
bool near(const ON_3dPoint& a, Pt b, double e = 1e-6) { return a.IsValid() && a.DistanceTo(ON_3dPoint(b)) <= e; }

}  // namespace

TEST(curve_nodes_analysis)
{
    {
        One k("curve.center");
        k.set("Arc", circle(3, {1, 2, 0}));
        CHECK(near(k.pt("Center"), {1, 2, 0}) && near(k.num("Radius"), 3));
    }
    {
        One k("curve.closed");
        k.set("Curve", circle(1));
        CHECK(k.num("Closed") == 1);
        One o("curve.closed");
        o.set("Curve", line({0, 0, 0}, {1, 0, 0}));
        CHECK(o.num("Closed") == 0 && o.num("Periodic") == 0);
    }
    {
        One k("curve.planar");
        k.set("Curve", circle(2));
        CHECK(k.num("Planar") == 1 && near(k.num("Deviation"), 0));
        One w("curve.planar");
        w.set("Curve", wave());
        CHECK(w.num("Planar") == 0 && w.num("Deviation") > 0.1);
    }
    {
        One k("curve.contains");
        k.set("Curve", square(2)).set("Point", P(1, 1, 5));
        CHECK(k.num("Relationship") == 1 && near(k.pt("Point"), {1, 1, 0}));
        k.set("Point", P(3, 1));
        CHECK(k.num("Relationship") == 0);
        k.set("Point", P(2, 1));
        CHECK(k.num("Relationship") == 2);
        One m("curve.contains.many");
        Data both = square(2);
        both.push_back(circle(1, {10, 0, 0})[0]);
        m.set("Curves", both).set("Point", P(10.5, 0));
        CHECK(m.num("Relationship") == 1 && m.num("Index") == 1);
    }
    {
        One k("curve.cpoints");
        k.set("Curve", wave());
        CHECK(k.count("Points") == 5 && near(k.pt("Points", 1), {3, 2, 0}) && near(k.num("Weights"), 1) && k.count("Knots") == 7);
        One p("curve.cpolygon");
        p.set("Curve", wave());
        CHECK(p.count("Points") == 5 && p.crv("Polygon") && p.len("Polygon") > 12);
    }
    {
        One k("curve.curvature");
        k.set("Curve", circle(4)).set("Parameter", N(0.3));
        CHECK(near(k.num("Radius"), 4, 1e-9));
        const ON_3dVector kv = *k.out("Curvature")[0].asVector();
        CHECK(near(kv.Length(), 0.25, 1e-9));
        const ON_Curve* cc = k.crv("Circle");
        ON_Arc arc;
        CHECK(cc && cc->IsArc(nullptr, &arc, 1e-9) && near(arc.Center(), ON_3dPoint::Origin, 1e-9));
        One g("curve.curvature.graph");
        g.set("Curve", circle(2)).set("Density", I(4)).set("Scale", N(4));
        CHECK(g.count("Hairs") >= 64 && near(g.len("Hairs"), 2));  // curvature 1/2 x scale 4
    }
    {
        One k("curve.torsion");
        k.set("Curve", circle(1)).set("Parameter", N(1));
        CHECK(near(k.num("Torsion"), 0));
        One w("curve.torsion");
        w.set("Curve", wave()).set("Parameter", N(0.7));
        CHECK(std::isfinite(w.num("Torsion")) && std::abs(w.num("Torsion")) > 1e-6);
    }
    {
        One k("curve.derivatives");
        k.set("Curve", line({0, 0, 0}, {4, 0, 0})).set("Parameter", N(2)).set("Count", I(2));  // a line runs 0 ... its length
        CHECK(k.count("Derivatives") == 2 && near(k.pt("Point"), {2, 0, 0}));
        CHECK(near(k.out("Derivatives")[0].asVector()->Length(), 1) && near(k.out("Derivatives")[1].asVector()->Length(), 0));
    }
    {
        One f("curve.frame");
        f.set("Curve", circle(2)).set("Parameter", N(0));
        const ON_Plane pl = f.plane("Frame");
        CHECK(near(pl.origin, {2, 0, 0}) && near(ON_3dPoint(pl.xaxis), {0, 1, 0}) && near(ON_3dPoint(pl.yaxis), {-1, 0, 0}));
        One p("curve.frame.perp");
        p.set("Curve", line({0, 0, 0}, {0, 0, 5})).set("Parameter", N(0.5));
        CHECK(near(ON_3dPoint(p.plane("Frame").zaxis), {0, 0, 1}));
        One h("curve.frame.horizontal");
        h.set("Curve", line({0, 0, 0}, {3, 3, 3})).set("Parameter", N(0.2));
        CHECK(near(h.plane("Frame").yaxis.z, 0) && h.plane("Frame").xaxis.z > 0.5);
    }
    {
        One k("curve.middle");
        k.set("Curve", line({0, 0, 0}, {6, 0, 0}));
        CHECK(near(k.pt("Midpoint"), {3, 0, 0}));
        One l("curve.length.param");
        l.set("Curve", line({0, 0, 0}, {6, 0, 0})).set("Parameter", N(1.5));
        CHECK(near(l.num("Before"), 1.5) && near(l.num("After"), 4.5));
        One d("curve.length.domain");
        d.set("Curve", circle(1)).set("Start", N(0)).set("End", N(ON_PI));
        CHECK(near(d.num("Length"), ON_PI, 1e-6));
    }
    {
        One k("curve.segments");
        k.set("Curve", polyline({{0, 0, 0}, {1, 0, 0}, {1, 3, 0}, {3, 3, 0}}));
        CHECK(near(k.num("Shortest"), 1) && near(k.num("Longest"), 3) && near(k.num("Longest Start"), 1) && near(k.num("Longest End"), 2));
        One d("curve.discontinuity");
        d.set("Curve", polyline({{0, 0, 0}, {1, 0, 0}, {1, 3, 0}, {3, 3, 0}}));
        CHECK(d.count("Points") == 2 && near(d.pt("Points", 1), {1, 3, 0}));
    }
    {
        One k("curve.extremes");
        k.set("Curve", wave());
        CHECK(near(k.pt("Highest").z, 0.5, 1e-6) && near(k.pt("Lowest").z, 0, 1e-6));
        One d("curve.depth");
        d.set("Curve", G(new ON_ArcCurve(ON_Arc(ON_Circle(ON_Plane::World_xy, 2), ON_Interval(0, ON_PI)))));
        CHECK(near(d.num("Max Depth"), 2, 1e-4));
    }
    {
        One k("curve.proximity");
        k.set("Curve A", line({0, 0, 0}, {10, 0, 0})).set("Curve B", line({5, 2, -1}, {5, 2, 1}));
        CHECK(near(k.num("Distance"), 2) && near(k.pt("Point A"), {5, 0, 0}));
        One n("curve.nearest");
        Data gs = line({0, 5, 0}, {10, 5, 0});
        gs.push_back(line({0, 1, 0}, {10, 1, 0})[0]);
        n.set("Curve", line({0, 0, 0}, {10, 0, 0})).set("Geometry", gs);
        CHECK(n.num("Index") == 1);
    }
    {
        One k("curve.side");
        k.set("Curve", line({0, 0, 0}, {10, 0, 0})).set("Point", P(5, 1));
        CHECK(k.num("Side") == 1 && k.num("Left") == 1);
        k.set("Point", P(5, -1));
        CHECK(k.num("Side") == -1 && k.num("Right") == 1);
    }
    {
        One k("curve.arc.parts");
        k.set("Arc", G(new ON_ArcCurve(ON_Arc(ON_Circle(ON_Plane::World_xy, 2), ON_Interval(0.5, 2)))));
        CHECK(near(k.num("Radius"), 2) && near(k.num("Start Angle"), 0.5) && near(k.num("End Angle"), 2));
        One r("curve.rect.parts");
        r.set("Rectangle", polyline({{0, 0, 0}, {4, 0, 0}, {4, 2, 0}, {0, 2, 0}}, true));
        CHECK(near(r.num("X Size"), 4) && near(r.num("Y Size"), 2) && near(r.plane("Plane").origin, {2, 1, 0}));
        One c("curve.polygon.center");
        c.set("Polyline", square(2));
        CHECK(near(c.pt("Vertices Center"), {1, 1, 0}) && near(c.pt("Edges Center"), {1, 1, 0}) && near(c.pt("Area Center"), {1, 1, 0}));
    }
}

TEST(curve_nodes_division)
{
    {
        One k("curve.divide.distance");
        k.set("Curve", circle(5)).set("Distance", N(5));
        // Chords of 5 on a circle of radius 5: six of them make the hexagon.
        CHECK(k.count("Points") == 6);
        for (size_t i = 1; i < 6; ++i) CHECK(near(k.pt("Points", i).DistanceTo(k.pt("Points", i - 1)), 5, 1e-9));
    }
    {
        One k("curve.divide.deviation");
        k.set("Curve", wave()).set("Count", I(8));
        CHECK(k.count("Points") == 9 && k.count("Deviation") == 8);
        // Equal-ish deviations: none more than four times another.
        const Data& d = k.out("Deviation");
        double lo = 1e9, hi = 0;
        for (const auto& v : d) lo = std::min(lo, *v.asNumber()), hi = std::max(hi, *v.asNumber());
        CHECK(hi < 4 * lo);
    }
    {
        One f("curve.frames");
        f.set("Curve", circle(1)).set("Count", I(4));
        CHECK(f.count("Frames") == 4);
        One h("curve.frames.horizontal");
        h.set("Curve", wave()).set("Count", I(5));
        CHECK(h.count("Frames") == 6 && near(h.plane("Frames", 3).yaxis.z, 0));
        One p("curve.frames.perp");
        p.set("Curve", wave()).set("Count", I(10));
        CHECK(p.count("Frames") == 11);
        // Each frame's normal is the tangent there; no frame turns away from the last by much.
        for (size_t i = 1; i < 11; ++i) CHECK(p.plane("Frames", i).xaxis * p.plane("Frames", i - 1).xaxis > 0.7);
        One a("curve.frames.perp");
        a.set("Curve", circle(3)).set("Count", I(12)).set("Align", B(true));
        CHECK(a.count("Frames") == 12 && near(std::abs(a.plane("Frames", 0).xaxis * ON_3dVector::ZAxis), std::abs(a.plane("Frames", 6).xaxis * ON_3dVector::ZAxis), 1e-6));
    }
    {
        One k("curve.contour");
        k.set("Curve", line({0, 0, 0}, {0, 0, 10})).set("Distance", N(2.5));
        CHECK(k.count("Points") == 5 && near(k.pt("Points", 2), {0, 0, 5}));
        One e("curve.contour.ex");
        e.set("Curve", line({0, 0, 0}, {0, 0, 10})).set("Distances", Ns({1, 2, 3}));
        CHECK(e.count("Points") == 4 && near(e.pt("Points", 3), {0, 0, 6}));
    }
    {
        One k("curve.shatter");
        k.set("Curve", line({0, 0, 0}, {10, 0, 0})).set("Parameters", Ns({2, 5}));
        CHECK(k.count("Segments") == 3 && near(k.len("Segments", 1), 3));
        One c("curve.shatter");
        c.set("Curve", circle(1)).set("Parameters", Ns({1, 2}));
        CHECK(c.count("Segments") == 2);
    }
    {
        One k("curve.dash");
        k.set("Curve", line({0, 0, 0}, {10, 0, 0})).set("Pattern", Ns({2, 1}));
        CHECK(k.count("Dashes") == 4 && k.count("Gaps") == 3 && near(k.len("Dashes"), 2) && near(k.len("Dashes", 3), 1));
    }
}

TEST(curve_nodes_primitives)
{
    {
        One k("curve.arc");
        k.set("Radius", N(2)).set("Start Angle", N(0)).set("End Angle", N(ON_PI / 2));
        CHECK(near(k.num("Length"), ON_PI, 1e-9));
        k.set("End Angle", N(-1));
        CHECK(!k.error().empty());
        One a("curve.arc.3pt");
        a.set("A", P(-1, 0)).set("B", P(0, 1)).set("C", P(1, 0));
        CHECK(near(a.num("Radius"), 1) && near(a.len("Arc"), ON_PI));
        One s("curve.arc.sed");
        s.set("Start", P(-1, 0)).set("End", P(1, 0)).set("Direction", V(0, 1));
        CHECK(near(s.num("Radius"), 1));
        One m("curve.arc.modify");
        m.set("Arc", G(new ON_ArcCurve(ON_Arc(ON_Circle(ON_Plane::World_xy, 1), ON_Interval(0, 1))))).set("Radius", N(3));
        CHECK(near(m.len("Arc"), 3));
    }
    {
        One k("curve.biarc");
        k.set("Start", P(0, 0)).set("Start Tangent", V(0, 1)).set("End", P(4, 0)).set("End Tangent", V(0, -1));
        // A half circle split in two arcs of radius 2.
        CHECK(k.crv("First Arc") && k.crv("Second Arc") && near(k.len("Biarc"), 2 * ON_PI, 1e-6));
    }
    {
        One k("curve.arcs.tangent");
        k.set("Circle A", circle(1, {-3, 0, 0})).set("Circle B", circle(1, {3, 0, 0})).set("Radius", N(4));
        ON_Arc arc;
        const ON_Curve* c = k.crv("Arc A");
        CHECK(c && c->IsArc(nullptr, &arc, 1e-9) && near(arc.Radius(), 4) && near(arc.Center().DistanceTo(ON_3dPoint(-3, 0, 0)), 5));
        CHECK(k.crv("Arc B"));
    }
    {
        One k("curve.circle.3pt");
        k.set("A", P(1, 0)).set("B", P(0, 1)).set("C", P(-1, 0));
        CHECK(near(k.num("Radius"), 1) && near(k.plane("Plane").origin, {0, 0, 0}));
        One c("curve.circle.cnr");
        c.set("Center", P(0, 0, 1)).set("Normal", V(1, 0, 0)).set("Radius", N(2));
        CHECK(near(c.len("Circle"), 4 * ON_PI, 1e-9));
        One f("curve.circle.fit");
        Data pts;
        for (int i = 0; i < 12; ++i) pts.push_back(Value::point(ON_3dPoint(5 + 3 * std::cos(i * 0.5), 1 + 3 * std::sin(i * 0.5), 2)));
        f.set("Points", pts);
        CHECK(near(f.num("Radius"), 3, 1e-9) && near(f.num("Deviation"), 0, 1e-9));
    }
    {
        // Between two parallel lines 4 apart: radius 2, centre on the middle line nearest the guide.
        One k("curve.circle.tt");
        k.set("Curve A", line({-10, 0, 0}, {10, 0, 0})).set("Curve B", line({-10, 4, 0}, {10, 4, 0})).set("Point", P(1, 1));
        ON_Arc arc;
        const ON_Curve* c = k.crv("Circle");
        CHECK(c && c->IsArc(nullptr, &arc, 1e-6) && near(arc.Radius(), 2, 1e-6) && near(arc.Center(), {1, 2, 0}, 1e-5));
        // In the corner of three lines (a 4 x 4 square's left, bottom and right sides): radius 2 at (2, 2).
        One t("curve.circle.ttt");
        t.set("Curve A", line({0, -5, 0}, {0, 5, 0})).set("Curve B", line({-5, 0, 0}, {9, 0, 0})).set("Curve C", line({4, -5, 0}, {4, 5, 0})).set("Point", P(1.5, 1.5));
        const ON_Curve* c3 = t.crv("Circle");
        CHECK(c3 && c3->IsArc(nullptr, &arc, 1e-6) && near(arc.Radius(), 2, 1e-6) && near(arc.Center(), {2, 2, 0}, 1e-5));
    }
    {
        One k("curve.incircle");
        k.set("A", P(0, 0)).set("B", P(4, 0)).set("C", P(0, 3));
        CHECK(near(k.num("Radius"), 1) && near(k.plane("Plane").origin, {1, 1, 0}));
        One e("curve.inellipse");
        e.set("A", P(0, 0)).set("B", P(4, 0)).set("C", P(0, 3));
        // Steiner's inellipse touches AB at its middle and is centred on the centroid.
        const ON_Curve* c = e.crv("Ellipse");
        CHECK(c && near(c->PointAt(dn::closestParameter(*c, ON_3dPoint(2, 0, 0))), {2, 0, 0}, 1e-6) && near(e.plane("Plane").origin, {4.0 / 3, 1, 0}));
        One l("curve.ellipse");
        l.set("Radius 1", N(5)).set("Radius 2", N(3));
        CHECK(near(l.pt("Focus 1"), {4, 0, 0}) && near(l.pt("Focus 2"), {-4, 0, 0}) && l.crv("Ellipse"));
    }
    {
        One k("curve.line.fit");
        k.set("Points", Ps({{0, 0, 0}, {1, 1, 0}, {2, 2, 0}, {3, 3, 0}}));
        CHECK(near(k.len("Line"), 3 * std::sqrt(2.0)) && near(k.num("Deviation"), 0));
        One p("curve.line.2plane");
        p.set("Line", line({2, 0, 0}, {3, 0, 0}));
        CHECK(near(p.len("Line"), 10));
        One q("curve.line.4pt");
        q.set("Line", line({0, 0, 0}, {1, 0, 0})).set("A", P(-2, 5)).set("B", P(7, -1));
        CHECK(near(q.len("Line"), 9));
    }
    {
        One k("curve.polygon");
        k.set("Radius", N(1)).set("Segments", I(6));
        CHECK(near(k.num("Length"), 6));
        k.set("Fillet Radius", N(0.1));
        CHECK(k.num("Length") < 6 && k.num("Length") > 5.5);
        One e("curve.polygon.edge");
        e.set("Start", P(0, 0)).set("End", P(1, 0)).set("Side", P(0, 1)).set("Segments", I(4));
        CHECK(near(e.pt("Center"), {0.5, 0.5, 0}) && near(e.num("Edge Radius"), 0.5) && near(e.len("Polygon"), 4));
        One r("curve.rect");
        r.set("X Size", N(4)).set("Y Size", N(2));
        CHECK(near(r.num("Length"), 12));
        One r2("curve.rect.2pt");
        r2.set("A", P(3, 3)).set("B", P(1, 2));
        CHECK(near(r2.num("Length"), 6));
        One r3("curve.rect.3pt");
        r3.set("A", P(0, 0)).set("B", P(2, 0)).set("C", P(5, 3));
        CHECK(near(r3.num("Length"), 10));
    }
    {
        One k("curve.tangent.point");
        k.set("Point", P(2, 0)).set("Circle", circle(1));
        CHECK(near(k.len("Tangent 1"), std::sqrt(3.0)) && near(k.len("Tangent 2"), std::sqrt(3.0)));
        One e("curve.tangent.ex");
        e.set("Circle A", circle(1)).set("Circle B", circle(1, {5, 0, 0}));
        CHECK(near(e.len("Tangent 1"), 5));
        One i("curve.tangent.in");
        i.set("Circle A", circle(1)).set("Circle B", circle(1, {4, 0, 0}));
        CHECK(near(i.len("Tangent 1"), std::sqrt(12.0)));
    }
}

TEST(curve_nodes_splines)
{
    {
        One k("curve.nurbs");
        k.set("Points", Ps({{0, 0, 0}, {1, 1, 0}, {2, 0, 0}, {3, 1, 0}})).set("Degree", I(3));
        CHECK(k.crv("Curve") && near(k.crv("Curve")->PointAtEnd(), {3, 1, 0}));
        One w("curve.nurbs.pwk");
        // A quarter circle: three points, weights 1, sqrt(2)/2, 1, knots 0 0 1 1 (degree 2).
        w.set("Points", Ps({{1, 0, 0}, {1, 1, 0}, {0, 1, 0}})).set("Weights", Ns({1, std::sqrt(0.5), 1})).set("Knots", Ns({0, 0, 1, 1}));
        CHECK(w.num("Degree") == 2 && near(w.num("Length"), ON_PI / 2, 1e-9));
        One kv("curve.knots");
        kv.set("Count", I(5)).set("Degree", I(3));
        CHECK(kv.count("Knots") == 7 && near(kv.num("Knots", 3), 1) && near(kv.num("Knots", 6), 2));
    }
    {
        One k("curve.interp.ends");
        k.set("Points", Ps({{0, 0, 0}, {2, 1, 0}, {4, 0, 0}, {6, 1, 0}})).set("Start Tangent", V(0, 1)).set("End Tangent", V(1, 0));
        const ON_Curve* c = k.crv("Curve");
        CHECK(c && near(c->PointAt(dn::closestParameter(*c, ON_3dPoint(2, 1, 0))), {2, 1, 0}, 1e-9));
        ON_3dVector t0 = c->TangentAt(c->Domain()[0]), t1 = c->TangentAt(c->Domain()[1]);
        CHECK(near(ON_3dPoint(t0), {0, 1, 0}, 1e-9) && near(ON_3dPoint(t1), {1, 0, 0}, 1e-9));
        One t("curve.tangent.curve");
        Data tans = V(1, 0);
        tans.push_back(V(0, 1)[0]);
        tans.push_back(V(-1, 0)[0]);
        t.set("Points", Ps({{0, 0, 0}, {1, 1, 0}, {0, 2, 0}})).set("Tangents", tans);
        const ON_Curve* tc = t.crv("Curve");
        CHECK(tc && near(ON_3dPoint(tc->TangentAt(tc->Domain().Mid())), {0, 1, 0}, 1e-9));
        One kk("curve.interp.kinky");
        kk.set("Points", Ps({{0, 0, 0}, {1, 0.1, 0}, {2, 0, 0}, {2, 2, 0}, {2.1, 3, 0}})).set("Angle", N(45));
        const ON_Curve* kc = kk.crv("Curve");
        double t2 = 0;
        CHECK(kc && kc->GetNextDiscontinuity(ON::continuity::G1_continuous, kc->Domain()[0], kc->Domain()[1], &t2) && near(kc->PointAt(t2), {2, 0, 0}, 1e-9));
    }
    {
        One k("curve.bezier");
        k.set("Start", P(0, 0)).set("Start Tangent", V(3, 0)).set("End", P(3, 0)).set("End Tangent", V(3, 0));
        CHECK(near(k.num("Length"), 3));
        One p("curve.polyarc");
        p.set("Points", Ps({{0, 0, 0}, {2, 0, 0}, {4, 2, 0}})).set("Tangent", V(1, 0));
        const ON_Curve* pc = p.crv("Curve");
        CHECK(pc && pc->IsContinuous(ON::continuity::G1_continuous, pc->Domain().ParameterAt(0.5)) && near(pc->PointAtEnd(), {4, 2, 0}));
        One s("curve.swing");
        s.set("Centers", Ps({{0, 0, 0}, {10, 0, 0}})).set("Radius", N(1));
        CHECK(s.count("Circles") == 2 && s.crv("Curve A") && s.crv("Curve B"));
        One sub("curve.sub");
        sub.set("Curve", line({0, 0, 0}, {10, 0, 0})).set("Start", N(2)).set("End", N(7));
        CHECK(near(sub.len("Curve"), 5));
        One wrap("curve.sub");
        wrap.set("Curve", circle(1)).set("Start", N(1.5 * ON_PI)).set("End", N(0.5 * ON_PI));
        CHECK(near(wrap.len("Curve"), ON_PI, 1e-6));
    }
    {
        One k("curve.blend");
        k.set("Curve A", line({0, 0, 0}, {1, 0, 0})).set("Curve B", line({3, 2, 0}, {4, 2, 0})).set("Continuity", I(1));
        const ON_Curve* c = k.crv("Blend");
        CHECK(c && near(c->PointAtStart(), {1, 0, 0}) && near(c->PointAtEnd(), {3, 2, 0}) && near(ON_3dPoint(c->TangentAt(c->Domain()[0])), {1, 0, 0}, 1e-9));
        One p("curve.blend.pt");
        p.set("Curve A", line({0, 0, 0}, {1, 0, 0})).set("Curve B", line({3, 2, 0}, {4, 2, 0})).set("Point", P(2, 1));
        CHECK(p.crv("Blend") && p.num("Deviation") < 1e-3);
        One cn("curve.connect");
        Data cs = line({0, 0, 0}, {1, 0, 0});
        cs.push_back(line({3, 2, 0}, {4, 2, 0})[0]);
        cn.set("Curves", cs).set("Close", B(true));
        CHECK(cn.count("Curve") == 1 && cn.crv("Curve")->IsClosed());
        One m("curve.match");
        m.set("Curve A", wave()).set("Curve B", line({12, 1, 0}, {14, 1, 0})).set("Continuity", I(1));
        const ON_Curve* mc = m.crv("Curve");
        CHECK(mc && near(mc->PointAtEnd(), {12, 1, 0}, 1e-6) && near(ON_3dPoint(mc->TangentAt(mc->Domain()[1])), {1, 0, 0}, 1e-6));
        One t("curve.tween");
        t.set("Curve A", line({0, 0, 0}, {10, 0, 0})).set("Curve B", line({0, 4, 0}, {10, 4, 0})).set("Factor", N(0.25));
        CHECK(near(t.crv("Tween")->PointAtStart(), {0, 1, 0}));
        One t2("curve.tween");
        t2.set("Curve A", circle(1)).set("Curve B", circle(3)).set("Factor", N(0.5));
        CHECK(near(t2.crv("Tween")->PointAt(t2.crv("Tween")->Domain()[0]).DistanceTo(ON_3dPoint::Origin), 2, 1e-3));
    }
    {
        One k("curve.catenary");
        k.set("Point A", P(0, 0)).set("Point B", P(10, 0)).set("Length", N(12));
        CHECK(near(k.len("Catenary"), 12, 1e-2));
        One s("curve.on.surface");
        s.set("Surface", planeSurface(10)).set("UV", Ps({{0, 0, 0}, {0.5, 0.2, 0}, {1, 1, 0}}));
        CHECK(s.crv("Curve") && near(s.crv("Curve")->PointAtEnd(), {10, 10, 0}, 1e-3));
        One g("curve.geodesic");
        g.set("Surface", planeSurface(10)).set("Start", P(1, 1, 3)).set("End", P(9, 7));
        CHECK(near(g.num("Length"), 10, 1e-2));
    }
}

TEST(curve_nodes_utilities)
{
    {
        One k("curve.extend");
        k.set("Curve", line({0, 0, 0}, {10, 0, 0})).set("Start", N(1)).set("End", N(2));
        CHECK(near(k.len("Curve"), 13));
        One f("curve.fillet");
        f.set("Curve", polyline({{0, 0, 0}, {5, 0, 0}, {5, 5, 0}})).set("Parameter", N(1)).set("Radius", N(1));
        CHECK(near(f.len("Curve"), 8 + ON_PI / 2, 1e-6));
        One fa("curve.fillet.all");
        fa.set("Curve", square(4)).set("Radius", N(1));
        CHECK(near(fa.len("Curve"), 8 + 2 * ON_PI, 1e-6));
        One fd("curve.fillet.distance");
        fd.set("Polyline", polyline({{0, 0, 0}, {5, 0, 0}, {5, 5, 0}})).set("Distance", N(1));
        CHECK(near(fd.len("Curve"), 8 + ON_PI / 2, 1e-6));
    }
    {
        One k("curve.fit");
        k.set("Curve", wave()).set("Tolerance", N(0.01));
        CHECK(k.crv("Curve") && k.num("Deviation") <= 0.0101);
        One r("curve.rebuild");
        r.set("Curve", wave()).set("Count", I(8));
        ON_NurbsCurve n;
        CHECK(r.crv("Curve") && r.crv("Curve")->GetNurbForm(n) && n.CVCount() == 8);
        One s("curve.simplify");
        ON_NurbsCurve* nl = ON_LineCurve(ON_Line(ON_3dPoint(0, 0, 0), ON_3dPoint(5, 0, 0))).NurbsCurve();
        nl->IncreaseDegree(3);
        s.set("Curve", G(nl));
        CHECK(s.num("Simplified") == 1 && s.crv("Curve")->IsLinear(1e-9));
        One p("curve.to.polyline");
        p.set("Curve", circle(5)).set("Tolerance", N(0.01));
        CHECK(p.crv("Polyline") && p.num("Segments") > 10 && near(p.len("Polyline"), 10 * ON_PI, 0.1));
    }
    {
        One k("curve.explode");
        k.set("Curve", square(2));
        CHECK(k.count("Segments") == 4 && k.count("Vertices") == 4);
        One s("curve.seam");
        s.set("Curve", circle(1)).set("Parameter", N(ON_PI));
        CHECK(near(s.crv("Curve")->PointAtStart(), {-1, 0, 0}));
    }
    {
        One k("curve.offset.loose");
        k.set("Curve", line({0, 0, 0}, {10, 0, 0})).set("Distance", N(2));
        CHECK(near(k.crv("Curve")->PointAtStart(), {0, 2, 0}));
        One t("curve.offset.loose3d");
        t.set("Curve", circle(2)).set("Distance", N(1));
        CHECK(near(t.crv("Curve")->PointAtStart().DistanceTo(ON_3dPoint::Origin), 3, 1e-6));
        One s("curve.offset.srf");
        s.set("Curve", line({1, 5, 0}, {9, 5, 0})).set("Surface", planeSurface(10)).set("Distance", N(2));
        CHECK(s.crv("Curves") && near(std::abs(s.crv("Curves")->PointAtStart().y - 5), 2, 1e-3));
    }
    {
        One k("curve.project");
        k.set("Curve", circle(2, {5, 5, 10})).set("Brep", planeSurface(10));
        CHECK(k.crv("Curves") && near(k.crv("Curves")->PointAtStart().z, 0, 1e-6));
        One p("curve.pull");
        p.set("Curve", line({1, 1, 2}, {9, 9, 2})).set("Surface", planeSurface(10));
        CHECK(p.crv("Curves") && near(p.crv("Curves")->PointAtEnd().z, 0, 1e-6));
    }
    {
        One c("curve.polyline.collapse");
        c.set("Polyline", polyline({{0, 0, 0}, {5, 0, 0}, {5.05, 0, 0}, {10, 0, 0}})).set("Tolerance", N(0.1));
        CHECK(c.num("Count") == 1);
        One r("curve.polyline.reduce");
        r.set("Polyline", polyline({{0, 0, 0}, {1, 0.01, 0}, {2, 0, 0}, {3, 2, 0}})).set("Tolerance", N(0.1));
        CHECK(r.num("Removed") == 1);
        One s("curve.polyline.smooth");
        s.set("Polyline", polyline({{0, 0, 0}, {1, 2, 0}, {2, 0, 0}})).set("Strength", N(1));
        CHECK(near(s.crv("Polyline")->PointAt(1), {1, 0, 0}));
    }
    {
        // Flip Curve's guide (batch 24 card I): flipped only when it runs against the guide.
        One f("crv.flip");
        f.set("Curve", line({0, 0, 0}, {10, 0, 0})).set("Guide", line({0, 1, 0}, {10, 1, 0}));
        CHECK(f.num("Flipped") == 0);
        f.set("Guide", line({10, 1, 0}, {0, 1, 0}));
        CHECK(f.num("Flipped") == 1 && near(f.crv("Curve")->PointAtStart(), {10, 0, 0}));
    }
}

// The chain the card asks for: points -> interpolate -> divide by distance -> perp frames -> circles on the frames ->
// Loft (the command node), and curvature along the curve.
TEST(curve_nodes_chain)
{
    static const bool commands = [] {
        std::ifstream f(std::string(DNURBS_SOURCE_DIR) + "/registry/commands.json");
        std::stringstream s;
        s << f.rdbuf();
        return registerCommandNodes(readRegistry(s.str())) > 100;
    }();
    CHECK(commands);
    dn::Document model;
    Graph g;
    Evaluator ev{g};
    EvalContext ctx;
    ctx.model = &model;
    const NodeId pts = g.add("list");
    Data p;
    for (const ON_3dPoint& q : {ON_3dPoint(0, 0, 0), ON_3dPoint(4, 3, 1), ON_3dPoint(9, 0, 3), ON_3dPoint(14, 4, 2)}) p.push_back(Value::point(q));
    CHECK(g.setValue(pts, "A", p));
    const NodeId interp = g.add("crv.interp"), divide = g.add("curve.divide.distance");
    const NodeId frame = g.add("curve.frame.perp"), circle = g.add("crv.circle"), loft = g.add("cmd:surface.loft");
    const NodeId curv = g.add("curve.curvature");
    CHECK(interp && divide && frame && circle && loft && curv);
    CHECK(g.connect(pts, "List", interp, "Points"));
    CHECK(g.connect(interp, "Curve", divide, "Curve"));
    CHECK(g.setValue(divide, "Distance", N(3)));
    CHECK(g.connect(interp, "Curve", frame, "Curve"));
    CHECK(g.connect(divide, "Parameters", frame, "Parameter"));
    CHECK(g.connect(frame, "Frame", circle, "Plane"));
    CHECK(g.setValue(circle, "Radius", N(0.6)));
    CHECK(g.connect(circle, "Circle", loft, "Curves"));
    CHECK(g.connect(interp, "Curve", curv, "Curve"));
    CHECK(g.connect(divide, "Parameters", curv, "Parameter"));
    ev.runAll(ctx);
    const size_t n = g.state(divide)->outputs[0].size();
    CHECK(n >= 5);
    CHECK(g.state(circle)->outputs[0].size() == n);
    // Each circle is a cross section: its plane's normal is the curve's tangent there.
    const ON_Curve* c = ON_Curve::Cast(g.state(interp)->outputs[0][0].asGeometry()->get());
    for (size_t i = 0; i < n; ++i) {
        const ON_Plane pl = *g.state(frame)->outputs[0][i].asPlane();
        const double t = *g.state(divide)->outputs[2][i].asNumber();
        ON_3dVector tan = c->TangentAt(t);
        tan.Unitize();
        if (!near(pl.zaxis * tan, 1, 1e-9)) std::printf("  frame %zu: z.t = %g, t = %g\n", i, pl.zaxis * tan, t);
        CHECK(near(pl.zaxis * tan, 1, 1e-9));
    }
    const NodeState* ls = g.state(loft);
    CHECK(ls && ls->error.empty());
    CHECK(ls && !ls->outputs.empty() && ls->outputs[0].size() == 1 && ON_Brep::Cast(ls->outputs[0][0].asGeometry()->get()));
    CHECK(g.state(curv)->outputs[3].size() == n);
    // Radii along a gentle curve (its interpolated ends are straight there: radius 0 means infinite).
    for (size_t i = 1; i + 1 < n; ++i) CHECK(*g.state(curv)->outputs[3][i].asNumber() > 0.5);
    std::printf("  chain: %zu circles lofted; curvature radius at the 2nd point %.4f\n", n, *g.state(curv)->outputs[3][1].asNumber());
}

// Every curve kind of this card: its words, sentence and sub-group, and it was run above.
TEST(curve_nodes_z_coverage)
{
    const std::vector<std::string>& w = dn::nodes::kindlib::crv::curveMoreWords();
    auto has = [&](const std::string& s) { return std::find(w.begin(), w.end(), s) != w.end(); };
    int count = 0;
    for (const NodeKind& k : nodeKinds()) {
        if (k.key.rfind("curve.", 0) != 0) continue;
        ++count;
        bool ok = has(k.name) && has(k.group) && k.category == "Curve";
        for (const Port& p : k.inputs) ok = ok && has(p.name);
        for (const Port& p : k.outputs) ok = ok && has(p.name);
        if (!ok) std::printf("  missing words for %s\n", k.key.c_str());
        CHECK(ok);
        if (kindDescription(k.key).empty()) std::printf("  no description for %s\n", k.key.c_str());
        CHECK(!kindDescription(k.key).empty());
        if (!ran().count(k.key)) std::printf("  not tested: %s\n", k.key.c_str());
        CHECK(ran().count(k.key));
        CHECK(!k.mainThread);  // pure geometry: computed on the editor's own thread
    }
    // The first curve nodes (batch 22) have their sub-groups too.
    for (const NodeKind& k : nodeKinds())
        if (k.key.rfind("crv.", 0) == 0) CHECK(!k.group.empty());
    std::printf("  %d curve kinds added by batch 24 card I\n", count);
    CHECK(count >= 90);
}
