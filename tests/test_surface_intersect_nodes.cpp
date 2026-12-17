// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// The surface and intersect nodes of batch 24 card J (docs/commands/surface_intersect_nodes.md): each kind run in a
// graph and checked against hand-worked numbers, the card's three graphs (surface -> frames -> curvature colours; two
// boxes -> solid difference; polysurface | plane -> region union), and every new kind's sentence and category.
#include <cmath>
#include <cstdlib>
#include <functional>
#include <map>
#include <set>

#include "core/Document.h"
#include "core/Measure.h"
#include "core/MoreIntersect.h"
#include "core/SurfaceTools.h"
#include "core/nodes/Bake.h"
#include "core/nodes/Evaluator.h"
#include "core/nodes/NodeKinds.h"
#include "core/nodes/PanelShapes.h"
#include "testing.h"

using namespace dn;
using namespace dn::nodes;

namespace {

Data N(double d) { return {Value::number(d)}; }
Data I(long long i) { return {Value::integer(i)}; }
Data B(bool b) { return {Value::boolean(b)}; }
Data P(double x, double y, double z) { return {Value::point(ON_3dPoint(x, y, z))}; }
Data V(double x, double y, double z) { return {Value::vector(ON_3dVector(x, y, z))}; }
Data PL(const ON_Plane& p) { return {Value::plane(p)}; }
Data G(ON_Geometry* g) { return {Value::geometry(Value::Geometry(g))}; }
Data GS(std::vector<ON_Geometry*> gs)
{
    Data d;
    for (auto* g : gs) d.push_back(Value::geometry(Value::Geometry(g)));
    return d;
}

std::set<std::string>& ran()
{
    static std::set<std::string> s;
    return s;
}

ON_Brep* box(double x0, double y0, double z0, double x1, double y1, double z1)
{
    const ON_3dPoint c[8] = {ON_3dPoint(x0, y0, z0), ON_3dPoint(x1, y0, z0), ON_3dPoint(x1, y1, z0), ON_3dPoint(x0, y1, z0),
                            ON_3dPoint(x0, y0, z1), ON_3dPoint(x1, y0, z1), ON_3dPoint(x1, y1, z1), ON_3dPoint(x0, y1, z1)};
    return ON_BrepBox(c);
}
ON_Curve* line(double ax, double ay, double az, double bx, double by, double bz) { return new ON_LineCurve(ON_3dPoint(ax, ay, az), ON_3dPoint(bx, by, bz)); }
ON_Curve* circle(double x, double y, double r) { return new ON_ArcCurve(ON_Circle(ON_3dPoint(x, y, 0), r)); }
ON_Curve* square(double x0, double y0, double s)
{
    ON_Polyline p;
    for (const ON_3dPoint& q : {ON_3dPoint(x0, y0, 0), ON_3dPoint(x0 + s, y0, 0), ON_3dPoint(x0 + s, y0 + s, 0), ON_3dPoint(x0, y0 + s, 0), ON_3dPoint(x0, y0, 0)}) p.Append(q);
    return new ON_PolylineCurve(p);
}

// One kind run once with inputs set; the graph kept for reading.
struct Run {
    std::unique_ptr<Graph> g;
    NodeId id = 0;
    const NodeState* s() const { return g->state(id); }
    const Data& out(size_t o) const { return s()->outputs[o]; }
    double num(size_t o, size_t i = 0) const { return *out(o)[i].asNumber(); }
    long long integer(size_t o, size_t i = 0) const { return *out(o)[i].asInteger(); }
    bool yes(size_t o, size_t i = 0) const { return *out(o)[i].asBoolean(); }
    ON_3dPoint pt(size_t o, size_t i = 0) const { return *out(o)[i].asPoint(); }
    const ON_Geometry* geo(size_t o, size_t i = 0) const { return out(o)[i].asGeometry()->get(); }
    const ON_Brep* brep(size_t o, size_t i = 0) const { return ON_Brep::Cast(geo(o, i)); }
    const ON_Curve* curve(size_t o, size_t i = 0) const { return ON_Curve::Cast(geo(o, i)); }
};

Document& model()
{
    static Document d;
    return d;
}

Run run(const char* key, std::map<std::string, Data> set, bool expectError = false)
{
    Run r;
    r.g = std::make_unique<Graph>();
    Evaluator ev(*r.g);
    EvalContext ctx;
    ctx.model = &model();
    r.id = r.g->add(key);
    CHECK(r.id);
    ran().insert(key);
    for (auto& [n, d] : set) {
        const bool ok = r.g->setValue(r.id, n, d);
        if (!ok) std::printf("  %s: no input %s\n", key, n.c_str());
        CHECK(ok);
    }
    ev.runAll(ctx);
    const NodeState* s = r.s();
    if (!expectError && s && !s->error.empty()) std::printf("  %s: %s\n", key, s->error.c_str());
    CHECK(s && s->error.empty() != expectError);
    return r;
}

bool near(double a, double b, double tol = 1e-6) { return std::abs(a - b) <= tol * std::max(1.0, std::abs(b)); }
bool near(const ON_3dPoint& a, const ON_3dPoint& b, double tol = 1e-6) { return a.DistanceTo(b) <= tol; }

double volumeOf(const ON_Geometry* g)
{
    const ON_Brep* b = ON_Brep::Cast(g);
    return b ? std::abs(brepVolume(*b).value) : 0;
}
double areaOf(const ON_Geometry* g)
{
    const ON_Brep* b = ON_Brep::Cast(g);
    return b ? brepArea(*b).value : 0;
}

// A closed mesh of the cube from a to b on every axis.
ON_Mesh* boxMesh(double a, double b)
{
    std::unique_ptr<ON_Brep> br(box(a, a, a, b, b, b));
    return meshOfBrep(*br, 0.001).release();
}

ON_Brep* sphere(double r) { return ON_BrepSphere(ON_Sphere(ON_3dPoint::Origin, r)); }

}  // namespace

TEST(srf_nodes_1_analysis)
{
    // Moments: a 2 x 3 x 4 box.
    const Run vm = run("sf.volume_moments", {{"Geometry", G(box(0, 0, 0, 2, 3, 4))}});
    CHECK(near(vm.num(0), 24, 1e-6) && near(vm.pt(1), ON_3dPoint(1, 1.5, 2), 1e-6));
    // Ixx about the centroid = V (b^2 + c^2) / 12 = 24 * 25 / 12 = 50.
    CHECK(near(vm.out(4)[0].asVector()->x, 50, 1e-4));
    const Run am = run("sf.area_moments", {{"Geometry", G(square(0, 0, 10))}});
    CHECK(near(am.num(0), 100, 1e-6) && near(am.pt(1), ON_3dPoint(5, 5, 0), 1e-6));
    // Curvature of a sphere of radius 2: Gaussian 1/4, mean 1/2 in size, principal both 1/2.
    const Run sc = run("sf.curvature", {{"Surface", G(sphere(2))}, {"U", N(0.3)}, {"V", N(0.4)}});
    CHECK(near(sc.num(1), 0.25, 1e-6) && near(std::abs(sc.num(2)), 0.5, 1e-6));
    const Run pc = run("sf.principal", {{"Surface", G(sphere(2))}, {"U", N(0.3)}, {"V", N(0.4)}});
    CHECK(near(std::abs(pc.num(1)), 0.5, 1e-6) && near(std::abs(pc.num(2)), 0.5, 1e-6));
    const Run oc = run("sf.osculating", {{"Surface", G(sphere(2))}, {"U", N(0.3)}, {"V", N(0.4)}});
    CHECK(oc.out(1).size() == 1 && oc.out(2).size() == 1);
    if (oc.out(1).size()) {
        CHECK(ON_ArcCurve::Cast(oc.geo(1)) && near(ON_ArcCurve::Cast(oc.geo(1))->Radius(), 2, 1e-6));
    }
    // A saddle z = x^2 - y^2 has no inflection; a wavy surface z = sin(x) does, along x = pi.
    {
        ON_NurbsSurface s(3, false, 4, 2, 12, 2);
        s.MakeClampedUniformKnotVector(0, 1.0);
        s.MakeClampedUniformKnotVector(1, 1.0);
        // Interpolated loosely: control points of a sine over 0..2pi (not exact, the sign change is near pi).
        for (int i = 0; i < 12; ++i)
            for (int j = 0; j < 2; ++j) s.SetCV(i, j, ON_3dPoint(2 * ON_PI * i / 11.0, 4.0 * j, std::sin(2 * ON_PI * i / 11.0)));
        // Bend it the other way along y so the Gaussian curvature changes sign.
        ON_NurbsSurface s2(3, false, 4, 3, 12, 3);
        s2.MakeClampedUniformKnotVector(0, 1.0);
        s2.MakeClampedUniformKnotVector(1, 1.0);
        for (int i = 0; i < 12; ++i)
            for (int j = 0; j < 3; ++j) s2.SetCV(i, j, ON_3dPoint(2 * ON_PI * i / 11.0, 2.0 * j, std::sin(2 * ON_PI * i / 11.0) + (j == 1 ? 1.0 : 0.0)));
        const Run inf = run("sf.inflection", {{"Surface", G(s2.BrepForm())}, {"Resolution", I(40)}});
        CHECK(!inf.out(0).empty());
    }
    const Run cp = run("sf.control_points", {{"Surface", G(box(0, 0, 0, 1, 1, 1))}});
    CHECK(cp.integer(3) == 2 && cp.integer(4) == 2 && cp.out(0).size() == 4);
    const Run ip = run("sf.is_planar", {{"Surface", G(box(0, 0, 0, 1, 1, 1))}});
    CHECK(ip.yes(0));
    const Run ip2 = run("sf.is_planar", {{"Surface", G(sphere(1))}});
    CHECK(!ip2.yes(0));
    const Run quad = run("sf.four_point", {{"A", P(0, 0, 0)}, {"B", P(4, 0, 0)}, {"C", P(4, 3, 0)}, {"D", P(0, 3, 0)}});
    const Run dim = run("sf.dimensions", {{"Surface", quad.out(0)}});
    CHECK(near(dim.num(0) * dim.num(1), 12, 1e-6));
    // Points in solids.
    const Run pin = run("sf.point_in_brep", {{"Solids", GS({box(0, 0, 0, 1, 1, 1), box(5, 5, 5, 6, 6, 6)})}, {"Point", P(5.5, 5.5, 5.5)}});
    CHECK(pin.yes(0) && pin.integer(1) == 1);
    const Run pon = run("sf.point_in_brep", {{"Solids", GS({box(0, 0, 0, 1, 1, 1)})}, {"Point", P(1, 0.5, 0.5)}, {"Strict", B(true)}});
    CHECK(!pon.yes(0));
    const Run ptr = run("sf.point_in_trim", {{"Surface", G(sphere(1))}, {"U", N(0.5)}, {"V", N(0.5)}});
    CHECK(ptr.yes(0));
    const Run sib = run("sf.shape_in_brep", {{"Solid", G(box(0, 0, 0, 10, 10, 10))}, {"Shape", G(line(1, 1, 1, 2, 2, 2))}});
    CHECK(sib.integer(0) == 0);
    const Run sib2 = run("sf.shape_in_brep", {{"Solid", G(box(0, 0, 0, 10, 10, 10))}, {"Shape", G(line(5, 5, 5, 20, 5, 5))}});
    CHECK(sib2.integer(0) == 1);
    const Run sib3 = run("sf.shape_in_brep", {{"Solid", G(box(0, 0, 0, 10, 10, 10))}, {"Shape", P(20, 0, 0)}});
    CHECK(sib3.integer(0) == 2);
    const Run ed = run("sf.edges", {{"Polysurface", G(box(0, 0, 0, 1, 1, 1))}});
    CHECK(ed.out(0).empty() && ed.out(1).size() == 12);
    const Run wf = run("sf.wireframe", {{"Polysurface", G(box(0, 0, 0, 1, 1, 1))}, {"Density", I(1)}});
    CHECK(wf.out(0).size() == 12 + 6 * 2);
    const Run topo = run("sf.topology", {{"Polysurface", G(box(0, 0, 0, 1, 1, 1))}});
    CHECK(topo.s()->trees[0].branches.size() == 6 && topo.s()->trees[0].branches[0].items.size() == 4);
    CHECK(topo.s()->trees[2].branches.size() == 12 && topo.s()->trees[2].branches[0].items.size() == 2);
    // Boxes taken apart.
    ON_Plane tilted(ON_3dPoint(1, 2, 3), ON_3dVector(1, 1, 0), ON_3dVector(-1, 1, 0));
    const Run cb = run("sf.center_box", {{"Base", PL(tilted)}, {"X", N(1)}, {"Y", N(2)}, {"Z", N(3)}});
    const Run dec = run("sf.box_deconstruct", {{"Box", {cb.out(0)[0]}}});
    CHECK(near(dec.num(1) * dec.num(2) * dec.num(3), 48, 1e-9) && near(dec.out(0)[0].asPlane()->origin, ON_3dPoint(1, 2, 3)));
    CHECK(dec.s()->warnings.empty());
    const Run cor = run("sf.box_corners", {{"Box", {cb.out(0)[0]}}});
    CHECK(cor.out(0).size() == 8);
    const Run bp = run("sf.box_props", {{"Box", {cb.out(0)[0]}}});
    CHECK(near(bp.num(3), 48) && near(bp.num(2), 2 * (2 * 4 + 4 * 6 + 6 * 2)) && bp.integer(4) == 0);
    const Run be = run("sf.box_eval", {{"Box", G(box(0, 0, 0, 2, 2, 2))}, {"U", N(0.5)}, {"V", N(0.5)}, {"W", N(1)}});
    CHECK(near(be.pt(1), ON_3dPoint(1, 1, 2)) && be.yes(2));
}

TEST(srf_nodes_2_freeform_primitive)
{
    const Run fp = run("sf.four_point", {{"A", P(0, 0, 0)}, {"B", P(10, 0, 0)}, {"C", P(10, 10, 0)}, {"D", P(0, 10, 0)}});
    CHECK(near(areaOf(fp.geo(0)), 100, 1e-6));
    const Run tri = run("sf.four_point", {});
    CHECK(near(areaOf(tri.geo(0)), 50, 1e-3));
    const Run bs = run("sf.boundary", {{"Curves", GS({square(0, 0, 10), square(2, 2, 2)})}});
    CHECK(bs.out(0).size() == 1 && near(areaOf(bs.geo(0)), 96, 1e-6));
    const Run es = run("sf.edge", {{"A", G(line(0, 0, 0, 10, 0, 0))}, {"B", G(line(0, 10, 0, 10, 10, 0))}});
    CHECK(near(areaOf(es.geo(0)), 100, 1e-6));
    const Run ex = run("sf.extrude", {{"Base", G(circle(0, 0, 1))}, {"Direction", V(0, 0, 5)}});
    CHECK(near(areaOf(ex.geo(0)), 2 * ON_PI * 5, 1e-4));
    const Run exs = run("sf.extrude", {{"Base", fp.out(0)}, {"Direction", V(0, 0, 2)}});
    CHECK(near(volumeOf(exs.geo(0)), 200, 1e-4));
    const Run expt = run("sf.extrude", {{"Base", P(1, 1, 1)}, {"Direction", V(0, 0, 2)}});
    CHECK(expt.curve(0) && near(expt.curve(0)->PointAtEnd(), ON_3dPoint(1, 1, 3)));
    const Run exl = run("sf.extrude_linear", {{"Profile", G(square(0, 0, 1))}, {"Axis", G(line(0, 0, 0, 0, 0, 3))}, {"Axis Plane", PL(ON_Plane(ON_3dPoint(5, 0, 0), ON_3dVector::ZAxis))}});
    CHECK(exl.brep(0) && near(exl.brep(0)->BoundingBox().m_min, ON_3dPoint(5, 0, 0)) && near(areaOf(exl.geo(0)), 12, 1e-6));
    const Run cone = run("sf.extrude_point", {{"Base", G(circle(0, 0, 1))}, {"Point", P(0, 0, 3)}});
    CHECK(near(volumeOf(cone.geo(0)), ON_PI * 3 / 3, 1e-3));
    const Run ea = run("sf.extrude_along", {{"Base", G(circle(0, 0, 1))}, {"Curve", G(line(0, 0, 0, 0, 0, 4))}});
    CHECK(near(areaOf(ea.geo(0)), 2 * ON_PI * 4, 1e-3));
    // Upright sides: a 10 x 10 x 3 box; leaning 45 degrees: a frustum, top 4 x 4.
    const Run up = run("sf.extrude_angled", {{"Polyline", G(square(0, 0, 10))}, {"Base Height", N(0)}, {"Top Height", N(3)}, {"Angles", N(0)}});
    CHECK(up.brep(0) && up.brep(0)->IsSolid() && near(volumeOf(up.geo(0)), 300, 1e-6));
    const Run lean = run("sf.extrude_angled", {{"Polyline", G(square(0, 0, 10))}, {"Top Height", N(3)}, {"Angles", N(45)}});
    CHECK(lean.brep(0) && near(volumeOf(lean.geo(0)), 3.0 / 3 * (100 + 16 + 40), 1e-6));
    run("sf.extrude_angled", {{"Polyline", G(square(0, 0, 2))}, {"Top Height", N(3)}, {"Angles", N(45)}}, true);
    // Lofts between two circles 4 apart: a cylinder side.
    const Run lo = run("sf.loft", {{"Curves", GS({circle(0, 0, 1), new ON_ArcCurve(ON_Circle(ON_Plane(ON_3dPoint(0, 0, 4), ON_3dVector::ZAxis), 1))})}, {"Type", I(1)}});
    CHECK(near(areaOf(lo.geo(0)), 2 * ON_PI * 4, 1e-3));
    run("sf.loft", {{"Curves", GS({circle(0, 0, 1)})}}, true);
    const Run flo = run("sf.fit_loft", {{"Curves", GS({line(0, 0, 0, 10, 0, 0), line(0, 5, 1, 10, 5, 1), line(0, 10, 0, 10, 10, 0)})}, {"U Count", I(4)}});
    CHECK(flo.brep(0));
    if (flo.brep(0)) {
        double u, v;
        CHECK(nearestOnSurface(flo.brep(0)->m_F[0], ON_3dPoint(5, 5, 1), u, v) < 1e-6);
    }
    const Run cpl = run("sf.cp_loft", {{"Curves", GS({line(0, 0, 0, 10, 0, 0), line(0, 10, 0, 10, 10, 0)})}, {"Degree", I(3)}});
    CHECK(near(areaOf(cpl.geo(0)), 100, 1e-6));
    const Run net = run("sf.network", {{"Curves U", GS({line(0, 0, 0, 10, 0, 0), line(0, 10, 0, 10, 10, 0)})}, {"Curves V", GS({line(0, 0, 0, 0, 10, 0), line(10, 0, 0, 10, 10, 0)})}});
    CHECK(near(areaOf(net.geo(0)), 100, 1e-3));
    const Run rev = run("sf.revolve", {{"Curve", G(line(1, 0, 0, 1, 0, 5))}, {"End Angle", N(180)}});
    CHECK(near(areaOf(rev.geo(0)), ON_PI * 5, 1e-4));
    const Run rr = run("sf.rail_revolve", {{"Curve", G(line(0, 0, 0, 1, 0, 0))}, {"Rail", G(circle(0, 0, 1))}});
    CHECK(near(areaOf(rr.geo(0)), ON_PI, 1e-3));
    const Run ru = run("sf.ruled", {{"A", G(line(0, 0, 0, 10, 0, 0))}, {"B", G(line(0, 0, 3, 10, 0, 3))}});
    CHECK(near(areaOf(ru.geo(0)), 30, 1e-6));
    const Run sum = run("sf.sum", {{"A", G(line(0, 0, 0, 10, 0, 0))}, {"B", G(line(0, 0, 0, 0, 4, 0))}});
    CHECK(near(areaOf(sum.geo(0)), 40, 1e-6));
    Data grid;
    for (int j = 0; j < 4; ++j)
        for (int i = 0; i < 5; ++i) grid.push_back(Value::point(ON_3dPoint(i, j, 0.1 * i * j)));
    const Run sfp = run("sf.from_points", {{"Points", grid}, {"U Count", I(5)}});
    {
        // Interpolating: it passes through an inside point.
        ON_3dPoint q;
        const ON_Brep* b = sfp.brep(0);
        CHECK(b);
        if (b) {
            double u, v;
            const ON_Surface* s = b->m_F[0].SurfaceOf();
            nearestOnSurface(*s, ON_3dPoint(2, 1, 0.2), u, v);
            CHECK(s->PointAt(u, v).DistanceTo(ON_3dPoint(2, 1, 0.2)) < 1e-3);
        }
    }
    run("sf.from_points", {{"Points", grid}, {"U Count", I(3)}}, true);
    const Run cps = run("sf.from_points", {{"Points", grid}, {"U Count", I(5)}, {"Interpolate", B(false)}});
    CHECK(cps.brep(0));
    const Run pipe = run("sf.pipe", {{"Curve", G(line(0, 0, 0, 0, 0, 10))}, {"Radius", N(1)}});
    CHECK(near(volumeOf(pipe.geo(0)), ON_PI * 10, 1e-3));
    const Run pv = run("sf.pipe_variable", {{"Curve", G(line(0, 0, 0, 0, 0, 10))}, {"Parameters", Data{Value::number(0), Value::number(1)}},
                                            {"Radii", Data{Value::number(1), Value::number(2)}}});
    CHECK(pv.brep(0) && near(pv.brep(0)->BoundingBox().m_max.x, 2, 0.05));
    const Run sw = run("sf.sweep1", {{"Rail", G(line(0, 0, 0, 0, 0, 10))}, {"Sections", GS({circle(0, 0, 1)})}});
    CHECK(near(areaOf(sw.geo(0)), 2 * ON_PI * 10, 1e-2));
    const Run sw2 = run("sf.sweep2", {{"Rail 1", G(line(0, 0, 0, 10, 0, 0))}, {"Rail 2", G(line(0, 5, 0, 10, 5, 0))}, {"Sections", GS({line(0, 0, 0, 0, 5, 0)})}});
    CHECK(near(areaOf(sw2.geo(0)), 50, 1e-3));
    const Run pa = run("sf.patch", {{"Curves", GS({circle(0, 0, 5)})}});
    CHECK(pa.brep(0) && near(areaOf(pa.geo(0)), ON_PI * 25, 0.02));
    ON_Polyline hex;
    for (int i = 0; i <= 6; ++i) hex.Append(ON_3dPoint(std::cos(i * ON_PI / 3), std::sin(i * ON_PI / 3), 0));
    const Run frag = run("sf.fragment_patch", {{"Boundary", G(new ON_PolylineCurve(hex))}});
    CHECK(frag.brep(0) && frag.brep(0)->m_F.Count() == 3 && near(areaOf(frag.geo(0)), 3 * std::sqrt(3.0) / 2, 1e-6));
    // Primitives.
    const Run b2 = run("sf.box_2pt", {{"A", P(1, 1, 1)}, {"B", P(3, 4, 5)}});
    CHECK(near(volumeOf(b2.geo(0)), 24, 1e-9));
    const Run br = run("sf.box_rect", {{"Rectangle", G(square(0, 0, 2))}, {"Height", N(3)}});
    CHECK(near(volumeOf(br.geo(0)), 12, 1e-9));
    const Run db = run("sf.domain_box", {{"X End", N(2)}, {"Y Start", N(-1)}, {"Z End", N(5)}});
    CHECK(near(volumeOf(db.geo(0)), 2 * 2 * 5, 1e-9));
    const Run sp = run("sf.sphere", {{"Radius", N(2)}});
    CHECK(near(volumeOf(sp.geo(0)), 4.0 / 3 * ON_PI * 8, 1e-4));
    const Run qs = run("sf.quad_sphere", {{"Radius", N(2)}});
    CHECK(qs.brep(0) && qs.brep(0)->m_F.Count() == 6 && near(volumeOf(qs.geo(0)), 4.0 / 3 * ON_PI * 8, 1e-3));
    const Run s4 = run("sf.sphere_4pt", {{"A", P(3, 0, 0)}, {"B", P(1, 2, 0)}, {"C", P(-1, 0, 0)}, {"D", P(1, 0, 2)}});
    CHECK(near(s4.pt(0), ON_3dPoint(1, 0, 0), 1e-9) && near(s4.num(1), 2, 1e-9));
    Data cloud;
    for (int i = 0; i < 40; ++i) {
        const double t = i * 0.7, s = i * 1.3;
        cloud.push_back(Value::point(ON_3dPoint(5 + 3 * std::sin(t) * std::cos(s), -2 + 3 * std::sin(t) * std::sin(s), 1 + 3 * std::cos(t))));
    }
    const Run sf = run("sf.sphere_fit", {{"Points", cloud}});
    CHECK(near(sf.pt(0), ON_3dPoint(5, -2, 1), 1e-6) && near(sf.num(1), 3, 1e-6));
    const Run cy = run("sf.cylinder", {{"Radius", N(1)}, {"Length", N(2)}});
    CHECK(near(volumeOf(cy.geo(0)), 2 * ON_PI, 1e-4));
    const Run co = run("sf.cone", {{"Radius", N(1)}, {"Length", N(3)}});
    CHECK(near(volumeOf(co.geo(0)), ON_PI, 1e-3) && near(co.pt(1), ON_3dPoint(0, 0, 3)));
    const Run pb = run("sf.plane_box", {{"Plane", PL(ON_Plane(ON_3dPoint(0, 0, 1), ON_3dVector::ZAxis))}, {"Box", G(box(0, 0, 0, 4, 2, 3))}});
    CHECK(near(areaOf(pb.geo(0)), 8, 1e-9));
    const Run ps = run("sf.plane_shape", {{"Shape", G(circle(0, 0, 2))}, {"Inflate", N(1)}});
    CHECK(near(areaOf(ps.geo(0)), 36, 1e-6));
    const Run bb = run("sf.bbox_plane", {{"Content", GS({box(0, 0, 0, 1, 1, 1), box(2, 2, 2, 3, 3, 3)})}});
    CHECK(bb.out(0).size() == 1 && near(volumeOf(bb.geo(0)), 27, 1e-9));
    const Run bb2 = run("sf.bbox_plane", {{"Content", GS({box(0, 0, 0, 1, 1, 1), box(2, 2, 2, 3, 3, 3)})}, {"Union", B(false)}});
    CHECK(bb2.out(0).size() == 2);
}

TEST(srf_nodes_3_util)
{
    const Run j = run("sf.join", {{"Polysurfaces", GS({box(0, 0, 0, 1, 1, 1)->DuplicateFace(0, false), box(0, 0, 0, 1, 1, 1)->DuplicateFace(1, false), box(5, 5, 5, 6, 6, 6)})}});
    CHECK(j.out(0).size() == 2 && j.brep(0) && j.brep(0)->m_F.Count() == 2);
    // An open box (its top taken off) capped back to a solid.
    ON_Brep* open = box(0, 0, 0, 2, 2, 2);
    std::unique_ptr<ON_Brep> openCopy(open);
    ON_Brep* topless = new ON_Brep(*open);
    int top = -1;
    for (int i = 0; i < topless->m_F.Count(); ++i)
        if (topless->m_F[i].BoundingBox().m_min.z > 1.9) top = i;
    topless->DeleteFace(topless->m_F[top], true);
    topless->Compact();
    const Run cap = run("sf.cap", {{"Polysurface", G(topless)}});
    CHECK(cap.integer(1) == 1 && cap.yes(2) && near(volumeOf(cap.geo(0)), 8, 1e-9));
    const Run edz = run("sf.edges_direction", {{"Polysurface", G(box(0, 0, 0, 1, 1, 1))}, {"Directions", V(0, 0, 1)}});
    CHECK(edz.out(0).size() == 4);
    const Run edf = run("sf.edges_faces", {{"Polysurface", G(box(0, 0, 0, 1, 1, 1))}, {"Points", P(0.5, 0.5, 1.2)}});
    CHECK(edf.out(0).size() == 4);
    const Run edl = run("sf.edges_length", {{"Polysurface", G(box(0, 0, 0, 1, 2, 3))}, {"Min", N(1.5)}, {"Max", N(2.5)}});
    CHECK(edl.out(0).size() == 4);
    const Run eds = run("sf.edges_linearity", {{"Polysurface", G(ON_BrepCylinder(ON_Cylinder(ON_Circle(ON_xy_plane, 1), 2), true, true))}});
    CHECK(eds.out(0).size() == 1);  // the seam is the one straight edge
    const Run edp = run("sf.edges_points", {{"Polysurface", G(box(0, 0, 0, 1, 1, 1))}, {"Points", P(0, 0, 0)}});
    CHECK(edp.out(0).size() == 3);
    const Run edp2 = run("sf.edges_points", {{"Polysurface", G(box(0, 0, 0, 1, 1, 1))}, {"Points", Data{Value::point(ON_3dPoint(0, 0, 0)), Value::point(ON_3dPoint(1, 0, 0))}}, {"Valence", I(2)}});
    CHECK(edp2.out(0).size() == 1);
    const Run cvx = run("sf.edges_convex", {{"Polysurface", G(box(0, 0, 0, 1, 1, 1))}});
    CHECK(cvx.out(0).size() == 12 && cvx.out(1).empty());
    // An L-shaped solid has one valley edge.
    {
        Data two = GS({box(0, 0, 0, 2, 1, 1), box(0, 0, 0, 1, 2, 1)});
        const Run u = run("x.solid_union", {{"Solids", two}});
        const Run lc = run("sf.edges_convex", {{"Polysurface", u.out(0)}});
        CHECK(lc.out(1).size() == 1);
        const Run mf = run("sf.merge_faces", {{"Polysurface", u.out(0)}});
        CHECK(mf.integer(2) <= mf.integer(1) && mf.integer(2) == 8);
    }
    const Run ce = run("sf.edges_closed", {{"Polysurface", G(ON_BrepCylinder(ON_Cylinder(ON_Circle(ON_xy_plane, 1), 2), true, true))}});
    CHECK(ce.out(0).size() == 2 && ce.out(2).size() == 1);
    // Copy a trimmed square's hole onto a bigger square.
    const Run holed = run("sf.boundary", {{"Curves", GS({square(0, 0, 10), square(4, 4, 2)})}});
    const Run tgt = run("sf.four_point", {{"A", P(0, 0, 0)}, {"B", P(20, 0, 0)}, {"C", P(20, 20, 0)}, {"D", P(0, 20, 0)}});
    const Run ct = run("sf.copy_trim", {{"Source", holed.out(0)}, {"Target", tgt.out(0)}});
    CHECK(near(areaOf(ct.geo(0)), 400 - 16, 1e-3));
    // Retrim: a small square's edges cut out of a big plane.
    const Run small = run("sf.four_point", {{"A", P(2, 2, 3)}, {"B", P(6, 2, 3)}, {"C", P(6, 6, 3)}, {"D", P(2, 6, 3)}});
    const Run rt = run("sf.retrim", {{"Source", small.out(0)}, {"Target", tgt.out(0)}});
    CHECK(rt.out(0).size() == 1 && near(areaOf(rt.geo(0)), 16, 1e-3));
    const Run iso = run("sf.isotrim", {{"Surface", tgt.out(0)}});
    CHECK(near(areaOf(iso.geo(0)), 100, 1e-6));
    const Run off = run("sf.offset", {{"Surface", G(sphere(2))}, {"Distance", N(1)}});
    CHECK(near(areaOf(off.geo(0)), 4 * ON_PI * 9, 1e-2));
    const Run offl = run("sf.offset_loose", {{"Surface", tgt.out(0)}, {"Distance", N(1)}});
    CHECK(offl.brep(0) && near(offl.brep(0)->BoundingBox().m_min.z, 1, 1e-9));
    const Run rv = run("sf.reverse", {{"Surface", tgt.out(0)}});
    CHECK(rv.brep(0) && rv.brep(0)->IsValid());
    const Run tr = run("sf.transpose", {{"Surface", tgt.out(0)}});
    CHECK(tr.brep(0) && tr.brep(0)->IsValid());
    const Run fl = run("sf.flip", {{"Surface", tgt.out(0)}, {"Guide", P(5, 5, -10)}});
    CHECK(fl.yes(1));
    const Run fl2 = run("sf.flip", {{"Surface", tgt.out(0)}, {"Guide", P(5, 5, 10)}});
    CHECK(!fl2.yes(1));
    const Run fr = run("sf.frames", {{"Surface", tgt.out(0)}, {"U Count", I(4)}, {"V Count", I(2)}});
    CHECK(fr.out(0).size() == 15 && near(fr.out(0)[14].asPlane()->origin, ON_3dPoint(20, 20, 0)));
    const Run ut = run("sf.untrim", {{"Surface", holed.out(0)}});
    CHECK(near(areaOf(ut.geo(0)), 100, 1e-6));
    const Run fe = run("sf.fillet_edges", {{"Polysurface", G(box(0, 0, 0, 4, 4, 4))}, {"Edges", I(0)}, {"Radius", N(0.5)}});
    CHECK(fe.brep(0) && fe.brep(0)->m_F.Count() == 7);
}

TEST(srf_nodes_4_intersect_math)
{
    const Run bl = run("x.brep_line", {{"Polysurface", G(box(0, 0, 0, 2, 2, 2))}, {"Line", G(line(1, 1, -5, 1, 1, 5))}});
    CHECK(bl.out(0).size() == 2);
    const Run bpl = run("x.brep_plane", {{"Shape", G(box(0, 0, 0, 2, 3, 4))}, {"Plane", PL(ON_Plane(ON_3dPoint(0, 0, 1), ON_3dVector::ZAxis))}});
    CHECK(bpl.out(0).size() == 1 && bpl.curve(0) && bpl.curve(0)->IsClosed());
    const Run cpl = run("x.curve_plane", {{"Curve", G(circle(0, 0, 2))}, {"Plane", PL(ON_Plane::World_yz)}});
    CHECK(cpl.out(0).size() == 2);
    const Run ll = run("x.line_line", {{"A", G(line(0, 0, 0, 2, 0, 0))}, {"B", G(line(1, -1, 1, 1, 1, 1))}});
    CHECK(near(ll.num(0), 0.5) && near(ll.pt(3), ON_3dPoint(1, 0, 1)));
    const Run lp = run("x.line_plane", {{"Line", G(line(1, 2, -1, 1, 2, 1))}});
    CHECK(near(lp.pt(0), ON_3dPoint(1, 2, 0)) && near(lp.num(1), 0.5));
    const Run pp = run("x.plane_plane", {});
    CHECK(pp.curve(0) && near(std::abs((pp.curve(0)->PointAtEnd() - pp.curve(0)->PointAtStart()).UnitVector().y), 1, 1e-9));
    const Run p3 = run("x.plane3", {{"A", PL(ON_Plane(ON_3dPoint(0, 0, 3), ON_3dVector::ZAxis))}, {"B", PL(ON_Plane(ON_3dPoint(2, 0, 0), ON_3dVector::XAxis))},
                                    {"C", PL(ON_Plane(ON_3dPoint(0, 1, 0), ON_3dVector::YAxis))}});
    CHECK(near(p3.pt(0), ON_3dPoint(2, 1, 3)) && p3.out(1).size() == 1);
    ON_Mesh* cube = boxMesh(0, 2);
    Data mesh = G(cube);
    const Run mp = run("x.mesh_plane", {{"Mesh", mesh}, {"Plane", PL(ON_Plane(ON_3dPoint(0, 0, 1), ON_3dVector::ZAxis))}});
    CHECK(!mp.out(0).empty());
    const Run mr = run("x.mesh_ray", {{"Mesh", mesh}, {"Point", P(1, 1, -5)}});
    CHECK(mr.yes(1) && near(mr.num(2), 5, 1e-6));
    const Run mr2 = run("x.mesh_ray", {{"Mesh", mesh}, {"Point", P(10, 1, -5)}});
    CHECK(!mr2.yes(1));
    const Run con = run("x.contour", {{"Shape", G(sphere(2))}, {"Distance", N(1)}});
    CHECK(con.out(0).size() == 3);  // z = -1, 0, 1 (the poles touch at +-2: points, no curves)
    const Run conm = run("x.contour", {{"Shape", mesh}, {"Point", P(0, 0, 0.5)}, {"Distance", N(1)}});
    CHECK(conm.out(0).size() == 2);
    const Run iv = run("x.isovist", {{"Count", I(8)}, {"Radius", N(10)}, {"Obstacles", GS({circle(0, 0, 3)})}});
    CHECK(iv.out(0).size() == 8 && near(iv.num(1, 0), 3, 1e-6) && iv.integer(2, 0) == 0);
    const Run iv2 = run("x.isovist", {{"Count", I(4)}, {"Radius", N(10)}, {"Obstacles", GS({box(5, -1, -1, 6, 1, 1)})}});
    CHECK(near(iv2.num(1, 0), 5, 1e-6) && near(iv2.num(1, 1), 10, 1e-9) && iv2.integer(2, 1) == -1);
    const Run ir = run("x.isovist_ray", {{"Obstacles", GS({line(4, -1, 0, 4, 1, 0)})}});
    CHECK(near(ir.num(1), 4, 1e-6) && ir.integer(2) == 0);
    const Run pr = run("x.plane_region", {{"Bounds", Data{Value::plane(ON_Plane(ON_3dPoint(3, 0, 0), ON_3dVector::XAxis)), Value::plane(ON_Plane(ON_3dPoint(-1, 0, 0), ON_3dVector::XAxis))}},
                                          {"Size", N(10)}});
    {
        double area = 0;
        MassProperties m;
        CHECK(pr.curve(0) && curveAreaProperties(*pr.curve(0), 1e-6, m));
        area = m.size;
        CHECK(near(area, 4 * 10, 1e-9));
    }
    Data ring;
    for (int i = 0; i < 50; ++i) ring.push_back(Value::point(ON_3dPoint(std::cos(i * 0.1257), std::sin(i * 0.1257), (i % 2) * 0.01)));
    const Run cs = run("x.cloud_section", {{"Cloud", ring}});
    CHECK(cs.out(0).size() == 1);
    const Run cc = run("x.cloud_contour", {{"Cloud", ring}, {"Direction", V(1, 0, 0)}, {"Distance", N(0.5)}});
    CHECK(cc.out(0).size() >= 3);
}

TEST(srf_nodes_5_intersect_physical_region_shape)
{
    const Run bb = run("x.brep_brep", {{"A", G(box(0, 0, 0, 2, 2, 2))}, {"B", G(box(1, 1, 1, 3, 3, 3))}});
    CHECK(!bb.out(0).empty());
    const Run bc = run("x.brep_curve", {{"Polysurface", G(sphere(2))}, {"Curve", G(line(-5, 0, 0, 5, 0, 0))}});
    CHECK(bc.out(0).size() == 2);
    const Run scv = run("x.surface_curve", {{"Surface", G(sphere(2))}, {"Curve", G(line(1, 0, 0, 1, 0, 5))}});
    CHECK(scv.out(0).size() == 1 && near(scv.pt(0), ON_3dPoint(1, 0, std::sqrt(3.0)), 1e-6));
    const Run ccv = run("x.curve_curve", {{"A", G(circle(0, 0, 1))}, {"B", G(circle(1, 0, 1))}});
    CHECK(ccv.out(0).size() == 2);
    ON_Polyline fig8;
    for (const ON_3dPoint& q : {ON_3dPoint(0, 0, 0), ON_3dPoint(2, 2, 0), ON_3dPoint(2, 0, 0), ON_3dPoint(0, 2, 0)}) fig8.Append(q);
    const Run self = run("x.curve_self", {{"Curve", G(new ON_PolylineCurve(fig8))}});
    CHECK(self.out(0).size() == 1 && near(self.pt(0), ON_3dPoint(1, 1, 0), 1e-6));
    const Run mc = run("x.multi_curves", {{"Curves", GS({line(0, 0, 0, 4, 0, 0), line(1, -1, 0, 1, 1, 0), line(3, -1, 0, 3, 1, 0)})}});
    CHECK(mc.out(0).size() == 2 && mc.integer(1, 0) == 0);
    ON_Mesh* m1 = boxMesh(0, 2);
    ON_Mesh* m2 = boxMesh(1, 3);
    const Data M1 = G(m1), M2 = G(m2);
    const Run mm = run("x.mesh_mesh", {{"A", M1}, {"B", M2}});
    CHECK(!mm.out(0).empty());
    const Run mcu = run("x.mesh_curve", {{"Mesh", M1}, {"Curve", G(line(0.7, 1.3, -1, 0.7, 1.3, 5))}});
    if (mcu.out(0).size() != 2)
        for (const Value& v : mcu.out(0)) std::printf("  mesh|curve point %g %g %g\n", v.asPoint()->x, v.asPoint()->y, v.asPoint()->z);
    CHECK(mcu.out(0).size() == 2);
    const Run sq = run("sf.four_point", {{"A", P(0, 0, 0)}, {"B", P(10, 0, 0)}, {"C", P(10, 10, 0)}, {"D", P(0, 10, 0)}});
    const Run split = run("x.surface_split", {{"Surface", sq.out(0)}, {"Curves", GS({line(5, -1, 0, 5, 11, 0)})}});
    CHECK(split.out(0).size() == 2 && near(areaOf(split.geo(0, 0)) + areaOf(split.geo(0, 1)), 100, 1e-6));
    for (const auto& w : split.s()->warnings) std::printf("  split warning: %s (%zu pieces)\n", w.c_str(), split.out(0).size());
    const Run c1 = run("x.collision_one", {{"Collider", P(0.5, 0.5, 0.5)}, {"Obstacles", GS({box(5, 5, 5, 6, 6, 6), box(0, 0, 0, 1, 1, 1)})}});
    CHECK(c1.yes(0) && c1.integer(1) == 1);
    const Run cm = run("x.collision_many", {{"Colliders", GS({box(0, 0, 0, 2, 2, 2), box(1, 1, 1, 3, 3, 3), box(9, 9, 9, 10, 10, 10), box(0.5, 0.5, 0.5, 0.7, 0.7, 0.7)})}});
    CHECK(cm.out(0).size() == 4 && cm.integer(1, 0) == 2 && !cm.yes(0, 2) && cm.yes(0, 3));
    const Run cl = run("x.clash", {{"First", GS({box(0, 0, 0, 2, 2, 2)})}, {"Second", GS({box(1, 1, 1, 3, 3, 3), box(8, 8, 8, 9, 9, 9)})}});
    CHECK(cl.integer(0) == 1 && cl.integer(3, 0) == 0);
    // Curves cut by regions and solids.
    const Run tr = run("x.trim_region", {{"Curve", G(line(-5, 1, 0, 15, 1, 0))}, {"Regions", GS({square(0, 0, 4), square(8, 0, 4)})}});
    CHECK(tr.out(0).size() == 2 && tr.out(1).size() == 3);
    const Run ts = run("x.trim_solid", {{"Curve", G(line(-5, 1, 1, 15, 1, 1))}, {"Solids", GS({box(0, 0, 0, 2, 2, 2)})}});
    CHECK(ts.out(0).size() == 1 && ts.out(1).size() == 2);
    const Run sb = run("x.split_curve_brep", {{"Curve", G(line(-5, 1, 1, 15, 1, 1))}, {"Polysurfaces", GS({box(0, 0, 0, 2, 2, 2)})}});
    CHECK(sb.out(0).size() == 3 && sb.out(1).size() == 2);
    // Regions.
    auto areaSum = [](const Run& r) {
        double s = 0;
        for (const Value& v : r.out(0)) {
            MassProperties m;
            if (const auto* c = ON_Curve::Cast(v.asGeometry()->get()); c && curveAreaProperties(*c, 1e-6, m)) s += m.size;
        }
        return s;
    };
    const Run ru = run("x.region_union", {{"Curves", GS({square(0, 0, 4), square(2, 2, 4)})}});
    CHECK(ru.out(0).size() == 1 && near(areaSum(ru), 28, 1e-6));
    const Run ri = run("x.region_intersection", {{"A", GS({square(0, 0, 4)})}, {"B", GS({square(2, 2, 4)})}});
    CHECK(ri.out(0).size() == 1 && near(areaSum(ri), 4, 1e-6));
    const Run rd = run("x.region_difference", {{"A", GS({square(0, 0, 4)})}, {"B", GS({square(2, 2, 4)})}});
    CHECK(rd.out(0).size() == 1 && near(areaSum(rd), 12, 1e-6));
    // Two crossing upright rectangles slot together: each loses a slot of Width x half the shared height.
    {
        ON_Polyline a, b;
        for (const ON_3dPoint& q : {ON_3dPoint(-5, 0, 0), ON_3dPoint(5, 0, 0), ON_3dPoint(5, 0, 4), ON_3dPoint(-5, 0, 4), ON_3dPoint(-5, 0, 0)}) a.Append(q);
        for (const ON_3dPoint& q : {ON_3dPoint(0, -5, 0), ON_3dPoint(0, 5, 0), ON_3dPoint(0, 5, 4), ON_3dPoint(0, -5, 4), ON_3dPoint(0, -5, 0)}) b.Append(q);
        {
            ON_Polyline slot;
            for (const ON_3dPoint& q : {ON_3dPoint(-0.25, 0, -1), ON_3dPoint(0.25, 0, -1), ON_3dPoint(0.25, 0, 2), ON_3dPoint(-0.25, 0, 2), ON_3dPoint(-0.25, 0, -1)}) slot.Append(q);
            const Run vd = run("x.region_difference", {{"A", G(new ON_PolylineCurve(a))}, {"B", G(new ON_PolylineCurve(slot))}});
            MassProperties vm;
            const auto* vc = vd.out(0).empty() ? nullptr : ON_Curve::Cast(vd.geo(0));
            CHECK(vd.out(0).size() == 1 && vc && curveAreaProperties(*vc, 1e-6, vm) && near(vm.size, 39, 1e-6));  // a slot in an upright region
        }
        const Run rs = run("x.region_slits", {{"Regions", GS({new ON_PolylineCurve(a), new ON_PolylineCurve(b)})}, {"Width", N(0.5)}});
        CHECK(rs.out(0).size() == 2);
        double total = 0;
        for (const Value& v : rs.out(0)) {
            const auto* c = ON_Curve::Cast(v.asGeometry()->get());
            ON_Plane p;
            c->IsPlanar(&p);
            MassProperties m;
            CHECK(curveAreaProperties(*c, 1e-6, m));
            total += m.size;
        }
        if (!near(total, 2 * 40 - 2 * 0.5 * 2, 1e-6)) {
            std::printf("  region slits: area %g, %zu curves\n", total, rs.out(0).size());
            for (const auto& w : rs.s()->warnings) std::printf("  slits warning: %s\n", w.c_str());
        }
        CHECK(near(total, 2 * 40 - 2 * 0.5 * 2, 1e-6));
    }
    // Solids.
    const Run su = run("x.solid_union", {{"Solids", GS({box(0, 0, 0, 2, 2, 2), box(1, 1, 1, 3, 3, 3)})}});
    CHECK(near(volumeOf(su.geo(0)), 15, 1e-6));
    const Run si = run("x.solid_intersection", {{"A", GS({box(0, 0, 0, 2, 2, 2)})}, {"B", GS({box(1, 1, 1, 3, 3, 3)})}});
    CHECK(near(volumeOf(si.geo(0)), 1, 1e-6));
    const Run sd = run("x.solid_difference", {{"A", GS({box(0, 0, 0, 2, 2, 2)})}, {"B", GS({box(1, 1, 1, 3, 3, 3)})}});
    CHECK(near(volumeOf(sd.geo(0)), 7, 1e-6));
    ON_PlaneSurface cutter(ON_Plane(ON_3dPoint(0, 0, 1), ON_3dVector::ZAxis));
    cutter.SetExtents(0, ON_Interval(-1, 3), true);
    cutter.SetExtents(1, ON_Interval(-1, 3), true);
    const Run spb = run("x.split_brep", {{"Polysurface", G(box(0, 0, 0, 2, 2, 2))}, {"Cutters", G(cutter.BrepForm())}});
    CHECK(spb.out(0).size() == 2);
    std::vector<ON_Geometry*> walls;
    {
        // Six big planes round a 2 x 2 x 2 space.
        for (int axis = 0; axis < 3; ++axis)
            for (double at : {0.0, 2.0}) {
                ON_3dVector n(axis == 0, axis == 1, axis == 2);
                ON_Plane p(ON_3dPoint(at * n.x, at * n.y, at * n.z), n);
                ON_PlaneSurface ps(p);
                ps.SetExtents(0, ON_Interval(-3, 5), true);
                ps.SetExtents(1, ON_Interval(-3, 5), true);
                walls.push_back(ps.BrepForm());
            }
    }
    const Run bv = run("x.boundary_volume", {{"Boundaries", GS(walls)}});
    CHECK(bv.out(0).size() == 1 && near(volumeOf(bv.geo(0)), 8, 1e-6));
    const Run mu = run("x.mesh_union", {{"Meshes", Data{M1[0], M2[0]}}});
    CHECK(mu.out(0).size() == 1);
    const Run mi = run("x.mesh_intersection", {{"A", M1}, {"B", M2}});
    CHECK(mi.out(0).size() == 1 && ON_Mesh::Cast(mi.geo(0)) && near(std::abs(meshVolume(*ON_Mesh::Cast(mi.geo(0)))), 1, 1e-6));
    const Run md = run("x.mesh_difference", {{"A", M1}, {"B", M2}});
    CHECK(md.out(0).size() == 1 && near(std::abs(meshVolume(*ON_Mesh::Cast(md.geo(0)))), 7, 1e-6));
    const Run ms = run("x.mesh_split", {{"Mesh", M1}, {"Splitters", M2}});
    CHECK(ms.out(0).size() >= 2);
}

// The card's three graphs.
TEST(srf_nodes_6_graphs)
{
    Document doc;
    EvalContext ctx;
    ctx.model = &doc;
    {
        // A surface -> frames -> curvature at each -> colours.
        Graph g;
        Evaluator ev(g);
        const NodeId s = g.add("sf.sphere"), fr = g.add("sf.frames"), cu = g.add("sf.curvature"), cc = g.add("sf.curvature_colours");
        const NodeId dv = g.add("srf.divide");
        g.setValue(fr, "U Count", I(6));
        g.setValue(fr, "V Count", I(4));
        g.setValue(dv, "U Count", I(6));
        g.setValue(dv, "V Count", I(4));
        // A cone is curved one way only: its colours vary with the radius.
        const NodeId co = g.add("sf.cone");
        g.setValue(co, "Radius", N(3));
        g.setValue(co, "Cap", B(false));
        CHECK(g.connect(co, "Cone", fr, "Surface"));
        CHECK(g.connect(co, "Cone", dv, "Surface"));
        CHECK(g.connect(co, "Cone", cu, "Surface"));
        CHECK(g.connect(fr, "U", cu, "U"));
        CHECK(g.connect(fr, "V", cu, "V"));
        CHECK(g.connect(dv, "Points", cc, "Points"));
        CHECK(g.connect(cu, "Mean", cc, "Values"));
        (void)s;
        ran().insert("sf.curvature_colours");
        ev.runAll(ctx);
        for (NodeId id : {co, fr, dv, cu, cc}) CHECK(g.state(id)->error.empty());
        CHECK(g.state(fr)->outputs[0].size() == 35 && g.state(cu)->outputs[2].size() == 35 && g.state(cc)->outputs[0].size() == 35);
        std::set<std::string> colours;
        for (const Value& v : g.state(cc)->outputs[1]) colours.insert(*v.asText());
        CHECK(colours.size() >= 3);
        ON_Color c;
        CHECK(psl::displayColour(*g.state(cc)->outputs[0][0].asGeometry()->get(), c));
    }
    {
        // Two boxes -> solid difference -> bake.
        Graph g;
        Evaluator ev(g);
        const NodeId a = g.add("sf.center_box"), b = g.add("sf.center_box"), d = g.add("x.solid_difference");
        g.setValue(a, "X", N(2));
        g.setValue(a, "Y", N(2));
        g.setValue(a, "Z", N(2));
        g.setValue(b, "Base", PL(ON_Plane(ON_3dPoint(2, 2, 2), ON_3dVector::ZAxis)));
        CHECK(g.connect(a, "Box", d, "A"));
        CHECK(g.connect(b, "Box", d, "B"));
        ev.runAll(ctx);
        CHECK(g.state(d)->error.empty() && g.state(d)->outputs[0].size() == 1);
        CHECK(near(volumeOf(g.state(d)->outputs[0][0].asGeometry()->get()), 64 - 1, 1e-6));
        const size_t before = doc.objects().size();
        CHECK(bake(g, {d}, doc).size() == 1 && doc.objects().size() == before + 1);
    }
    {
        // Two boxes cut by a plane -> region union of the sections.
        Graph g;
        Evaluator ev(g);
        const NodeId a = g.add("sf.box_2pt"), b = g.add("sf.box_2pt"), ca = g.add("x.brep_plane"), cb = g.add("x.brep_plane"),
                     m = g.add("tree.merge"), u = g.add("x.region_union");
        g.setValue(a, "A", P(0, 0, 0));
        g.setValue(a, "B", P(4, 4, 4));
        g.setValue(b, "A", P(2, 2, 0));
        g.setValue(b, "B", P(6, 6, 4));
        for (NodeId c : {ca, cb}) g.setValue(c, "Plane", PL(ON_Plane(ON_3dPoint(0, 0, 1), ON_3dVector::ZAxis)));
        CHECK(g.connect(a, "Box", ca, "Shape"));
        CHECK(g.connect(b, "Box", cb, "Shape"));
        CHECK(g.connect(ca, "Curves", m, "A"));
        CHECK(g.connect(cb, "Curves", m, "B"));
        CHECK(g.connect(m, "Tree", u, "Curves"));
        ev.runAll(ctx);
        CHECK(g.state(u)->error.empty() && g.state(u)->outputs[0].size() == 1);
        MassProperties mp;
        const auto* c = ON_Curve::Cast(g.state(u)->outputs[0][0].asGeometry()->get());
        CHECK(c && curveAreaProperties(*c, 1e-6, mp) && near(mp.size, 28, 1e-6));
    }
}

// Every new kind ran above, and has its sentence and its category in the library.
TEST(srf_nodes_z_coverage)
{
    int kinds = 0;
    for (const NodeKind& k : nodeKinds()) {
        const bool srf = k.key.rfind("sf.", 0) == 0, x = k.key.rfind("x.", 0) == 0;
        if (!(srf || x)) continue;
        ++kinds;
        CHECK(k.category == (srf ? "Surface" : "Intersect"));
        if (kindDescription(k.key).empty()) std::printf("  no sentence: %s\n", k.key.c_str());
        CHECK(!kindDescription(k.key).empty());
        // Run in slices (tests/windows/run_tests.py sets DNURBS_TEST_SLICE), the tests above may be in another process:
        // whether each kind was run is only known when the whole file runs here.
        if (std::getenv("DNURBS_TEST_SLICE")) continue;
        if (!ran().count(k.key)) std::printf("  not run: %s\n", k.key.c_str());
        CHECK(ran().count(k.key));
    }
    CHECK(kinds >= 110);
    const auto& cats = basicCategories();
    CHECK(std::find(cats.begin(), cats.end(), "Intersect") != cats.end());
}
