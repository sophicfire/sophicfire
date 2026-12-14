// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Math nodes (docs/commands/nodes.md, 节点 › 数学): arithmetic, rounding, trigonometry, constants, domains, statistics of
// a list, random numbers and comparisons. Angles are radians, as in Expression.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <random>

#include "core/Tr.h"
#include "core/nodes/KindsCommon.h"

namespace dn::nodes::kindlib {

namespace {

// A node of one number in, one out.
NodeKind unary(const char* key, const char* name, std::function<bool(double, double&, std::string&)> f, double def = 0)
{
    NodeKind k = kind(key, name, "Math");
    k.inputs = {in("Value", Type::Number, num(def))};
    k.outputs = {out("Result", Type::Number)};
    k.run = [f](RunArgs& a, std::string& error) {
        double r = 0;
        if (!f(number(a.in[0]), r, error) || !finite(r, error)) return false;
        a.out[0].push_back(Value::number(r));
        return true;
    };
    return k;
}
NodeKind unary(const char* key, const char* name, double (*f)(double), double def = 0)
{
    return unary(key, name, [f](double x, double& r, std::string&) {
        r = f(x);
        return true;
    }, def);
}

// A node of two numbers A and B in, one out.
NodeKind binary(const char* key, const char* name, std::function<bool(double, double, double&, std::string&)> f, double a0,
                double b0)
{
    NodeKind k = kind(key, name, "Math");
    k.inputs = {in("A", Type::Number, num(a0)), in("B", Type::Number, num(b0))};
    k.outputs = {out("Result", Type::Number)};
    k.run = [f](RunArgs& a, std::string& error) {
        double r = 0;
        if (!f(number(a.in[0]), number(a.in[1]), r, error) || !finite(r, error)) return false;
        a.out[0].push_back(Value::number(r));
        return true;
    };
    return k;
}
NodeKind binary(const char* key, const char* name, double (*f)(double, double), double a0, double b0)
{
    return binary(key, name, [f](double x, double y, double& r, std::string&) {
        r = f(x, y);
        return true;
    }, a0, b0);
}

// A constant times Factor.
NodeKind constant(const char* key, const char* name, double c)
{
    NodeKind k = kind(key, name, "Math");
    k.inputs = {in("Factor", Type::Number, num(1))};
    k.outputs = {out("Result", Type::Number)};
    k.run = [c](RunArgs& a, std::string&) {
        a.out[0].push_back(Value::number(c * number(a.in[0])));
        return true;
    };
    return k;
}

// The numbers of a whole-list input (values that are not numbers are skipped).
std::vector<double> numbers(const Data& d)
{
    std::vector<double> v;
    v.reserve(d.size());
    for (const Value& x : d)
        if (const double* n = x.asNumber()) v.push_back(*n);
    return v;
}

// A number of the list's whole, from a whole-list input of numbers.
NodeKind ofList(const char* key, const char* name, const char* output, std::function<bool(const std::vector<double>&, double&, std::string&)> f)
{
    NodeKind k = kind(key, name, "Math");
    k.inputs = {whole("Numbers", Type::Number)};
    k.outputs = {out(output, Type::Number)};
    k.run = [f](RunArgs& a, std::string& error) {
        const std::vector<double> v = numbers(a.in[0]);
        if (v.empty()) {
            a.warnings.push_back(tr("The list is empty: nothing to do."));
            return true;
        }
        double r = 0;
        if (!f(v, r, error) || !finite(r, error)) return false;
        a.out[0].push_back(Value::number(r));
        return true;
    };
    return k;
}

}  // namespace

std::vector<NodeKind> mathKinds()
{
    std::vector<NodeKind> ks;
    ks.push_back(binary("math.add", "Addition", [](double x, double y) { return x + y; }, 0, 0));
    ks.push_back(binary("math.subtract", "Subtraction", [](double x, double y) { return x - y; }, 0, 0));
    ks.push_back(binary("math.multiply", "Multiplication", [](double x, double y) { return x * y; }, 1, 1));
    ks.push_back(binary("math.divide", "Division", [](double x, double y, double& r, std::string& error) {
        if (y == 0) {
            error = tr("Division by zero.");
            return false;
        }
        r = x / y;
        return true;
    }, 1, 1));
    // The remainder takes the sign of B (-1 mod 3 is 2): what counting round a circle wants.
    ks.push_back(binary("math.modulo", "Modulus", [](double x, double y, double& r, std::string& error) {
        if (y == 0) {
            error = tr("Division by zero.");
            return false;
        }
        r = x - y * std::floor(x / y);
        return true;
    }, 0, 1));
    ks.push_back(binary("math.power", "Power", [](double x, double y) { return std::pow(x, y); }, 2, 2));
    ks.push_back(unary("math.negate", "Negative", [](double x) { return -x; }));
    ks.push_back(unary("math.absolute", "Absolute", [](double x) { return std::abs(x); }));
    ks.push_back(unary("math.sqrt", "Square Root", [](double x, double& r, std::string& error) {
        if (x < 0) {
            error = tr("A negative number has no square root.");
            return false;
        }
        r = std::sqrt(x);
        return true;
    }));
    {
        NodeKind k = kind("math.round", "Round", "Math");
        k.inputs = {in("Value", Type::Number, num(0)), in("Decimals", Type::Integer, integer(0))};
        k.outputs = {out("Nearest", Type::Number), out("Floor", Type::Number), out("Ceiling", Type::Number)};
        k.run = [](RunArgs& a, std::string& error) {
            const long long d = integerOf(a.in[1]);
            if (d < 0 || d > 12) {
                error = tr("Decimals must be between 0 and 12.");
                return false;
            }
            const double f = std::pow(10.0, double(d)), x = number(a.in[0]) * f;
            a.out[0].push_back(Value::number(std::round(x) / f));
            a.out[1].push_back(Value::number(std::floor(x) / f));
            a.out[2].push_back(Value::number(std::ceil(x) / f));
            return true;
        };
        ks.push_back(std::move(k));
    }
    ks.push_back(binary("math.min", "Minimum", [](double x, double y) { return std::min(x, y); }, 0, 0));
    ks.push_back(binary("math.max", "Maximum", [](double x, double y) { return std::max(x, y); }, 0, 0));
    {
        NodeKind k = kind("math.clamp", "Clamp", "Math");
        k.inputs = {in("Value", Type::Number, num(0)), in("Min", Type::Number, num(0)), in("Max", Type::Number, num(1))};
        k.outputs = {out("Result", Type::Number)};
        k.run = [](RunArgs& a, std::string&) {
            double lo = number(a.in[1]), hi = number(a.in[2]);
            if (lo > hi) std::swap(lo, hi);
            a.out[0].push_back(Value::number(std::clamp(number(a.in[0]), lo, hi)));
            return true;
        };
        ks.push_back(std::move(k));
    }
    ks.push_back(unary("math.sin", "Sine", [](double x) { return std::sin(x); }));
    ks.push_back(unary("math.cos", "Cosine", [](double x) { return std::cos(x); }));
    ks.push_back(unary("math.tan", "Tangent of Angle", [](double x) { return std::tan(x); }));
    ks.push_back(unary("math.asin", "Arcsine", [](double x, double& r, std::string& error) {
        if (x < -1 - 1e-12 || x > 1 + 1e-12) {
            error = tr("Arcsine and arccosine take numbers from -1 to 1.");
            return false;
        }
        r = std::asin(std::clamp(x, -1.0, 1.0));
        return true;
    }));
    ks.push_back(unary("math.acos", "Arccosine", [](double x, double& r, std::string& error) {
        if (x < -1 - 1e-12 || x > 1 + 1e-12) {
            error = tr("Arcsine and arccosine take numbers from -1 to 1.");
            return false;
        }
        r = std::acos(std::clamp(x, -1.0, 1.0));
        return true;
    }, 1));
    {
        NodeKind k = kind("math.atan2", "Arctangent", "Math");
        k.inputs = {in("Y", Type::Number, num(0)), in("X", Type::Number, num(1))};
        k.outputs = {out("Result", Type::Number)};
        k.run = [](RunArgs& a, std::string&) {
            a.out[0].push_back(Value::number(std::atan2(number(a.in[0]), number(a.in[1]))));
            return true;
        };
        ks.push_back(std::move(k));
    }
    ks.push_back(unary("math.degrees", "Degrees", [](double x) { return x * 180.0 / ON_PI; }));
    ks.push_back(unary("math.radians", "Radians", [](double x) { return x * ON_PI / 180.0; }));
    ks.push_back(unary("math.log", "Logarithm", [](double x, double& r, std::string& error) {
        if (x <= 0) {
            error = tr("Only numbers above zero have a logarithm.");
            return false;
        }
        r = std::log(x);
        return true;
    }, 1));
    ks.push_back(constant("math.pi", "Pi", ON_PI));
    ks.push_back(constant("math.e", "Euler Number", std::exp(1.0)));
    ks.push_back(constant("math.golden", "Golden Ratio", (1 + std::sqrt(5.0)) / 2));
    {
        // A domain is two numbers, Start and End (there is no interval value): this node makes and takes one apart.
        NodeKind k = kind("math.domain", "Domain", "Math");
        k.inputs = {in("A", Type::Number, num(0)), in("B", Type::Number, num(1))};
        k.outputs = {out("Start", Type::Number), out("End", Type::Number), out("Length", Type::Number), out("Middle", Type::Number)};
        k.run = [](RunArgs& a, std::string&) {
            const double s = number(a.in[0]), e = number(a.in[1]);
            a.out[0].push_back(Value::number(s));
            a.out[1].push_back(Value::number(e));
            a.out[2].push_back(Value::number(e - s));
            a.out[3].push_back(Value::number((s + e) / 2));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("math.domain.at", "Domain Value", "Math");
        k.inputs = {in("Start", Type::Number, num(0)), in("End", Type::Number, num(1)), in("Parameter", Type::Number, num(0.5))};
        k.outputs = {out("Value", Type::Number)};
        k.run = [](RunArgs& a, std::string&) {
            const double s = number(a.in[0]), e = number(a.in[1]);
            a.out[0].push_back(Value::number(s + (e - s) * number(a.in[2])));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("math.remap", "Remap", "Math");
        k.inputs = {in("Value", Type::Number, num(0.5)), in("Source Start", Type::Number, num(0)), in("Source End", Type::Number, num(1)),
                    in("Target Start", Type::Number, num(0)), in("Target End", Type::Number, num(10))};
        k.outputs = {out("Result", Type::Number)};
        k.run = [](RunArgs& a, std::string& error) {
            const double s0 = number(a.in[1]), s1 = number(a.in[2]);
            if (s0 == s1) {
                error = tr("The source domain has no length.");
                return false;
            }
            const double t = (number(a.in[0]) - s0) / (s1 - s0);
            a.out[0].push_back(Value::number(number(a.in[3]) + (number(a.in[4]) - number(a.in[3])) * t));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("math.bounds", "Bounds", "Math");
        k.inputs = {whole("Numbers", Type::Number)};
        k.outputs = {out("Start", Type::Number), out("End", Type::Number)};
        k.run = [](RunArgs& a, std::string&) {
            const std::vector<double> v = numbers(a.in[0]);
            if (v.empty()) {
                a.warnings.push_back(tr("The list is empty: nothing to do."));
                return true;
            }
            const auto [lo, hi] = std::minmax_element(v.begin(), v.end());
            a.out[0].push_back(Value::number(*lo));
            a.out[1].push_back(Value::number(*hi));
            return true;
        };
        ks.push_back(std::move(k));
    }
    ks.push_back(ofList("math.sum", "Sum", "Sum", [](const std::vector<double>& v, double& r, std::string&) {
        r = 0;
        for (double x : v) r += x;
        return true;
    }));
    ks.push_back(ofList("math.average", "Average", "Average", [](const std::vector<double>& v, double& r, std::string&) {
        r = 0;
        for (double x : v) r += x;
        r /= double(v.size());
        return true;
    }));
    ks.push_back(ofList("math.product", "Product", "Product", [](const std::vector<double>& v, double& r, std::string&) {
        r = 1;
        for (double x : v) r *= x;
        return true;
    }));
    {
        // The same Seed gives the same numbers on every machine: the generator is fixed (64-bit Mersenne Twister) and its
        // output is turned into a number in [0, 1) by hand, not by a library distribution that may differ.
        NodeKind k = kind("math.random", "Random", "Math");
        k.inputs = {in("Start", Type::Number, num(0)), in("End", Type::Number, num(1)), in("Count", Type::Integer, integer(10)),
                    in("Seed", Type::Integer, integer(1))};
        k.outputs = {out("Numbers", Type::Number)};
        k.run = [](RunArgs& a, std::string& error) {
            const long long n = integerOf(a.in[2]);
            if (n < 0 || n > 100000) {
                error = tr("Count must be between 0 and 100000.");
                return false;
            }
            std::mt19937_64 gen(std::uint64_t(integerOf(a.in[3])));
            const double s = number(a.in[0]), e = number(a.in[1]);
            for (long long i = 0; i < n; ++i) {
                const double u = double(gen() >> 11) * (1.0 / 9007199254740992.0);
                a.out[0].push_back(Value::number(s + (e - s) * u));
            }
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("math.compare", "Compare", "Math");
        k.inputs = {in("A", Type::Number, num(0)), in("B", Type::Number, num(0))};
        k.outputs = {out("Equal", Type::Boolean), out("Smaller", Type::Boolean), out("Larger", Type::Boolean)};
        k.run = [](RunArgs& a, std::string&) {
            const double x = number(a.in[0]), y = number(a.in[1]);
            const bool eq = std::abs(x - y) <= 1e-12 * std::max({1.0, std::abs(x), std::abs(y)});
            a.out[0].push_back(Value::boolean(eq));
            a.out[1].push_back(Value::boolean(!eq && x < y));
            a.out[2].push_back(Value::boolean(!eq && x > y));
            return true;
        };
        ks.push_back(std::move(k));
    }
    return ks;
}

}  // namespace dn::nodes::kindlib
