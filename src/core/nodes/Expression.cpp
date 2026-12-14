// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "core/nodes/Expression.h"

#include <cctype>
#include <cmath>
#include <cstdlib>
#include <algorithm>
#include <vector>

namespace dn::nodes {

namespace {

// Card 62C: a name may hold UTF-8 letters (a document parameter 层高): any byte from 0x80 is part of a name. ASCII is read
// as before.
bool nameStart(char c)
{
    const unsigned char u = static_cast<unsigned char>(c);
    return std::isalpha(u) || c == '_' || u >= 0x80;
}
bool nameChar(char c)
{
    const unsigned char u = static_cast<unsigned char>(c);
    return std::isalnum(u) || c == '_' || u >= 0x80;
}

struct Parser {
    const std::string& t;
    const std::map<std::string, double>& vars;
    size_t i = 0;
    std::string why;

    bool fail(const std::string& what)
    {
        if (why.empty()) why = what + " (at " + std::to_string(i + 1) + ")";
        return false;
    }
    void space()
    {
        while (i < t.size() && std::isspace(static_cast<unsigned char>(t[i]))) ++i;
    }
    bool eat(const char* s)
    {
        space();
        const size_t n = std::char_traits<char>::length(s);
        if (t.compare(i, n, s) != 0) return false;
        // A word must not run on into a name ("orange" is not "or").
        if (std::isalpha(static_cast<unsigned char>(s[0])) && i + n < t.size() && nameChar(t[i + n])) return false;
        i += n;
        return true;
    }
    bool peek(char c)
    {
        space();
        return i < t.size() && t[i] == c;
    }

    bool orExpr(double& v)
    {
        if (!andExpr(v)) return false;
        while (eat("or")) {
            double r = 0;
            if (!andExpr(r)) return false;
            v = (v != 0 || r != 0) ? 1 : 0;
        }
        return true;
    }
    bool andExpr(double& v)
    {
        if (!notExpr(v)) return false;
        while (eat("and")) {
            double r = 0;
            if (!notExpr(r)) return false;
            v = (v != 0 && r != 0) ? 1 : 0;
        }
        return true;
    }
    bool notExpr(double& v)
    {
        if (eat("not")) {
            if (!notExpr(v)) return false;
            v = v == 0 ? 1 : 0;
            return true;
        }
        return compare(v);
    }
    bool compare(double& v)
    {
        if (!add(v)) return false;
        static const char* ops[] = {"<=", ">=", "==", "!=", "<", ">"};
        for (const char* op : ops)
            if (eat(op)) {
                double r = 0;
                if (!add(r)) return false;
                const std::string o = op;
                v = o == "<=" ? v <= r : o == ">=" ? v >= r : o == "==" ? std::abs(v - r) <= 1e-12 : o == "!=" ? std::abs(v - r) > 1e-12
                    : o == "<" ? v < r : v > r;
                return true;
            }
        return true;
    }
    bool add(double& v)
    {
        if (!mul(v)) return false;
        while (true) {
            if (eat("+")) {
                double r = 0;
                if (!mul(r)) return false;
                v += r;
            } else if (eat("-")) {
                double r = 0;
                if (!mul(r)) return false;
                v -= r;
            } else return true;
        }
    }
    bool mul(double& v)
    {
        if (!unary(v)) return false;
        while (true) {
            if (eat("*")) {
                double r = 0;
                if (!unary(r)) return false;
                v *= r;
            } else if (eat("/")) {
                double r = 0;
                if (!unary(r)) return false;
                v /= r;
            } else if (eat("%")) {
                double r = 0;
                if (!unary(r)) return false;
                v = std::fmod(v, r);
            } else return true;
        }
    }
    bool unary(double& v)
    {
        if (eat("-")) {
            if (!unary(v)) return false;
            v = -v;
            return true;
        }
        if (eat("+")) return unary(v);
        return power(v);
    }
    bool power(double& v)
    {
        if (!primary(v)) return false;
        if (eat("^")) {
            double r = 0;
            if (!unary(r)) return false;  // right to left: 2^3^2 = 2^9
            v = std::pow(v, r);
        }
        return true;
    }
    bool call(const std::string& name, std::vector<double>& args, double& v)
    {
        auto need = [&](size_t n) {
            if (args.size() == n) return true;
            return fail(name + " takes " + std::to_string(n) + (n == 1 ? " value" : " values"));
        };
        using F1 = double (*)(double);
        static const std::map<std::string, F1> one = {
            {"sin", [](double x) { return std::sin(x); }},   {"cos", [](double x) { return std::cos(x); }},
            {"tan", [](double x) { return std::tan(x); }},   {"asin", [](double x) { return std::asin(x); }},
            {"acos", [](double x) { return std::acos(x); }}, {"atan", [](double x) { return std::atan(x); }},
            {"sqrt", [](double x) { return std::sqrt(x); }}, {"abs", [](double x) { return std::abs(x); }},
            {"floor", [](double x) { return std::floor(x); }}, {"ceil", [](double x) { return std::ceil(x); }},
            {"round", [](double x) { return std::round(x); }}, {"log", [](double x) { return std::log(x); }},
            {"log10", [](double x) { return std::log10(x); }}, {"exp", [](double x) { return std::exp(x); }},
            {"rad", [](double x) { return x * ON_PI_VALUE / 180.0; }}, {"deg", [](double x) { return x * 180.0 / ON_PI_VALUE; }},
        };
        if (const auto it = one.find(name); it != one.end()) {
            if (!need(1)) return false;
            v = it->second(args[0]);
            return true;
        }
        if (name == "atan2" || name == "pow") {
            if (!need(2)) return false;
            v = name == "pow" ? std::pow(args[0], args[1]) : std::atan2(args[0], args[1]);
            return true;
        }
        if (name == "min" || name == "max") {
            if (args.empty()) return fail(name + " needs at least one value");
            v = args[0];
            for (double a : args) v = name == "min" ? std::min(v, a) : std::max(v, a);
            return true;
        }
        if (name == "if") {
            if (!need(3)) return false;
            v = args[0] != 0 ? args[1] : args[2];
            return true;
        }
        return fail("unknown function " + name);
    }
    static constexpr double ON_PI_VALUE = 3.141592653589793238462643;
    bool primary(double& v)
    {
        space();
        if (i >= t.size()) return fail("an expression ends too early");
        const char c = t[i];
        if (c == '(') {
            ++i;
            if (!orExpr(v)) return false;
            if (!eat(")")) return fail("a ')' is missing");
            return true;
        }
        if (std::isdigit(static_cast<unsigned char>(c)) || c == '.') {
            const char* start = t.c_str() + i;
            char* end = nullptr;
            v = std::strtod(start, &end);
            if (end == start) return fail("a number cannot be read");
            i += size_t(end - start);
            return true;
        }
        if (nameStart(c)) {
            std::string name;
            while (i < t.size() && nameChar(t[i])) name += t[i++];
            if (peek('(')) {
                ++i;
                std::vector<double> args;
                if (!peek(')'))
                    while (true) {
                        double a = 0;
                        if (!orExpr(a)) return false;
                        args.push_back(a);
                        if (eat(",")) continue;
                        break;
                    }
                if (!eat(")")) return fail("a ')' is missing");
                return call(name, args, v);
            }
            if (const auto it = vars.find(name); it != vars.end()) return v = it->second, true;
            if (name == "pi") return v = ON_PI_VALUE, true;
            // Card 38B: e is the constant only when no variable of that name is given (an Evaluate node lets e be a
            // variable, as the user's definitions use it); euler is the constant always.
            if (name == "e" || name == "euler") return v = 2.718281828459045235360287, true;
            return fail("unknown name " + name);
        }
        return fail(std::string("unexpected '") + c + "'");
    }
};

}  // namespace

std::optional<double> evaluateExpression(const std::string& text, const std::map<std::string, double>& variables, std::string* why)
{
    Parser p{text, variables, 0, {}};
    double v = 0;
    bool ok = p.orExpr(v);
    if (ok) {
        p.space();
        if (p.i != text.size()) ok = p.fail("unexpected text");
    }
    if (!ok) {
        if (why) *why = p.why;
        return std::nullopt;
    }
    return v;
}

std::vector<std::string> expressionNames(const std::string& text)
{
    // The same words the parser reads: a name followed by '(' is a function; and / or / not are operators; pi, e and
    // euler are constants (e only when no variable of that name is given, so it is listed).
    std::vector<std::string> out;
    size_t i = 0;
    while (i < text.size()) {
        const char c = text[i];
        if (std::isdigit(static_cast<unsigned char>(c)) || (c == '.' && i + 1 < text.size() && std::isdigit(static_cast<unsigned char>(text[i + 1])))) {
            // A number (with an exponent such as 1e-3, whose e is not a name).
            const char* start = text.c_str() + i;
            char* end = nullptr;
            std::strtod(start, &end);
            i += end > start ? size_t(end - start) : 1;
            continue;
        }
        if (!nameStart(c)) {
            ++i;
            continue;
        }
        std::string name;
        while (i < text.size() && nameChar(text[i])) name += text[i++];
        size_t j = i;
        while (j < text.size() && std::isspace(static_cast<unsigned char>(text[j]))) ++j;
        if (j < text.size() && text[j] == '(') continue;  // a function
        if (name == "and" || name == "or" || name == "not" || name == "pi" || name == "euler") continue;
        if (std::find(out.begin(), out.end(), name) == out.end()) out.push_back(name);
    }
    return out;
}

}  // namespace dn::nodes
