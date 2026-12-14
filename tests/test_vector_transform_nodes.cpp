// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Batch 24 card K's node kinds (docs/commands/vector_transform_nodes.md): points, planes, grids, fields, more transforms
// and morphs. Every kind is run at least once with a check of its numbers, and has its sentence for the editor.
#include <algorithm>
#include <functional>
#include <chrono>
#include <cmath>
#include <set>

#include "core/CurveMath.h"
#include "core/Document.h"
#include "core/Sdf.h"  // batch 54: SDF nodes
#include "core/Measure.h"      // card HSNODE: volumes and areas
#include "core/SolidKernel.h"  // card HSNODE: occtShapingAvailable
#include "core/VoxelField.h"
#include "core/nodes/Evaluator.h"
#include "core/nodes/KindsVT.h"
#include "testing.h"

using namespace dn::nodes;
using namespace dn::nodes::kindlib;

namespace {

std::set<std::string>& tried()
{
    static std::set<std::string> s;
    return s;
}

struct Run {
    dn::Document model;
    Graph g;
    Evaluator ev{g};
    EvalContext ctx;
    NodeId id = 0;
    explicit Run(const char* key)
    {
        ctx.model = &model;
        id = g.add(key);
        CHECK(id);
        tried().insert(key);
    }
    Run& set(const char* input, Data d)
    {
        CHECK(g.setValue(id, input, std::move(d)));
        return *this;
    }
    const NodeState* state()
    {
        ev.runAll(ctx);
        return g.state(id);
    }
    const Data& out(const char* output)
    {
        static const Data none;
        const NodeState* s = state();
        const NodeKind* k = g.kindOf(id);
        const int o = k ? k->outputIndex(output) : -1;
        CHECK(o >= 0);
        return s && o >= 0 && size_t(o) < s->outputs.size() ? s->outputs[size_t(o)] : none;
    }
    const Tree& tree(const char* output)
    {
        static const Tree none;
        const NodeState* s = state();
        const int o = g.kindOf(id)->outputIndex(output);
        return s && o >= 0 && size_t(o) < s->trees.size() ? s->trees[size_t(o)] : none;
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
    ON_3dVector vec(const char* output, size_t i = 0)
    {
        const Data& d = out(output);
        return i < d.size() && d[i].asVector() ? *d[i].asVector() : ON_3dVector::UnsetVector;
    }
    ON_Plane pln(const char* output, size_t i = 0)
    {
        const Data& d = out(output);
        return i < d.size() && d[i].asPlane() ? *d[i].asPlane() : ON_Plane::UnsetPlane;
    }
    const ON_Geometry* geo(const char* output, size_t i = 0)
    {
        const Data& d = out(output);
        return i < d.size() && d[i].asGeometry() ? d[i].asGeometry()->get() : nullptr;
    }
    std::string txt(const char* output, size_t i = 0)
    {
        const Data& d = out(output);
        return i < d.size() ? toText(d[i]) : std::string("<none>");
    }
    size_t count(const char* output) { return out(output).size(); }
    std::string error()
    {
        const NodeState* s = state();
        return s ? s->error : std::string();
    }
};

Data N(double v) { return {Value::number(v)}; }
Data I(long long v) { return {Value::integer(v)}; }
Data B(bool v) { return {Value::boolean(v)}; }
Data T(const char* s) { return {Value::text(s)}; }
Data P(double x, double y, double z = 0) { return {Value::point(ON_3dPoint(x, y, z))}; }
Data V(double x, double y, double z = 0) { return {Value::vector(ON_3dVector(x, y, z))}; }
Data PL(const ON_Plane& p) { return {Value::plane(p)}; }
Data Ps(std::initializer_list<ON_3dPoint> l)
{
    Data d;
    for (const ON_3dPoint& p : l) d.push_back(Value::point(p));
    return d;
}
Data G(ON_Geometry* g) { return {Value::geometry(Value::Geometry(g))}; }
Data line(double x0, double y0, double z0, double x1, double y1, double z1) { return G(new ON_LineCurve(ON_3dPoint(x0, y0, z0), ON_3dPoint(x1, y1, z1))); }
Data rect(double x0, double y0, double x1, double y1)
{
    ON_Polyline p;
    p.Append(ON_3dPoint(x0, y0, 0)), p.Append(ON_3dPoint(x1, y0, 0)), p.Append(ON_3dPoint(x1, y1, 0)), p.Append(ON_3dPoint(x0, y1, 0)),
        p.Append(ON_3dPoint(x0, y0, 0));
    return G(new ON_PolylineCurve(p));
}
ON_Brep* square(double w)
{
    ON_PlaneSurface ps(ON_Plane::World_xy);
    ps.SetExtents(0, ON_Interval(0, w), true);
    ps.SetExtents(1, ON_Interval(0, w), true);
    return ps.BrepForm();
}

bool near(double a, double b, double e = 1e-9) { return std::abs(a - b) <= e; }
bool near(const ON_3dPoint& a, const ON_3dPoint& b, double e = 1e-9) { return a.IsValid() && a.DistanceTo(b) <= e; }
bool near(const ON_3dVector& a, const ON_3dVector& b, double e = 1e-9) { return a.IsValid() && (a - b).Length() <= e; }

}  // namespace

TEST(vt_nodes_1_points)
{
    CHECK(near(Run("pt.oriented").set("Plane", PL(ON_Plane(ON_3dPoint(1, 0, 0), ON_3dVector::YAxis, -ON_3dVector::XAxis))).set("U", N(2)).set("W", N(3)).pt("Point"),
               ON_3dPoint(1, 2, 3)));
    CHECK(near(Run("pt.polar").set("XY Angle", N(90)).set("Distance", N(2)).pt("Point"), ON_3dPoint(0, 2, 0)));
    CHECK(near(Run("pt.polar").set("Z Angle", N(90)).set("Distance", N(2)).pt("Point"), ON_3dPoint(0, 0, 2)));
    CHECK(near(Run("pt.cylindrical").set("Angle", N(180)).set("Radius", N(3)).set("Elevation", N(4)).pt("Point"), ON_3dPoint(-3, 0, 4)));
    {
        Run r("pt.to.polar");
        r.set("Point", P(0, 3, 4));
        CHECK(near(r.num("XY Angle"), 90) && near(r.num("Distance"), 5) && near(r.num("Z Angle"), std::atan2(4.0, 3.0) * 180 / ON_PI));
    }
    CHECK(near(Run("pt.barycentric").set("A", P(0, 0)).set("B", P(3, 0)).set("C", P(0, 3)).pt("Point"), ON_3dPoint(1, 1, 0)));
    CHECK(!Run("pt.barycentric").set("U", N(1)).set("V", N(-1)).set("W", N(0)).error().empty());
    {
        Run r("pt.from.numbers");
        r.set("Numbers", {Value::number(1), Value::number(2), Value::number(3), Value::number(4), Value::number(5)}).set("Mask", T("xy"));
        CHECK(r.count("Points") == 2 && near(r.pt("Points", 1), ON_3dPoint(3, 4, 0)));
        CHECK(Run("pt.to.numbers").set("Points", Ps({ON_3dPoint(1, 2, 3), ON_3dPoint(4, 5, 6)})).set("Mask", T("zx")).num("Numbers", 3) == 4);
    }
    const Data cloud = Ps({ON_3dPoint(0, 0, 0), ON_3dPoint(5, 0, 0), ON_3dPoint(1, 0, 0), ON_3dPoint(1.0005, 0, 0), ON_3dPoint(9, 9, 0)});
    {
        Run r("pt.closest.n");
        r.set("Point", P(0.9, 0)).set("Points", cloud).set("Count", I(3));
        CHECK(r.count("Points") == 3 && r.txt("Indices", 0) == "2" && r.txt("Indices", 1) == "3" && r.txt("Indices", 2) == "0");
    }
    {
        Run r("pt.cull.dup");
        r.set("Points", cloud).set("Tolerance", N(0.01));
        CHECK(r.count("Points") == 4 && r.txt("Valence", 2) == "2");
        Run avg("pt.cull.dup");
        avg.set("Points", cloud).set("Tolerance", N(0.01)).set("Mode", I(1));
        CHECK(near(avg.pt("Points", 2).x, 1.00025, 1e-9));
        CHECK(Run("pt.cull.dup").set("Points", cloud).set("Tolerance", N(0.01)).set("Mode", I(2)).count("Points") == 3);
    }
    {
        Run r("pt.groups");
        r.set("Points", cloud).set("Distance", N(1.5));
        const Tree& t = r.tree("Groups");
        CHECK(t.branches.size() == 3);  // {0, 1, 1.0005} {5} {9,9}
        CHECK(t.branches[0].path == (Path{0, 0}) && t.branches[0].items.size() == 3);
    }
    {
        Run r("pt.sort");
        r.set("Points", Ps({ON_3dPoint(1, 2, 0), ON_3dPoint(1, 1, 0), ON_3dPoint(0, 5, 0)}));
        CHECK(r.txt("Indices", 0) == "2" && r.txt("Indices", 1) == "1");
        Run c("pt.sort.curve");
        c.set("Points", Ps({ON_3dPoint(8, 1, 0), ON_3dPoint(2, -1, 0), ON_3dPoint(5, 0, 0)})).set("Curve", line(0, 0, 0, 10, 0, 0));
        CHECK(c.txt("Indices", 0) == "1" && c.txt("Indices", 2) == "0");
    }
    {
        Run r("pt.pull");
        r.set("Point", P(3, 4, 0)).set("Geometry", {line(0, 0, 0, 10, 0, 0)[0], line(0, 10, 0, 10, 10, 0)[0]});
        CHECK(near(r.pt("Point"), ON_3dPoint(3, 0, 0)) && near(r.num("Distance"), 4));
        Run all("pt.pull");
        all.set("Point", P(3, 4, 0)).set("Geometry", {line(0, 0, 0, 10, 0, 0)[0], line(0, 10, 0, 10, 10, 0)[0]}).set("Closest", B(false));
        CHECK(all.count("Point") == 2 && near(all.pt("Point", 1), ON_3dPoint(3, 10, 0)));
    }
    {
        Run r("pt.project");
        r.set("Point", P(2, 3, 10)).set("Direction", V(0, 0, -1)).set("Geometry", G(square(5)));
        CHECK(near(r.pt("Point"), ON_3dPoint(2, 3, 0), 1e-6) && r.txt("Index") == "0");
        Run miss("pt.project");
        miss.set("Point", P(20, 3, 10)).set("Geometry", G(square(5)));
        CHECK(miss.count("Point") == 0);
    }
    {
        Run t("pt.tag");
        t.set("Location", P(1, 2, 3)).set("Text", T("hello"));
        CHECK(ON_TextDot::Cast(t.geo("Tag")) && near(ON_TextDot::Cast(t.geo("Tag"))->CenterPoint(), ON_3dPoint(1, 2, 3)));
        Run t3("pt.tag3d");
        t3.set("Text", T("A")).set("Size", N(2));
        CHECK(ON_Text::Cast(t3.geo("Tag")) != nullptr);
    }
    {
        Run c("pt.cloud");
        c.set("Points", cloud).set("Colours", T("#ff0000"));
        const auto* pc = ON_PointCloud::Cast(c.geo("Cloud"));
        CHECK(pc && pc->m_P.Count() == 5 && pc->HasPointColors());
        const Data cl = c.out("Cloud");
        Run d("pt.cloud.deconstruct");
        d.set("Cloud", cl);
        CHECK(d.count("Points") == 5 && d.txt("Colours", 4) == "#ff0000");
        Run n("pt.cloud.closest");
        n.set("Point", P(8, 8)).set("Cloud", cl);
        CHECK(n.txt("Index") == "4" && near(n.num("Distance"), std::sqrt(2.0)));
        Run red("pt.cloud.reduce");
        red.set("Cloud", cl).set("Count", I(2));
        const auto* rc = ON_PointCloud::Cast(red.geo("Cloud"));
        CHECK(rc && rc->m_P.Count() >= 1 && rc->m_P.Count() < 5);
    }
}

TEST(vt_nodes_2_vectors_planes)
{
    {
        Run r("vector.divide");
        r.set("Vector", V(3, 4)).set("Factor", N(2));
        CHECK(near(r.vec("Vector"), ON_3dVector(1.5, 2, 0)) && near(r.num("Length"), 2.5));
        CHECK(!Run("vector.divide").set("Factor", N(0)).error().empty());
    }
    {
        // Noon at the June solstice on the Tropic of Cancer at its own meridian: the sun nearly straight overhead.
        Run r("vector.solar");
        r.set("Latitude", N(23.44)).set("Longitude", N(0)).set("Time Zone", N(0)).set("Hour", N(12));
        CHECK(r.num("Elevation") > 85 && r.txt("Above Horizon") == "Yes");
        CHECK(r.vec("Direction").z < -0.99);
        // Midnight there: below the horizon.
        Run night("vector.solar");
        night.set("Latitude", N(23.44)).set("Longitude", N(0)).set("Time Zone", N(0)).set("Hour", N(0));
        CHECK(night.num("Elevation") < 0 && night.txt("Above Horizon") == "No");
        // Morning in Shanghai: the sun is in the east, so its rays go west (-x).
        Run sh("vector.solar");
        sh.set("Hour", N(8));
        CHECK(sh.vec("Direction").x < 0);
    }
    CHECK(Run("col.blend").set("Colour A", T("#000000")).set("Colour B", T("255,255,255")).set("Factor", N(0.5)).txt("Colour") == "#808080");
    CHECK(!Run("col.blend").set("Colour A", T("nope")).error().empty());

    {
        const ON_Plane p = Run("pl.3pt").set("A", P(1, 1)).set("B", P(2, 1)).set("C", P(1, 1, 5)).pln("Plane");
        CHECK(near(p.origin, ON_3dPoint(1, 1, 0)) && near(p.zaxis, ON_3dVector(0, -1, 0)));
        CHECK(!Run("pl.3pt").set("C", P(2, 0)).error().empty());
    }
    CHECK(near(Run("pl.linept").set("Line", line(0, 0, 0, 0, 5, 0)).set("Point", P(0, 0, 3)).pln("Plane").zaxis, ON_3dVector(1, 0, 0)));
    CHECK(near(Run("pl.2lines").set("Line A", line(0, 0, 0, 2, 0, 0)).set("Line B", line(5, 5, 0, 5, 5, 1)).pln("Plane").zaxis, ON_3dVector(0, -1, 0)));
    {
        const ON_Plane p = Run("pl.adjust").set("Normal", V(1, 0, 0)).pln("Plane");
        CHECK(near(p.zaxis, ON_3dVector(1, 0, 0)) && near(p.yaxis, ON_3dVector(0, 1, 0)));
        CHECK(near(Run("pl.adjust").set("Normal", V(0, 0, -1)).pln("Plane").zaxis, ON_3dVector(0, 0, -1)));
    }
    {
        Run r("pl.align");
        r.set("Direction", V(0, 1, 5));
        CHECK(near(r.pln("Plane").xaxis, ON_3dVector(0, 1, 0)) && near(r.num("Angle"), 90));
        ON_Plane a = ON_Plane::World_xy, b = ON_Plane::World_xy;
        b.Rotate(ON_PI * 0.9, b.zaxis);
        Run m("pl.align.many");
        m.set("Planes", {Value::plane(a), Value::plane(b)});
        CHECK(near(m.pln("Planes", 1).xaxis, ON_3dVector(1, 0, 0), 1e-9));
    }
    {
        const ON_Plane f = Run("pl.flip").set("Swap Axes", B(true)).pln("Plane");
        CHECK(near(f.xaxis, ON_3dVector(0, 1, 0)) && near(f.zaxis, ON_3dVector(0, 0, -1)));
        CHECK(near(Run("pl.rotate").set("Angle", N(90)).pln("Plane").xaxis, ON_3dVector(0, 1, 0)));
        CHECK(near(Run("pl.offset").set("Offset", N(-2)).pln("Plane").origin, ON_3dPoint(0, 0, -2)));
        CHECK(near(Run("pl.origin").set("Origin", P(4, 5, 6)).pln("Plane").origin, ON_3dPoint(4, 5, 6)));
    }
    {
        Run r("pl.fit");
        r.set("Points", Ps({ON_3dPoint(0, 0, 2), ON_3dPoint(4, 0, 2), ON_3dPoint(4, 4, 2), ON_3dPoint(0, 4, 2)}));
        const ON_Plane p = r.pln("Plane");
        CHECK(near(p.origin, ON_3dPoint(2, 2, 2), 1e-6) && std::abs(p.zaxis.z) > 1 - 1e-9 && near(r.num("Deviation"), 0, 1e-9));
        CHECK(!Run("pl.fit").set("Points", Ps({ON_3dPoint(0, 0, 0)})).error().empty());
    }
    {
        Run r("pl.closest");
        r.set("Point", P(2, 3, -4));
        CHECK(near(r.pt("Point"), ON_3dPoint(2, 3, 0)) && near(r.pt("UV"), ON_3dPoint(2, 3, 0)) && near(r.num("Distance"), -4));
        Run c("pl.coords");
        c.set("Point", P(1, 2, 3)).set("Plane", PL(ON_Plane(ON_3dPoint(1, 0, 0), ON_3dVector::YAxis, ON_3dVector::ZAxis)));
        CHECK(near(c.num("X"), 2) && near(c.num("Y"), 3) && near(c.num("Z"), 0));
    }
}

TEST(vt_nodes_3_grids)
{
    {
        Run r("grid.square");
        r.set("Extent X", I(3)).set("Extent Y", I(2)).set("Size", N(2));
        const Tree& pts = r.tree("Points");
        CHECK(pts.branches.size() == 4 && pts.branches[3].path == (Path{0, 3}) && pts.branches[3].items.size() == 3);
        CHECK(r.tree("Cells").branches.size() == 3 && r.count("Cells") == 6);
        CHECK(near(r.pt("Points", 11), ON_3dPoint(6, 4, 0)));
    }
    {
        Run r("grid.rect");
        r.set("Size X", N(1)).set("Size Y", N(3)).set("Extent X", I(1)).set("Extent Y", I(1));
        CHECK(r.count("Points") == 4 && near(r.pt("Points", 3), ON_3dPoint(1, 3, 0)));
    }
    {
        Run r("grid.hex");
        r.set("Extent X", I(3)).set("Extent Y", I(2)).set("Size", N(1));
        CHECK(r.count("Cells") == 6 && r.count("Points") == 6 && r.tree("Points").branches.size() == 3);
        // Column 1 sits half a cell up; neighbouring centres are sqrt(3) apart.
        CHECK(near(r.pt("Points", 2), ON_3dPoint(1.5, std::sqrt(3.0) / 2, 0)) && near(r.pt("Points", 0).DistanceTo(r.pt("Points", 2)), std::sqrt(3.0)));
        const auto* cell = ON_Curve::Cast(r.geo("Cells"));
        CHECK(cell && cell->IsClosed() && near(dn::arcLength(*cell, cell->Domain().Min(), cell->Domain().Max()), 6, 1e-9));
    }
    {
        Run r("grid.tri");
        r.set("Extent X", I(4)).set("Extent Y", I(2));
        CHECK(r.count("Cells") == 8);
        double area = 0;
        const auto* c = ON_Curve::Cast(r.geo("Cells", 1));
        ON_SimpleArray<ON_3dPoint> p;
        CHECK(c && c->IsPolyline(&p) && p.Count() == 4);
        area = 0.5 * ON_CrossProduct(p[1] - p[0], p[2] - p[0]).Length();
        CHECK(near(area, std::sqrt(3.0) / 4, 1e-9));
    }
    {
        Run r("grid.radial");
        r.set("Rings", I(2)).set("Segments", I(6));
        CHECK(r.count("Cells") == 12 && r.count("Points") == 13 && r.tree("Points").branches.size() == 3);
    }
    {
        Run a("pop.2d"), b("pop.2d");
        a.set("Region", rect(0, 0, 10, 5)).set("Count", I(60)).set("Seed", I(7));
        b.set("Region", rect(0, 0, 10, 5)).set("Count", I(60)).set("Seed", I(7));
        CHECK(a.count("Population") == 60);
        bool inside = true, same = true;
        double nearest = ON_DBL_MAX;
        for (size_t i = 0; i < 60; ++i) {
            const ON_3dPoint p = a.pt("Population", i);
            inside = inside && p.x >= 0 && p.x <= 10 && p.y >= 0 && p.y <= 5;
            same = same && near(p, b.pt("Population", i), 0);
            for (size_t j = 0; j < i; ++j) nearest = std::min(nearest, p.DistanceTo(a.pt("Population", j)));
        }
        CHECK(inside && same);
        CHECK(nearest > 0.2);  // spread out: random points this many would come much closer
    }
    {
        Run r("pop.3d");
        r.set("Region", G(ON_BrepBox(std::array<ON_3dPoint, 8>{ON_3dPoint(0, 0, 0), ON_3dPoint(2, 0, 0), ON_3dPoint(2, 2, 0), ON_3dPoint(0, 2, 0),
                                                               ON_3dPoint(0, 0, 2), ON_3dPoint(2, 0, 2), ON_3dPoint(2, 2, 2), ON_3dPoint(0, 2, 2)}.data())))
            .set("Count", I(30));
        bool inside = r.count("Population") == 30;
        for (size_t i = 0; i < 30; ++i) {
            const ON_3dPoint p = r.pt("Population", i);
            inside = inside && p.x >= -1e-9 && p.x <= 2 + 1e-9 && p.z >= -1e-9 && p.z <= 2 + 1e-9;
        }
        CHECK(inside);
    }
    {
        Run r("pop.geo");
        r.set("Geometry", G(square(4))).set("Count", I(25));
        bool on = r.count("Population") == 25;
        for (size_t i = 0; i < 25; ++i) on = on && std::abs(r.pt("Population", i).z) < 1e-9;
        CHECK(on);
        Run c("pop.geo");
        c.set("Geometry", line(0, 0, 0, 10, 0, 0)).set("Count", I(5));
        CHECK(c.count("Population") == 5 && std::abs(c.pt("Population", 0).y) < 1e-12);
    }
    {
        Run r("cloud.sphere");
        r.set("Center", P(1, 1, 1)).set("Radius", N(2)).set("Count", I(50));
        CHECK(r.count("Cloud") == 50 && near(r.pt("Cloud", 17).DistanceTo(ON_3dPoint(1, 1, 1)), 2, 1e-9) && near(r.vec("Normals", 17).Length(), 1, 1e-9));
        Run f("cloud.random");
        f.set("Geometry", G(square(3))).set("Count", I(40));
        CHECK(f.count("Cloud") == 40);
    }
}

TEST(vt_nodes_4_fields)
{
    Run pc("field.point");
    pc.set("Point", P(0, 0, 0)).set("Charge", N(1)).set("Decay", N(2));
    const Data charge = pc.out("Field");
    CHECK(fieldOf(charge) != nullptr);
    {
        Run e("field.eval");
        e.set("Field", charge).set("Point", P(2, 0, 0));
        CHECK(near(e.vec("Tensor"), ON_3dVector(0.25, 0, 0)) && near(e.num("Strength"), 0.25));
    }
    Run sp("field.spin");
    sp.set("Strength", N(2)).set("Radius", N(1));
    const Data spin = sp.out("Field");
    {
        Run e("field.eval");
        e.set("Field", spin).set("Point", P(0.5, 0, 3));
        CHECK(near(e.vec("Tensor"), ON_3dVector(0, 1, 0)));  // half the strength halfway out, turning anticlockwise
    }
    Run lc("field.line");
    lc.set("Line", line(0, -5, 0, 0, 5, 0)).set("Charge", N(2));
    Run vf("field.force");
    vf.set("Line", line(0, 0, 0, 0, 0, 3)).set("Bounds", G(ON_BrepBox(std::array<ON_3dPoint, 8>{ON_3dPoint(-1, -1, -1), ON_3dPoint(1, -1, -1), ON_3dPoint(1, 1, -1),
                                                                                                   ON_3dPoint(-1, 1, -1), ON_3dPoint(-1, -1, 1), ON_3dPoint(1, -1, 1),
                                                                                                   ON_3dPoint(1, 1, 1), ON_3dPoint(-1, 1, 1)}.data())));
    Run m("field.merge");
    m.set("Fields", {lc.out("Field")[0], vf.out("Field")[0]});
    const Data merged = m.out("Field");
    {
        Run e("field.eval");
        e.set("Field", merged).set("Point", P(0.5, 0, 0));
        CHECK(near(e.vec("Tensor"), ON_3dVector(4, 0, 3)));  // 2 / 0.5 away from the line, plus the force inside its box
        Run out("field.eval");
        out.set("Field", merged).set("Point", P(4, 0, 0));
        CHECK(near(out.vec("Tensor"), ON_3dVector(0.5, 0, 0)));  // outside the force's bounds
        Run br("field.break");
        br.set("Field", merged);
        CHECK(br.count("Fields") == 2);
    }
    {
        Run fl("field.streamline");
        fl.set("Field", charge).set("Point", P(1, 0.0, 0)).set("Steps", I(20)).set("Step Length", N(0.5));
        const auto* c = ON_Curve::Cast(fl.geo("Curve"));
        CHECK(c && near(c->PointAtEnd(), ON_3dPoint(11, 0, 0), 1e-6));
        Run both("field.streamline");
        both.set("Field", spin).set("Point", P(1, 0, 0)).set("Steps", I(60)).set("Step Length", N(0.1)).set("Both Ways", B(true));
        const auto* s = ON_Curve::Cast(both.geo("Curve"));
        CHECK(s && near(s->PointAtStart().DistanceTo(ON_3dPoint::Origin), 1, 0.01) && near(s->PointAtEnd().DistanceTo(ON_3dPoint::Origin), 1, 0.01));
    }
    {
        Run sd("field.scalar");
        sd.set("Field", charge).set("Samples", I(11)).set("Size", N(4));
        const auto* mesh = ON_Mesh::Cast(sd.geo("Display"));
        CHECK(mesh && mesh->VertexCount() == 121 && mesh->HasVertexColors() && sd.count("Points") == 121);
        Run dd("field.direction");
        dd.set("Field", spin).set("Samples", I(5));
        CHECK(dd.count("Display") == 24);  // every sample but the axis
        Run pd("field.perp");
        pd.set("Field", vf.out("Field")).set("Samples", I(3)).set("Size", N(1));
        const auto* pm = ON_Mesh::Cast(pd.geo("Display"));
        CHECK(pm && pm->m_C.Count() == 9 && pm->m_C[4] == ON_Color(0xe0, 0x40, 0x30));
        Run td("field.tensor");
        td.set("Field", charge).set("Samples", I(4)).set("Size", N(3));
        CHECK(td.count("Display") == 16);
    }
    CHECK(!Run("field.eval").set("Field", P(1, 1)).error().empty());
}

TEST(vt_nodes_5_transforms)
{
    const Data unit = G(ON_BrepBox(std::array<ON_3dPoint, 8>{ON_3dPoint(0, 0, 0), ON_3dPoint(1, 0, 0), ON_3dPoint(1, 1, 0), ON_3dPoint(0, 1, 0),
                                                             ON_3dPoint(0, 0, 1), ON_3dPoint(1, 0, 1), ON_3dPoint(1, 1, 1), ON_3dPoint(0, 1, 1)}.data()));
    const Data big = G(ON_BrepBox(std::array<ON_3dPoint, 8>{ON_3dPoint(10, 0, 0), ON_3dPoint(12, 0, 0), ON_3dPoint(12, 3, 0), ON_3dPoint(10, 3, 0),
                                                            ON_3dPoint(10, 0, 4), ON_3dPoint(12, 0, 4), ON_3dPoint(12, 3, 4), ON_3dPoint(10, 3, 4)}.data()));
    {
        Run r("xform.map.box");
        r.set("Geometry", P(1, 1, 1)).set("Source", unit).set("Target", big);
        CHECK(near(r.pt("Geometry"), ON_3dPoint(12, 3, 4)) && xformOf(r.out("Transform")) != nullptr);
    }
    CHECK(near(Run("xform.map.rect").set("Geometry", P(1, 1, 2)).set("Source", rect(0, 0, 2, 2)).set("Target", rect(10, 0, 14, 8)).pt("Geometry"),
               ON_3dPoint(12, 4, 2)));
    {
        ON_Polyline a, b;
        for (const ON_3dPoint& p : {ON_3dPoint(0, 0, 0), ON_3dPoint(1, 0, 0), ON_3dPoint(0, 1, 0), ON_3dPoint(0, 0, 0)}) a.Append(p);
        for (const ON_3dPoint& p : {ON_3dPoint(5, 5, 0), ON_3dPoint(5, 7, 0), ON_3dPoint(3, 5, 0), ON_3dPoint(5, 5, 0)}) b.Append(p);
        CHECK(near(Run("xform.map.tri").set("Geometry", P(0.5, 0.5)).set("Source", G(new ON_PolylineCurve(a))).set("Target", G(new ON_PolylineCurve(b))).pt("Geometry"),
                   ON_3dPoint(4, 6, 0)));
    }
    CHECK(near(Run("xform.orient.dir").set("Geometry", P(1, 0, 0)).set("Point B", P(5, 5, 0)).pt("Geometry"), ON_3dPoint(5, 6, 0)));
    CHECK(near(Run("xform.project").set("Geometry", P(1, 2, 3)).pt("Geometry"), ON_3dPoint(1, 2, 0)));
    CHECK(near(Run("xform.project.along").set("Geometry", P(1, 2, 3)).set("Direction", V(1, 0, 1)).pt("Geometry"), ON_3dPoint(-2, 2, 0)));
    CHECK(near(Run("xform.shear").set("Geometry", P(0, 0, 2)).set("Grip", P(0, 0, 1)).set("Target", P(1, 0, 1)).pt("Geometry"), ON_3dPoint(2, 0, 2)));
    CHECK(near(Run("xform.shear.angle").set("Geometry", P(0, 0, 1)).set("Angle X", N(45)).pt("Geometry"), ON_3dPoint(1, 0, 1)));
    {
        Run r("xform.array.rect");
        r.set("Geometry", P(0, 0)).set("X Count", I(2)).set("Y Count", I(3)).set("X Spacing", N(5)).set("Y Spacing", N(1));
        CHECK(r.count("Geometry") == 6 && r.tree("Geometry").branches.size() == 2 && near(r.pt("Geometry", 5), ON_3dPoint(5, 2, 0)));
        Run b("xform.array.box");
        b.set("Geometry", P(0, 0)).set("X Count", I(2)).set("Y Count", I(2)).set("Z Count", I(2));
        CHECK(b.count("Geometry") == 8 && b.tree("Geometry").branches.size() == 4);
    }
    {
        Run r("xform.array.curve");
        r.set("Geometry", P(0, 0)).set("Curve", line(0, 0, 0, 10, 0, 0)).set("Count", I(3));
        CHECK(r.count("Geometry") == 3 && near(r.pt("Geometry", 2), ON_3dPoint(10, 0, 0), 1e-6));
        Run k("xform.kaleidoscope");
        k.set("Geometry", P(2, 1)).set("Segments", I(4));
        CHECK(k.count("Geometry") == 8 && near(k.pt("Geometry", 1), ON_3dPoint(2, -1, 0)) && near(k.pt("Geometry", 2), ON_3dPoint(-1, 2, 0)));
    }
    CHECK(near(Run("xform.move.away").set("Geometry", P(3, 4)).set("Emitter", P(0, 0)).set("Distance", N(5)).pt("Geometry"), ON_3dPoint(6, 8, 0)));
    {
        Run r("xform.move.plane");
        r.set("Geometry", big).set("Plane", PL(ON_Plane(ON_3dPoint(0, 0, -3), ON_3dVector::ZAxis)));
        ON_BoundingBox b;
        CHECK(r.geo("Geometry") && r.geo("Geometry")->GetBoundingBox(b) && near(b.m_min.z, -3, 1e-9));
        Run stay("xform.move.plane");
        stay.set("Geometry", P(0, 0, 5)).set("Above", B(false));
        CHECK(near(stay.pt("Geometry"), ON_3dPoint(0, 0, 5)));
    }
    CHECK(near(Run("xform.rotate.line").set("Geometry", P(1, 0, 0)).set("Axis", line(0, 0, 0, 0, 0, 1)).pt("Geometry"), ON_3dPoint(0, 1, 0)));
    CHECK(near(Run("xform.rotate.dir").set("Geometry", P(2, 0, 0)).set("Center", P(1, 0, 0)).pt("Geometry"), ON_3dPoint(1, 1, 0)));
    // Transformations as values: Move's Transform, compounded with Rotate's, applied, inverted, split.
    {
        Run mv("xf.move");
        mv.set("Geometry", P(0, 0)).set("Motion", V(1, 0, 0));
        Run rot("xf.rotate");
        rot.set("Geometry", P(0, 0)).set("Angle", N(90));
        Run c("xform.compound");
        c.set("Transforms", {mv.out("Transform")[0], rot.out("Transform")[0]});
        const Data comp = c.out("Transform");
        CHECK(near(Run("xform.apply").set("Geometry", P(1, 0)).set("Transform", comp).pt("Geometry"), ON_3dPoint(0, 2, 0)));  // moved, then turned
        Run inv("xform.inverse");
        inv.set("Transform", comp);
        CHECK(near(Run("xform.apply").set("Geometry", P(0, 2)).set("Transform", inv.out("Transform")).pt("Geometry"), ON_3dPoint(1, 0, 0)));
        CHECK(Run("xform.split").set("Transform", comp).count("Fragments") == 2);
        CHECK(!Run("xform.inverse").set("Transform", PL(ON_Plane::World_xy)).error().empty());
    }
    // Groups: made, merged, split, named, moved as one.
    {
        Run g("grp.make");
        g.set("Geometry", Ps({ON_3dPoint(1, 0, 0), ON_3dPoint(2, 0, 0)}));
        const Data grp = g.out("Group");
        Run mv("xf.move");
        mv.set("Geometry", grp).set("Motion", V(0, 0, 1));
        Run un("grp.ungroup");
        un.set("Group", mv.out("Geometry"));
        CHECK(un.count("Geometry") == 2 && near(un.pt("Geometry", 1), ON_3dPoint(2, 0, 1)));
        Run m("grp.merge");
        m.set("Group A", grp).set("Group B", grp);
        CHECK(groupOf(m.out("Group")) && groupOf(m.out("Group"))->items.size() == 4);
        Run s("grp.split");
        s.set("Group", m.out("Group")).set("Indices", {Value::integer(-1), Value::integer(0)}).set("Wrap", B(true));
        CHECK(groupOf(s.out("Group A"))->items.size() == 2 && groupOf(s.out("Group B"))->items.size() == 2);
        Run n("grp.named");
        n.set("Group", grp).set("Name", T("posts"));
        Run back("grp.named");
        back.set("Group", n.out("Group"));
        CHECK(back.txt("Name") == "posts" && back.count("Geometry") == 2);
    }
}

TEST(vt_nodes_6_morphs)
{
    // A unit cube's box onto a twisted box twice as big, its top turned; a point and a line follow.
    Run tb("morph.twistedbox");
    tb.set("Corner B", P(2, 0, 0)).set("Corner C", P(2, 2, 0)).set("Corner D", P(0, 2, 0)).set("Corner E", P(0, 0, 2)).set("Corner F", P(2, 0, 2))
        .set("Corner G", P(2, 2, 2)).set("Corner H", P(0, 2, 2));
    const Data target = tb.out("Box");
    Corners c;
    CHECK(boxCorners(target[0], c) && near(c[6], ON_3dPoint(2, 2, 2)));
    const Data unit = G(ON_BrepBox(std::array<ON_3dPoint, 8>{ON_3dPoint(0, 0, 0), ON_3dPoint(1, 0, 0), ON_3dPoint(1, 1, 0), ON_3dPoint(0, 1, 0),
                                                             ON_3dPoint(0, 0, 1), ON_3dPoint(1, 0, 1), ON_3dPoint(1, 1, 1), ON_3dPoint(0, 1, 1)}.data()));
    CHECK(near(Run("morph.box").set("Geometry", P(0.5, 0.25, 1)).set("Reference", unit).set("Target", target).pt("Geometry"), ON_3dPoint(1, 0.5, 2), 1e-9));
    {
        Run r("morph.box");
        r.set("Geometry", unit).set("Reference", unit).set("Target", target);
        ON_BoundingBox b;
        CHECK(ON_Brep::Cast(r.geo("Geometry")) && r.geo("Geometry")->GetBoundingBox(b) && near(b.m_max, ON_3dPoint(2, 2, 2), 1e-6));
    }
    // On a 4 by 4 square: a surface box 1 high over its middle quarter, and a box morph into it.
    {
        Run sb("morph.surfacebox");
        sb.set("Surface", G(square(4))).set("U Start", N(0.25)).set("U End", N(0.75)).set("V Start", N(0.25)).set("V End", N(0.75));
        CHECK(boxCorners(sb.out("Box")[0], c) && near(c[0], ON_3dPoint(1, 1, 0)) && near(c[6], ON_3dPoint(3, 3, 1)));
        Run bb("morph.blendbox");
        ON_Brep* top = square(4);
        top->Translate(ON_3dVector(0, 0, 5));
        bb.set("Surface A", G(square(4))).set("Surface B", G(top));
        CHECK(boxCorners(bb.out("Box")[0], c) && near(c[7], ON_3dPoint(0, 4, 5)));
        Run sm("morph.surface");
        sm.set("Geometry", P(0.5, 0.5, 1)).set("Reference", unit).set("Surface", G(square(4))).set("Height", N(3));
        CHECK(near(sm.pt("Geometry"), ON_3dPoint(2, 2, 3), 1e-9));
    }
    {
        // Two triangles of a mesh: two copies.
        auto* mesh = new ON_Mesh(2, 4, true, false);
        mesh->SetVertex(0, ON_3dPoint(0, 0, 0)), mesh->SetVertex(1, ON_3dPoint(1, 0, 0)), mesh->SetVertex(2, ON_3dPoint(1, 1, 0)), mesh->SetVertex(3, ON_3dPoint(0, 1, 0));
        mesh->SetTriangle(0, 0, 1, 2), mesh->SetTriangle(1, 0, 2, 3);
        mesh->ComputeFaceNormals();
        Run r("morph.tomesh");
        r.set("Geometry", unit).set("Mesh", G(mesh)).set("Height", N(0.5));
        CHECK(r.count("Geometry") == 2);
    }
    {
        // Bend: the 10 long spine along x onto a quarter circle of the same length.
        ON_Arc arc(ON_Circle(ON_Plane::World_xy, ON_3dPoint(0, 20 / ON_PI, 0), 20 / ON_PI), ON_Interval(-ON_PI / 2, 0));
        Run r("morph.bend");
        r.set("Geometry", P(10, 0, 0)).set("Arc", G(new ON_ArcCurve(arc)));
        CHECK(near(r.pt("Geometry"), arc.EndPoint(), 1e-3));
    }
    CHECK(near(Run("morph.twist").set("Geometry", P(1, 0, 10)).set("Axis", line(0, 0, 0, 0, 0, 10)).set("Angle", N(90)).pt("Geometry"), ON_3dPoint(0, 1, 10), 1e-9));
    {
        Run r("morph.twist");
        r.set("Geometry", line(1, 0, 0, 1, 0, 10)).set("Axis", line(0, 0, 0, 0, 0, 10)).set("Angle", N(180));
        const auto* crv = ON_Curve::Cast(r.geo("Geometry"));
        CHECK(crv && near(crv->PointAtEnd(), ON_3dPoint(-1, 0, 10), 1e-6) && near(crv->PointAt(crv->Domain().Mid()).DistanceTo(ON_3dPoint(0, 0, 5)), 1, 0.01));
        Run rigid("morph.twist");
        rigid.set("Geometry", line(1, 0, 0, 1, 0, 10)).set("Axis", line(0, 0, 0, 0, 0, 10)).set("Angle", N(180)).set("Rigid", B(true));
        // Rigid: the line only moves, as its middle (1, 0, 5) does: a quarter turn there, to (0, 1, 5).
        CHECK(ON_Curve::Cast(rigid.geo("Geometry")) && near(ON_Curve::Cast(rigid.geo("Geometry"))->PointAtStart(), ON_3dPoint(0, 1, 0), 1e-6));
    }
    CHECK(near(Run("morph.taper").set("Geometry", P(1, 0, 10)).set("Axis", line(0, 0, 0, 0, 0, 10)).pt("Geometry"), ON_3dPoint(0.5, 0, 10), 1e-9));
    CHECK(near(Run("morph.stretch").set("Geometry", P(0, 1, 1)).set("Axis", line(0, 0, 0, 0, 0, 1)).set("Length", N(3)).pt("Geometry"), ON_3dPoint(0, 1, 3), 1e-9));
    CHECK(near(Run("morph.flow").set("Geometry", P(5, 0, 0)).set("Base", line(0, 0, 0, 10, 0, 0)).set("Target", line(0, 0, 0, 0, 10, 0)).pt("Geometry"),
               ON_3dPoint(0, 5, 0), 1e-3));
    {
        Run r("morph.maelstrom");
        r.set("Geometry", P(0.000001, 0, 0)).set("Radius", N(5)).set("Angle", N(90));
        CHECK(near(r.pt("Geometry"), ON_3dPoint(0, 0.000001, 0), 1e-9));
        CHECK(near(Run("morph.maelstrom").set("Geometry", P(6, 0, 0)).pt("Geometry"), ON_3dPoint(6, 0, 0)));
    }
    {
        Run r("morph.splop");
        r.set("Geometry", P(0, 0, 1)).set("Surface", G(square(4))).set("Rigid", B(true));
        CHECK(near(r.pt("Geometry"), ON_3dPoint(2, 2, 1), 1e-6));
    }
    {
        ON_Brep* top = square(4);
        top->Translate(ON_3dVector(0, 0, 5));
        CHECK(near(Run("morph.sporph").set("Geometry", P(1, 3, 0)).set("Base", G(square(4))).set("Target", G(top)).pt("Geometry"), ON_3dPoint(1, 3, 5), 1e-6));
        ON_Brep* wide = square(8);
        Run m("morph.maptosrf");
        m.set("Curve", line(1, 1, 0, 3, 1, 0)).set("Source", G(square(4))).set("Target", G(wide));
        const auto* crv = ON_Curve::Cast(m.geo("Curve"));
        CHECK(crv && near(crv->PointAtEnd(), ON_3dPoint(6, 2, 0), 1e-6));
    }
    {
        Run r("morph.mirror.curve");
        r.set("Point", P(3, 2, 0)).set("Curve", line(0, 0, 0, 10, 0, 0));
        CHECK(near(r.pt("Point"), ON_3dPoint(3, -2, 0)) && near(r.num("Distance"), 2));
        Run t("morph.mirror.curve");
        t.set("Point", P(3, 2, 0)).set("Curve", line(0, 0, 0, 10, 0, 0)).set("Tangent", B(false));
        CHECK(near(t.pt("Point"), ON_3dPoint(3, -2, 0)));
        CHECK(near(Run("morph.mirror.surface").set("Geometry", P(1, 1, 3)).set("Surface", G(square(4))).pt("Geometry"), ON_3dPoint(1, 1, -3), 1e-6));
    }
    {
        Run r("morph.pointdeform");
        r.set("Geometry", line(0, 0, 0, 10, 0, 0)).set("Points", P(9, 0, 0)).set("Motion", V(0, 0, 4));
        const auto* crv = ON_Curve::Cast(r.geo("Geometry"));
        CHECK(crv && near(crv->PointAtEnd(), ON_3dPoint(10, 0, 4)) && near(crv->PointAtStart(), ON_3dPoint(0, 0, 0)));
        Run s("morph.pointdeform");
        s.set("Geometry", G(square(4))).set("Points", P(4, 4, 0)).set("Motion", V(0, 0, 1));
        CHECK(ON_Surface::Cast(s.geo("Geometry")) != nullptr);
    }
    {
        Run r("morph.spatial");
        r.set("Geometry", P(0, 0, 0)).set("Points", P(0, 0, 0)).set("Forces", V(0, 0, 2)).set("Radius", N(1));
        CHECK(near(r.pt("Geometry"), ON_3dPoint(0, 0, 2)));
        CHECK(near(Run("morph.spatial").set("Geometry", P(5, 0, 0)).set("Points", P(0, 0, 0)).set("Forces", V(0, 0, 2)).set("Radius", N(1)).pt("Geometry"),
                   ON_3dPoint(5, 0, 0)));
    }
    CHECK(near(Run("morph.camera").set("Geometry", P(1, 2, 3)).set("Point", P(0, 0, 1)).set("Factor", N(2)).pt("Geometry"), ON_3dPoint(-2, -4, -3)));
    {
        // Card BASE-A: a line 3 above a 4 by 4 square put onto it, then 1 off it along the normal.
        Run r("morph.conform");
        r.set("Geometry", line(1, 2, 3, 3, 2, 3)).set("Guide", G(square(4)));
        const auto* crv = ON_Curve::Cast(r.geo("Geometry"));
        CHECK(crv && std::abs(crv->PointAtStart().z) < 1e-3 && std::abs(crv->PointAtEnd().z) < 1e-3);
        Run o("morph.conform");
        o.set("Geometry", line(1, 2, 3, 3, 2, 3)).set("Guide", G(square(4))).set("Offset", N(1));
        const auto* off = ON_Curve::Cast(o.geo("Geometry"));
        CHECK(off && std::abs(std::abs(off->PointAtStart().z) - 1) < 1e-3);
    }
}

// A hexagonal grid's centres, their distance to an attractor remapped into radii, circles drawn: one circle per cell,
// smaller near the attractor; the tree of columns carried through.
TEST(vt_nodes_7_attractor_graph)
{
    dn::Document model;
    Graph g;
    Evaluator ev{g};
    EvalContext ctx;
    ctx.model = &model;
    const NodeId hex = g.add("grid.hex"), dist = g.add("vec.distance"), remap = g.add("math.remap"), xy = g.add("vec.plane.xy"),
                 circle = g.add("crv.circle");
    CHECK(hex && dist && remap && xy && circle);
    g.setValue(hex, "Extent X", I(6));
    g.setValue(hex, "Extent Y", I(5));
    g.setValue(dist, "B", P(0, 0, 0));
    g.setValue(remap, "Source Start", N(0));
    g.setValue(remap, "Source End", N(12));
    g.setValue(remap, "Target Start", N(0.1));
    g.setValue(remap, "Target End", N(0.8));
    CHECK(g.connect(hex, "Points", dist, "A"));
    CHECK(g.connect(dist, "Distance", remap, "Value"));
    const NodeKind* ck = g.kindOf(circle);
    CHECK(ck && ck->input("Plane") && ck->input("Radius"));
    CHECK(g.connect(hex, "Points", xy, "Origin"));
    CHECK(g.connect(xy, "Plane", circle, "Plane"));
    CHECK(g.connect(remap, "Result", circle, "Radius"));
    ev.runAll(ctx);
    const NodeState* s = g.state(circle);
    CHECK(s && s->error.empty() && s->outputs[0].size() == 30 && s->trees[0].branches.size() == 6);
    const auto* first = ON_Curve::Cast(s->outputs[0][0].asGeometry()->get());
    const auto* last = ON_Curve::Cast(s->outputs[0][29].asGeometry()->get());
    ON_Arc c0, c1;
    CHECK(first && last && first->IsArc(nullptr, &c0) && last->IsArc(nullptr, &c1) && c0.Radius() < c1.Radius() && near(c0.Radius(), 0.1, 1e-9));
}

// Card 38B's Points in Region (its own tests are in test_batch38b.cpp): one point in a box, one out.
TEST(vt_nodes_y_points_in_region)
{
    ON_3dPoint c[8] = {ON_3dPoint(0, 0, 0), ON_3dPoint(1, 0, 0), ON_3dPoint(1, 1, 0), ON_3dPoint(0, 1, 0),
                       ON_3dPoint(0, 0, 1), ON_3dPoint(1, 0, 1), ON_3dPoint(1, 1, 1), ON_3dPoint(0, 1, 1)};
    Run r("pt.in.region");
    r.set("Points", {Value::point(ON_3dPoint(0.5, 0.5, 0.5)), Value::point(ON_3dPoint(2, 0.5, 0.5))});
    r.set("Regions", {Value::geometry(Value::Geometry(ON_BrepBox(c)))});
    CHECK(r.out("Inside").size() == 1 && r.out("Outside").size() == 1);
}

// Card NPICK's Pick Points and Points by Region (their own tests are in test_node_point_pick.cpp):
// no picks pass nothing; BelowZ keeps the one low point.
TEST(vt_nodes_y_point_pick)
{
    Run p("pt.pick");
    p.set("Geometry", {Value::point(ON_3dPoint(0, 0, 0)), Value::point(ON_3dPoint(1, 0, 0))});
    CHECK(p.out("Points").empty());
    Run r("pt.pick.region");
    r.set("Points", {Value::point(ON_3dPoint(0, 0, -1)), Value::point(ON_3dPoint(1, 0, 2))});
    r.set("Z", {Value::number(0)});
    CHECK(r.out("Points").size() == 1 && r.out("Rest").size() == 1);
}

// Every kind of this card has its sentence and was run above.
// Batch 54's SDF nodes (docs/commands/batch54_plan.md) are run here too, so the coverage below holds them.
TEST(vt_nodes_y_sdf_54)
{
    // 54B: SDF Region: a ball half sunk in a slab's top, worked in by displacement; the top rises to the ball's.
    ON_3dPoint c[8] = {ON_3dPoint(0, 0, 0), ON_3dPoint(40, 0, 0), ON_3dPoint(40, 40, 0), ON_3dPoint(0, 40, 0),
                       ON_3dPoint(0, 0, 10), ON_3dPoint(40, 0, 10), ON_3dPoint(40, 40, 10), ON_3dPoint(0, 40, 10)};
    dn::SdfTree ball;
    dn::SdfNode b;
    b.shape = dn::SdfShape::Sphere;
    b.size = ON_3dVector(4, 4, 4);
    ball.root.children.push_back(b);
    Run r("sdf.region");
    r.set("Geometry", G(ON_BrepBox(c)));
    r.set("SDF", G(new ON_Mesh(dn::sdfCarrier(ball, ON_Xform::TranslationTransformation(20, 20, 10)))));
    r.set("Blend", N(1));
    r.set("Max Depth", N(6));
    const Data& g = r.out("Geometry");
    const ON_Mesh* m = g.empty() ? nullptr : ON_Mesh::Cast(g[0].asGeometry() ? g[0].asGeometry()->get() : nullptr);
    CHECK(m != nullptr);
    if (m) CHECK(std::abs(m->BoundingBox().m_max.z - 14) < 0.7);
    const Data& mode = r.out("Mode");
    CHECK(!mode.empty() && mode[0].asText() && *mode[0].asText() == "Displace");
}

// Card 54D: the volume nodes. An SDF value's distance at a point, and SDF parts made directly.
static double sdfAt54(const Data& d, const ON_3dPoint& p)
{
    const ON_Geometry* g = d.empty() || !d[0].asGeometry() ? nullptr : d[0].asGeometry()->get();
    auto o = g ? dn::sdfOf(*g) : std::nullopt;
    if (!o) return 1e9;
    ON_Xform inv = o->toWorld.Inverse();
    return dn::sdfDistance(o->tree, inv * p);
}
static dn::SdfNode part54(dn::SdfShape s, ON_3dVector size, ON_3dPoint at, double blend = 0)
{
    dn::SdfNode n;
    n.shape = s;
    n.size = size;
    n.blend = blend;
    n.xform = ON_Xform::TranslationTransformation(at - ON_3dPoint::Origin);
    return n;
}
static Data carrier54(std::vector<dn::SdfNode> parts)
{
    dn::SdfTree t;
    t.root.children = std::move(parts);
    return G(new ON_Mesh(dn::sdfCarrier(t)));
}

TEST(vt_nodes_y_sdf_54d)
{
    const Data ball = carrier54({part54(dn::SdfShape::Sphere, ON_3dVector(5, 5, 5), ON_3dPoint(0, 0, 0))});
    // Offset: +2 and -2 on a ball of radius 5, exact and not; within a cell (64 cells over about 14: 0.22).
    for (bool exact : {false, true})
        for (double d : {2.0, -2.0}) {
            Run r("sdf.offset");
            r.set("SDF", ball).set("Distance", N(d)).set("Exact", B(exact)).set("Resolution", I(64));
            const Data& o = r.out("SDF");
            for (const ON_3dPoint& p : {ON_3dPoint(5 + d, 0, 0), ON_3dPoint(0, 0, -(5 + d)), ON_3dPoint(0, (5 + d) * 0.6, (5 + d) * 0.8)}) {
                const double v = sdfAt54(o, p);
                if (std::abs(v) > 0.25) std::printf("  offset %g exact %d: %g at %g,%g,%g\n", d, int(exact), v, p.x, p.y, p.z);
                CHECK(std::abs(v) < 0.25);
            }
        }
    // Two blended boxes, offset 1.5 exactly: every point of the offset surface is 1.5 from the blended surface.
    {
        const Data boxes = carrier54({part54(dn::SdfShape::Box, ON_3dVector(10, 10, 10), ON_3dPoint(0, 0, 0)),
                                      part54(dn::SdfShape::Box, ON_3dVector(10, 10, 10), ON_3dPoint(8, 6, 4), 3)});
        Run r("sdf.offset");
        r.set("SDF", boxes).set("Distance", N(1.5)).set("Exact", B(true)).set("Resolution", I(96));
        const Data& o = r.out("SDF");
        auto oo = dn::sdfOf(*o[0].asGeometry()->get());
        CHECK(oo.has_value());
        auto io = dn::sdfOf(*boxes[0].asGeometry()->get());
        dn::SdfMeshSettings fine;
        fine.resolution = 256;
        const ON_Mesh orig = dn::sdfMesh(io->tree, fine);
        dn::TriangleTree tt(dn::trianglesOfMeshes({&orig}));
        dn::SdfMeshSettings ms;
        ms.resolution = 96;
        const ON_Mesh off = dn::sdfMesh(oo->tree, ms);
        CHECK(off.m_V.Count() > 100);
        const double cell = oo->tree.root.children[0].field->h;
        double worst = 0, worstPlain = 0;
        for (int i = 0; i < off.m_V.Count(); i += 7) worst = std::max(worst, std::abs(tt.nearest(off.Vertex(i)).distance - 1.5));
        // the plain offset of a blend is not this exact (in the seam the blended distance is less than the truth)
        Run p("sdf.offset");
        p.set("SDF", boxes).set("Distance", N(1.5));
        auto po = dn::sdfOf(*p.out("SDF")[0].asGeometry()->get());
        const ON_Mesh plain = dn::sdfMesh(po->tree, ms);
        for (int i = 0; i < plain.m_V.Count(); i += 7) worstPlain = std::max(worstPlain, std::abs(tt.nearest(plain.Vertex(i)).distance - 1.5));
        std::printf("  blended boxes offset 1.5: exact worst %.3f, plain worst %.3f (cell %.3f)\n", worst, worstPlain, cell);
        CHECK(worst < cell);
    }
    // Close fills a gap 1 wide between two boxes; Open takes off a rod 1 across.
    {
        const Data two = carrier54({part54(dn::SdfShape::Box, ON_3dVector(10, 10, 10), ON_3dPoint(5, 5, 5)),
                                    part54(dn::SdfShape::Box, ON_3dVector(10, 10, 10), ON_3dPoint(16, 5, 5))});
        CHECK(sdfAt54(two, ON_3dPoint(10.5, 5, 5)) > 0.4);
        Run r("sdf.morph");
        r.set("SDF", two).set("Mode", T("Close")).set("Radius", N(1)).set("Resolution", I(96));
        const Data& o = r.out("SDF");
        CHECK(sdfAt54(o, ON_3dPoint(10.5, 5, 5)) < 0);
        CHECK(sdfAt54(o, ON_3dPoint(10.5, 5, 2)) < 0);
        CHECK(std::abs(sdfAt54(o, ON_3dPoint(0, 5, 5))) < 0.3);  // the outer side stays
        const Data rod = carrier54({part54(dn::SdfShape::Box, ON_3dVector(10, 10, 10), ON_3dPoint(0, 0, 0)),
                                    part54(dn::SdfShape::Cylinder, ON_3dVector(0.5, 0, 10), ON_3dPoint(0, 0, 10))});
        CHECK(sdfAt54(rod, ON_3dPoint(0, 0, 10)) < 0);
        Run r2("sdf.morph");
        r2.set("SDF", rod).set("Mode", T("Open")).set("Radius", N(0.75)).set("Resolution", I(96));
        const Data& o2 = r2.out("SDF");
        CHECK(sdfAt54(o2, ON_3dPoint(0, 0, 10)) > 0);
        CHECK(sdfAt54(o2, ON_3dPoint(0, 0, 0)) < -1);  // deep inside: the band's depth (true distances only near the surface)
        CHECK(std::abs(sdfAt54(o2, ON_3dPoint(5, 0, 0))) < 0.3);  // the box's side stays
    }
    // Smooth: a box's flat side stays, its corner rounds off (moves in).
    {
        const Data box = carrier54({part54(dn::SdfShape::Box, ON_3dVector(10, 10, 10), ON_3dPoint(0, 0, 0))});
        Run r("sdf.smooth");
        r.set("SDF", box).set("Iterations", I(3)).set("Width", I(1)).set("Resolution", I(48));
        const Data& o = r.out("SDF");
        CHECK(std::abs(sdfAt54(o, ON_3dPoint(5, 0, 0))) < 0.2);
        CHECK(sdfAt54(o, ON_3dPoint(4.9, 4.9, 4.9)) > 0);
    }
    // Blend: T 0 and 1 are A and B; halfway between.
    {
        const Data big = carrier54({part54(dn::SdfShape::Sphere, ON_3dVector(8, 8, 8), ON_3dPoint(0, 0, 0))});
        for (double tt : {0.0, 1.0, 0.5}) {
            Run r("sdf.blend");
            r.set("A", ball).set("B", big).set("T", N(tt)).set("Resolution", I(64));
            const Data& o = r.out("SDF");
            CHECK(std::abs(sdfAt54(o, ON_3dPoint(5 + 3 * tt, 0, 0))) < 0.15);
            const ON_3dPoint q(1, 2, 3);
            CHECK(std::abs(sdfAt54(o, q) - ((1 - tt) * sdfAt54(ball, q) + tt * sdfAt54(big, q))) < 0.1);
        }
    }
    // Union All equals SDF Union two by two.
    {
        const Data a = carrier54({part54(dn::SdfShape::Sphere, ON_3dVector(3, 3, 3), ON_3dPoint(0, 0, 0))});
        const Data b = carrier54({part54(dn::SdfShape::Sphere, ON_3dVector(3, 3, 3), ON_3dPoint(4, 0, 0))});
        const Data c = carrier54({part54(dn::SdfShape::Box, ON_3dVector(3, 3, 3), ON_3dPoint(2, 3, 0))});
        Data all = a;
        all.push_back(b[0]), all.push_back(c[0]);
        Run r("sdf.union_all");
        r.set("SDFs", all).set("Blend", N(1.5));
        const Data& o = r.out("SDF");
        Run u1("sdf.union");
        u1.set("A", a).set("B", b).set("Blend", N(1.5));
        const Data ab = u1.out("SDF");
        Run u2("sdf.union");
        u2.set("A", ab).set("B", c).set("Blend", N(1.5));
        const Data& abc = u2.out("SDF");
        double worst = 0;
        for (int i = 0; i < 200; ++i) {
            const ON_3dPoint p(-4 + (i % 7) * 1.7, -4 + (i / 7 % 5) * 2.1, -3 + (i / 35) * 1.3);
            worst = std::max(worst, std::abs(sdfAt54(o, p) - sdfAt54(abc, p)));
        }
        CHECK(worst < 1e-9);
    }
    // Sample on the ball: distance, normal, nearest point and inside.
    {
        Run r("sdf.sample");
        r.set("SDF", ball).set("Point", P(0, 6, 8));
        CHECK(std::abs(number(r.out("Distance")) - 5) < 1e-6);
        const ON_3dVector n = vectorOf(r.out("Normal"));
        CHECK((n - ON_3dVector(0, 0.6, 0.8)).Length() < 1e-4);
        CHECK(pointOf(r.out("Closest")).DistanceTo(ON_3dPoint(0, 3, 4)) < 1e-4);
        CHECK(!yes(r.out("Inside")));
        Run r2("sdf.sample");
        r2.set("SDF", ball).set("Point", P(1, 1, 1));
        CHECK(yes(r2.out("Inside")));
    }
    // Info: a ball's volume and area within 1 %, its box, its parts.
    {
        Run r("sdf.info");
        r.set("SDF", ball).set("Resolution", I(96));
        const double v = number(r.out("Volume")), a = number(r.out("Area"));
        std::printf("  ball volume %.2f (%.2f), area %.2f (%.2f)\n", v, 4.0 / 3 * ON_PI * 125, a, 4 * ON_PI * 25);
        CHECK(std::abs(v / (4.0 / 3 * ON_PI * 125) - 1) < 0.01);
        CHECK(std::abs(a / (4 * ON_PI * 25) - 1) < 0.01);
        CHECK(integerOf(r.out("Parts")) == 1);
        CHECK(integerOf(r.out("Exact Parts")) == 1);
        const ON_Geometry* box = geometryOf(r.out("Box"));
        CHECK(box && std::abs(box->BoundingBox().Diagonal().x - 10) < 0.1);
    }
    // Timings at 128 cells (the SDF's own resolution), two blended boxes.
    {
        const Data boxes = carrier54({part54(dn::SdfShape::Box, ON_3dVector(10, 10, 10), ON_3dPoint(0, 0, 0)),
                                      part54(dn::SdfShape::Box, ON_3dVector(10, 10, 10), ON_3dPoint(8, 6, 4), 3)});
        auto timed = [&](const char* key, std::function<void(Run&)> set) {
            Run r(key);
            set(r);
            const auto t0 = std::chrono::steady_clock::now();
            r.state();
            std::printf("  %s at 128 cells: %.2f s\n", key, std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count());
        };
        timed("sdf.offset", [&](Run& r) { r.set("SDF", boxes).set("Distance", N(1)).set("Exact", B(true)).set("Resolution", I(128)); });
        timed("sdf.morph", [&](Run& r) { r.set("SDF", boxes).set("Radius", N(1)).set("Resolution", I(128)); });
        timed("sdf.smooth", [&](Run& r) { r.set("SDF", boxes).set("Iterations", I(2)).set("Resolution", I(128)); });
        timed("sdf.blend", [&](Run& r) { r.set("A", boxes).set("B", ball).set("T", N(0.5)).set("Resolution", I(128)); });
        timed("sdf.info", [&](Run& r) { r.set("SDF", boxes).set("Resolution", I(128)); });
    }
}

// ---- card HSNODE (docs/commands/hard_surface_nodes.md): the hard-surface kinds. This program has no OCCT: what only
// OCCT does (two chamfer distances, a radius changing along an edge) says so; tests/occt/test_occt_hs_nodes.cpp does them.

namespace {

Data boxData(double x, double y, double z)
{
    const ON_3dPoint c[8] = {ON_3dPoint(0, 0, 0), ON_3dPoint(x, 0, 0), ON_3dPoint(x, y, 0), ON_3dPoint(0, y, 0), ON_3dPoint(0, 0, z), ON_3dPoint(x, 0, z), ON_3dPoint(x, y, z), ON_3dPoint(0, y, z)};
    return G(ON_BrepBox(c));
}
const ON_Brep* brepOut(Run& r, const char* output) { return ON_Brep::Cast(r.geo(output)); }
double volumeOf(const ON_Brep* b) { return b ? dn::brepVolume(*b).value : NAN; }
double areaOf(const ON_Brep* b) { return b ? dn::brepArea(*b).value : NAN; }
// The names of the box's four upright edges (neither top nor bottom in them), as Part Names gives them.
Data uprightEdges(const Data& box)
{
    Run names("hs.names");
    names.set("Solid", box);
    Data d;
    for (const Value& v : names.out("Edge Names"))
        if (const std::string* t = v.asText(); t && t->find("top") == std::string::npos && t->find("bottom") == std::string::npos) d.push_back(v);
    return d;
}
ON_Brep* squareAt(double x0, double x1, double y0, double y1, double z)
{
    ON_PlaneSurface ps(ON_Plane(ON_3dPoint(0, 0, z), ON_3dVector::ZAxis));
    ps.SetExtents(0, ON_Interval(x0, x1), true);
    ps.SetExtents(1, ON_Interval(y0, y1), true);
    return ps.BrepForm();
}

}  // namespace

TEST(vt_nodes_y_hard_surface_names_chamfer)
{
    const Data box = boxData(10, 10, 10);
    {
        Run r("hs.names");
        r.set("Solid", box);
        CHECK(r.count("Face Names") == 6 && r.count("Edge Names") == 12);
        bool top = false;
        for (const Value& v : r.out("Face Names")) top = top || toText(v) == "top";
        CHECK(top);
        CHECK(!Run("hs.names").set("Solid", line(0, 0, 0, 1, 0, 0)).error().empty());
    }
    const Data upright = uprightEdges(box);
    CHECK(upright.size() == 4);
    {
        Run r("hs.chamfer");
        r.set("Solid", box).set("Edges", upright).set("Distance", N(1));
        const ON_Brep* b = brepOut(r, "Solid");
        CHECK(b && b->IsSolid() && b->m_F.Count() == 10 && b->m_E.Count() == 24);
        CHECK(near(volumeOf(b), 1000 - 4 * 0.5 * 10, 1e-6) && near(r.num("Volume"), 980, 1e-6));
        CHECK(near(areaOf(b), 2 * (100 - 4 * 0.5) + 4 * 8 * 10 + 4 * std::sqrt(2.0) * 10, 1e-6));
        CHECK(r.txt("Done") == "4" && r.txt("Kernel") == "Sophicfire");
        std::printf("    chamfer: %d faces, %d edges, volume %.6g\n", b ? b->m_F.Count() : 0, b ? b->m_E.Count() : 0, volumeOf(b));
    }
    {
        // By index, the two distances the same (Distance 2 equal): an even chamfer too.
        Run r("hs.chamfer");
        r.set("Solid", box).set("Edges", I(0)).set("Distance", N(2)).set("Distance 2", N(2));
        CHECK(r.error().empty() && near(r.num("Volume"), 1000 - 0.5 * 4 * 10, 1e-6));
    }
    // Bad input: a name not there (the error lists the names), an index past the end, no distance, two distances here.
    std::string e = Run("hs.chamfer").set("Solid", box).set("Edges", T("side.nowhere|top")).error();
    CHECK(e.find("no edge named 'side.nowhere|top'") != std::string::npos && e.find("|top") != e.rfind("side.nowhere|top"));
    e = Run("hs.chamfer").set("Solid", box).set("Edges", I(99)).error();
    CHECK(e.find("no edge 99") != std::string::npos);
    CHECK(!Run("hs.chamfer").set("Solid", box).set("Edges", upright).set("Distance", N(0)).error().empty());
    CHECK(Run("hs.chamfer").set("Solid", box).error().find("give the edges") != std::string::npos);
    if (!dn::occtShapingAvailable()) {
        e = Run("hs.chamfer").set("Solid", box).set("Edges", upright).set("Distance", N(1)).set("Distance 2", N(2)).error();
        CHECK(e.find("OCCT") != std::string::npos);
    }
    // Too big: two chamfers 8 on a face 10 wide would cut each other; the error names the edges and says how big may do.
    e = Run("hs.chamfer").set("Solid", box).set("Edges", upright).set("Distance", N(8)).error();
    std::printf("    too big a chamfer: %s\n", e.c_str());
    CHECK(e.find("too big for edge") != std::string::npos && e.find("less than 5") != std::string::npos);
    // An open edge (a surface's) cannot be chamfered: said by name.
    e = Run("hs.chamfer").set("Solid", G(square(10))).set("Edges", I(0)).error();
    CHECK(e.find("not between two faces") != std::string::npos);
}

TEST(vt_nodes_y_hard_surface_shell_fillet)
{
    const Data box = boxData(10, 10, 10);
    {
        Run r("hs.shell");
        r.set("Solid", box).set("Thickness", N(1)).set("Open Faces", T("top"));
        const ON_Brep* b = brepOut(r, "Solid");
        CHECK(b && b->IsSolid());
        CHECK(near(volumeOf(b), 1000 - 8 * 8 * 9, 1e-6) && near(r.num("Volume"), 424, 1e-6));
        CHECK(near(areaOf(b), 500 + 36 + 64 + 4 * 8 * 9, 1e-6));
        CHECK(b && b->m_F.Count() == 11);
    }
    {
        Run r("hs.shell");  // no openings: a sealed hollow
        r.set("Solid", box).set("Thickness", N(1));
        CHECK(near(r.num("Volume"), 1000 - 512, 1e-6));
    }
    CHECK(Run("hs.shell").set("Solid", box).set("Thickness", N(6)).set("Open Faces", T("top")).error().find("could not be shelled (opening face") != std::string::npos);
    CHECK(Run("hs.shell").set("Solid", box).set("Open Faces", T("roof")).error().find("no face named 'roof'") != std::string::npos);
    CHECK(!Run("hs.shell").set("Solid", box).set("Thickness", N(0)).error().empty());
    // Variable Fillet: one radius at every parameter is a plain fillet (Sophicfire's own here).
    const Data upright = uprightEdges(box);
    {
        Run r("hs.fillet.variable");
        r.set("Solid", box).set("Edges", upright).set("Parameters", {Value::number(0), Value::number(1)}).set("Radii", {Value::number(1), Value::number(1)});
        const ON_Brep* b = brepOut(r, "Solid");
        CHECK(b && b->IsSolid() && b->m_F.Count() == 10);
        CHECK(near(volumeOf(b), 1000 - 4 * (1 - ON_PI / 4) * 10, 1e-3));
        CHECK(r.txt("Done") == "4");
        std::printf("    variable fillet, one radius: volume %.6g (%s)\n", volumeOf(b), r.txt("Kernel").c_str());
    }
    CHECK(Run("hs.fillet.variable").set("Solid", box).set("Edges", upright).set("Radii", {Value::number(1)}).error().find("same length") != std::string::npos);
    CHECK(Run("hs.fillet.variable").set("Solid", box).set("Edges", upright).set("Parameters", {Value::number(0), Value::number(1.5)}).error().find("0 to 1") != std::string::npos);
    if (!dn::occtShapingAvailable())
        CHECK(Run("hs.fillet.variable").set("Solid", box).set("Edges", upright).error().find("OCCT") != std::string::npos);
}

TEST(vt_nodes_y_hard_surface_draft_offset)
{
    const Data box = boxData(10, 10, 10);
    {
        Run r("hs.draft");
        r.set("Solid", box).set("Angle", N(5));
        const ON_Brep* b = brepOut(r, "Solid");
        CHECK(b && b->IsSolid() && b->m_F.Count() == 6 && b->m_E.Count() == 12);
        const double top = 10 - 2 * 10 * std::tan(5 * ON_PI / 180);
        const double want = 10.0 / 3 * (100 + top * top + 10 * top);  // a frustum of a square pyramid
        CHECK(near(volumeOf(b), want, 1e-6) && near(r.num("Volume"), want, 1e-6));
        CHECK(r.count("Faces") == 4);
        ON_BoundingBox bb = b ? b->BoundingBox() : ON_BoundingBox();
        CHECK(near(bb.Max().z, 10, 1e-9) && near(bb.Max().x, 10, 1e-9));
        std::printf("    draft 5 degrees: volume %.6g (frustum %.6g), %s\n", volumeOf(b), want, r.txt("Kernel").c_str());
    }
    {
        // The neutral plane at the top: the walls lean in going up from there, so the bottom grows.
        Run r("hs.draft");
        r.set("Solid", box).set("Faces", T("side.north, side.south")).set("Angle", N(5)).set("Neutral Plane", PL(ON_Plane(ON_3dPoint(0, 0, 10), ON_3dVector::ZAxis)));
        const ON_Brep* b = brepOut(r, "Solid");
        ON_BoundingBox bb = b ? b->BoundingBox() : ON_BoundingBox();
        CHECK(r.count("Faces") == 2 && near(bb.Min().y, -10 * std::tan(5 * ON_PI / 180), 1e-9) && near(bb.Min().x, 0, 1e-9));
    }
    {
        // A shell drafted: the inside walls lean the same way as the outside ones, so the wall keeps its thickness (1).
        Run sh("hs.shell");
        sh.set("Solid", box).set("Thickness", N(1)).set("Open Faces", T("top"));
        Run r("hs.draft");
        r.set("Solid", sh.out("Solid")).set("Angle", N(5));
        const double t = std::tan(5 * ON_PI / 180);
        auto frustum = [](double a, double b, double h) { return h / 3 * (a * a + b * b + a * b); };
        const double want = frustum(10, 10 - 20 * t, 10) - frustum(8 - 2 * t, 8 - 20 * t, 9);
        std::printf("    shell drafted 5 degrees: volume %.6g (want %.6g), %zu faces drafted, %s %s\n", r.num("Volume"), want, r.count("Faces"),
                    r.txt("Kernel").c_str(), r.error().c_str());
        CHECK(r.count("Faces") == 8 && near(r.num("Volume"), want, 1e-6));
        const ON_Brep* b = brepOut(r, "Solid");
        CHECK(b && b->IsSolid() && b->IsValid());
    }
    CHECK(Run("hs.draft").set("Solid", box).set("Faces", T("top")).error().find("parallel to the neutral plane") != std::string::npos);
    CHECK(!Run("hs.draft").set("Solid", box).set("Angle", N(0)).error().empty());
    CHECK(!Run("hs.draft").set("Solid", box).set("Pull", V(0, 0, 0)).error().empty());
    // Offset Surface's Solid (card HSNODE): the slab between a square and its offset; Both Sides: either side.
    {
        Run r("sf.offset");
        r.set("Surface", G(square(10))).set("Distance", N(2)).set("Solid", B(true));
        const ON_Brep* b = brepOut(r, "Surface");
        CHECK(b && b->IsSolid() && near(volumeOf(b), 200, 1e-6) && near(areaOf(b), 200 + 4 * 20, 1e-6));
        Run both("sf.offset");
        both.set("Surface", G(square(10))).set("Distance", N(2)).set("Solid", B(true)).set("Both Sides", B(true));
        CHECK(near(volumeOf(brepOut(both, "Surface")), 400, 1e-6));
        Run two("sf.offset");
        two.set("Surface", G(square(10))).set("Distance", N(2)).set("Both Sides", B(true));
        CHECK(two.count("Surface") == 2);
        CHECK(Run("sf.offset").set("Surface", G(square(10))).set("Distance", N(0)).set("Solid", B(true)).error().find("zero") != std::string::npos);
    }
}

TEST(vt_nodes_y_hard_surface_blend_match)
{
    // Two flat squares 5 apart across and 5 up: the blend joins A's edge y 10 to B's edge y 15.
    const Data a = G(squareAt(0, 10, 0, 10, 0)), b = G(squareAt(0, 10, 15, 25, 5));
    for (const char* c : {"G0", "G1", "G2"}) {
        Run r("hs.blendsrf");
        r.set("Surface A", a).set("Surface B", b).set("Continuity", T(c));
        const ON_Brep* s = brepOut(r, "Blend");
        CHECK(s && s->m_F.Count() == 1);
        ON_BoundingBox bb = s ? s->BoundingBox() : ON_BoundingBox();
        CHECK(near(bb.Min().y, 10, 1e-6) && near(bb.Max().y, 15, 1e-6) && near(bb.Max().z, 5, 1e-6));
        std::printf("    blend %s: achieved %s, gap %.3g, angle %.3g\n", c, r.txt("Achieved").c_str(), r.num("Gap"), r.num("Angle"));
        CHECK(r.txt("Achieved") == c);
        CHECK(r.num("Gap") < 1e-3);
        if (std::string(c) != "G0") CHECK(r.num("Angle") < 0.1);
    }
    {
        // By name: A's edge along y 10 is 'side.north|open' style; give it by index instead and B's by the nearest pair.
        Run r("hs.blendsrf");
        r.set("Surface A", a).set("Edge A", I(99)).set("Surface B", b);
        CHECK(r.error().find("Edge A") != std::string::npos);
    }
    CHECK(Run("hs.blendsrf").set("Surface A", a).set("Surface B", b).set("Continuity", T("G5")).error().find("G0, G1 or G2") != std::string::npos);
    CHECK(!Run("hs.blendsrf").set("Surface A", boxData(1, 1, 1)).set("Surface B", b).error().empty());  // a closed box has no open edge
    // Match: a square 0.5 off A's edge and 1 up, its near edge moved onto A's edge, G1 then G2.
    for (const char* c : {"G1", "G2"}) {
        Run r("hs.matchsrf");
        r.set("Surface", G(squareAt(0, 10, 10.5, 20, 1))).set("Target", a).set("Continuity", T(c));
        const ON_Brep* s = brepOut(r, "Surface");
        CHECK(s && s->m_F.Count() == 1);
        ON_BoundingBox bb = s ? s->BoundingBox() : ON_BoundingBox();
        CHECK(near(bb.Min().y, 10, 1e-6) && near(bb.Min().z, 0, 1e-6));
        std::printf("    match %s: achieved %s, gap %.3g, angle %.3g %s\n", c, r.txt("Achieved").c_str(), r.num("Gap"), r.num("Angle"), r.error().c_str());
        CHECK(r.txt("Achieved") == c);
    }
    CHECK(Run("hs.matchsrf").set("Surface", boxData(1, 1, 1)).set("Target", a).error().find("single surface") != std::string::npos);
}

TEST(vt_nodes_z_coverage)
{
    for (const char* key : {"sdf.region", "sdf.offset", "sdf.morph", "sdf.smooth", "sdf.blend", "sdf.union_all", "sdf.sample", "sdf.info"}) {  // batch 54
        if (!tried().count(key)) std::printf("  not tested: %s\n", key);
        CHECK(tried().count(key) > 0);
        CHECK(!kindDescription(key).empty());
    }
    int n = 0;
    for (const NodeKind& k : nodeKinds()) {
        bool mine = false;
        for (const char* pre : {"pt.", "pl.", "grid.", "pop.", "cloud.", "field.", "xform.", "grp.", "morph.", "vector.", "col."}) mine = mine || k.key.rfind(pre, 0) == 0;
        if (!mine) continue;
        ++n;
        if (kindDescription(k.key).empty()) std::printf("  no description for %s\n", k.key.c_str());
        CHECK(!kindDescription(k.key).empty());
        if (!tried().count(k.key)) std::printf("  not tested: %s\n", k.key.c_str());
        CHECK(tried().count(k.key) > 0);
        CHECK(std::find(basicCategories().begin(), basicCategories().end(), k.category) != basicCategories().end());
    }
    std::printf("  %d kinds added by batch 24 card K\n", n);
    CHECK(n >= 100);
    // Card HSNODE: the hard-surface kinds (hs.*) and Offset Surface's Solid, each tried, described, under Surface.
    int hs = 0;
    for (const NodeKind& k : nodeKinds()) {
        if (k.key.rfind("hs.", 0) != 0 && k.key != "sf.offset") continue;
        ++hs;
        if (!tried().count(k.key)) std::printf("  not tested: %s\n", k.key.c_str());
        CHECK(tried().count(k.key) > 0);
        CHECK(!kindDescription(k.key).empty());
        CHECK(k.category == "Surface");
        CHECK(k.key == "sf.offset" || k.group == "Hard Surface");
    }
    std::printf("  %d hard-surface kinds (card HSNODE)\n", hs);
    CHECK(hs == 8);
}
