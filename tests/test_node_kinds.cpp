// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Batch 22's basic node kinds (docs/commands/nodes.md, 修正 of card A): every kind run at least once with a numeric
// check, and every kind has its words and sentence for the editor.
#include <algorithm>
#include <cmath>
#include <set>

#include "core/Document.h"
#include "core/nodes/Bake.h"
#include "core/nodes/Evaluator.h"
#include "testing.h"

using namespace dn::nodes;

namespace {

std::set<std::string>& ran()
{
    static std::set<std::string> s;
    return s;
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
    std::string txt(const char* output, size_t i = 0)
    {
        const Data& d = out(output);
        return i < d.size() ? toText(d[i]) : std::string("<none>");
    }
    size_t count(const char* output) { return out(output).size(); }
    std::string error()
    {
        ev.runAll(ctx);
        const NodeState* s = g.state(id);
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
Data Ns(std::initializer_list<double> l)
{
    Data d;
    for (double v : l) d.push_back(Value::number(v));
    return d;
}
Data Is(std::initializer_list<long long> l)
{
    Data d;
    for (long long v : l) d.push_back(Value::integer(v));
    return d;
}
Data Bs(std::initializer_list<bool> l)
{
    Data d;
    for (bool v : l) d.push_back(Value::boolean(v));
    return d;
}
Data Ts(std::initializer_list<const char*> l)
{
    Data d;
    for (const char* v : l) d.push_back(Value::text(v));
    return d;
}
Data G(ON_Geometry* g) { return {Value::geometry(Value::Geometry(g))}; }

// The numbers of a list written "1 2 3".
std::string row(const Data& d)
{
    std::string s;
    for (const Value& v : d) s += (s.empty() ? "" : " ") + toText(v);
    return s;
}

bool near(double a, double b, double e = 1e-9) { return std::abs(a - b) <= e; }
bool near(const ON_3dPoint& a, const ON_3dPoint& b, double e = 1e-9) { return a.IsValid() && a.DistanceTo(b) <= e; }

ON_Brep* box(double x, double y, double z)
{
    ON_3dPoint c[8] = {ON_3dPoint(0, 0, 0), ON_3dPoint(x, 0, 0), ON_3dPoint(x, y, 0), ON_3dPoint(0, y, 0),
                       ON_3dPoint(0, 0, z), ON_3dPoint(x, 0, z), ON_3dPoint(x, y, z), ON_3dPoint(0, y, z)};
    return ON_BrepBox(c);
}
ON_Brep* square(double w)
{
    ON_PlaneSurface ps(ON_Plane::World_xy);
    ps.SetExtents(0, ON_Interval(0, w), true);
    ps.SetExtents(1, ON_Interval(0, w), true);
    return ps.BrepForm();
}

}  // namespace

TEST(node_kinds_1_arithmetic)
{
    CHECK(near(One("math.add").set("A", N(2)).set("B", N(3)).num("Result"), 5));
    CHECK(near(One("math.subtract").set("A", N(2)).set("B", N(3)).num("Result"), -1));
    CHECK(near(One("math.multiply").set("A", N(2)).set("B", N(3)).num("Result"), 6));
    CHECK(near(One("math.divide").set("A", N(3)).set("B", N(2)).num("Result"), 1.5));
    CHECK(!One("math.divide").set("A", N(3)).set("B", N(0)).error().empty());
    CHECK(near(One("math.modulo").set("A", N(7)).set("B", N(3)).num("Result"), 1));
    CHECK(near(One("math.modulo").set("A", N(-1)).set("B", N(3)).num("Result"), 2));
    CHECK(near(One("math.power").set("A", N(2)).set("B", N(10)).num("Result"), 1024));
    CHECK(near(One("math.negate").set("Value", N(4)).num("Result"), -4));
    CHECK(near(One("math.absolute").set("Value", N(-4)).num("Result"), 4));
    CHECK(near(One("math.sqrt").set("Value", N(9)).num("Result"), 3));
    CHECK(!One("math.sqrt").set("Value", N(-1)).error().empty());
    {
        One r("math.round");
        r.set("Value", N(2.345)).set("Decimals", I(2));
        CHECK(near(r.num("Nearest"), 2.35, 1e-12) && near(r.num("Floor"), 2.34, 1e-12) && near(r.num("Ceiling"), 2.35, 1e-12));
        One q("math.round");
        q.set("Value", N(-2.5));
        CHECK(near(q.num("Floor"), -3) && near(q.num("Ceiling"), -2));
    }
    CHECK(near(One("math.min").set("A", N(2)).set("B", N(-3)).num("Result"), -3));
    CHECK(near(One("math.max").set("A", N(2)).set("B", N(-3)).num("Result"), 2));
    CHECK(near(One("math.clamp").set("Value", N(5)).set("Min", N(0)).set("Max", N(3)).num("Result"), 3));
    CHECK(near(One("math.clamp").set("Value", N(-5)).set("Min", N(3)).set("Max", N(0)).num("Result"), 0));
    CHECK(near(One("math.log").set("Value", N(std::exp(2.0))).num("Result"), 2));
}

TEST(node_kinds_2_trig_constants_domains)
{
    CHECK(near(One("math.sin").set("Value", N(ON_PI / 6)).num("Result"), 0.5));
    CHECK(near(One("math.cos").set("Value", N(ON_PI / 3)).num("Result"), 0.5));
    CHECK(near(One("math.tan").set("Value", N(ON_PI / 4)).num("Result"), 1));
    CHECK(near(One("math.asin").set("Value", N(1)).num("Result"), ON_PI / 2));
    CHECK(near(One("math.acos").set("Value", N(0)).num("Result"), ON_PI / 2));
    CHECK(!One("math.acos").set("Value", N(2)).error().empty());
    CHECK(near(One("math.atan2").set("Y", N(1)).set("X", N(-1)).num("Result"), 3 * ON_PI / 4));
    CHECK(near(One("math.degrees").set("Value", N(ON_PI)).num("Result"), 180));
    CHECK(near(One("math.radians").set("Value", N(90)).num("Result"), ON_PI / 2));
    CHECK(near(One("math.pi").set("Factor", N(2)).num("Result"), 2 * ON_PI));
    CHECK(near(One("math.e").num("Result"), 2.718281828459045));
    CHECK(near(One("math.golden").num("Result"), 1.618033988749895));
    {
        One d("math.domain");
        d.set("A", N(2)).set("B", N(10));
        CHECK(near(d.num("Start"), 2) && near(d.num("End"), 10) && near(d.num("Length"), 8) && near(d.num("Middle"), 6));
    }
    CHECK(near(One("math.domain.at").set("Start", N(2)).set("End", N(10)).set("Parameter", N(0.25)).num("Value"), 4));
    CHECK(near(One("math.remap").set("Value", N(5)).set("Source Start", N(0)).set("Source End", N(10)).set("Target Start", N(100))
                   .set("Target End", N(200)).num("Result"),
               150));
    {
        One b("math.bounds");
        b.set("Numbers", Ns({3, -1, 7, 2}));
        CHECK(near(b.num("Start"), -1) && near(b.num("End"), 7));
    }
    CHECK(near(One("math.sum").set("Numbers", Ns({1, 2, 3, 4})).num("Sum"), 10));
    CHECK(near(One("math.average").set("Numbers", Ns({1, 2, 3, 4})).num("Average"), 2.5));
    CHECK(near(One("math.product").set("Numbers", Ns({1, 2, 3, 4})).num("Product"), 24));
    {
        // An empty list (a node not linked yet) is a warning, not an error: nothing comes out.
        One e("math.sum");
        CHECK(e.error().empty() && e.out("Sum").empty() && !e.g.state(e.id)->warnings.empty());
    }
    {
        // Seeded: the same numbers each time, all in range, different for another seed.
        One r1("math.random"), r2("math.random"), r3("math.random");
        r1.set("Start", N(5)).set("End", N(6)).set("Count", I(50)).set("Seed", I(7));
        r2.set("Start", N(5)).set("End", N(6)).set("Count", I(50)).set("Seed", I(7));
        r3.set("Start", N(5)).set("End", N(6)).set("Count", I(50)).set("Seed", I(8));
        const Data a = r1.out("Numbers"), b = r2.out("Numbers"), c = r3.out("Numbers");
        CHECK(a.size() == 50 && row(a) == row(b) && row(a) != row(c));
        bool inRange = true;
        double sum = 0;
        for (const Value& v : a) {
            inRange = inRange && *v.asNumber() >= 5 && *v.asNumber() < 6;
            sum += *v.asNumber();
        }
        CHECK(inRange && sum / 50 > 5.2 && sum / 50 < 5.8);
    }
    {
        One c("math.compare");
        c.set("A", N(1)).set("B", N(2));
        CHECK(c.txt("Equal") == "No" && c.txt("Smaller") == "Yes" && c.txt("Larger") == "No");
        One e("math.compare");
        e.set("A", N(0.1 + 0.2)).set("B", N(0.3));
        CHECK(e.txt("Equal") == "Yes");
    }
}

TEST(node_kinds_3_vectors)
{
    {
        One d("vec.deconstruct");
        d.set("Point", P(1, 2, 3));
        CHECK(near(d.num("X"), 1) && near(d.num("Y"), 2) && near(d.num("Z"), 3));
    }
    {
        One v("vec.2pt");
        v.set("Start", P(1, 1, 0)).set("End", P(4, 5, 0));
        CHECK(v.txt("Vector") == "3,4,0" && near(v.num("Length"), 5));
    }
    CHECK(One("vec.add").set("A", V(1, 2, 3)).set("B", V(1, 1, 1)).txt("Vector") == "2,3,4");
    CHECK(One("vec.subtract").set("A", V(1, 2, 3)).set("B", V(1, 1, 1)).txt("Vector") == "0,1,2");
    CHECK(One("vec.scale").set("Vector", V(1, 2, 3)).set("Factor", N(2)).txt("Vector") == "2,4,6");
    CHECK(near(One("vec.length").set("Vector", V(3, 4, 12)).num("Length"), 13));
    CHECK(One("vec.amplitude").set("Vector", V(0, 3, 4)).set("Length", N(10)).txt("Vector") == "0,6,8");
    CHECK(One("vec.unit").set("Vector", V(0, 3, 4)).txt("Vector") == "0,0.6,0.8");
    CHECK(!One("vec.unit").set("Vector", V(0, 0, 0)).error().empty());
    CHECK(One("vec.reverse").set("Vector", V(1, -2, 3)).txt("Vector") == "-1,2,-3");
    CHECK(near(One("vec.dot").set("A", V(1, 2, 3)).set("B", V(4, 5, 6)).num("Dot"), 32));
    CHECK(One("vec.cross").set("A", V(1, 0, 0)).set("B", V(0, 1, 0)).txt("Cross") == "0,0,1");
    {
        One a("vec.angle");
        a.set("A", V(1, 0, 0)).set("B", V(1, 1, 0));
        CHECK(near(a.num("Angle"), ON_PI / 4) && near(a.num("Degrees"), 45));
    }
    CHECK(near(One("vec.distance").set("A", P(0, 0, 0)).set("B", P(1, 2, 2)).num("Distance"), 3));
    CHECK(near(One("vec.mid").set("A", P(0, 0, 0)).set("B", P(2, 4, 6)).pt("Point"), ON_3dPoint(1, 2, 3)));
    {
        Data pts = P(0, 0, 0);
        pts.push_back(Value::point(ON_3dPoint(4, 0, 0)));
        pts.push_back(Value::point(ON_3dPoint(2, 6, 0)));
        CHECK(near(One("vec.average").set("Points", pts).pt("Point"), ON_3dPoint(2, 2, 0)));
        One c("vec.closest");
        c.set("Point", P(3, 1, 0)).set("Points", pts);
        CHECK(near(c.pt("Point"), ON_3dPoint(4, 0, 0)) && c.num("Index") == 1 && near(c.num("Distance"), std::sqrt(2.0)));
    }
    CHECK(One("vec.x").set("Factor", N(2)).txt("Vector") == "2,0,0");
    CHECK(One("vec.y").set("Factor", N(-1)).txt("Vector") == "0,-1,0");
    CHECK(One("vec.z").txt("Vector") == "0,0,1");
    {
        One xy("vec.plane.xy"), xz("vec.plane.xz"), yz("vec.plane.yz");
        xy.set("Origin", P(1, 2, 3));
        const ON_Plane a = *xy.out("Plane")[0].asPlane(), b = *xz.out("Plane")[0].asPlane(), c = *yz.out("Plane")[0].asPlane();
        CHECK(near(a.origin, ON_3dPoint(1, 2, 3)) && near(ON_3dPoint(a.zaxis), ON_3dPoint(0, 0, 1)));
        CHECK(near(ON_3dPoint(b.zaxis), ON_3dPoint(0, -1, 0)) && near(ON_3dPoint(b.yaxis), ON_3dPoint(0, 0, 1)));
        CHECK(near(ON_3dPoint(c.zaxis), ON_3dPoint(1, 0, 0)));
    }
    {
        One n("vec.plane.normal");
        n.set("Origin", P(0, 0, 5)).set("Normal", V(0, 0, 2));
        const ON_Plane p = *n.out("Plane")[0].asPlane();
        CHECK(near(p.origin, ON_3dPoint(0, 0, 5)) && near(ON_3dPoint(p.zaxis), ON_3dPoint(0, 0, 1)));
        One d("vec.plane.deconstruct");
        d.set("Plane", PL(ON_Plane(ON_3dPoint(1, 0, 0), ON_3dVector::YAxis, ON_3dVector::ZAxis)));
        CHECK(near(d.pt("Origin"), ON_3dPoint(1, 0, 0)) && d.txt("X Axis") == "0,1,0" && d.txt("Y Axis") == "0,0,1" && d.txt("Z Axis") == "1,0,0");
    }
}

TEST(node_kinds_4_lists)
{
    {
        One s("list.sort");
        s.set("Keys", Ns({3, 1, 2})).set("Values", Ts({"c", "a", "b"}));
        CHECK(row(s.out("Keys")) == "1 2 3" && row(s.out("Values")) == "a b c" && row(s.out("Indices")) == "1 2 0");
        One t("list.sort");
        t.set("Keys", Ts({"pear", "apple"}));
        CHECK(row(t.out("Keys")) == "apple pear" && t.out("Values").empty());
    }
    CHECK(row(One("list.reverse").set("List", Ns({1, 2, 3})).out("List")) == "3 2 1");
    CHECK(row(One("list.shift").set("List", Ns({1, 2, 3, 4})).set("Shift", I(1)).out("List")) == "2 3 4 1");
    CHECK(row(One("list.shift").set("List", Ns({1, 2, 3, 4})).set("Shift", I(-1)).set("Wrap", B(false)).out("List")) == "1 2 3");
    {
        One s("list.sub");
        s.set("List", Ns({10, 11, 12, 13, 14})).set("Start", I(1)).set("End", I(3));
        CHECK(row(s.out("List")) == "11 12 13" && row(s.out("Indices")) == "1 2 3");
    }
    {
        One f("list.first");
        f.set("List", Ns({4, 5, 6}));
        CHECK(near(f.num("First"), 4) && near(f.num("Last"), 6));
    }
    CHECK(row(One("list.cull.pattern").set("List", Ns({1, 2, 3, 4, 5})).set("Pattern", Bs({true, false})).out("List")) == "1 3 5");
    CHECK(row(One("list.cull.index").set("List", Ns({1, 2, 3, 4, 5})).set("Indices", Is({0, 3})).out("List")) == "2 3 5");
    CHECK(row(One("list.cull.index").set("List", Ns({1, 2, 3})).set("Indices", Is({-1})).set("Wrap", B(true)).out("List")) == "1 2");
    {
        One d("list.dispatch");
        d.set("List", Ns({1, 2, 3, 4, 5}));
        CHECK(row(d.out("A")) == "1 3 5" && row(d.out("B")) == "2 4");
    }
    CHECK(row(One("list.pick").set("Pattern", Bs({true, false, true})).set("If Yes", Ns({1, 2, 3})).set("If No", Ns({7, 8, 9})).out("List")) == "1 8 3");
    CHECK(row(One("list.weave").set("A", Ns({1, 2, 3})).set("B", Ns({7, 8, 9})).out("List")) == "1 7 2 8 3 9");
    CHECK(row(One("list.weave").set("Pattern", Is({0, 0, 1})).set("A", Ns({1, 2, 3, 4})).set("B", Ns({7, 8})).out("List")) == "1 2 7 3 4 8");
    CHECK(row(One("list.repeat").set("List", Ns({1, 2})).set("Length", I(5)).out("List")) == "1 2 1 2 1");
    CHECK(row(One("list.duplicate").set("List", Ns({1, 2})).set("Times", I(3)).out("List")) == "1 2 1 2 1 2");
    CHECK(row(One("list.duplicate").set("List", Ns({1, 2})).set("Times", I(2)).set("Keep Order", B(false)).out("List")) == "1 1 2 2");
    {
        One h("list.cross");
        h.set("A", Ns({1, 2})).set("B", Ns({7, 8, 9}));
        CHECK(row(h.out("A")) == "1 1 1 2 2 2" && row(h.out("B")) == "7 8 9 7 8 9");
        One l("list.cross");
        l.set("A", Ns({1, 2})).set("B", Ns({7, 8, 9})).set("Mode", T("Longest"));
        CHECK(row(l.out("A")) == "1 2 2" && row(l.out("B")) == "7 8 9");
        One s("list.cross");
        s.set("A", Ns({1, 2})).set("B", Ns({7, 8, 9})).set("Mode", T("shortest"));
        CHECK(row(s.out("A")) == "1 2" && row(s.out("B")) == "7 8");
        CHECK(!One("list.cross").set("A", Ns({1})).set("B", Ns({2})).set("Mode", T("sideways")).error().empty());
    }
    CHECK(row(One("list.insert").set("List", Ns({1, 2, 3})).set("Items", Ns({8, 9})).set("Index", I(1)).out("List")) == "1 8 9 2 3");
    CHECK(row(One("list.replace").set("List", Ns({1, 2, 3, 4})).set("Items", Ns({0})).set("Indices", Is({1, 3})).out("List")) == "1 0 3 0");
    {
        One p("list.partition");
        p.set("List", Ns({1, 2, 3, 4, 5})).set("Size", I(2)).set("Part", I(2));
        CHECK(row(p.out("List")) == "5" && near(p.num("Parts"), 3));
        One q("list.partition");
        q.set("List", Ns({1, 2, 3, 4, 5})).set("Size", I(2)).set("Part", Is({0, 1}));  // a part for each, joined
        CHECK(row(q.out("List")) == "1 2 3 4");
    }
    {
        One s("list.split");
        s.set("List", Ns({1, 2, 3, 4})).set("Index", I(-1));
        CHECK(row(s.out("A")) == "1 2 3" && row(s.out("B")) == "4");
    }
    {
        One f("list.find");
        f.set("List", Ts({"a", "b", "c"})).set("Item", T("c"));
        CHECK(near(f.num("Index"), 2) && f.txt("Found") == "Yes");
    }
    {
        One u("list.unique");
        u.set("List", Ns({1, 2, 1, 3, 2}));
        CHECK(row(u.out("List")) == "1 2 3" && row(u.out("Indices")) == "0 1 3");
    }
    {
        One s1("list.shuffle"), s2("list.shuffle");
        s1.set("List", Ns({1, 2, 3, 4, 5, 6, 7, 8})).set("Seed", I(3));
        s2.set("List", Ns({1, 2, 3, 4, 5, 6, 7, 8})).set("Seed", I(3));
        const Data a = s1.out("List");
        Data sorted = a;
        std::sort(sorted.begin(), sorted.end(), [](const Value& x, const Value& y) { return *x.asNumber() < *y.asNumber(); });
        CHECK(row(a) == row(s2.out("List")) && row(sorted) == "1 2 3 4 5 6 7 8" && row(a) != "1 2 3 4 5 6 7 8");
    }
    {
        Data l = Ns({1});
        l.push_back(Value());
        l.push_back(Value::text(" "));
        l.push_back(Value::number(4));
        One c("list.clean");
        c.set("List", l);
        CHECK(row(c.out("List")) == "1 4" && near(c.num("Removed"), 2));
        One f("list.fill");
        f.set("List", l);
        CHECK(row(f.out("List")) == "1 1 1 4");
        One g("list.fill");
        g.set("List", l).set("Fill", N(0));
        CHECK(row(g.out("List")) == "1 0 0 4");
    }
}

TEST(node_kinds_5_text_and_logic)
{
    CHECK(One("text.concat").set("A", T("ab")).set("B", T("cd")).txt("Result") == "abcd");
    CHECK(One("text.join").set("Texts", Ts({"a", "b", "c"})).set("Separator", T("-")).txt("Result") == "a-b-c");
    CHECK(One("text.format").set("Format", T("{0} x {1:2} {{ok}}")).set("A", T("w")).set("B", N(3.14159)).txt("Text") == "w x 3.14 {ok}");
    CHECK(!One("text.format").set("Format", T("{2}")).error().empty());
    {
        One s("text.split");
        s.set("Text", T("a,,b"));
        CHECK(row(s.out("Parts")) == "a  b" && s.count("Parts") == 3);
    }
    CHECK(near(One("text.length").set("Text", T("h\xc3\xa9llo")).num("Length"), 5));
    CHECK(One("text.number").set("Number", N(2.5)).set("Decimals", I(3)).txt("Text") == "2.500");
    CHECK(One("text.number").set("Number", N(-0.0001)).set("Decimals", I(2)).txt("Text") == "0.00");
    {
        One c("text.contains");
        c.set("Text", T("Hello World")).set("Search", T("world"));
        CHECK(c.txt("Found") == "Yes" && near(c.num("Index"), 6));
        One d("text.contains");
        d.set("Text", T("Hello World")).set("Search", T("world")).set("Match Case", B(true));
        CHECK(d.txt("Found") == "No" && near(d.num("Index"), -1));
    }
    {
        One r("text.replace");
        r.set("Text", T("a-b-c")).set("Find", T("-")).set("Replace With", T("--"));
        CHECK(r.txt("Result") == "a--b--c" && near(r.num("Count"), 2));
    }
    {
        One c("text.case");
        c.set("Text", T("MiXed 1"));
        CHECK(c.txt("Upper") == "MIXED 1" && c.txt("Lower") == "mixed 1");
    }
    CHECK(row(One("logic.and").set("A", Bs({true, true, false})).set("B", Bs({true, false, false})).out("Result")) == "Yes No No");
    CHECK(row(One("logic.or").set("A", Bs({true, false})).set("B", Bs({false, false})).out("Result")) == "Yes No");
    CHECK(row(One("logic.xor").set("A", Bs({true, true})).set("B", Bs({true, false})).out("Result")) == "No Yes");
    CHECK(near(One("logic.not").set("Value", B(true)).num("Result"), 0));
    {
        One e("logic.equal");
        e.set("A", I(2)).set("B", N(2.0));
        CHECK(e.txt("Equal") == "Yes" && e.txt("Not Equal") == "No");
        One f("logic.equal");
        f.set("A", T("a")).set("B", T("b"));
        CHECK(near(f.num("Equal"), 0));
    }
    CHECK(row(One("logic.gate").set("Switch", Bs({true, false})).set("If Yes", Ns({1, 2})).set("If No", Ns({7, 8})).out("Result")) == "1 8");
    CHECK(row(One("logic.filter").set("Index", Is({0, 2, 1})).set("A", N(1)).set("B", N(2)).set("C", N(3)).out("Result")) == "1 3 2");
    CHECK(!One("logic.filter").set("Index", I(3)).set("A", N(1)).error().empty());
    CHECK(row(One("logic.stream").set("Index", I(1)).set("A", Ns({1, 2})).set("B", Ns({7, 8, 9})).out("Result")) == "7 8 9");
    {
        One r("logic.route");
        r.set("Index", I(2)).set("List", Ns({4, 5}));
        CHECK(r.out("A").empty() && row(r.out("C")) == "4 5");
    }
}

TEST(node_kinds_6_curves)
{
    {
        One l("crv.line");
        l.set("Start", P(0, 0, 0)).set("End", P(3, 4, 0));
        const auto* c = ON_LineCurve::Cast(l.out("Line")[0].asGeometry()->get());
        CHECK(c && near(c->m_line.Length(), 5));
        CHECK(!One("crv.line").set("Start", P(1, 1)).set("End", P(1, 1)).error().empty());
    }
    {
        One l("crv.line.dir");
        l.set("Start", P(1, 0, 0)).set("Direction", V(0, 2, 0)).set("Length", N(5));
        const auto* c = ON_Curve::Cast(l.out("Line")[0].asGeometry()->get());
        CHECK(c && near(c->PointAtEnd(), ON_3dPoint(1, 5, 0)));
    }
    Data square = P(0, 0);
    for (auto p : {ON_3dPoint(10, 0, 0), ON_3dPoint(10, 10, 0), ON_3dPoint(0, 10, 0)}) square.push_back(Value::point(p));
    {
        One p("crv.polyline");
        p.set("Points", square).set("Closed", B(true));
        const auto* c = ON_Curve::Cast(p.out("Polyline")[0].asGeometry()->get());
        CHECK(c && c->IsClosed());
        One len("crv.length");
        len.set("Curve", p.out("Polyline"));
        CHECK(near(len.num("Length"), 40));
        One area("crv.area");
        area.set("Curve", p.out("Polyline"));
        CHECK(near(area.num("Area"), 100, 1e-6) && near(area.pt("Centroid"), ON_3dPoint(5, 5, 0), 1e-6));
        // Offset outward of a counter-clockwise square: to the right, a negative distance.
        One o("crv.offset");
        o.set("Curve", p.out("Polyline")).set("Distance", N(-1));
        One oa("crv.area");
        oa.set("Curve", o.out("Curves"));
        CHECK(o.count("Curves") == 1 && near(oa.num("Area"), 144, 1e-6));
    }
    {
        One i("crv.interp");
        i.set("Points", square);
        const auto* c = ON_Curve::Cast(i.out("Curve")[0].asGeometry()->get());
        CHECK(c && near(c->PointAtStart(), ON_3dPoint(0, 0, 0), 1e-9) && near(c->PointAtEnd(), ON_3dPoint(0, 10, 0), 1e-9));
        CHECK(!One("crv.interp").set("Points", square).set("Degree", I(2)).error().empty());
    }
    Data circle;
    {
        One c("crv.circle");
        c.set("Plane", PL(ON_Plane::World_xy)).set("Radius", N(2));
        circle = c.out("Circle");
        One len("crv.length");
        len.set("Curve", circle);
        CHECK(near(len.num("Length"), 4 * ON_PI, 1e-9));
    }
    const Data line = G(new ON_LineCurve(ON_3dPoint(0, 0, 0), ON_3dPoint(10, 0, 0)));
    {
        One d("crv.divide");
        d.set("Curve", line).set("Count", I(4));
        CHECK(d.count("Points") == 5 && near(d.pt("Points", 1), ON_3dPoint(2.5, 0, 0)) && d.txt("Tangents", 2) == "1,0,0");
        CHECK(near(d.num("Parameters", 4), ON_LineCurve(ON_3dPoint(0, 0, 0), ON_3dPoint(10, 0, 0)).Domain()[1]));  // the end
        One c("crv.divide");
        c.set("Curve", circle).set("Count", I(4));
        CHECK(c.count("Points") == 4);  // closed: the seam once
    }
    {
        One d("crv.divide.length");
        d.set("Curve", line).set("Length", N(3));
        CHECK(d.count("Points") == 4 && near(d.pt("Points", 3), ON_3dPoint(9, 0, 0)));
    }
    {
        One e("crv.eval");
        e.set("Curve", line).set("Parameter", N(ON_LineCurve(ON_3dPoint(0, 0, 0), ON_3dPoint(10, 0, 0)).Domain().ParameterAt(0.3)));
        CHECK(near(e.pt("Point"), ON_3dPoint(3, 0, 0)) && e.txt("Tangent") == "1,0,0");
    }
    {
        One e("crv.eval.length");
        e.set("Curve", circle).set("Length", N(0.25));
        CHECK(near(e.pt("Point"), ON_3dPoint(0, 2, 0), 1e-8));
        One f("crv.eval.length");
        f.set("Curve", line).set("Length", N(4)).set("Normalized", B(false));
        CHECK(near(f.pt("Point"), ON_3dPoint(4, 0, 0), 1e-9) && near(f.num("Parameter"), ON_LineCurve(ON_3dPoint(0, 0, 0), ON_3dPoint(10, 0, 0)).Domain().ParameterAt(0.4), 1e-9));
    }
    {
        One e("crv.ends");
        e.set("Curve", line);
        CHECK(near(e.pt("Start"), ON_3dPoint(0, 0, 0)) && near(e.pt("End"), ON_3dPoint(10, 0, 0)));
    }
    {
        One c("crv.closest");
        c.set("Point", P(4, 3, 0)).set("Curve", line);
        CHECK(near(c.pt("Point"), ON_3dPoint(4, 0, 0), 1e-9) && near(c.num("Distance"), 3, 1e-9) && near(c.num("Parameter"), ON_LineCurve(ON_3dPoint(0, 0, 0), ON_3dPoint(10, 0, 0)).Domain().ParameterAt(0.4), 1e-9));
        CHECK(!One("crv.closest").set("Curve", P(0, 0, 0)).error().empty());
    }
    {
        One d("crv.domain");
        d.set("Curve", circle);
        const ON_Interval cd = ON_Curve::Cast(circle[0].asGeometry()->get())->Domain();
        CHECK(near(d.num("Start"), cd[0]) && near(d.num("End"), cd[1]) && cd.Length() > 0);
        One r("crv.reparam");
        r.set("Curve", circle);
        One d2("crv.domain");
        d2.set("Curve", r.out("Curve"));
        CHECK(near(d2.num("End"), 1));
    }
    {
        One f("crv.flip");
        f.set("Curve", line);
        One e("crv.ends");
        e.set("Curve", f.out("Curve"));
        CHECK(near(e.pt("Start"), ON_3dPoint(10, 0, 0)));
    }
    {
        Data two = line;
        two.push_back(Value::geometry(std::make_shared<ON_LineCurve>(ON_3dPoint(10, 0, 0), ON_3dPoint(10, 5, 0))));
        two.push_back(Value::geometry(std::make_shared<ON_LineCurve>(ON_3dPoint(50, 0, 0), ON_3dPoint(60, 0, 0))));
        One j("crv.join");
        j.set("Curves", two);
        CHECK(j.count("Curves") == 2);
        One len("crv.length");
        len.set("Curve", {j.out("Curves")[0]});
        CHECK(near(len.num("Length"), 15, 1e-9));
    }
}

TEST(node_kinds_7_surfaces)
{
    const Data sq = G(square(10));
    {
        One p("srf.plane");
        p.set("Width", N(4)).set("Height", N(2));
        One a("srf.area");
        a.set("Geometry", p.out("Surface"));
        CHECK(near(a.num("Area"), 8, 1e-9) && near(a.pt("Centroid"), ON_3dPoint(0, 0, 0), 1e-9));
    }
    {
        One e("srf.eval");
        e.set("Surface", sq).set("U", N(0.25)).set("V", N(0.5));
        CHECK(near(e.pt("Point"), ON_3dPoint(2.5, 5, 0)) && e.txt("Normal") == "0,0,1");
        CHECK(e.out("Frame")[0].asPlane() != nullptr);
    }
    {
        One d("srf.domain");
        d.set("Surface", sq);
        CHECK(near(d.num("U End"), 10) && near(d.num("V Start"), 0));
    }
    {
        One i("srf.iso");
        i.set("Surface", sq).set("Parameter", N(0.3));
        One e("crv.ends");
        e.set("Curve", i.out("Curve"));
        CHECK(near(e.pt("Start"), ON_3dPoint(0, 3, 0)) && near(e.pt("End"), ON_3dPoint(10, 3, 0)));
        One j("srf.iso");
        j.set("Surface", sq).set("Parameter", N(0.3)).set("Along V", B(true));
        One f("crv.ends");
        f.set("Curve", j.out("Curve"));
        CHECK(near(f.pt("End"), ON_3dPoint(3, 10, 0)));
    }
    {
        One d("srf.divide");
        d.set("Surface", sq).set("U Count", I(2)).set("V Count", I(4));
        CHECK(d.count("Points") == 15 && near(d.pt("Points", 4), ON_3dPoint(0, 10, 0)) && d.txt("Normals", 7) == "0,0,1");  // N-B: by U column
    }
    {
        One c("srf.closest");
        c.set("Point", P(3, 4, 7)).set("Surface", sq);
        CHECK(near(c.pt("Point"), ON_3dPoint(3, 4, 0), 1e-7) && near(c.num("U"), 0.3, 1e-7) && near(c.num("V"), 0.4, 1e-7) &&
              near(c.num("Distance"), 7, 1e-7));
    }
    const Data cube = G(box(2, 3, 4));
    {
        One a("srf.area");
        a.set("Geometry", cube);
        CHECK(near(a.num("Area"), 2 * (6 + 8 + 12), 1e-8));
        One v("srf.volume");
        v.set("Geometry", cube);
        CHECK(near(v.num("Volume"), 24, 1e-8) && near(v.pt("Centroid"), ON_3dPoint(1, 1.5, 2), 1e-8));
        CHECK(!One("srf.volume").set("Geometry", sq).error().empty());
    }
    {
        One d("srf.deconstruct");
        d.set("Polysurface", cube);
        CHECK(d.count("Faces") == 6 && d.count("Edges") == 12 && d.count("Vertices") == 8);
    }
    {
        One b("srf.bbox");
        b.set("Geometry", cube);
        CHECK(near(b.pt("Max"), ON_3dPoint(2, 3, 4)) && near(b.pt("Center"), ON_3dPoint(1, 1.5, 2)) && b.count("Box") == 1);
        One f("srf.bbox");
        f.set("Geometry", sq);
        // Card N-D: a flat input gives its rectangle (a closed curve), as the BoundingBox command does.
        CHECK(f.count("Box") == 1 && near(f.pt("Min"), ON_3dPoint(0, 0, 0)));
        const auto* rect = f.count("Box") ? ON_Curve::Cast(f.out("Box")[0].asGeometry()->get()) : nullptr;
        CHECK(rect && rect->IsClosed() && rect->IsPlanar());
    }
}

TEST(node_kinds_8_transforms)
{
    CHECK(near(One("xf.move").set("Geometry", P(1, 2, 3)).set("Motion", V(1, 1, 1)).pt("Geometry"), ON_3dPoint(2, 3, 4)));
    {
        // Geometry is copied: the input stays where it was.
        auto line = std::make_shared<ON_LineCurve>(ON_3dPoint(0, 0, 0), ON_3dPoint(1, 0, 0));
        One m("xf.move");
        m.set("Geometry", {Value::geometry(line)}).set("Motion", V(0, 0, 5));
        const auto* c = ON_Curve::Cast(m.out("Geometry")[0].asGeometry()->get());
        CHECK(c && near(c->PointAtEnd(), ON_3dPoint(1, 0, 5)) && near(line->PointAtEnd(), ON_3dPoint(1, 0, 0)));
    }
    CHECK(near(One("xf.rotate").set("Geometry", P(1, 0, 0)).set("Angle", N(90)).pt("Geometry"), ON_3dPoint(0, 1, 0)));
    CHECK(near(One("xf.rotate.axis").set("Geometry", P(2, 0, 0)).set("Angle", N(180)).set("Center", P(1, 0, 0)).set("Axis", V(0, 1, 0))
                   .pt("Geometry"),
               ON_3dPoint(0, 0, 0)));
    CHECK(near(One("xf.scale").set("Geometry", P(2, 1, 0)).set("Center", P(1, 1, 0)).set("Factor", N(3)).pt("Geometry"), ON_3dPoint(4, 1, 0)));
    {
        // Non-uniform on a circle: it becomes a NURBS ellipse 2 x 1 times the radius.
        One c("crv.circle");
        c.set("Radius", N(1));
        One s("xf.scale.nu");
        s.set("Geometry", c.out("Circle")).set("X", N(2));
        One b("srf.bbox");
        b.set("Geometry", s.out("Geometry"));
        CHECK(near(b.pt("Max"), ON_3dPoint(2, 1, 0), 1e-9));
        One t("xf.scale.nu");
        t.set("Geometry", P(1, 1, 1)).set("Plane", PL(ON_Plane(ON_3dPoint(0, 0, 0), ON_3dVector::YAxis, ON_3dVector::ZAxis))).set("X", N(5));
        CHECK(near(t.pt("Geometry"), ON_3dPoint(1, 5, 1), 1e-9));  // the plane's X is the world's Y
    }
    CHECK(near(One("xf.mirror").set("Geometry", P(3, 2, 1)).pt("Geometry"), ON_3dPoint(-3, 2, 1)));
    {
        One o("xf.orient");
        o.set("Geometry", P(1, 0, 0)).set("To", PL(ON_Plane(ON_3dPoint(10, 0, 0), ON_3dVector::YAxis, -ON_3dVector::XAxis)));
        CHECK(near(o.pt("Geometry"), ON_3dPoint(10, 1, 0), 1e-12));
        One p("xf.orient");
        p.set("Geometry", V(1, 0, 0)).set("To", PL(ON_Plane(ON_3dPoint(10, 0, 0), ON_3dVector::YAxis, -ON_3dVector::XAxis)));
        CHECK(p.txt("Geometry") == "0,1,0");  // a vector turns but does not move
    }
    {
        One a("xf.array.linear");
        a.set("Geometry", P(0, 0, 0)).set("Direction", V(2, 0, 0)).set("Count", I(4));
        CHECK(a.count("Geometry") == 4 && near(a.pt("Geometry", 3), ON_3dPoint(6, 0, 0)));
    }
    {
        One a("xf.array.polar");
        a.set("Geometry", P(1, 0, 0)).set("Count", I(4));
        CHECK(a.count("Geometry") == 4 && near(a.pt("Geometry", 1), ON_3dPoint(0, 1, 0), 1e-12) && near(a.pt("Geometry", 3), ON_3dPoint(0, -1, 0), 1e-12));
        One h("xf.array.polar");
        h.set("Geometry", P(1, 0, 0)).set("Count", I(3)).set("Angle", N(180));
        CHECK(near(h.pt("Geometry", 2), ON_3dPoint(-1, 0, 0), 1e-12));
    }
}

// The card's example: Divide Curve → points → Move → Bake (docs/commands/nodes.md, 修正 of card A).
TEST(node_kinds_9_divide_move_bake)
{
    dn::Document model;
    Graph g;
    Evaluator ev(g);
    EvalContext ctx;
    ctx.model = &model;
    const NodeId circle = g.add("crv.circle"), divide = g.add("crv.divide"), move = g.add("xf.move"), up = g.add("vec.z");
    g.setValue(circle, "Radius", N(5));
    g.setValue(divide, "Count", I(8));
    g.setValue(up, "Factor", N(3));
    CHECK(g.connect(circle, "Circle", divide, "Curve"));
    CHECK(g.connect(divide, "Points", move, "Geometry"));
    CHECK(g.connect(up, "Vector", move, "Motion"));
    ev.runAll(ctx);
    const Data& moved = g.state(move)->outputs[0];
    CHECK(moved.size() == 8 && near(*moved[2].asPoint(), ON_3dPoint(0, 5, 3), 1e-9));
    // Points bake as point objects (the Move node's eight).
    const size_t before = model.objects().size();
    CHECK(bake(g, {move}, model).size() == 8 && model.objects().size() == before + 8);
}

// Every basic kind has its words for the editor, and every one batch 22 added was run above.
TEST(node_kinds_z_coverage)
{
    const std::set<std::string> old = {"number", "slider", "integer", "boolean", "text", "point", "vector", "plane", "list",
                                       "list.item", "list.length", "list.range", "list.series", "expression", "model.pick"};
    const std::vector<std::string>& w = kindWords();
    auto has = [&](const std::string& s) { return std::find(w.begin(), w.end(), s) != w.end(); };
    int added = 0;
    for (const NodeKind& k : nodeKinds()) {
        // The kinds of this card and the first step's (other cards' kinds, a script node say, have their own tests).
        bool mine = old.count(k.key) > 0;
        for (const char* pre : {"math.", "vec.", "list.", "text.", "logic.", "crv.", "srf.", "xf."}) mine = mine || k.key.rfind(pre, 0) == 0;
        if (!mine) continue;
        bool ok = has(k.name) && has(k.category);
        for (const Port& p : k.inputs) ok = ok && has(p.name);
        for (const Port& p : k.outputs) ok = ok && has(p.name);
        if (!ok) std::printf("  missing words for %s\n", k.key.c_str());
        CHECK(ok);
        CHECK(std::find(basicCategories().begin(), basicCategories().end(), k.category) != basicCategories().end());
        if (old.count(k.key)) continue;
        ++added;
        if (kindDescription(k.key).empty()) std::printf("  no description for %s\n", k.key.c_str());
        CHECK(!kindDescription(k.key).empty());
        if (!ran().empty() && !ran().count(k.key)) std::printf("  not tested: %s\n", k.key.c_str());
        CHECK(ran().empty() || ran().count(k.key));
    }
    std::printf("  %d kinds added by batch 22, %zu basic kinds in all\n", added, size_t(added) + old.size());
    CHECK(added >= 85);
}
