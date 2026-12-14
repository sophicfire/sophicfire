// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Batch 24 card L, maths (docs/commands/maths_sets_nodes.md): more operators, powers and logarithms, trigonometry,
// triangle centres and solving, domains, matrices (a tree, one branch per row), complex numbers (a real and an imaginary
// number), more gates and Evaluate (its inputs are the names its expression uses). Registered with addKindSource.
#include <algorithm>
#include <cfloat>
#include <cmath>
#include <complex>
#include <map>
#include <mutex>
#include <set>

#include "core/Tr.h"
#include "core/nodes/Expression.h"
#include "core/nodes/KindsCommon.h"
#include "core/nodes/KindsMathsSets.h"

#ifndef QT_TRANSLATE_NOOP
#define QT_TRANSLATE_NOOP(scope, text) text
#endif

namespace dn::nodes {

namespace {
using namespace kindlib;

NodeKind said(NodeKind k, const char* description)
{
    addKindDescription(k.key, description);
    return k;
}

// One number in, one out.
NodeKind unary(const char* key, const char* name, std::function<bool(double, double&, std::string&)> f, double def,
               const char* description, const char* category = "Math")
{
    NodeKind k = kind(key, name, category);
    k.inputs = {in("Value", Type::Number, num(def))};
    k.outputs = {out("Result", Type::Number)};
    k.run = [f](RunArgs& a, std::string& error) {
        double r = 0;
        if (!f(number(a.in[0]), r, error) || !finite(r, error)) return false;
        a.out[0].push_back(Value::number(r));
        return true;
    };
    return said(std::move(k), description);
}
NodeKind plain(const char* key, const char* name, double (*f)(double), double def, const char* description)
{
    return unary(key, name, [f](double x, double& r, std::string&) {
        r = f(x);
        return true;
    }, def, description);
}

// Two numbers in, two switches out (a comparison and the same or-equal).
NodeKind comparison(const char* key, const char* name, const char* o1, const char* o2, bool larger, const char* description)
{
    NodeKind k = kind(key, name, "Math");
    k.inputs = {in("A", Type::Number, num(0)), in("B", Type::Number, num(0))};
    k.outputs = {out(o1, Type::Boolean), out(o2, Type::Boolean)};
    k.run = [larger](RunArgs& a, std::string&) {
        const double x = number(a.in[0]), y = number(a.in[1]);
        a.out[0].push_back(Value::boolean(larger ? x > y : x < y));
        a.out[1].push_back(Value::boolean(larger ? x >= y : x <= y));
        return true;
    };
    return said(std::move(k), description);
}

// Switches in, a switch out.
NodeKind gate(const char* key, const char* name, int count, std::function<bool(bool, bool, bool)> f, const char* description)
{
    NodeKind k = kind(key, name, "Logic");
    const char* names[] = {"A", "B", "C"};
    for (int i = 0; i < count; ++i) k.inputs.push_back(in(names[i], Type::Boolean, boolean(false)));
    k.outputs = {out("Result", Type::Boolean)};
    k.run = [f, count](RunArgs& a, std::string&) {
        const bool x = yes(a.in[0]), y = count > 1 && yes(a.in[1]), z = count > 2 && yes(a.in[2]);
        a.out[0].push_back(Value::boolean(f(x, y, z)));
        return true;
    };
    return said(std::move(k), description);
}

std::vector<double> numbers(const Data& d)
{
    std::vector<double> v;
    v.reserve(d.size());
    for (const Value& x : d) {
        if (const double* n = x.asNumber()) v.push_back(*n);
        else if (auto c = convert(x, Type::Number); c && c->asNumber()) v.push_back(*c->asNumber());
    }
    return v;
}

Value line(const ON_3dPoint& p, const ON_3dPoint& q) { return geometry(new ON_LineCurve(p, q)); }

// ---- matrices: a tree, one branch per row
bool readMatrix(const Tree& t, std::vector<std::vector<double>>& m, std::string& error)
{
    m.clear();
    for (const Branch& b : t.branches) {
        if (b.items.empty()) continue;
        m.push_back(numbers(b.items));
        if (m.back().size() != b.items.size()) {
            error = tr("A matrix holds numbers only.");
            return false;
        }
        if (m.back().size() != m.front().size()) {
            error = tr("Every row of a matrix must have as many numbers (a branch per row).");
            return false;
        }
    }
    if (m.empty()) {
        error = tr("The matrix is empty.");
        return false;
    }
    return true;
}
Tree matrixTree(const std::vector<std::vector<double>>& m)
{
    Tree t;
    for (size_t r = 0; r < m.size(); ++r) {
        Branch b{{int(r)}, {}};
        for (double x : m[r]) b.items.push_back(Value::number(x));
        t.branches.push_back(std::move(b));
    }
    return t;
}
NodeKind matrixKind(const char* key, const char* name)
{
    NodeKind k = kind(key, name, "Math");
    k.wholeTree = true;
    return k;
}

// ---- complex numbers: a real and an imaginary number
using Cx = std::complex<double>;
NodeKind complexUnary(const char* key, const char* name, std::function<bool(Cx, Cx&, std::string&)> f, const char* description)
{
    NodeKind k = kind(key, name, "Math");
    k.inputs = {in("Real", Type::Number, num(1)), in("Imaginary", Type::Number, num(0))};
    k.outputs = {out("Real", Type::Number), out("Imaginary", Type::Number)};
    k.run = [f](RunArgs& a, std::string& error) {
        Cx r;
        if (!f(Cx(number(a.in[0]), number(a.in[1])), r, error)) return false;
        if (!finite(r.real(), error) || !finite(r.imag(), error)) return false;
        a.out[0].push_back(Value::number(r.real()));
        a.out[1].push_back(Value::number(r.imag()));
        return true;
    };
    return said(std::move(k), description);
}
std::function<bool(Cx, Cx&, std::string&)> cx(Cx (*f)(const Cx&))
{
    return [f](Cx z, Cx& r, std::string&) {
        r = f(z);
        return true;
    };
}
// 1 / f(z), an error where f(z) is 0.
std::function<bool(Cx, Cx&, std::string&)> cxInverse(Cx (*f)(const Cx&))
{
    return [f](Cx z, Cx& r, std::string& error) {
        const Cx d = f(z);
        if (std::abs(d) < 1e-300) {
            error = tr("Division by zero.");
            return false;
        }
        r = 1.0 / d;
        return true;
    };
}

// ---- triangles
bool triangle(const RunArgs& a, ON_3dPoint& A, ON_3dPoint& B, ON_3dPoint& C, std::string& error)
{
    A = pointOf(a.in[0]), B = pointOf(a.in[1]), C = pointOf(a.in[2]);
    if (ON_CrossProduct(B - A, C - A).Length() <= 1e-12 * std::max(1.0, (B - A).LengthSquared() + (C - A).LengthSquared())) {
        error = tr("The three points are on one line: there is no triangle.");
        return false;
    }
    return true;
}
ON_3dPoint circumcentre(const ON_3dPoint& A, const ON_3dPoint& B, const ON_3dPoint& C)
{
    const ON_3dVector a = A - C, b = B - C, n = ON_CrossProduct(a, b);
    return C + ON_CrossProduct(a.LengthSquared() * b - b.LengthSquared() * a, n) / (2 * n.LengthSquared());
}
ON_3dPoint foot(const ON_3dPoint& p, const ON_3dPoint& a, const ON_3dPoint& b)
{
    const ON_3dVector d = b - a;
    return a + d * (((p - a) * d) / d.LengthSquared());
}

// ---- Evaluate
std::mutex& evalMutex()
{
    static std::mutex m;
    return m;
}

NodeKind evaluateKind(const std::vector<std::string>& vars, const std::string& expression)
{
    NodeKind k = kind("maths.evaluate", "Evaluate", "Math");
    k.key = evaluateKey(vars);
    k.inputs = {in("Expression", Type::Text, {Value::text(expression)})};
    for (const std::string& v : vars) {
        Port p = in("x", Type::Number, num(0));
        p.name = v;
        k.inputs.push_back(std::move(p));
    }
    k.outputs = {out("Result", Type::Number)};
    k.run = [vars](RunArgs& a, std::string& error) {
        std::map<std::string, double> values;
        for (size_t i = 0; i < vars.size() && i + 1 < a.in.size(); ++i) values[vars[i]] = number(a.in[i + 1]);
        std::string why;
        const auto r = evaluateExpression(words(a.in[0]), values, &why);
        if (!r) {
            error = tr("The expression cannot be worked out: %1", why);
            return false;
        }
        if (!finite(*r, error)) return false;
        a.out[0].push_back(Value::number(*r));
        return true;
    };
    // The inputs follow the expression typed into the node (Graph::setValue asks).
    k.reshape = [](const Node& n) {
        const auto it = n.values.find("Expression");
        if (it == n.values.end() || it->second.empty()) return std::string();
        return evaluateKey(expressionVariables(toText(it->second[0])));
    };
    return k;
}

std::vector<NodeKind> makeMathsKinds()
{
    std::vector<NodeKind> ks;
    // ---- operators
    ks.push_back(comparison("maths.larger", "Larger Than", "Larger", "Larger or Equal", true,
                            QT_TRANSLATE_NOOP("DNURBS", "Whether A is larger than B, and larger or equal")));
    ks.push_back(comparison("maths.smaller", "Smaller Than", "Smaller", "Smaller or Equal", false,
                            QT_TRANSLATE_NOOP("DNURBS", "Whether A is smaller than B, and smaller or equal")));
    {
        NodeKind k = kind("maths.intdiv", "Integer Division", "Math");
        k.inputs = {in("A", Type::Integer, integer(7)), in("B", Type::Integer, integer(2))};
        k.outputs = {out("Result", Type::Integer), out("Remainder", Type::Integer)};
        k.run = [](RunArgs& a, std::string& error) {
            const long long x = integerOf(a.in[0]), y = integerOf(a.in[1]);
            if (y == 0) {
                error = tr("Division by zero.");
                return false;
            }
            // Rounded down, so that A = B * Result + Remainder with the remainder's sign that of B (as Modulus).
            long long q = x / y;
            if ((x % y != 0) && ((x < 0) != (y < 0))) --q;
            a.out[0].push_back(Value::integer(q));
            a.out[1].push_back(Value::integer(x - q * y));
            return true;
        };
        ks.push_back(said(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "How many whole Bs go into A (rounded down), and what is left")));
    }
    {
        NodeKind k = kind("maths.factorial", "Factorial", "Math");
        k.inputs = {in("Number", Type::Integer, integer(5))};
        k.outputs = {out("Factorial", Type::Number)};
        k.run = [](RunArgs& a, std::string& error) {
            const long long n = integerOf(a.in[0]);
            if (n < 0 || n > 170) {
                error = tr("Factorial takes a whole number from 0 to 170.");
                return false;
            }
            double f = 1;
            for (long long i = 2; i <= n; ++i) f *= double(i);
            a.out[0].push_back(Value::number(f));
            return true;
        };
        ks.push_back(said(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "1 x 2 x ... x N")));
    }
    // Mass addition and multiplication: numbers, points and vectors (as vectors), or text (joined).
    for (const bool add : {true, false}) {
        NodeKind k = kind(add ? "maths.massadd" : "maths.massmul", add ? "Mass Addition" : "Mass Multiplication", "Math");
        k.inputs = {whole("Values", Type::Any)};
        k.outputs = {out("Result", Type::Any), out("Partial Results", Type::Any)};
        k.run = [add](RunArgs& a, std::string& error) {
            const Data& d = a.in[0];
            if (d.empty()) {
                a.warnings.push_back(tr("The list is empty: nothing to do."));
                return true;
            }
            const bool allText = std::all_of(d.begin(), d.end(), [](const Value& v) { return v.asText() && !readNumber(*v.asText()); });
            const bool anyVector = std::any_of(d.begin(), d.end(), [](const Value& v) { return v.asPoint() || v.asVector(); });
            if (allText && add) {
                std::string s;
                for (const Value& v : d) {
                    s += *v.asText();
                    a.out[1].push_back(Value::text(s));
                }
                a.out[0].push_back(Value::text(s));
                return true;
            }
            if (anyVector) {
                if (!add) {
                    error = tr("Points and vectors can be added up, not multiplied.");
                    return false;
                }
                ON_3dVector s(0, 0, 0);
                const bool points = d[0].asPoint() != nullptr;
                for (const Value& v : d) {
                    const auto c = convert(v, Type::Vector);
                    if (!c || !c->asVector()) {
                        error = tr("Every item must be a point or a vector.");
                        return false;
                    }
                    s += *c->asVector();
                    a.out[1].push_back(points ? Value::point(ON_3dPoint(s)) : Value::vector(s));
                }
                a.out[0].push_back(points ? Value::point(ON_3dPoint(s)) : Value::vector(s));
                return true;
            }
            const std::vector<double> v = numbers(d);
            if (v.size() != d.size()) {
                error = tr("Every item must be a number.");
                return false;
            }
            double s = add ? 0 : 1;
            for (double x : v) {
                s = add ? s + x : s * x;
                a.out[1].push_back(Value::number(s));
            }
            if (!finite(s, error)) return false;
            a.out[0].push_back(Value::number(s));
            return true;
        };
        ks.push_back(said(std::move(k), add ? QT_TRANSLATE_NOOP("DNURBS", "All the items added up (numbers, points, vectors or text), with the running totals")
                                            : QT_TRANSLATE_NOOP("DNURBS", "All the numbers multiplied together, with the running products")));
    }
    {
        NodeKind k = kind("maths.reldiff", "Relative Differences", "Math");
        k.inputs = {whole("Values", Type::Any)};
        k.outputs = {out("Differences", Type::Any)};
        k.run = [](RunArgs& a, std::string& error) {
            const Data& d = a.in[0];
            for (size_t i = 1; i < d.size(); ++i) {
                const Value &p = d[i - 1], &q = d[i];
                if ((p.asPoint() || p.asVector()) && (q.asPoint() || q.asVector())) {
                    a.out[0].push_back(Value::vector(convert(q, Type::Vector)->asVector()[0] - convert(p, Type::Vector)->asVector()[0]));
                    continue;
                }
                const auto x = convert(p, Type::Number), y = convert(q, Type::Number);
                if (!x || !y) {
                    error = tr("Every item must be a number, a point or a vector.");
                    return false;
                }
                a.out[0].push_back(Value::number(*y->asNumber() - *x->asNumber()));
            }
            return true;
        };
        ks.push_back(said(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "Each item minus the one before it (one fewer than the list)")));
    }
    {
        NodeKind k = kind("maths.seriesadd", "Series Addition", "Math");
        k.inputs = {whole("Numbers", Type::Number), in("Goal", Type::Number, num(10)), in("Start", Type::Number, num(0))};
        k.outputs = {out("Series", Type::Number), out("Remainder", Type::Number)};
        k.run = [](RunArgs& a, std::string&) {
            const std::vector<double> v = numbers(a.in[0]);
            const double goal = number(a.in[1]);
            double s = number(a.in[2]);
            // Takes the numbers in order until the total reaches the goal (or the list runs out).
            const bool up = goal >= s;
            for (double x : v) {
                if (up ? s >= goal : s <= goal) break;
                s += x;
                a.out[0].push_back(Value::number(x));
            }
            a.out[1].push_back(Value::number(goal - s));
            return true;
        };
        ks.push_back(said(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "Adds the numbers in order, from Start, until the total reaches Goal; what is left over")));
    }
    {
        NodeKind k = kind("maths.similar", "Similarity", "Math");
        k.inputs = {in("A", Type::Number, num(0)), in("B", Type::Number, num(0)), in("Threshold", Type::Number, num(10))};
        k.outputs = {out("Similar", Type::Boolean), out("Difference", Type::Number)};
        k.run = [](RunArgs& a, std::string&) {
            const double x = number(a.in[0]), y = number(a.in[1]), t = std::abs(number(a.in[2]));
            const double d = std::abs(x - y);
            a.out[0].push_back(Value::boolean(d <= t / 100.0 * std::max(std::abs(x), std::abs(y))));
            a.out[1].push_back(Value::number(d));
            return true;
        };
        ks.push_back(said(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "Whether A and B differ by at most Threshold percent of the larger, and by how much")));
    }
    // ---- powers and logarithms
    ks.push_back(plain("maths.cube", "Cube", [](double x) { return x * x * x; }, 2, QT_TRANSLATE_NOOP("DNURBS", "The number to the power 3")));
    ks.push_back(plain("maths.cbrt", "Cube Root", [](double x) { return std::cbrt(x); }, 8, QT_TRANSLATE_NOOP("DNURBS", "The number whose cube is the value (negative ones too)")));
    ks.push_back(unary("maths.inverse", "One Over X", [](double x, double& r, std::string& error) {
        if (x == 0) {
            error = tr("Division by zero.");
            return false;
        }
        r = 1 / x;
        return true;
    }, 2, QT_TRANSLATE_NOOP("DNURBS", "1 divided by the number")));
    ks.push_back(plain("maths.exp", "Power of E", [](double x) { return std::exp(x); }, 1, QT_TRANSLATE_NOOP("DNURBS", "e to the power of the number")));
    ks.push_back(plain("maths.pow2", "Power of 2", [](double x) { return std::exp2(x); }, 3, QT_TRANSLATE_NOOP("DNURBS", "2 to the power of the number")));
    ks.push_back(plain("maths.pow10", "Power of 10", [](double x) { return std::pow(10.0, x); }, 2, QT_TRANSLATE_NOOP("DNURBS", "10 to the power of the number")));
    ks.push_back(unary("maths.log10", "Logarithm 10", [](double x, double& r, std::string& error) {
        if (x <= 0) {
            error = tr("Only a number above 0 has a logarithm.");
            return false;
        }
        r = std::log10(x);
        return true;
    }, 100, QT_TRANSLATE_NOOP("DNURBS", "The base-10 logarithm of a number")));
    {
        NodeKind k = kind("maths.logn", "Logarithm N", "Math");
        k.inputs = {in("Number", Type::Number, num(8)), in("Base", Type::Number, num(2))};
        k.outputs = {out("Result", Type::Number)};
        k.run = [](RunArgs& a, std::string& error) {
            const double x = number(a.in[0]), b = number(a.in[1]);
            if (x <= 0 || b <= 0 || b == 1) {
                error = tr("The number and the base must be above 0, and the base not 1.");
                return false;
            }
            a.out[0].push_back(Value::number(std::log(x) / std::log(b)));
            return true;
        };
        ks.push_back(said(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "The logarithm of a number to any base")));
    }
    // ---- trigonometry (radians)
    auto reciprocal = [](double (*f)(double)) {
        return [f](double x, double& r, std::string& error) {
            const double d = f(x);
            if (std::abs(d) < 1e-15) {
                error = tr("Division by zero.");
                return false;
            }
            r = 1 / d;
            return true;
        };
    };
    ks.push_back(unary("maths.sec", "Secant", reciprocal([](double x) { return std::cos(x); }), 0, QT_TRANSLATE_NOOP("DNURBS", "1 over the cosine of an angle in radians")));
    ks.push_back(unary("maths.csc", "Cosecant", reciprocal([](double x) { return std::sin(x); }), 1, QT_TRANSLATE_NOOP("DNURBS", "1 over the sine of an angle in radians")));
    ks.push_back(unary("maths.cot", "Cotangent", reciprocal([](double x) { return std::tan(x); }), 1, QT_TRANSLATE_NOOP("DNURBS", "1 over the tangent of an angle in radians")));
    ks.push_back(plain("maths.sinc", "Sinc", [](double x) { return std::abs(x) < 1e-12 ? 1.0 : std::sin(x) / x; }, 1,
                       QT_TRANSLATE_NOOP("DNURBS", "The sine of x divided by x (1 at 0)")));
    {
        // Triangle centres: the point and the three lines that meet there.
        struct Centre {
            const char* key;
            const char* name;
            const char* point;
            const char* lines[3];
            int which;
            const char* description;
        };
        const Centre centres[] = {
            {"maths.tri.centroid", "Centroid", "Centroid", {"Median AB", "Median BC", "Median CA"}, 0,
             QT_TRANSLATE_NOOP("DNURBS", "Where a triangle's medians meet; each median runs from a side's middle to the opposite corner")},
            {"maths.tri.circumcentre", "Circumcentre", "Circumcentre", {"Bisector AB", "Bisector BC", "Bisector CA"}, 1,
             QT_TRANSLATE_NOOP("DNURBS", "The centre of the circle through a triangle's corners; the lines run from each side's middle to it")},
            {"maths.tri.incentre", "Incentre", "Incentre", {"Bisector A", "Bisector B", "Bisector C"}, 2,
             QT_TRANSLATE_NOOP("DNURBS", "The centre of the circle inside a triangle; the lines halve each corner's angle")},
            {"maths.tri.orthocentre", "Orthocentre", "Orthocentre", {"Altitude AB", "Altitude BC", "Altitude CA"}, 3,
             QT_TRANSLATE_NOOP("DNURBS", "Where a triangle's heights meet; each runs from a corner square to the opposite side")},
        };
        for (const Centre& c : centres) {
            NodeKind k = kind(c.key, c.name, "Math");
            k.inputs = {in("Point A", Type::Point, point(0, 0, 0)), in("Point B", Type::Point, point(4, 0, 0)), in("Point C", Type::Point, point(1, 3, 0))};
            k.outputs = {out(c.point, Type::Point), out(c.lines[0], Type::Geometry), out(c.lines[1], Type::Geometry), out(c.lines[2], Type::Geometry)};
            const int which = c.which;
            k.run = [which](RunArgs& a, std::string& error) {
                ON_3dPoint A, B, C;
                if (!triangle(a, A, B, C, error)) return false;
                const ON_3dPoint mAB = 0.5 * (A + B), mBC = 0.5 * (B + C), mCA = 0.5 * (C + A);
                ON_3dPoint p;
                Value l[3];
                if (which == 0) {
                    p = (A + B + C) / 3.0;
                    l[0] = line(mAB, C), l[1] = line(mBC, A), l[2] = line(mCA, B);
                } else if (which == 1) {
                    p = circumcentre(A, B, C);
                    l[0] = line(mAB, p), l[1] = line(mBC, p), l[2] = line(mCA, p);
                } else if (which == 2) {
                    const double la = B.DistanceTo(C), lb = C.DistanceTo(A), lc = A.DistanceTo(B);
                    p = (la * A + lb * B + lc * C) / (la + lb + lc);
                    // Each bisector from its corner to the opposite side (it splits the side as the other two sides).
                    l[0] = line(A, B + (C - B) * (lc / (lb + lc)));
                    l[1] = line(B, C + (A - C) * (la / (la + lc)));
                    l[2] = line(C, A + (B - A) * (lb / (la + lb)));
                } else {
                    p = A + B + C - 2 * circumcentre(A, B, C);
                    l[0] = line(C, foot(C, A, B)), l[1] = line(A, foot(A, B, C)), l[2] = line(B, foot(B, C, A));
                }
                a.out[0].push_back(Value::point(p));
                for (int i = 0; i < 3; ++i) a.out[size_t(i) + 1].push_back(l[i]);
                return true;
            };
            ks.push_back(said(std::move(k), c.description));
        }
    }
    {
        // A right triangle: legs P and Q, hypotenuse R; Alpha faces P, Beta faces Q (radians). Any two values, one a length.
        NodeKind k = kind("maths.tri.right", "Right Trigonometry", "Math");
        const char* names[] = {"Alpha", "Beta", "P", "Q", "R"};
        for (const char* n : names) k.inputs.push_back(maybe(in(n, Type::Number)));
        for (const char* n : names) k.outputs.push_back(out(n, Type::Number));
        k.run = [](RunArgs& a, std::string& error) {
            std::optional<double> v[5];
            for (int i = 0; i < 5; ++i)
                if (!a.in[size_t(i)].empty()) v[i] = number(a.in[size_t(i)]);
            auto &al = v[0], &be = v[1], &p = v[2], &q = v[3], &r = v[4];
            for (int i = 2; i < 5; ++i)
                if (v[i] && *v[i] <= 0) {
                    error = tr("Lengths must be above 0.");
                    return false;
                }
            for (int i = 0; i < 2; ++i)
                if (v[i] && (*v[i] <= 0 || *v[i] >= ON_PI / 2)) {
                    error = tr("Alpha and Beta must be between 0 and pi/2.");
                    return false;
                }
            if (!al && be) al = ON_PI / 2 - *be;
            if (al) {
                if (p) r = *p / std::sin(*al), q = *p / std::tan(*al);
                else if (q) r = *q / std::cos(*al), p = *q * std::tan(*al);
                else if (r) p = *r * std::sin(*al), q = *r * std::cos(*al);
            } else if (p && q) r = std::hypot(*p, *q);
            else if (p && r && *r > *p) q = std::sqrt(*r * *r - *p * *p);
            else if (q && r && *r > *q) p = std::sqrt(*r * *r - *q * *q);
            if (!p || !q || !r) {
                error = tr("Give two values, at least one a length (the hypotenuse R longer than a leg).");
                return false;
            }
            al = std::atan2(*p, *q), be = ON_PI / 2 - *al;
            for (int i = 0; i < 5; ++i) a.out[size_t(i)].push_back(Value::number(*v[i]));
            return true;
        };
        ks.push_back(said(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "Solves a right triangle (legs P and Q, hypotenuse R, angles in radians) from two of its values")));
    }
    {
        // Any triangle: angles Alpha, Beta, Gamma facing sides A, B, C. Three values, at least one a side.
        NodeKind k = kind("maths.tri.solve", "Triangle Trigonometry", "Math");
        const char* names[] = {"Alpha", "Beta", "Gamma", "A", "B", "C"};
        for (const char* n : names) k.inputs.push_back(maybe(in(n, Type::Number)));
        for (const char* n : names) k.outputs.push_back(out(n, Type::Number));
        k.run = [](RunArgs& a, std::string& error) {
            std::optional<double> ang[3], side[3];
            for (int i = 0; i < 3; ++i) {
                if (!a.in[size_t(i)].empty()) ang[i] = number(a.in[size_t(i)]);
                if (!a.in[size_t(i) + 3].empty()) side[i] = number(a.in[size_t(i) + 3]);
                if ((ang[i] && (*ang[i] <= 0 || *ang[i] >= ON_PI)) || (side[i] && *side[i] <= 0)) {
                    error = tr("Angles must be between 0 and pi, sides above 0.");
                    return false;
                }
            }
            bool ambiguous = false;
            for (int round = 0; round < 6; ++round) {
                const int angles = int(bool(ang[0])) + bool(ang[1]) + bool(ang[2]);
                if (angles == 2)
                    for (int i = 0; i < 3; ++i)
                        if (!ang[i]) ang[i] = ON_PI - *ang[(i + 1) % 3] - *ang[(i + 2) % 3];
                for (int i = 0; i < 3; ++i) {
                    const int j = (i + 1) % 3, l = (i + 2) % 3;
                    // Two sides and the angle between them: the third side.
                    if (ang[i] && !side[i] && side[j] && side[l])
                        side[i] = std::sqrt(std::max(0.0, *side[j] * *side[j] + *side[l] * *side[l] - 2 * *side[j] * *side[l] * std::cos(*ang[i])));
                    // Three sides: the angle.
                    if (!ang[i] && side[0] && side[1] && side[2]) {
                        const double c = (*side[j] * *side[j] + *side[l] * *side[l] - *side[i] * *side[i]) / (2 * *side[j] * *side[l]);
                        if (c < -1 || c > 1) {
                            error = tr("These three sides do not make a triangle.");
                            return false;
                        }
                        ang[i] = std::acos(c);
                    }
                }
                // A side and the angle facing it: the law of sines for the others.
                for (int i = 0; i < 3; ++i) {
                    if (!ang[i] || !side[i]) continue;
                    const double ratio = *side[i] / std::sin(*ang[i]);
                    for (int j = 0; j < 3; ++j) {
                        if (j == i) continue;
                        if (ang[j] && !side[j]) side[j] = ratio * std::sin(*ang[j]);
                        else if (side[j] && !ang[j]) {
                            const double s = *side[j] / ratio;
                            if (s > 1 + 1e-12) {
                                error = tr("These values do not make a triangle.");
                                return false;
                            }
                            ang[j] = std::asin(std::min(1.0, s));  // the sharp one of the two possible angles
                            ambiguous = ambiguous || (s < 1 - 1e-12 && *side[j] > *side[i]);
                        }
                    }
                }
            }
            for (int i = 0; i < 3; ++i)
                if (!ang[i] || !side[i]) {
                    error = tr("Give three values, at least one of them a side.");
                    return false;
                }
            if (std::abs(*ang[0] + *ang[1] + *ang[2] - ON_PI) > 1e-9) {
                error = tr("These values do not make a triangle.");
                return false;
            }
            if (ambiguous) a.warnings.push_back(tr("Two triangles fit these values; this is the one with the sharper angle."));
            for (int i = 0; i < 3; ++i) {
                a.out[size_t(i)].push_back(Value::number(*ang[i]));
                a.out[size_t(i) + 3].push_back(Value::number(*side[i]));
            }
            return true;
        };
        ks.push_back(said(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "Solves a triangle (angles in radians facing sides A, B, C) from three of its values")));
    }
    // ---- numbers of a list and the like
    ks.push_back(said([] {
        NodeKind k = kind("maths.epsilon", "Epsilon", "Math");
        k.inputs = {in("Factor", Type::Number, num(1))};
        k.outputs = {out("Result", Type::Number)};
        k.run = [](RunArgs& a, std::string&) {
            a.out[0].push_back(Value::number(DBL_EPSILON * number(a.in[0])));
            return true;
        };
        return k;
    }(), QT_TRANSLATE_NOOP("DNURBS", "The smallest step between 1 and the next number a computer holds, times Factor")));
    {
        NodeKind k = kind("maths.blur", "Blur Numbers", "Math");
        k.inputs = {whole("Numbers", Type::Number), in("Strength", Type::Number, num(0.5)), in("Iterations", Type::Integer, integer(1)),
                    in("Lock Ends", Type::Boolean, boolean(false)), in("Wrap", Type::Boolean, boolean(false))};
        k.outputs = {out("Numbers", Type::Number)};
        k.run = [](RunArgs& a, std::string& error) {
            std::vector<double> v = numbers(a.in[0]);
            const double s = std::clamp(number(a.in[1]), 0.0, 1.0);
            const long long it = integerOf(a.in[2]);
            const bool lock = yes(a.in[3]), wrap = yes(a.in[4]);
            if (it < 0 || it > 10000) {
                error = tr("Iterations must be between 0 and 10000.");
                return false;
            }
            const size_t n = v.size();
            for (long long r = 0; r < it && n > 1; ++r) {
                std::vector<double> w = v;
                for (size_t i = 0; i < n; ++i) {
                    const bool first = i == 0, last = i + 1 == n;
                    if ((first || last) && !wrap && lock) continue;
                    const double prev = first ? (wrap ? v[n - 1] : v[1]) : v[i - 1];
                    const double next = last ? (wrap ? v[0] : v[n - 2]) : v[i + 1];
                    w[i] = (1 - s) * v[i] + s * 0.5 * (prev + next);
                }
                v = std::move(w);
            }
            for (double x : v) a.out[0].push_back(Value::number(x));
            return true;
        };
        ks.push_back(said(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "Each number moved towards the average of its neighbours, Iterations times")));
    }
    {
        NodeKind k = kind("maths.interpolate", "Interpolate Data", "Math");
        k.inputs = {whole("Data", Type::Any), in("Parameter", Type::Number, num(0.5))};
        k.outputs = {out("Value", Type::Any)};
        k.run = [](RunArgs& a, std::string& error) {
            const Data& d = a.in[0];
            if (d.empty()) {
                a.warnings.push_back(tr("The list is empty: nothing to do."));
                return true;
            }
            const double t = std::clamp(number(a.in[1]), 0.0, 1.0) * double(d.size() - 1);
            const size_t i = std::min(size_t(t), d.size() - 1), j = std::min(i + 1, d.size() - 1);
            const double f = t - double(i);
            const Value &p = d[i], &q = d[j];
            if (p.asPoint() && q.asPoint()) a.out[0].push_back(Value::point(*p.asPoint() + f * (*q.asPoint() - *p.asPoint())));
            else if (p.asVector() && q.asVector()) a.out[0].push_back(Value::vector(*p.asVector() + f * (*q.asVector() - *p.asVector())));
            else if (auto x = convert(p, Type::Number), y = convert(q, Type::Number); x && y)
                a.out[0].push_back(Value::number(*x->asNumber() + f * (*y->asNumber() - *x->asNumber())));
            else if (f == 0) a.out[0].push_back(p);
            else {
                error = tr("Only numbers, points and vectors can be blended.");
                return false;
            }
            return true;
        };
        ks.push_back(said(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "The value at Parameter (0 to 1) along a list of numbers, points or vectors, blended between neighbours")));
    }
    {
        // Each item's last result is kept per node (and item); a new value moves Strength of the way towards it.
        NodeKind k = kind("maths.smooth", "Smooth Numbers", "Math");
        k.inputs = {in("Numbers", Type::Number, num(0)), in("Strength", Type::Number, num(0.5)), in("Reset", Type::Boolean, boolean(false))};
        k.outputs = {out("Numbers", Type::Number)};
        k.run = [](RunArgs& a, std::string&) {
            static std::map<std::pair<NodeId, int>, double> last;
            std::lock_guard<std::mutex> lock(evalMutex());
            const double x = number(a.in[0]), s = std::clamp(number(a.in[1]), 0.0, 1.0);
            const auto key = std::make_pair(a.node.id, a.item);
            auto it = last.find(key);
            double r = x;
            if (it != last.end() && !yes(a.in[2])) r = it->second + s * (x - it->second);
            last[key] = r;
            a.out[0].push_back(Value::number(r));
            if (std::abs(r - x) > 1e-9 * std::max(1.0, std::abs(x))) a.warnings.push_back(tr("Still moving towards the new value: recompute to go on."));
            return true;
        };
        ks.push_back(said(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "Follows changing numbers smoothly: each run moves Strength of the way from the last result to the new number")));
    }
    {
        NodeKind k = kind("maths.truncate", "Truncate", "Math");
        k.inputs = {whole("Numbers", Type::Number), in("Factor", Type::Number, num(0.1))};
        k.outputs = {out("Result", Type::Number)};
        k.run = [](RunArgs& a, std::string&) {
            const std::vector<double> v = numbers(a.in[0]);
            const double f = std::clamp(number(a.in[1]), 0.0, 1.0);
            const size_t cut = size_t(std::floor(double(v.size()) * f / 2 + 1e-9));
            std::vector<size_t> order(v.size());
            for (size_t i = 0; i < order.size(); ++i) order[i] = i;
            std::stable_sort(order.begin(), order.end(), [&v](size_t x, size_t y) { return v[x] < v[y]; });
            std::vector<bool> drop(v.size(), false);
            for (size_t i = 0; i < cut && i < order.size(); ++i) drop[order[i]] = drop[order[order.size() - 1 - i]] = true;
            for (size_t i = 0; i < v.size(); ++i)
                if (!drop[i]) a.out[0].push_back(Value::number(v[i]));
            return true;
        };
        ks.push_back(said(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "A list without its smallest and largest numbers: Factor (0 to 1) of the list, half from each end; the order kept")));
    }
    {
        NodeKind k = kind("maths.wavg", "Weighted Average", "Math");
        k.inputs = {whole("Numbers", Type::Number), whole("Weights", Type::Number, num(1))};
        k.outputs = {out("Average", Type::Number)};
        k.run = [](RunArgs& a, std::string& error) {
            const std::vector<double> v = numbers(a.in[0]), w = numbers(a.in[1]);
            if (v.empty() || w.empty()) {
                a.warnings.push_back(tr("The list is empty: nothing to do."));
                return true;
            }
            double s = 0, sw = 0;
            for (size_t i = 0; i < v.size(); ++i) {
                const double wi = w[std::min(i, w.size() - 1)];  // the last weight goes on, as the longest list does
                s += v[i] * wi, sw += wi;
            }
            if (sw == 0) {
                error = tr("The weights add up to 0.");
                return false;
            }
            a.out[0].push_back(Value::number(s / sw));
            return true;
        };
        ks.push_back(said(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "The average with each number counted by its weight")));
    }
    {
        NodeKind k = kind("maths.mean", "Mean", "Math");
        k.inputs = {whole("Numbers", Type::Number)};
        k.outputs = {out("Arithmetic", Type::Number), out("Geometric", Type::Number), out("Harmonic", Type::Number)};
        k.run = [](RunArgs& a, std::string&) {
            const std::vector<double> v = numbers(a.in[0]);
            if (v.empty()) {
                a.warnings.push_back(tr("The list is empty: nothing to do."));
                return true;
            }
            double s = 0, logs = 0, inv = 0;
            bool positive = true;
            for (double x : v) {
                s += x;
                positive = positive && x > 0;
                if (x > 0) logs += std::log(x), inv += 1 / x;
            }
            const double n = double(v.size());
            a.out[0].push_back(Value::number(s / n));
            if (positive) {
                a.out[1].push_back(Value::number(std::exp(logs / n)));
                a.out[2].push_back(Value::number(n / inv));
            } else a.warnings.push_back(tr("The geometric and harmonic means need numbers above 0."));
            return true;
        };
        ks.push_back(said(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "The arithmetic, geometric and harmonic means of a list of numbers")));
    }
    // ---- domains (a domain is two numbers, Start and End)
    {
        NodeKind k = kind("maths.domain.divide", "Divide Domain", "Math");
        k.inputs = {in("Start", Type::Number, num(0)), in("End", Type::Number, num(1)), in("Count", Type::Integer, integer(4))};
        k.outputs = {out("Starts", Type::Number), out("Ends", Type::Number)};
        k.run = [](RunArgs& a, std::string& error) {
            const double s = number(a.in[0]), e = number(a.in[1]);
            const long long n = integerOf(a.in[2]);
            if (n < 1 || n > 100000) {
                error = tr("Count must be between 1 and 100000.");
                return false;
            }
            for (long long i = 0; i < n; ++i) {
                a.out[0].push_back(Value::number(s + (e - s) * double(i) / double(n)));
                a.out[1].push_back(Value::number(i + 1 == n ? e : s + (e - s) * double(i + 1) / double(n)));
            }
            return true;
        };
        ks.push_back(said(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "A domain cut into Count equal parts: their starts and ends")));
    }
    {
        NodeKind k = kind("maths.domain.divide2", "Divide Domain 2D", "Math");
        k.inputs = {in("U Start", Type::Number, num(0)), in("U End", Type::Number, num(1)), in("V Start", Type::Number, num(0)),
                    in("V End", Type::Number, num(1)), in("U Count", Type::Integer, integer(2)), in("V Count", Type::Integer, integer(2))};
        k.outputs = {out("U Starts", Type::Number), out("U Ends", Type::Number), out("V Starts", Type::Number), out("V Ends", Type::Number)};
        k.run = [](RunArgs& a, std::string& error) {
            const double u0 = number(a.in[0]), u1 = number(a.in[1]), v0 = number(a.in[2]), v1 = number(a.in[3]);
            const long long nu = integerOf(a.in[4]), nv = integerOf(a.in[5]);
            if (countProduct({nu, nv}, 1000000) < 0) {  // card 40G: an infinite count wrapped nu * nv round
                error = tr("U Count and V Count must be at least 1 (and their product at most 1000000).");
                return false;
            }
            // U runs slowest: the parts of the first U strip come first.
            for (long long i = 0; i < nu; ++i)
                for (long long j = 0; j < nv; ++j) {
                    a.out[0].push_back(Value::number(u0 + (u1 - u0) * double(i) / double(nu)));
                    a.out[1].push_back(Value::number(u0 + (u1 - u0) * double(i + 1) / double(nu)));
                    a.out[2].push_back(Value::number(v0 + (v1 - v0) * double(j) / double(nv)));
                    a.out[3].push_back(Value::number(v0 + (v1 - v0) * double(j + 1) / double(nv)));
                }
            return true;
        };
        ks.push_back(said(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "A two-way domain cut into U Count x V Count parts, U by U")));
    }
    {
        NodeKind k = kind("maths.domain.consecutive", "Consecutive Domains", "Math");
        k.inputs = {whole("Numbers", Type::Number), in("Additive", Type::Boolean, boolean(false))};
        k.outputs = {out("Starts", Type::Number), out("Ends", Type::Number)};
        k.run = [](RunArgs& a, std::string&) {
            const std::vector<double> v = numbers(a.in[0]);
            if (yes(a.in[1])) {
                // Each number a length: 0 to n0, n0 to n0 + n1 ...
                double s = 0;
                for (double x : v) {
                    a.out[0].push_back(Value::number(s));
                    a.out[1].push_back(Value::number(s + x));
                    s += x;
                }
            } else
                for (size_t i = 1; i < v.size(); ++i) {
                    a.out[0].push_back(Value::number(v[i - 1]));
                    a.out[1].push_back(Value::number(v[i]));
                }
            return true;
        };
        ks.push_back(said(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "Domains between each number and the next (Additive: each number is a length added on)")));
    }
    {
        NodeKind k = kind("maths.domain.includes", "Includes", "Math");
        k.inputs = {in("Value", Type::Number, num(0.5)), in("Start", Type::Number, num(0)), in("End", Type::Number, num(1))};
        k.outputs = {out("Includes", Type::Boolean), out("Deviation", Type::Number)};
        k.run = [](RunArgs& a, std::string&) {
            const double x = number(a.in[0]), s = number(a.in[1]), e = number(a.in[2]);
            const double lo = std::min(s, e), hi = std::max(s, e);
            a.out[0].push_back(Value::boolean(x >= lo && x <= hi));
            a.out[1].push_back(Value::number(x < lo ? lo - x : x > hi ? x - hi : 0.0));
            return true;
        };
        ks.push_back(said(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "Whether a number is inside a domain, and how far outside it is")));
    }
    {
        NodeKind k = kind("maths.domain.find", "Find Domain", "Math");
        k.inputs = {whole("Starts", Type::Number), whole("Ends", Type::Number), in("Number", Type::Number, num(0)), in("Strict", Type::Boolean, boolean(false))};
        k.outputs = {out("Index", Type::Integer), out("Neighbour", Type::Integer)};
        k.run = [](RunArgs& a, std::string&) {
            const std::vector<double> s = numbers(a.in[0]), e = numbers(a.in[1]);
            const double x = number(a.in[2]);
            const bool strict = yes(a.in[3]);
            long long found = -1, near = -1;
            double best = INFINITY;
            for (size_t i = 0; i < std::min(s.size(), e.size()); ++i) {
                const double lo = std::min(s[i], e[i]), hi = std::max(s[i], e[i]);
                const bool inside = strict ? (x > lo && x < hi) : (x >= lo && x <= hi);
                if (inside && found < 0) found = (long long)i;
                const double d = x < lo ? lo - x : x > hi ? x - hi : 0.0;
                if (d < best) best = d, near = (long long)i;
            }
            a.out[0].push_back(Value::integer(found));
            a.out[1].push_back(Value::integer(near));
            return true;
        };
        ks.push_back(said(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "The first domain holding a number (-1: none), and the nearest one")));
    }
    {
        NodeKind k = kind("maths.bounds2d", "Bounds 2D", "Math");
        k.inputs = {whole("Points", Type::Point)};
        k.outputs = {out("U Start", Type::Number), out("U End", Type::Number), out("V Start", Type::Number), out("V End", Type::Number)};
        k.run = [](RunArgs& a, std::string&) {
            double x0 = INFINITY, x1 = -INFINITY, y0 = INFINITY, y1 = -INFINITY;
            for (const Value& v : a.in[0])
                if (const ON_3dPoint* p = v.asPoint()) x0 = std::min(x0, p->x), x1 = std::max(x1, p->x), y0 = std::min(y0, p->y), y1 = std::max(y1, p->y);
            if (x0 > x1) {
                a.warnings.push_back(tr("The list is empty: nothing to do."));
                return true;
            }
            a.out[0].push_back(Value::number(x0));
            a.out[1].push_back(Value::number(x1));
            a.out[2].push_back(Value::number(y0));
            a.out[3].push_back(Value::number(y1));
            return true;
        };
        ks.push_back(said(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "The smallest and largest X (as U) and Y (as V) of a list of points")));
    }
    // ---- matrices
    {
        NodeKind k = matrixKind("maths.matrix.construct", "Construct Matrix");
        k.inputs = {in("Rows", Type::Integer, integer(3)), in("Columns", Type::Integer, integer(3)), maybe(whole("Values", Type::Number))};
        k.outputs = {out("Matrix", Type::Number)};
        k.run = [](RunArgs& a, std::string& error) {
            const long long r = integerOf(a.in[0]), c = integerOf(a.in[1]);
            if (countProduct({r, c}, 1000000) < 0) {  // card 40G
                error = tr("Rows and Columns must be at least 1 (and at most 1000000 numbers).");
                return false;
            }
            const std::vector<double> v = numbers(a.in[2]);
            std::vector<std::vector<double>> m(size_t(r), std::vector<double>(size_t(c), 0.0));
            for (long long i = 0; i < r; ++i)
                for (long long j = 0; j < c; ++j) {
                    const size_t at = size_t(i * c + j);
                    // No values: the identity matrix. Too few: the rest are 0.
                    m[size_t(i)][size_t(j)] = v.empty() ? (i == j ? 1.0 : 0.0) : at < v.size() ? v[at] : 0.0;
                }
            if (!v.empty() && v.size() != size_t(r * c)) a.warnings.push_back(tr("%1 values for %2 places.", v.size(), r * c));
            (*a.outTrees)[0] = matrixTree(m);
            return true;
        };
        ks.push_back(said(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "A matrix (a branch per row) filled row by row from Values; no values: the identity")));
    }
    {
        NodeKind k = matrixKind("maths.matrix.deconstruct", "Deconstruct Matrix");
        k.inputs = {in("Matrix", Type::Number)};
        k.outputs = {out("Rows", Type::Integer), out("Columns", Type::Integer), out("Values", Type::Number)};
        k.run = [](RunArgs& a, std::string& error) {
            std::vector<std::vector<double>> m;
            if (!readMatrix((*a.inTrees)[0], m, error)) return false;
            (*a.outTrees)[0] = Tree::list({Value::integer((long long)m.size())});
            (*a.outTrees)[1] = Tree::list({Value::integer((long long)m[0].size())});
            Data all;
            for (const auto& row : m)
                for (double x : row) all.push_back(Value::number(x));
            (*a.outTrees)[2] = Tree::list(std::move(all));
            return true;
        };
        ks.push_back(said(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "A matrix's size and its numbers row by row")));
    }
    {
        NodeKind k = matrixKind("maths.matrix.invert", "Invert Matrix");
        k.inputs = {in("Matrix", Type::Number), in("Tolerance", Type::Number, num(1e-12))};
        k.outputs = {out("Matrix", Type::Number), out("Success", Type::Boolean)};
        k.run = [](RunArgs& a, std::string& error) {
            std::vector<std::vector<double>> m;
            if (!readMatrix((*a.inTrees)[0], m, error)) return false;
            const size_t n = m.size();
            if (m[0].size() != n) {
                error = tr("Only a square matrix can be inverted.");
                return false;
            }
            const double tol = std::abs(number(a.in[1]));
            std::vector<std::vector<double>> inv(n, std::vector<double>(n, 0.0));
            for (size_t i = 0; i < n; ++i) inv[i][i] = 1;
            bool ok = true;
            for (size_t c = 0; c < n && ok; ++c) {
                size_t p = c;
                for (size_t r = c + 1; r < n; ++r)
                    if (std::abs(m[r][c]) > std::abs(m[p][c])) p = r;
                if (std::abs(m[p][c]) <= tol) {
                    ok = false;
                    break;
                }
                std::swap(m[p], m[c]);
                std::swap(inv[p], inv[c]);
                const double d = m[c][c];
                for (size_t j = 0; j < n; ++j) m[c][j] /= d, inv[c][j] /= d;
                for (size_t r = 0; r < n; ++r) {
                    if (r == c) continue;
                    const double f = m[r][c];
                    for (size_t j = 0; j < n; ++j) m[r][j] -= f * m[c][j], inv[r][j] -= f * inv[c][j];
                }
            }
            (*a.outTrees)[1] = Tree::list({Value::boolean(ok)});
            if (!ok) a.warnings.push_back(tr("The matrix has no inverse (it is singular within the tolerance)."));
            else (*a.outTrees)[0] = matrixTree(inv);
            return true;
        };
        ks.push_back(said(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "The inverse of a square matrix, and whether there is one")));
    }
    {
        NodeKind k = matrixKind("maths.matrix.transpose", "Transpose Matrix");
        k.inputs = {in("Matrix", Type::Number)};
        k.outputs = {out("Matrix", Type::Number)};
        k.run = [](RunArgs& a, std::string& error) {
            std::vector<std::vector<double>> m;
            if (!readMatrix((*a.inTrees)[0], m, error)) return false;
            std::vector<std::vector<double>> t(m[0].size(), std::vector<double>(m.size()));
            for (size_t i = 0; i < m.size(); ++i)
                for (size_t j = 0; j < m[0].size(); ++j) t[j][i] = m[i][j];
            (*a.outTrees)[0] = matrixTree(t);
            return true;
        };
        ks.push_back(said(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "A matrix with its rows and columns swapped")));
    }
    for (const bool rows : {true, false}) {
        NodeKind k = matrixKind(rows ? "maths.matrix.swaprows" : "maths.matrix.swapcols", rows ? "Swap Rows" : "Swap Columns");
        k.inputs = {in("Matrix", Type::Number), in(rows ? "Row A" : "Column A", Type::Integer, integer(0)), in(rows ? "Row B" : "Column B", Type::Integer, integer(1))};
        k.outputs = {out("Matrix", Type::Number)};
        k.run = [rows](RunArgs& a, std::string& error) {
            std::vector<std::vector<double>> m;
            if (!readMatrix((*a.inTrees)[0], m, error)) return false;
            const long long n = (long long)(rows ? m.size() : m[0].size());
            const long long i = integerOf(a.in[1]), j = integerOf(a.in[2]);
            if (i < 0 || j < 0 || i >= n || j >= n) {
                error = tr("The index is outside the matrix (0 to %1).", n - 1);
                return false;
            }
            if (rows) std::swap(m[size_t(i)], m[size_t(j)]);
            else
                for (auto& row : m) std::swap(row[size_t(i)], row[size_t(j)]);
            (*a.outTrees)[0] = matrixTree(m);
            return true;
        };
        ks.push_back(said(std::move(k), rows ? QT_TRANSLATE_NOOP("DNURBS", "A matrix with two rows swapped (counting from 0)")
                                             : QT_TRANSLATE_NOOP("DNURBS", "A matrix with two columns swapped (counting from 0)")));
    }
    {
        NodeKind k = matrixKind("maths.matrix.multiply", "Multiply Matrices");
        k.inputs = {in("A", Type::Number), in("B", Type::Number)};
        k.outputs = {out("Matrix", Type::Number)};
        k.run = [](RunArgs& a, std::string& error) {
            std::vector<std::vector<double>> x, y;
            if (!readMatrix((*a.inTrees)[0], x, error) || !readMatrix((*a.inTrees)[1], y, error)) return false;
            if (x[0].size() != y.size()) {
                error = tr("A needs as many columns as B has rows.");
                return false;
            }
            std::vector<std::vector<double>> m(x.size(), std::vector<double>(y[0].size(), 0.0));
            for (size_t i = 0; i < x.size(); ++i)
                for (size_t j = 0; j < y[0].size(); ++j)
                    for (size_t l = 0; l < y.size(); ++l) m[i][j] += x[i][l] * y[l][j];
            (*a.outTrees)[0] = matrixTree(m);
            return true;
        };
        ks.push_back(said(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "The product of two matrices (rows of A times columns of B)")));
    }
    // ---- complex numbers
    ks.push_back(complexUnary("maths.complex.exp", "Complex Exponential", cx([](const Cx& z) { return std::exp(z); }),
                              QT_TRANSLATE_NOOP("DNURBS", "e to the power of a complex number")));
    ks.push_back(complexUnary("maths.complex.log", "Complex Logarithm", [](Cx z, Cx& r, std::string& error) {
        if (std::abs(z) == 0) {
            error = tr("0 has no logarithm.");
            return false;
        }
        r = std::log(z);
        return true;
    }, QT_TRANSLATE_NOOP("DNURBS", "The natural logarithm of a complex number")));
    ks.push_back(complexUnary("maths.complex.sqrt", "Complex Square Root", cx([](const Cx& z) { return std::sqrt(z); }),
                              QT_TRANSLATE_NOOP("DNURBS", "The square root of a complex number")));
    ks.push_back(complexUnary("maths.complex.sin", "Complex Sine", cx([](const Cx& z) { return std::sin(z); }), QT_TRANSLATE_NOOP("DNURBS", "The sine of a complex angle")));
    ks.push_back(complexUnary("maths.complex.cos", "Complex Cosine", cx([](const Cx& z) { return std::cos(z); }), QT_TRANSLATE_NOOP("DNURBS", "The cosine of a complex angle")));
    ks.push_back(complexUnary("maths.complex.tan", "Complex Tangent", cx([](const Cx& z) { return std::tan(z); }), QT_TRANSLATE_NOOP("DNURBS", "The tangent of a complex angle")));
    ks.push_back(complexUnary("maths.complex.asin", "Complex Arcsine", cx([](const Cx& z) { return std::asin(z); }), QT_TRANSLATE_NOOP("DNURBS", "The complex angle whose sine is the number")));
    ks.push_back(complexUnary("maths.complex.acos", "Complex Arccosine", cx([](const Cx& z) { return std::acos(z); }), QT_TRANSLATE_NOOP("DNURBS", "The complex angle whose cosine is the number")));
    ks.push_back(complexUnary("maths.complex.atan", "Complex Arctangent", cx([](const Cx& z) { return std::atan(z); }), QT_TRANSLATE_NOOP("DNURBS", "The complex angle whose tangent is the number")));
    ks.push_back(complexUnary("maths.complex.sec", "Complex Secant", cxInverse([](const Cx& z) { return std::cos(z); }), QT_TRANSLATE_NOOP("DNURBS", "1 over the cosine of a complex angle")));
    ks.push_back(complexUnary("maths.complex.csc", "Complex Cosecant", cxInverse([](const Cx& z) { return std::sin(z); }), QT_TRANSLATE_NOOP("DNURBS", "1 over the sine of a complex angle")));
    ks.push_back(complexUnary("maths.complex.cot", "Complex Cotangent", cxInverse([](const Cx& z) { return std::tan(z); }), QT_TRANSLATE_NOOP("DNURBS", "1 over the tangent of a complex angle")));
    ks.push_back(complexUnary("maths.complex.conjugate", "Complex Conjugate", cx([](const Cx& z) { return std::conj(z); }),
                              QT_TRANSLATE_NOOP("DNURBS", "A complex number with its imaginary part's sign turned round")));
    {
        NodeKind k = kind("maths.complex.polar", "Complex Modulus", "Math");
        k.inputs = {in("Real", Type::Number, num(1)), in("Imaginary", Type::Number, num(0))};
        k.outputs = {out("Modulus", Type::Number), out("Argument", Type::Number)};
        k.run = [](RunArgs& a, std::string&) {
            const Cx z(number(a.in[0]), number(a.in[1]));
            a.out[0].push_back(Value::number(std::abs(z)));
            a.out[1].push_back(Value::number(std::arg(z)));
            return true;
        };
        ks.push_back(said(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "A complex number's size (modulus) and angle (argument, radians)")));
    }
    {
        NodeKind k = kind("maths.complex.fromPolar", "Complex from Polar", "Math");
        k.inputs = {in("Modulus", Type::Number, num(1)), in("Argument", Type::Number, num(0))};
        k.outputs = {out("Real", Type::Number), out("Imaginary", Type::Number)};
        k.run = [](RunArgs& a, std::string&) {
            const Cx z = std::polar(number(a.in[0]), number(a.in[1]));
            a.out[0].push_back(Value::number(z.real()));
            a.out[1].push_back(Value::number(z.imag()));
            return true;
        };
        ks.push_back(said(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "A complex number from its size and angle (radians)")));
    }
    {
        NodeKind k = kind("maths.complex.op", "Complex Arithmetic", "Math");
        k.inputs = {in("A Real", Type::Number, num(1)), in("A Imaginary", Type::Number, num(0)), in("B Real", Type::Number, num(0)),
                    in("B Imaginary", Type::Number, num(1)), in("Operation", Type::Text, text("*"))};
        k.outputs = {out("Real", Type::Number), out("Imaginary", Type::Number)};
        k.run = [](RunArgs& a, std::string& error) {
            const Cx x(number(a.in[0]), number(a.in[1])), y(number(a.in[2]), number(a.in[3]));
            const std::string op = words(a.in[4]);
            Cx r;
            if (op == "+") r = x + y;
            else if (op == "-") r = x - y;
            else if (op == "*") r = x * y;
            else if (op == "/") {
                if (std::abs(y) == 0) {
                    error = tr("Division by zero.");
                    return false;
                }
                r = x / y;
            } else if (op == "^") r = std::pow(x, y);
            else {
                error = tr("Operation is one of + - * / ^.");
                return false;
            }
            if (!finite(r.real(), error) || !finite(r.imag(), error)) return false;
            a.out[0].push_back(Value::number(r.real()));
            a.out[1].push_back(Value::number(r.imag()));
            return true;
        };
        ks.push_back(said(std::move(k), QT_TRANSLATE_NOOP("DNURBS", "Two complex numbers added, taken away, multiplied, divided or raised (+ - * / ^)")));
    }
    // ---- gates (And, Or, Not and Exclusive Or are in the Logic list already)
    ks.push_back(gate("gate.and3", "And 3", 3, [](bool a, bool b, bool c) { return a && b && c; }, QT_TRANSLATE_NOOP("DNURBS", "Yes when A, B and C all are")));
    ks.push_back(gate("gate.or3", "Or 3", 3, [](bool a, bool b, bool c) { return a || b || c; }, QT_TRANSLATE_NOOP("DNURBS", "Yes when any of A, B and C is")));
    ks.push_back(gate("gate.nand", "Not And", 2, [](bool a, bool b, bool) { return !(a && b); }, QT_TRANSLATE_NOOP("DNURBS", "No only when A and B both are Yes")));
    ks.push_back(gate("gate.nor", "Not Or", 2, [](bool a, bool b, bool) { return !(a || b); }, QT_TRANSLATE_NOOP("DNURBS", "Yes only when A and B both are No")));
    ks.push_back(gate("gate.xnor", "Same", 2, [](bool a, bool b, bool) { return a == b; }, QT_TRANSLATE_NOOP("DNURBS", "Yes when A and B are both Yes or both No")));
    ks.push_back(gate("gate.majority", "Majority", 3, [](bool a, bool b, bool c) { return int(a) + int(b) + int(c) >= 2; },
                      QT_TRANSLATE_NOOP("DNURBS", "Yes when at least two of A, B and C are")));
    // ---- Evaluate
    ks.push_back(said(evaluateKind({"x", "y"}, "x + y"),
                      QT_TRANSLATE_NOOP("DNURBS", "Works out an expression; its inputs are the names the expression uses (type a*x^2 + b: inputs a, x, b; e is a name too, the constant is euler); constant pi")));
    return ks;
}

[[maybe_unused]] const bool kMathsAdded = addKindSource(makeMathsKinds);
[[maybe_unused]] const bool kEvaluateMaker = [] {
    registerKindMaker("maths.evaluate:", [](const Node& n) -> std::optional<NodeKind> {
        std::vector<std::string> vars;
        const std::string rest = n.kind.substr(std::string("maths.evaluate:").size());
        size_t s = 0;
        while (s <= rest.size() && !rest.empty()) {
            const size_t c = rest.find(',', s);
            const std::string v = rest.substr(s, c == std::string::npos ? std::string::npos : c - s);
            if (!v.empty()) vars.push_back(v);
            if (c == std::string::npos) break;
            s = c + 1;
        }
        const auto it = n.values.find("Expression");
        NodeKind k = evaluateKind(vars, it != n.values.end() && !it->second.empty() ? toText(it->second[0]) : std::string());
        k.inputs[0].defaults = {Value::text("x + y")};
        return k;
    });
    return true;
}();

}  // namespace

std::vector<std::string> expressionVariables(const std::string& e)
{
    // Card 38B: e is a variable (an input e); the constant is spelled euler (or exp(1)).
    static const std::set<std::string> reserved = {"pi", "euler", "and", "or", "not", "if"};
    std::vector<std::string> out;
    size_t i = 0;
    const size_t n = e.size();
    auto alpha = [](char c) { return std::isalpha(static_cast<unsigned char>(c)) || c == '_'; };
    auto alnum = [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; };
    while (i < n) {
        const char c = e[i];
        if (std::isdigit(static_cast<unsigned char>(c)) || (c == '.' && i + 1 < n && std::isdigit(static_cast<unsigned char>(e[i + 1])))) {
            // A number, with its exponent (1e3, 2.5E-2), so the e is not read as a name.
            while (i < n && (std::isdigit(static_cast<unsigned char>(e[i])) || e[i] == '.')) ++i;
            if (i < n && (e[i] == 'e' || e[i] == 'E')) {
                size_t j = i + 1;
                if (j < n && (e[j] == '+' || e[j] == '-')) ++j;
                if (j < n && std::isdigit(static_cast<unsigned char>(e[j]))) {
                    i = j;
                    while (i < n && std::isdigit(static_cast<unsigned char>(e[i]))) ++i;
                }
            }
            continue;
        }
        if (!alpha(c)) {
            ++i;
            continue;
        }
        const size_t s = i;
        while (i < n && alnum(e[i])) ++i;
        std::string name = e.substr(s, i - s);
        size_t j = i;
        while (j < n && std::isspace(static_cast<unsigned char>(e[j]))) ++j;
        if (j < n && e[j] == '(') continue;  // a function
        if (reserved.count(name) || name == "Expression") continue;  // (the node's own input has that name)
        if (std::find(out.begin(), out.end(), name) == out.end()) out.push_back(std::move(name));
    }
    return out;
}

std::string evaluateKey(const std::vector<std::string>& v)
{
    if (v == std::vector<std::string>{"x", "y"}) return "maths.evaluate";
    std::string k = "maths.evaluate:";
    for (size_t i = 0; i < v.size(); ++i) k += (i ? "," : "") + v[i];
    return k;
}

}  // namespace dn::nodes
