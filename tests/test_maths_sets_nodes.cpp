// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Batch 24 card L (docs/commands/maths_sets_nodes.md): the maths, time, list, set, text and tree kinds. Every kind is
// run at least once with a check; every kind has its words and sentence; Evaluate's inputs follow its expression;
// the data matching is the longest list; a points grid cut into a tree gives diagonal lines through Relative Item.
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <set>

#include "core/Document.h"
#include "core/nodes/Evaluator.h"
#include "core/nodes/KindsMathsSets.h"
#include "core/nodes/ScriptNode.h"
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
    // Feeds an input from an Entwine node: one branch per list ({0}, {1} ...).
    One& tree(const char* input, std::vector<Data> rows)
    {
        const NodeId e = g.add("tree.entwine");
        const char* names[] = {"A", "B", "C", "D", "E", "F"};
        for (size_t i = 0; i < rows.size(); ++i) g.setValue(e, names[i], rows[i]);
        CHECK(g.connect(e, "Tree", id, input));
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
    const Tree& treeOut(const char* output)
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
        const auto c = i < d.size() ? convert(d[i], Type::Point) : std::nullopt;
        return c ? *c->asPoint() : ON_3dPoint::UnsetPoint;
    }
    std::string txt(const char* output, size_t i = 0)
    {
        const Data& d = out(output);
        return i < d.size() ? toText(d[i]) : std::string("<none>");
    }
    std::string list(const char* output)
    {
        std::string s;
        for (const Value& v : out(output)) s += (s.empty() ? "" : " ") + (v.empty() ? std::string("_") : toText(v));
        return s;
    }
    size_t count(const char* output) { return out(output).size(); }
    std::string error()
    {
        ev.runAll(ctx);
        const NodeState* s = g.state(id);
        return s ? s->error : std::string();
    }
    std::string warnings()
    {
        ev.runAll(ctx);
        std::string w;
        for (const std::string& x : g.state(id)->warnings) w += x + "\n";
        return w;
    }
};

Data N(double v) { return {Value::number(v)}; }
Data I(long long v) { return {Value::integer(v)}; }
Data B(bool v) { return {Value::boolean(v)}; }
Data T(const char* s) { return {Value::text(s)}; }
Data P(double x, double y, double z = 0) { return {Value::point(ON_3dPoint(x, y, z))}; }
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
Data Ts(std::initializer_list<const char*> l)
{
    Data d;
    for (const char* v : l) d.push_back(Value::text(v));
    return d;
}
bool near(double a, double b, double tol = 1e-9) { return std::abs(a - b) <= tol; }
bool near(const ON_3dPoint& a, const ON_3dPoint& b, double tol = 1e-9) { return a.DistanceTo(b) <= tol; }

}  // namespace

TEST(maths_sets_operators)
{
    CHECK(One("maths.larger").set("A", N(3)).set("B", N(3)).list("Larger") == "No");
    CHECK(One("maths.larger").set("A", N(3)).set("B", N(3)).list("Larger or Equal") == "Yes");
    CHECK(One("maths.smaller").set("A", N(2)).set("B", N(3)).list("Smaller") == "Yes");
    {
        One o("maths.intdiv");
        o.set("A", I(-7)).set("B", I(2));
        CHECK(o.num("Result") == -4 && o.num("Remainder") == 1);
        CHECK(!One("maths.intdiv").set("B", I(0)).error().empty());
    }
    CHECK(One("maths.factorial").set("Number", I(5)).num("Factorial") == 120);
    CHECK(!One("maths.factorial").set("Number", I(-1)).error().empty());
    {
        One o("maths.massadd");
        o.set("Values", Ns({1, 2, 3, 4}));
        CHECK(o.num("Result") == 10 && o.list("Partial Results") == "1 3 6 10");
        One p("maths.massadd");
        p.set("Values", Data{Value::point(ON_3dPoint(1, 0, 0)), Value::vector(ON_3dVector(0, 2, 0))});
        CHECK(near(p.pt("Result"), ON_3dPoint(1, 2, 0)));
        CHECK(One("maths.massadd").set("Values", Ts({"ab", "c"})).txt("Result") == "abc");
    }
    {
        One o("maths.massmul");
        o.set("Values", Ns({2, 3, 4}));
        CHECK(o.num("Result") == 24 && o.list("Partial Results") == "2 6 24");
    }
    CHECK(One("maths.reldiff").set("Values", Ns({1, 4, 9, 16})).list("Differences") == "3 5 7");
    {
        One o("maths.seriesadd");
        o.set("Numbers", Ns({3, 3, 3, 3, 3})).set("Goal", N(10)).set("Start", N(0));
        CHECK(o.list("Series") == "3 3 3 3" && o.num("Remainder") == -2);
    }
    {
        One o("maths.similar");
        o.set("A", N(100)).set("B", N(95)).set("Threshold", N(10));
        CHECK(o.list("Similar") == "Yes" && o.num("Difference") == 5);
        CHECK(One("maths.similar").set("A", N(100)).set("B", N(80)).list("Similar") == "No");
    }
}

TEST(maths_sets_powers_trig)
{
    CHECK(One("maths.cube").set("Value", N(3)).num("Result") == 27);
    CHECK(near(One("maths.cbrt").set("Value", N(-27)).num("Result"), -3));
    CHECK(One("maths.inverse").set("Value", N(4)).num("Result") == 0.25);
    CHECK(!One("maths.inverse").set("Value", N(0)).error().empty());
    CHECK(near(One("maths.exp").set("Value", N(1)).num("Result"), std::exp(1.0)));
    CHECK(One("maths.pow2").set("Value", N(10)).num("Result") == 1024);
    CHECK(near(One("maths.pow10").set("Value", N(3)).num("Result"), 1000));
    CHECK(near(One("maths.log10").set("Value", N(1000)).num("Result"), 3));
    CHECK(!One("maths.log10").set("Value", N(-1)).error().empty());
    CHECK(near(One("maths.logn").set("Number", N(81)).set("Base", N(3)).num("Result"), 4));
    CHECK(!One("maths.logn").set("Base", N(1)).error().empty());
    CHECK(near(One("maths.sec").set("Value", N(ON_PI / 3)).num("Result"), 2));
    CHECK(near(One("maths.csc").set("Value", N(ON_PI / 6)).num("Result"), 2));
    CHECK(near(One("maths.cot").set("Value", N(ON_PI / 4)).num("Result"), 1));
    CHECK(!One("maths.csc").set("Value", N(0)).error().empty());
    CHECK(One("maths.sinc").set("Value", N(0)).num("Result") == 1);
    CHECK(near(One("maths.sinc").set("Value", N(ON_PI / 2)).num("Result"), 2 / ON_PI));
}

TEST(maths_sets_triangles)
{
    // A right triangle 0,0 / 4,0 / 0,3.
    auto tri = [](const char* key) {
        One o(key);
        o.set("Point A", P(0, 0)).set("Point B", P(4, 0)).set("Point C", P(0, 3));
        return o.pt(key == std::string("maths.tri.centroid") ? "Centroid"
                    : key == std::string("maths.tri.circumcentre") ? "Circumcentre"
                    : key == std::string("maths.tri.incentre") ? "Incentre"
                                                                : "Orthocentre");
    };
    CHECK(near(tri("maths.tri.centroid"), ON_3dPoint(4.0 / 3, 1, 0)));
    CHECK(near(tri("maths.tri.circumcentre"), ON_3dPoint(2, 1.5, 0)));
    CHECK(near(tri("maths.tri.incentre"), ON_3dPoint(1, 1, 0)));  // r = (3 + 4 - 5) / 2
    CHECK(near(tri("maths.tri.orthocentre"), ON_3dPoint(0, 0, 0)));  // the right angle's corner
    {
        One o("maths.tri.circumcentre");
        o.set("Point A", P(0, 0)).set("Point B", P(4, 0)).set("Point C", P(0, 3));
        CHECK(o.count("Bisector AB") == 1);
        One bad("maths.tri.incentre");
        bad.set("Point A", P(0, 0)).set("Point B", P(1, 0)).set("Point C", P(2, 0));
        CHECK(!bad.error().empty());
    }
    {
        One o("maths.tri.right");
        o.set("P", N(3)).set("Q", N(4));
        CHECK(near(o.num("R"), 5) && near(o.num("Alpha"), std::atan2(3.0, 4.0)) && near(o.num("Beta"), std::atan2(4.0, 3.0)));
        One h("maths.tri.right");
        h.set("Alpha", N(ON_PI / 6)).set("R", N(2));
        CHECK(near(h.num("P"), 1) && near(h.num("Q"), std::sqrt(3.0)));
        CHECK(!One("maths.tri.right").set("Alpha", N(0.3)).error().empty());
    }
    {
        // 3-4-5 from its three sides; then from two sides and the angle between them; then angle-side-angle.
        One s("maths.tri.solve");
        s.set("A", N(3)).set("B", N(4)).set("C", N(5));
        CHECK(near(s.num("Gamma"), ON_PI / 2) && near(s.num("Alpha"), std::asin(0.6)));
        One sas("maths.tri.solve");
        sas.set("A", N(3)).set("B", N(4)).set("Gamma", N(ON_PI / 2));
        CHECK(near(sas.num("C"), 5));
        One asa("maths.tri.solve");
        asa.set("Alpha", N(ON_PI / 3)).set("Beta", N(ON_PI / 3)).set("C", N(2));
        CHECK(near(asa.num("A"), 2) && near(asa.num("Gamma"), ON_PI / 3));
        CHECK(!One("maths.tri.solve").set("A", N(1)).set("B", N(1)).set("C", N(5)).error().empty());
        CHECK(!One("maths.tri.solve").set("Alpha", N(1)).set("Beta", N(1)).set("Gamma", N(1.14159)).error().empty());
    }
}

TEST(maths_sets_util_domains)
{
    CHECK(One("maths.epsilon").set("Factor", N(2)).num("Result") == 2 * 2.220446049250313e-16);
    CHECK(One("maths.blur").set("Numbers", Ns({0, 0, 3, 0, 0})).set("Strength", N(1)).list("Numbers") == "0 1.5 0 1.5 0");
    CHECK(One("maths.blur").set("Numbers", Ns({9, 0, 3})).set("Lock Ends", B(true)).set("Strength", N(1)).list("Numbers") == "9 6 3");
    CHECK(One("maths.interpolate").set("Data", Ns({0, 10, 20})).set("Parameter", N(0.75)).num("Value") == 15);
    {
        One o("maths.interpolate");
        o.set("Data", Data{Value::point(ON_3dPoint(0, 0, 0)), Value::point(ON_3dPoint(2, 0, 0))}).set("Parameter", N(0.25));
        CHECK(near(o.pt("Value"), ON_3dPoint(0.5, 0, 0)));
    }
    {
        // Smooth Numbers: 0, then 10 with strength 0.5 gives 5, then 7.5.
        One o("maths.smooth");
        o.set("Numbers", N(0));
        CHECK(o.num("Numbers") == 0);
        o.set("Numbers", N(10));
        CHECK(o.num("Numbers") == 5);
        o.g.markDirty(o.id);
        CHECK(o.num("Numbers") == 7.5);
        o.set("Reset", B(true));
        CHECK(o.num("Numbers") == 10);
    }
    CHECK(One("maths.truncate").set("Numbers", Ns({5, 1, 9, 3, 7, 2, 8, 4, 6, 10})).set("Factor", N(0.2)).list("Result") == "5 9 3 7 2 8 4 6");
    CHECK(One("maths.wavg").set("Numbers", Ns({1, 2})).set("Weights", Ns({3, 1})).num("Average") == 1.25);
    {
        One o("maths.mean");
        o.set("Numbers", Ns({1, 2, 4}));
        CHECK(near(o.num("Arithmetic"), 7.0 / 3) && near(o.num("Geometric"), 2) && near(o.num("Harmonic"), 3 / 1.75));
    }
    {
        One o("maths.domain.divide");
        o.set("Start", N(0)).set("End", N(10)).set("Count", I(4));
        CHECK(o.list("Starts") == "0 2.5 5 7.5" && o.list("Ends") == "2.5 5 7.5 10");
    }
    {
        One o("maths.domain.divide2");
        o.set("U Count", I(2)).set("V Count", I(3));
        CHECK(o.count("U Starts") == 6 && o.list("U Starts") == "0 0 0 0.5 0.5 0.5" && o.num("V Ends", 2) == 1);
    }
    CHECK(One("maths.domain.consecutive").set("Numbers", Ns({0, 2, 5})).list("Ends") == "2 5");
    CHECK(One("maths.domain.consecutive").set("Numbers", Ns({2, 3})).set("Additive", B(true)).list("Ends") == "2 5");
    {
        One o("maths.domain.includes");
        o.set("Value", N(12)).set("Start", N(0)).set("End", N(10));
        CHECK(o.list("Includes") == "No" && o.num("Deviation") == 2);
    }
    {
        One o("maths.domain.find");
        o.set("Starts", Ns({0, 5, 10})).set("Ends", Ns({5, 10, 15})).set("Number", N(7));
        CHECK(o.num("Index") == 1 && o.num("Neighbour") == 1);
        One none("maths.domain.find");
        none.set("Starts", Ns({0})).set("Ends", Ns({5})).set("Number", N(7));
        CHECK(none.num("Index") == -1 && none.num("Neighbour") == 0);
    }
    {
        One o("maths.bounds2d");
        o.set("Points", Data{Value::point(ON_3dPoint(1, 5, 0)), Value::point(ON_3dPoint(-2, 3, 0))});
        CHECK(o.num("U Start") == -2 && o.num("U End") == 1 && o.num("V Start") == 3 && o.num("V End") == 5);
    }
}

TEST(maths_sets_matrix_complex_gates)
{
    {
        One o("maths.matrix.construct");
        o.set("Rows", I(2)).set("Columns", I(2));
        const Tree& t = o.treeOut("Matrix");
        CHECK(t.branches.size() == 2 && toText(t.branches[1].items[1]) == "1" && toText(t.branches[1].items[0]) == "0");
        One f("maths.matrix.construct");
        f.set("Rows", I(2)).set("Columns", I(3)).set("Values", Ns({1, 2, 3, 4, 5, 6}));
        CHECK(f.treeOut("Matrix").branches[1].items.size() == 3);
    }
    {
        One o("maths.matrix.deconstruct");
        o.tree("Matrix", {Ns({1, 2, 3}), Ns({4, 5, 6})});
        CHECK(o.num("Rows") == 2 && o.num("Columns") == 3 && o.list("Values") == "1 2 3 4 5 6");
        One bad("maths.matrix.deconstruct");
        bad.tree("Matrix", {Ns({1, 2}), Ns({3})});
        CHECK(!bad.error().empty());
    }
    {
        One o("maths.matrix.invert");
        o.tree("Matrix", {Ns({4, 7}), Ns({2, 6})});
        const Tree& t = o.treeOut("Matrix");
        CHECK(t.branches.size() == 2 && near(*t.branches[0].items[0].asNumber(), 0.6) && near(*t.branches[1].items[0].asNumber(), -0.2));
        CHECK(o.list("Success") == "Yes");
        One s("maths.matrix.invert");
        s.tree("Matrix", {Ns({1, 2}), Ns({2, 4})});
        CHECK(s.list("Success") == "No" && s.count("Matrix") == 0);
    }
    {
        One o("maths.matrix.transpose");
        o.tree("Matrix", {Ns({1, 2, 3}), Ns({4, 5, 6})});
        const Tree& t = o.treeOut("Matrix");
        CHECK(t.branches.size() == 3 && toText(t.branches[2].items[1]) == "6");
    }
    {
        One r("maths.matrix.swaprows");
        r.tree("Matrix", {Ns({1, 2}), Ns({3, 4})});
        CHECK(r.list("Matrix") == "3 4 1 2");
        One c("maths.matrix.swapcols");
        c.tree("Matrix", {Ns({1, 2}), Ns({3, 4})});
        CHECK(c.list("Matrix") == "2 1 4 3");
        CHECK(!One("maths.matrix.swapcols").tree("Matrix", {Ns({1, 2})}).set("Column B", I(5)).error().empty());
        One m("maths.matrix.multiply");
        m.tree("A", {Ns({1, 2}), Ns({3, 4})}).tree("B", {Ns({5}), Ns({6})});
        CHECK(m.list("Matrix") == "17 39");
    }
    {
        // e^(i pi) = -1; i * i = -1; |3 + 4i| = 5.
        One e("maths.complex.exp");
        e.set("Real", N(0)).set("Imaginary", N(ON_PI));
        CHECK(near(e.num("Real"), -1) && near(e.num("Imaginary"), 0));
        One m("maths.complex.op");
        m.set("A Real", N(0)).set("A Imaginary", N(1)).set("B Real", N(0)).set("B Imaginary", N(1)).set("Operation", T("*"));
        CHECK(near(m.num("Real"), -1));
        CHECK(!One("maths.complex.op").set("Operation", T("%")).error().empty());
        CHECK(!One("maths.complex.op").set("B Imaginary", N(0)).set("Operation", T("/")).error().empty());
        One p("maths.complex.polar");
        p.set("Real", N(3)).set("Imaginary", N(4));
        CHECK(p.num("Modulus") == 5);
        One q("maths.complex.fromPolar");
        q.set("Modulus", N(2)).set("Argument", N(ON_PI / 2));
        CHECK(near(q.num("Real"), 0) && near(q.num("Imaginary"), 2));
        CHECK(One("maths.complex.conjugate").set("Imaginary", N(2)).num("Imaginary") == -2);
        CHECK(near(One("maths.complex.log").set("Real", N(-1)).num("Imaginary"), ON_PI));
        CHECK(!One("maths.complex.log").set("Real", N(0)).error().empty());
        CHECK(near(One("maths.complex.sqrt").set("Real", N(-4)).num("Imaginary"), 2));
        // On the real line they agree with the plain functions.
        const double x = 0.4;
        CHECK(near(One("maths.complex.sin").set("Real", N(x)).num("Real"), std::sin(x)));
        CHECK(near(One("maths.complex.cos").set("Real", N(x)).num("Real"), std::cos(x)));
        CHECK(near(One("maths.complex.tan").set("Real", N(x)).num("Real"), std::tan(x)));
        CHECK(near(One("maths.complex.asin").set("Real", N(x)).num("Real"), std::asin(x)));
        CHECK(near(One("maths.complex.acos").set("Real", N(x)).num("Real"), std::acos(x)));
        CHECK(near(One("maths.complex.atan").set("Real", N(x)).num("Real"), std::atan(x)));
        CHECK(near(One("maths.complex.sec").set("Real", N(x)).num("Real"), 1 / std::cos(x)));
        CHECK(near(One("maths.complex.csc").set("Real", N(x)).num("Real"), 1 / std::sin(x)));
        CHECK(near(One("maths.complex.cot").set("Real", N(x)).num("Real"), 1 / std::tan(x)));
        CHECK(!One("maths.complex.csc").set("Real", N(0)).error().empty());
    }
    auto gate = [](const char* key, bool a, bool b, bool c = false) {
        One o(key);
        o.set("A", B(a)).set("B", B(b));
        if (o.g.kindOf(o.id)->input("C")) o.set("C", B(c));
        return o.list("Result") == "Yes";
    };
    CHECK(gate("gate.and3", true, true, true) && !gate("gate.and3", true, true, false));
    CHECK(gate("gate.or3", false, false, true) && !gate("gate.or3", false, false, false));
    CHECK(!gate("gate.nand", true, true) && gate("gate.nand", true, false));
    CHECK(gate("gate.nor", false, false) && !gate("gate.nor", true, false));
    CHECK(gate("gate.xnor", true, true) && gate("gate.xnor", false, false) && !gate("gate.xnor", true, false));
    CHECK(gate("gate.majority", true, false, true) && !gate("gate.majority", true, false, false));
}

TEST(maths_sets_evaluate)
{
    // Card 38B: e is a variable (the constant is euler); the e of 2.5E-2 is still part of the number.
    CHECK(expressionVariables("a*x^2 + b*sin(x) + pi + 1e3 + 2.5E-2*euler") == (std::vector<std::string>{"a", "x", "b"}));
    CHECK(expressionVariables("a*x^2 + 2.5E-2*e") == (std::vector<std::string>{"a", "x", "e"}));
    CHECK(evaluateKey({"x", "y"}) == "maths.evaluate" && evaluateKey({"a", "b"}) == "maths.evaluate:a,b");
    One o("maths.evaluate");
    CHECK(o.set("x", N(2)).set("y", N(3)).num("Result") == 5);
    // A link into x stays when the expression keeps x; y goes.
    const NodeId n = o.g.add("number");
    o.g.setValue(n, "Value", N(4));
    CHECK(o.g.connect(n, "Value", o.id, "x"));
    o.set("Expression", T("a*x^2 + b"));
    CHECK(o.g.node(o.id)->kind == "maths.evaluate:a,x,b");
    const NodeKind* k = o.g.kindOf(o.id);
    CHECK(k && k->inputs.size() == 4 && k->inputs[1].name == "a" && k->inputs[3].name == "b");
    CHECK(kindPrivate(k->key));
    CHECK(o.g.linkInto(o.id, "x").has_value());
    o.set("a", N(2)).set("b", N(1));
    CHECK(o.num("Result") == 33);
    // Back to x and y: the library's kind again.
    o.set("Expression", T("x - y"));
    CHECK(o.g.node(o.id)->kind == "maths.evaluate");
    CHECK(o.num("Result") == 4);
    // A bad expression is an error, not a crash.
    o.set("Expression", T("x +"));
    CHECK(!o.error().empty());
    // A made kind comes back from its key (a file, an undo).
    Node fresh;
    fresh.kind = "maths.evaluate:p,q";
    fresh.values["Expression"] = T("p/q");
    const NodeKind* made = ensureKind(fresh);
    CHECK(made && made->inputs.size() == 3 && made->inputs[2].name == "q");
}

TEST(maths_sets_time)
{
    CHECK(dateText(*readDate("2026-11-18 09:30")) == "2026-11-18 09:30:00");
    CHECK(dateText(*readDate("2024-02-29T23:59:59.25")) == "2024-02-29 23:59:59.25");
    CHECK(!readDate("2025-02-29") && !readDate("2026-13-01") && !readDate("abc"));
    CHECK(*readDate("1970-01-02") == 86400 && dateText(-86400) == "1969-12-31 00:00:00");
    CHECK(*readSpan("-01:30") == -5400 && spanText(90061.5) == "25:01:01.5" && *readSpan("90") == 90);
    {
        One o("time.date");
        o.set("Year", I(2026)).set("Month", I(11)).set("Day", I(18)).set("Hour", I(9)).set("Minute", I(5)).set("Second", N(7));
        CHECK(o.txt("Date") == "2026-11-18 09:05:07");
        CHECK(!One("time.date").set("Month", I(2)).set("Day", I(30)).error().empty());
    }
    {
        One o("time.deconstruct");
        o.set("Date", T("2026-11-18 09:30:15"));
        CHECK(o.num("Year") == 2026 && o.num("Month") == 11 && o.num("Day") == 18 && o.num("Hour") == 9 && o.num("Minute") == 30 &&
              o.num("Second") == 15);
        CHECK(o.num("Weekday") == 3 && o.num("Day of Year") == 322);  // a Wednesday
        CHECK(!One("time.deconstruct").set("Date", T("soon")).error().empty());
    }
    CHECK(One("time.time").set("Hour", I(1)).set("Minute", I(2)).set("Second", N(3)).txt("Time") == "01:02:03");
    {
        One o("time.smooth");
        o.set("Days", N(1.5)).set("Minutes", N(0.5));
        CHECK(o.txt("Time") == "36:00:30" && o.num("Seconds") == 129630);
    }
    CHECK(One("time.combine").set("Date", T("2026-11-18 23:00")).set("Time", T("08:15")).txt("Date") == "2026-11-18 08:15:00");
    CHECK(One("time.add").set("Date", T("2026-12-31 23:00")).set("Time", T("02:00:00")).txt("Date") == "2027-01-01 01:00:00");
    {
        One o("time.between");
        o.set("A", T("2026-01-01")).set("B", T("2026-03-01"));
        CHECK(o.num("Days") == 59);
    }
    {
        One o("time.range");
        o.set("Start", T("2026-01-01")).set("End", T("2026-01-03")).set("Count", I(5));
        CHECK(o.list("Dates") == "2026-01-01 00:00:00 2026-01-01 12:00:00 2026-01-02 00:00:00 2026-01-02 12:00:00 2026-01-03 00:00:00");
        One s("time.range");
        s.set("Start", T("00:00")).set("End", T("01:00")).set("Count", I(3));
        CHECK(s.list("Dates") == "00:00:00 00:30:00 01:00:00");
    }
    CHECK(One("time.interpolate").set("A", T("2026-01-01")).set("B", T("2026-01-02")).set("Parameter", N(0.25)).txt("Date") == "2026-01-01 06:00:00");
}

TEST(maths_sets_lists)
{
    {
        One o("sets.combine");
        o.set("A", Data{Value::number(1), Value{}, Value{}}).set("B", Data{Value{}, Value::number(2)}).set("C", Ns({7, 8, 9}));
        CHECK(o.list("Result") == "1 2 9" && o.list("Index") == "0 1 2");
    }
    auto two = [](const char* key, const char* mode) {
        One o(key);
        o.set("A", Ns({1, 2, 3, 4, 5})).set("B", Ns({7, 8, 9})).set("Mode", T(mode));
        return o.list("B");
    };
    CHECK(two("sets.longest", "Repeat Last") == "7 8 9 9 9");
    CHECK(two("sets.longest", "Repeat First") == "7 8 9 7 7");
    CHECK(two("sets.longest", "Wrap") == "7 8 9 7 8");
    CHECK(two("sets.longest", "Flip") == "7 8 9 8 7");
    CHECK(!One("sets.longest").set("Mode", T("Sideways")).error().empty());
    {
        One o("sets.shortest");
        o.set("A", Ns({1, 2, 3, 4, 5})).set("B", Ns({7, 8, 9}));
        CHECK(o.list("A") == "1 2 3");
        One s("sets.shortest");
        s.set("A", Ns({1, 2, 3, 4, 5})).set("B", Ns({7, 8, 9})).set("Mode", T("Trim Start"));
        CHECK(s.list("A") == "3 4 5");
        One i("sets.shortest");
        i.set("A", Ns({1, 2, 3, 4, 5})).set("B", Ns({7, 8, 9})).set("Mode", T("Interpolate"));
        CHECK(i.list("A") == "1 3 5");
    }
    {
        One o("sets.null");
        o.set("Item", Data{Value{}});
        CHECK(o.list("Empty") == "Yes");
        One n("sets.null");
        n.set("Item", N(2));
        CHECK(n.list("Empty") == "No" && n.list("Invalid") == "No" && n.txt("Description") == "Number");
    }
    {
        One o("sets.pickchoose");
        o.set("Pattern", Is({0, 1, 1, 0})).set("A", Ts({"a0", "a1", "a2", "a3"})).set("B", Ts({"b0", "b1", "b2", "b3"}));
        CHECK(o.list("Result") == "a0 b1 b2 a3");
        CHECK(!One("sets.pickchoose").set("Pattern", Is({5})).set("A", Ns({1})).error().empty());
    }
    {
        One o("sets.sift");
        o.set("List", Ns({1, 2, 3, 4})).set("Pattern", Is({0, 1}));
        CHECK(o.list("Output 0") == "1 _ 3 _" && o.list("Output 1") == "_ 2 _ 4");
    }
    {
        One o("sets.partition");
        o.set("List", Ns({1, 2, 3, 4, 5, 6, 7})).set("Size", I(3));
        const Tree& t = o.treeOut("Chunks");
        CHECK(t.branches.size() == 3 && pathText(t.branches[2].path) == "{0;2}" && t.branches[2].items.size() == 1);
        CHECK(!One("sets.partition").set("List", Ns({1})).set("Size", I(0)).error().empty());
    }
    CHECK(One("sets.charseq").set("Count", I(28)).list("Sequence").substr(48) == "Y Z AA AB");
    CHECK(One("sets.charseq").set("Count", I(3)).set("Characters", T("xy")).set("Format", T("<{0}>")).list("Sequence") == "<x> <y> <xx>");
    CHECK(One("sets.cullnth").set("List", Ns({1, 2, 3, 4, 5, 6})).set("N", I(3)).list("List") == "1 2 4 5");
    CHECK(One("sets.fibonacci").set("Count", I(8)).list("Series") == "0 1 1 2 3 5 8 13");
    CHECK(One("sets.sequence").set("Length", I(6)).list("Sequence") == "0 1 1 2 3 5");
    CHECK(One("sets.sequence").set("Notation", T("b*2")).set("Initial", Ns({1})).set("Length", I(4)).list("Sequence") == "1 2 4 8");
    CHECK(!One("sets.sequence").set("Notation", T("q +")).error().empty());
    {
        One o("sets.jitter");
        o.set("List", Ns({0, 1, 2, 3, 4, 5, 6, 7, 8, 9})).set("Jitter", N(0));
        CHECK(o.list("List") == "0 1 2 3 4 5 6 7 8 9");
        One j("sets.jitter");
        j.set("List", Ns({0, 1, 2, 3, 4, 5, 6, 7, 8, 9})).set("Jitter", N(1)).set("Seed", I(3));
        std::vector<std::string> sorted;
        for (const Value& v : j.out("List")) sorted.push_back(toText(v));
        CHECK(j.list("List") != "0 1 2 3 4 5 6 7 8 9" && sorted.size() == 10);
        One again("sets.jitter");
        again.set("List", Ns({0, 1, 2, 3, 4, 5, 6, 7, 8, 9})).set("Jitter", N(1)).set("Seed", I(3));
        CHECK(again.list("Indices") == j.list("Indices"));
    }
    {
        One o("sets.randomreduce");
        o.set("List", Ns({1, 2, 3, 4, 5, 6})).set("Reduction", I(2));
        CHECK(o.count("List") == 4);
    }
    CHECK(One("sets.stack").set("Data", Ts({"a", "b", "c"})).set("Stack", Is({1, 2})).list("Data") == "a b b c");
    // An empty item among the numbers (an upstream run that gave nothing) is left out: it crashed (2026-12-31).
    CHECK(One("sets.stack").set("Data", Ts({"a", "b", "c"})).set("Stack", {Value{}, Value::integer(1), Value::integer(2)}).list("Data") == "a b b c");
    CHECK(One("sets.sift").set("List", Ns({1, 2})).set("Pattern", {Value{}, Value::integer(1)}).error().empty());
    CHECK(One("sets.pickchoose").set("Pattern", {Value::integer(0), Value{}}).set("A", Ns({1})).error().empty());
}

TEST(maths_sets_sets_text)
{
    auto op = [](const char* key, const char* output) {
        One o(key);
        o.set("A", Data{Value::number(1), Value::integer(2), Value::number(3), Value::number(3)}).set("B", Ns({3, 4, 2}));
        return o.list(output);
    };
    CHECK(op("sets.union", "Union") == "1 2 3 4");
    CHECK(op("sets.intersection", "Intersection") == "2 3");  // 2 as an integer and as a number are one member
    CHECK(op("sets.difference", "Difference") == "1");
    CHECK(op("sets.symdiff", "Difference") == "1 4");
    {
        One o("sets.create");
        o.set("List", Ts({"a", "b", "a", "c"}));
        CHECK(o.list("Set") == "a b c" && o.list("Map") == "0 1 0 2");
    }
    {
        One o("sets.majority");
        o.set("A", Ns({1, 2})).set("B", Ns({2, 3})).set("C", Ns({3, 4}));
        CHECK(o.list("Result") == "2 3");
    }
    CHECK(One("sets.disjoint").set("A", Ns({1, 2})).set("B", Ns({3})).list("Result") == "Yes");
    CHECK(One("sets.subset").set("A", Ns({1, 2, 3})).set("B", Ns({3, 1})).list("Result") == "Yes");
    CHECK(One("sets.subset").set("A", Ns({1, 2})).set("B", Ns({3})).list("Result") == "No");
    {
        One o("sets.cartesian");
        o.set("A", Ts({"a", "b"})).set("B", Ns({1, 2, 3}));
        const Tree& ta = o.treeOut("A");
        const Tree& tb = o.treeOut("B");
        CHECK(ta.branches.size() == 2 && ta.branches[1].items.size() == 3 && toText(ta.branches[1].items[0]) == "b" &&
              toText(tb.branches[1].items[2]) == "3" && pathText(ta.branches[1].path) == "{0;1}");
    }
    {
        One o("sets.delconsec");
        o.set("List", Ns({1, 1, 2, 2, 2, 3, 1})).set("Wrap", B(true));
        CHECK(o.list("List") == "1 2 3" && o.num("Count") == 4);
    }
    {
        One o("sets.similar");
        o.set("Item", N(4.2)).set("Set", Ns({1, 5, 9}));
        CHECK(o.num("Hit") == 5 && o.num("Index") == 1);
        One t("sets.similar");
        t.set("Item", T("wal")).set("Set", Ts({"door", "wall", "floor"}));
        CHECK(t.txt("Hit") == "wall");
    }
    {
        One o("sets.keyvalue");
        o.set("Keys", Ts({"w", "h"})).set("Values", Ns({3, 4})).set("Search", T("h"));
        CHECK(o.num("Result") == 4);
        One m("sets.keyvalue");
        m.set("Keys", Ts({"w"})).set("Values", Ns({3})).set("Search", T("z"));
        CHECK(m.count("Result") == 0 && !m.warnings().empty());
    }
    {
        One o("sets.memberindex");
        o.set("Set", Ns({4, 1, 4})).set("Member", N(4));
        CHECK(o.list("Indices") == "0 2" && o.num("Count") == 2);
    }
    CHECK(One("sets.replacemembers").set("Set", Ns({1, 2, 3, 2})).set("Find", Ns({2})).set("Replace", Ts({"two"})).list("Result") == "1 two 3 two");
    {
        One o("sets.text.chars");
        o.set("Text", T("a中b"));
        CHECK(o.list("Characters") == "a 中 b" && o.num("Codes", 1) == 0x4E2D);
    }
    auto match = [](const char* t, const char* p, bool re = false, bool cs = true) {
        One o("sets.text.match");
        o.set("Text", T(t)).set("Pattern", T(p)).set("Regular Expression", B(re)).set("Match Case", B(cs));
        return o.list("Match") == "Yes";
    };
    CHECK(match("Wall 12", "Wall *") && match("A7", "?#") && !match("AB", "?#") && !match("wall", "Wall*") && match("wall", "Wall*", false, false));
    CHECK(match("Room 101", "[0-9]{3}", true) && !match("Room", "[0-9]", true));
    CHECK(!One("sets.text.match").set("Pattern", T("(")).set("Regular Expression", B(true)).error().empty());
    {
        One o("sets.text.sort");
        o.set("Keys", Ts({"a10", "B2", "a2"})).set("Values", Ns({1, 2, 3}));
        CHECK(o.list("Keys") == "a2 a10 B2" && o.list("Values") == "3 1 2");
    }
    CHECK(One("sets.text.distance").set("A", T("kitten")).set("B", T("sitting")).num("Distance") == 3);
    CHECK(One("sets.text.distance").set("A", T("ABC")).set("B", T("abc")).set("Match Case", B(false)).num("Distance") == 0);
    CHECK(One("sets.text.fragment").set("Text", T("abcdef")).set("Start", I(2)).set("Count", I(3)).txt("Fragment") == "cde");
    CHECK(One("sets.text.fragment").set("Text", T("abcdef")).set("Start", I(-2)).txt("Fragment") == "ef");
    CHECK(One("sets.text.trim").set("Text", T("  ab \n")).txt("Result") == "ab");
    CHECK(One("sets.text.trim").set("Text", T("  ab  ")).set("End", B(false)).txt("Result") == "ab  ");
    CHECK(One("sets.text.splitany").set("Text", T("a,b;;c")).list("Parts") == "a b c");
    CHECK(One("sets.text.splitany").set("Text", T("a,,b")).set("Keep Empty", B(true)).count("Parts") == 3);
    {
        // Without the window (card 77H): Sophicfire's own single-line letters, outlined. With a maker, its curves land on the plane.
        CHECK(One("sets.text.curves").error().empty() && One("sets.text.curves").count("Curves") > 0);
        setTextCurveMaker([](const std::string&, const std::string&, double h) {
            return std::vector<std::shared_ptr<const ON_Curve>>{std::make_shared<ON_LineCurve>(ON_3dPoint(0, 0, 0), ON_3dPoint(h, 0, 0))};
        });
        One o("sets.text.curves");
        ON_Plane up(ON_3dPoint(0, 0, 5), ON_3dVector(1, 0, 0), ON_3dVector(0, 1, 0));
        o.set("Height", N(2)).set("Plane", Data{Value::plane(up)});
        const Data& c = o.out("Curves");
        const auto* crv = c.empty() ? nullptr : dynamic_cast<const ON_Curve*>(c[0].asGeometry()->get());
        CHECK(crv && near(crv->PointAtEnd(), ON_3dPoint(2, 0, 5)));
        setTextCurveMaker(nullptr);
    }
}

TEST(maths_sets_trees)
{
    {
        One o("trees.clean");
        o.tree("Tree", {Data{Value::number(1), Value{}}, Data{Value{}}});
        CHECK(o.treeOut("Tree").branches.size() == 1 && o.list("Tree") == "1");
        One keep("trees.clean");
        keep.tree("Tree", {Data{Value::number(1), Value{}}, Data{Value{}}}).set("Remove Empty", B(false));
        CHECK(keep.treeOut("Tree").branches.size() == 2);
    }
    CHECK(One("trees.path.construct").set("Indices", Is({0, 2})).txt("Path") == "{0;2}");
    CHECK(One("trees.path.deconstruct").set("Path", T("{3;1}")).list("Indices") == "3 1");
    CHECK(!One("trees.path.deconstruct").set("Path", T("x")).error().empty());
    auto cmp = [](const char* path, const char* mask) { return One("trees.path.compare").set("Path", T(path)).set("Mask", T(mask)).list("Match") == "Yes"; };
    CHECK(cmp("{0;2}", "{0;*}") && cmp("{0;2}", "{*}") && cmp("{0;2}", "{?;2}") && !cmp("{0;2}", "{?}") && cmp("{0;2;5}", "{0;(1 to 3);(5,7)}") &&
          !cmp("{0;4}", "{0;(1 to 3)}") && cmp("{1}", "{*;1}"));
    CHECK(!pathMatches({0}, "{x}"));
    {
        One o("trees.match");
        o.tree("Tree", {Ns({1, 2}), Ns({3})}).tree("Guide", {Ns({0, 0, 0})});
        CHECK(o.treeOut("Tree").branches.size() == 1 && o.list("Tree") == "1 2 3");
        One u("trees.unflatten");
        u.set("Tree", Ns({1, 2, 3})).tree("Guide", {Ns({0}), Ns({0, 0})});
        CHECK(u.treeOut("Tree").branches.size() == 2 && u.treeOut("Tree").branches[1].items.size() == 2);
    }
    {
        One o("trees.nullcheck");
        o.tree("Tree", {Ns({1}), Data{Value{}, Value::number(2)}});
        CHECK(o.list("Empty") == "No Yes" && o.list("Count") == "0 1");
    }
    {
        One o("trees.prune");
        o.tree("Tree", {Ns({1}), Ns({1, 2, 3}), Ns({1, 2})}).set("Minimum", I(2)).set("Maximum", I(2));
        CHECK(o.treeOut("Tree").branches.size() == 1 && o.list("Tree") == "1 2");
    }
    {
        One o("trees.relative");
        o.tree("Tree", {Ns({1, 2, 3})}).set("Offset", T("[1]"));
        CHECK(o.list("A") == "1 2" && o.list("B") == "2 3");
        One w("trees.relative");
        w.tree("Tree", {Ns({1, 2, 3})}).set("Offset", T("(1)")).set("Wrap Items", B(true));
        CHECK(w.list("B") == "2 3 1");
        CHECK(!One("trees.relative").set("Offset", T("{a}")).error().empty());
        One two("trees.relative2");
        two.tree("Tree A", {Ns({1, 2})}).tree("Tree B", {Ns({10, 20})}).set("Offset", T("[0]"));
        CHECK(two.list("B") == "10 20");
    }
    {
        One o("trees.replacepaths");
        o.tree("Tree", {Ns({1}), Ns({2})}).set("Search", T("{1}")).set("Replace", T("{0}"));
        CHECK(o.treeOut("Tree").branches.size() == 1 && o.list("Tree") == "1 2");
    }
    {
        One o("trees.shiftpaths");
        o.set("Tree", Ns({1})).set("Offset", I(1));
        CHECK(pathText(o.treeOut("Tree").branches[0].path) == "{0}");
        One g("trees.shiftpaths");
        // {0;0} and {0;1} lose their first part: {0} and {1}.
        g.tree("Tree", {Ns({1}), Ns({2})});
        const NodeId graft = g.g.add("tree.graft");
        g.g.setValue(graft, "Tree", Ns({5, 6}));
        CHECK(g.g.connect(graft, "Tree", g.id, "Tree"));
        CHECK(pathText(g.treeOut("Tree").branches[1].path) == "{1}");
    }
    {
        One o("trees.split");
        o.tree("Tree", {Ns({1}), Ns({2}), Ns({3})}).set("Masks", Ts({"{0}", "{2}"}));
        CHECK(o.list("Matching") == "1 3" && o.list("Rest") == "2");
    }
    {
        One o("trees.item");
        o.tree("Tree", {Ns({1, 2}), Ns({3, 4})}).set("Path", T("{1}")).set("Index", I(3)).set("Wrap", B(true));
        CHECK(o.list("Item") == "4");
        One n("trees.item");
        n.tree("Tree", {Ns({1, 2})}).set("Path", T("{0}")).set("Index", I(5));
        CHECK(n.count("Item") == 0 && !n.warnings().empty());
    }
}

// The data matching is Grasshopper's default: by branch, then by the longest list (shorter lists repeat their last item).
TEST(maths_sets_longest_list_default)
{
    One o("math.add");
    o.set("A", Ns({1, 2, 3, 4})).set("B", Ns({10, 20}));
    CHECK(o.list("Result") == "11 22 23 24");
    One s("maths.larger");
    s.set("A", Ns({1, 5})).set("B", N(3));
    CHECK(s.list("Larger") == "No Yes");
}

// Points on a 5 x 5 grid, cut into a branch per column, each point paired with the next column's next point: 16 lines,
// the diagonal pattern.
TEST(maths_sets_tree_flow_diagonals)
{
    dn::Document model;
    Graph g;
    Evaluator ev(g);
    EvalContext ctx;
    ctx.model = &model;
    const NodeId xs = g.add("list.series"), ys = g.add("list.series"), cross = g.add("list.cross"), pt = g.add("point");
    g.setValue(xs, "Count", {Value::integer(5)});
    g.setValue(ys, "Count", {Value::integer(5)});
    CHECK(g.connect(xs, "Series", cross, "A") && g.connect(ys, "Series", cross, "B"));
    CHECK(g.connect(cross, "A", pt, "X") && g.connect(cross, "B", pt, "Y"));
    const NodeId part = g.add("sets.partition"), rel = g.add("trees.relative"), line = g.add("crv.line");
    g.setValue(part, "Size", {Value::integer(5)});
    g.setValue(rel, "Offset", {Value::text("{1}[1]")});
    CHECK(g.connect(pt, "Point", part, "List") && g.connect(part, "Chunks", rel, "Tree"));
    CHECK(g.connect(rel, "A", line, "Start") && g.connect(rel, "B", line, "End"));
    ev.runAll(ctx);
    const NodeState* s = g.state(line);
    CHECK(s && s->error.empty());
    // Card NODEGAP: the last column has no next one, so it gives no branch (an empty one made Line warn).
    CHECK(s && s->outputs[0].size() == 16 && s->trees[0].branches.size() == 4 && s->warnings.empty());
    for (const Branch& b : s ? s->trees[0].branches : std::vector<Branch>{}) CHECK(b.items.size() == 4);
    const auto* c = s && !s->outputs[0].empty() ? dynamic_cast<const ON_Curve*>(s->outputs[0][5].asGeometry()->get()) : nullptr;
    // Column 1 (x = 1), its second point (y = 1), to column 2's third (y = 2).
    CHECK(c && near(c->PointAtStart(), ON_3dPoint(1, 1, 0)) && near(c->PointAtEnd(), ON_3dPoint(2, 2, 0)));
}

// Every kind of the card has its words and sentence, sits in a known category, and was run above.
TEST(maths_sets_z_coverage)
{
    const std::vector<std::string>& w = mathsSetsWords();
    const std::vector<std::string>& old = kindWords();
    auto has = [&](const std::string& s) { return std::find(w.begin(), w.end(), s) != w.end() || std::find(old.begin(), old.end(), s) != old.end(); };
    int n = 0;
    for (const NodeKind& k : nodeKinds()) {
        bool mine = false;
        for (const std::string& p : mathsSetsPrefixes()) mine = mine || k.key.rfind(p, 0) == 0;
        if (!mine || k.key.find(':') != std::string::npos) continue;
        ++n;
        bool ok = has(k.name) && has(k.category);
        for (const Port& p : k.inputs) ok = ok && (has(p.name) || k.key == "maths.evaluate");
        for (const Port& p : k.outputs) ok = ok && has(p.name);
        if (!ok) std::printf("  missing words for %s\n", k.key.c_str());
        CHECK(ok);
        CHECK(std::find(basicCategories().begin(), basicCategories().end(), k.category) != basicCategories().end());
        if (kindDescription(k.key).empty()) std::printf("  no description for %s\n", k.key.c_str());
        CHECK(!kindDescription(k.key).empty());
        // Run in slices (tests/windows/run_tests.py sets DNURBS_TEST_SLICE), the tests above may be in another process:
        // whether each kind was run is only known when the whole file runs here.
        if (std::getenv("DNURBS_TEST_SLICE")) continue;
        if (!ran().count(k.key)) std::printf("  not tested: %s\n", k.key.c_str());
        CHECK(ran().count(k.key));
    }
    std::printf("  %d kinds of batch 24 card L\n", n);
    CHECK(n >= 100);
}
