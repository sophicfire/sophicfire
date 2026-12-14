// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 47A: the construction step graph (core/Tracery.h, docs/commands/tracery.md).
#include "core/Tracery.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <set>
#include <sstream>

#include "core/nodes/Json.h"

namespace dn::tracery {

namespace {

constexpr double kPi = 3.14159265358979323846;

Vec2 operator+(Vec2 a, Vec2 b) { return {a.x + b.x, a.y + b.y}; }
Vec2 operator-(Vec2 a, Vec2 b) { return {a.x - b.x, a.y - b.y}; }
Vec2 operator*(Vec2 a, double s) { return {a.x * s, a.y * s}; }
double dot(Vec2 a, Vec2 b) { return a.x * b.x + a.y * b.y; }
double cross(Vec2 a, Vec2 b) { return a.x * b.y - a.y * b.x; }
double len(Vec2 a) { return std::hypot(a.x, a.y); }
double dist(Vec2 a, Vec2 b) { return len(a - b); }
Vec2 unit(Vec2 a)
{
    const double l = len(a);
    return l > 0 ? a * (1 / l) : Vec2{1, 0};
}
Vec2 leftNormal(Vec2 d) { return {-d.y, d.x}; }
Vec2 rotateAbout(Vec2 p, Vec2 c, double a)
{
    const double cs = std::cos(a), sn = std::sin(a);
    const Vec2 v = p - c;
    return {c.x + v.x * cs - v.y * sn, c.y + v.x * sn + v.y * cs};
}
Vec2 rotateDir(Vec2 d, double a) { return rotateAbout(d, {0, 0}, a); }
Vec2 mirrorPoint(Vec2 p, Vec2 o, Vec2 dir)
{
    const Vec2 v = p - o;
    const Vec2 along = dir * dot(v, dir);
    return o + along * 2 - v;
}
Vec2 mirrorDir(Vec2 d, Vec2 dir) { return dir * (2 * dot(d, dir)) - d; }

std::string fmt(double v)
{
    if (std::fabs(v) < 5e-13) v = 0;
    char buf[48];
    std::snprintf(buf, sizeof buf, "%.10g", v);
    return buf;
}

bool reservedWord(const std::string& s)
{
    static const std::set<std::string> words = {"small", "large", "left", "right", "up", "down", "pi", "from", "to",
                                                "array", "mirror", "offsets", "ccw", "cw", "short", "long", "nocentre"};
    return words.count(s) > 0;
}

bool validName(const std::string& s)
{
    if (s.empty() || s.size() > 40) return false;
    if (!(std::isalpha(static_cast<unsigned char>(s[0])) || s[0] == '_')) return false;
    for (char ch : s)
        if (!(std::isalnum(static_cast<unsigned char>(ch)) || ch == '_' || ch == '\'')) return false;
    return !reservedWord(s);
}

// "F.2" -> ("F", 2); "F" -> ("F", -1).
std::pair<std::string, int> splitEntry(const std::string& s)
{
    const size_t dotAt = s.rfind('.');
    if (dotAt == std::string::npos || dotAt == 0 || dotAt + 1 >= s.size()) return {s, -1};
    for (size_t i = dotAt + 1; i < s.size(); ++i)
        if (!std::isdigit(static_cast<unsigned char>(s[i]))) return {s, -1};
    return {s.substr(0, dotAt), std::atoi(s.c_str() + dotAt + 1)};
}

const std::set<std::string>& sorterWords()
{
    static const std::set<std::string> w = {"small", "large", "left", "right", "up", "down"};
    return w;
}
const std::set<std::string>& ruleKeys()
{
    static const std::set<std::string> k = {"near", "far", "left", "right", "in", "out", "around", "inside", "outside"};
    return k;
}
bool isRule(const std::string& tok)
{
    if (sorterWords().count(tok)) return true;
    const size_t c = tok.find(':');
    return c != std::string::npos && ruleKeys().count(tok.substr(0, c)) > 0 && c + 1 < tok.size();
}

}  // namespace

// ---------------------------------------------------------------- values

Value Value::num(double v)
{
    Value r;
    r.kind = Kind::Number;
    r.number = v;
    return r;
}
Value Value::point(Vec2 p)
{
    Value r;
    r.kind = Kind::Point;
    r.p = p;
    return r;
}
Value Value::line(Vec2 through, Vec2 d)
{
    Value r;
    r.kind = Kind::Line;
    r.p = through;
    r.dir = unit(d);
    return r;
}
Value Value::circle(Vec2 c, double rad)
{
    Value r;
    r.kind = Kind::Circle;
    r.p = c;
    r.r = rad;
    return r;
}

const char* kindName(Value::Kind k)
{
    switch (k) {
    case Value::Kind::Number: return "number";
    case Value::Kind::Point: return "point";
    case Value::Kind::Line: return "line";
    case Value::Kind::Circle: return "circle";
    default: return "nothing";
    }
}

const char* statusName(Status s)
{
    switch (s) {
    case Status::Ok: return "ok";
    case Status::Failed: return "failed";
    case Status::Blocked: return "blocked";
    default: return "error";
    }
}

const Item* Graph::item(const std::string& n) const
{
    for (const Item& it : items)
        if (it.name == n) return &it;
    return nullptr;
}
Item* Graph::item(const std::string& n)
{
    for (Item& it : items)
        if (it.name == n) return &it;
    return nullptr;
}
const Product* Graph::product(const std::string& n) const
{
    for (const Product& p : products)
        if (p.name == n) return &p;
    return nullptr;
}
int Graph::indexOf(const std::string& n) const
{
    for (size_t i = 0; i < items.size(); ++i)
        if (items[i].name == n) return int(i);
    return -1;
}
const ItemResult* Evaluation::item(const std::string& n) const
{
    for (const auto& [name, r] : items)
        if (name == n) return &r;
    return nullptr;
}
const ProductResult* Evaluation::product(const std::string& n) const
{
    for (const ProductResult& p : products)
        if (p.name == n) return &p;
    return nullptr;
}

// ---------------------------------------------------------------- the steps there are

const std::vector<OpInfo>& ops()
{
    static const std::vector<OpInfo> list = {
        {"number", "number VALUE", "number", "Root: a free quantity (a width, a count, a ratio)."},
        {"point", "point X Y", "point", "Root: a free point."},
        {"expr", "expr EXPRESSION", "number", "A number worked out from others: R*sin(pi/n)/(1+sin(pi/n)), dist(A,B)/3."},
        {"xy", "xy X Y", "point", "A point at coordinates given by two expressions (b/2 0)."},
        {"polar", "polar P DISTANCE ANGLE | polar C ANGLE", "point",
         "The point at a distance and angle (degrees, from the x axis) from P; or on circle C at that angle."},
        {"center", "center C", "point", "The centre of circle C."},
        {"divide", "divide P Q T", "point", "The point a fraction T of the way from P to Q (1/3: the first of three parts)."},
        {"mid", "mid P Q", "point", "The middle of segment PQ."},
        {"line", "line P Q | line P ANGLE", "line", "The line through P and Q (directed P to Q), or through P at an angle."},
        {"perp", "perp L P", "line", "The line through P perpendicular to line L (L's direction turned left)."},
        {"parallel", "parallel L P", "line", "The line through P parallel to line L."},
        {"bisector", "bisector A V B | bisector L1 L2", "line",
         "The bisector of the angle A-V-B (through V); or of two lines' directions (through where they meet)."},
        {"mediator", "mediator P Q", "line", "The perpendicular bisector of PQ (directed with PQ turned left)."},
        {"circle", "circle C RADIUS | circle C P", "circle", "The circle about point C with a radius, or through point P."},
        {"circle3", "circle3 A B C", "circle", "The circle through three points."},
        {"offset", "offset X D", "circle or line", "A concentric circle D larger (smaller when negative); a line moved D to its left."},
        {"meet", "meet A B [rules]", "point",
         "Where two circles or lines meet. Two circles or a circle and a line meet twice: rules choose (near:X, far:X, "
         "left:L, right:L, inside:C, outside:C, left, right, up, down)."},
        {"touch", "touch A B", "point", "Where two tangent circles (or a circle and a tangent line) touch; fails when they do not touch."},
        {"tangent", "tangent A B C [rules] | tangent A B RADIUS [rules]", "circle",
         "A circle tangent to three circles, lines or points (Apollonius), or to two with a given radius. Up to eight "
         "solutions: rules choose (out:F externally tangent, in:F inside F, around:F enclosing F, left:L, right:L, "
         "near:X, far:X, small, large)."},
        {"mirror", "mirror X L", "as X", "X mirrored across line L."},
        {"rotate", "rotate X P ANGLE", "as X", "X rotated about point P by an angle (degrees, anticlockwise)."},
        {"scale", "scale X P FACTOR", "as X", "X scaled about point P."},
        {"array", "array X P COUNT [ANGLE]", "as X, COUNT entries",
         "X rotated about P COUNT times (by 360/COUNT, or by ANGLE degrees); entry k is NAME.k, NAME alone entry 0."},
        // card 47B: the steps behind the arcs' drag handles (core/TraceryDrag.h)
        {"apex", "apex P Q RISE", "point",
         "The middle of the arc from P to Q that rises RISE from the chord (positive: to the left of P->Q). With circle3 P apex Q: "
         "an arc by its two ends and its rise, r = (c^2/4 + h^2) / 2h."},
        {"apexr", "apexr P Q RADIUS [small|large]", "point",
         "The middle of the arc from P to Q of radius |RADIUS| (positive: bulging to the left of P->Q); small: the lesser arc, large: "
         "the greater. Fails when the radius is less than half the chord."},
        {"arcto", "arcto P L Q", "circle", "The circle through P, tangent there to line L's direction, and through Q (a tangent arc)."},
        {"arcend", "arcend P L Q", "line",
         "The direction in which the arc leaving P along L arrives at Q, through Q: the next arc of a tangent chain starts along it (G1)."},
        {"touching", "touching O X [rules]", "circle",
         "The circle about O tangent to X (a circle, line or point). Two for a circle: rules choose (out:X outside it, in:X inside, "
         "around:X enclosing it)."},
    };
    return list;
}

const OpInfo* opInfo(const std::string& op)
{
    for (const OpInfo& o : ops())
        if (op == o.op) return &o;
    return nullptr;
}

namespace {

// Allowed argument counts.
std::pair<int, int> argCount(const std::string& op)
{
    static const std::map<std::string, std::pair<int, int>> n = {
        {"number", {1, 1}}, {"point", {2, 2}},   {"expr", {1, 1}},    {"xy", {2, 2}},      {"polar", {2, 3}},
        {"center", {1, 1}}, {"divide", {3, 3}},  {"mid", {2, 2}},     {"line", {2, 2}},    {"perp", {2, 2}},
        {"parallel", {2, 2}}, {"bisector", {2, 3}}, {"mediator", {2, 2}}, {"circle", {2, 2}}, {"circle3", {3, 3}},
        {"offset", {2, 2}}, {"meet", {2, 2}},    {"touch", {2, 2}},   {"tangent", {3, 3}}, {"mirror", {2, 2}},
        {"rotate", {3, 3}}, {"scale", {3, 3}},   {"array", {3, 4}},
        {"apex", {3, 3}},   {"apexr", {3, 3}},   {"arcto", {3, 3}},   {"arcend", {3, 3}}, {"touching", {2, 2}},  // card 47B
    };
    auto it = n.find(op);
    return it == n.end() ? std::pair<int, int>{-1, -1} : it->second;
}

}  // namespace

// ---------------------------------------------------------------- expressions

namespace {

const std::set<std::string>& exprFunctions()
{
    static const std::set<std::string> f = {"sin", "cos", "tan", "asin", "acos", "atan", "atan2", "sqrt", "abs", "min", "max",
                                            "pow", "floor", "round", "deg", "rad", "dist", "radius", "x", "y"};
    return f;
}

struct ExprParser {
    const std::string& s;
    const std::function<std::optional<Value>(const std::string&)>& lookup;
    size_t i = 0;
    std::string why;

    void ws()
    {
        while (i < s.size() && std::isspace(static_cast<unsigned char>(s[i]))) ++i;
    }
    bool eat(char c)
    {
        ws();
        if (i < s.size() && s[i] == c) {
            ++i;
            return true;
        }
        return false;
    }
    bool fail(const std::string& w)
    {
        if (why.empty()) why = w;
        return false;
    }
    std::string ident()
    {
        ws();
        size_t b = i;
        while (i < s.size() && (std::isalnum(static_cast<unsigned char>(s[i])) || s[i] == '_' || s[i] == '\'' ||
                                (s[i] == '.' && i + 1 < s.size() && std::isdigit(static_cast<unsigned char>(s[i + 1])) && i > b)))
            ++i;
        return s.substr(b, i - b);
    }
    std::optional<Value> named(const std::string& n)
    {
        auto v = lookup(n);
        if (!v) fail("unknown name " + n);
        return v;
    }
    bool expr(double& v)
    {
        if (!term(v)) return false;
        for (;;) {
            if (eat('+')) {
                double r;
                if (!term(r)) return false;
                v += r;
            } else if (eat('-')) {
                double r;
                if (!term(r)) return false;
                v -= r;
            } else
                return true;
        }
    }
    bool term(double& v)
    {
        if (!power(v)) return false;
        for (;;) {
            if (eat('*')) {
                double r;
                if (!power(r)) return false;
                v *= r;
            } else if (eat('/')) {
                double r;
                if (!power(r)) return false;
                if (r == 0) return fail("division by zero");
                v /= r;
            } else
                return true;
        }
    }
    bool power(double& v)
    {
        if (!unary(v)) return false;
        if (eat('^')) {
            double r;
            if (!power(r)) return false;
            v = std::pow(v, r);
        }
        return true;
    }
    bool unary(double& v)
    {
        if (eat('-')) {
            if (!unary(v)) return false;
            v = -v;
            return true;
        }
        if (eat('+')) return unary(v);
        return primary(v);
    }
    bool primary(double& v)
    {
        ws();
        if (i >= s.size()) return fail("an expression ends too soon");
        if (eat('(')) {
            if (!expr(v)) return false;
            return eat(')') ? true : fail("a ')' is missing");
        }
        if (std::isdigit(static_cast<unsigned char>(s[i])) || s[i] == '.') {
            const char* start = s.c_str() + i;
            char* end = nullptr;
            v = std::strtod(start, &end);
            if (end == start) return fail("not a number at " + s.substr(i));
            i += size_t(end - start);
            return true;
        }
        const std::string n = ident();
        if (n.empty()) return fail("unexpected '" + s.substr(i, 1) + "'");
        ws();
        if (i < s.size() && s[i] == '(' && exprFunctions().count(n)) {
            ++i;
            if (n == "dist" || n == "radius" || n == "x" || n == "y") {
                std::vector<Value> a;
                do {
                    const std::string arg = ident();
                    if (arg.empty()) return fail(n + "() takes names of points or circles");
                    auto val = named(arg);
                    if (!val) return false;
                    a.push_back(*val);
                } while (eat(','));
                if (!eat(')')) return fail("a ')' is missing after " + n + "(");
                if (n == "dist") {
                    if (a.size() != 2) return fail("dist(P, Q) takes two points");
                    v = dist(a[0].p, a[1].p);
                } else if (n == "radius") {
                    if (a.size() != 1 || a[0].kind != Value::Kind::Circle) return fail("radius(C) takes a circle");
                    v = a[0].r;
                } else {
                    if (a.size() != 1 || a[0].kind == Value::Kind::Number || a[0].kind == Value::Kind::None)
                        return fail(n + "(P) takes a point");
                    v = n == "x" ? a[0].p.x : a[0].p.y;
                }
                return true;
            }
            std::vector<double> a;
            do {
                double t;
                if (!expr(t)) return false;
                a.push_back(t);
            } while (eat(','));
            if (!eat(')')) return fail("a ')' is missing after " + n + "(");
            const size_t want = (n == "atan2" || n == "min" || n == "max" || n == "pow") ? 2 : 1;
            if (a.size() != want && !((n == "min" || n == "max") && a.size() >= 2)) return fail(n + "() takes " + std::to_string(want) + " value(s)");
            if (n == "sin") v = std::sin(a[0]);
            else if (n == "cos") v = std::cos(a[0]);
            else if (n == "tan") v = std::tan(a[0]);
            else if (n == "asin") v = std::asin(std::clamp(a[0], -1.0, 1.0));
            else if (n == "acos") v = std::acos(std::clamp(a[0], -1.0, 1.0));
            else if (n == "atan") v = std::atan(a[0]);
            else if (n == "atan2") v = std::atan2(a[0], a[1]);
            else if (n == "sqrt") {
                if (a[0] < 0) return fail("sqrt of a negative number");
                v = std::sqrt(a[0]);
            } else if (n == "abs") v = std::fabs(a[0]);
            else if (n == "min") v = *std::min_element(a.begin(), a.end());
            else if (n == "max") v = *std::max_element(a.begin(), a.end());
            else if (n == "pow") v = std::pow(a[0], a[1]);
            else if (n == "floor") v = std::floor(a[0]);
            else if (n == "round") v = std::round(a[0]);
            else if (n == "deg") v = a[0] * 180 / kPi;
            else if (n == "rad") v = a[0] * kPi / 180;
            return std::isfinite(v) ? true : fail(n + "() gives no finite value");
        }
        if (n == "pi") {
            v = kPi;
            return true;
        }
        auto val = named(n);
        if (!val) return false;
        if (val->kind != Value::Kind::Number) return fail(n + " is a " + kindName(val->kind) + ", not a number");
        v = val->number;
        return true;
    }
};

}  // namespace

std::optional<double> evalExpr(const std::string& text, const std::function<std::optional<Value>(const std::string&)>& lookup,
                               std::string* why)
{
    ExprParser p{text, lookup};
    double v = 0;
    bool ok = p.expr(v);
    if (ok) {
        p.ws();
        if (p.i != text.size()) ok = p.fail("unexpected '" + text.substr(p.i) + "'");
    }
    if (ok && !std::isfinite(v)) ok = p.fail("the value is not finite");
    if (!ok) {
        if (why) *why = "'" + text + "': " + p.why;
        return std::nullopt;
    }
    return v;
}

std::vector<std::string> exprNames(const std::string& text)
{
    std::vector<std::string> out;
    size_t i = 0;
    while (i < text.size()) {
        const char ch = text[i];
        if (std::isdigit(static_cast<unsigned char>(ch)) || ch == '.') {
            while (i < text.size() && (std::isalnum(static_cast<unsigned char>(text[i])) || text[i] == '.')) ++i;  // 1e-3
            if (i < text.size() && (text[i - 1] == 'e' || text[i - 1] == 'E') && (text[i] == '-' || text[i] == '+')) ++i;
            continue;
        }
        if (std::isalpha(static_cast<unsigned char>(ch)) || ch == '_') {
            size_t b = i;
            while (i < text.size() && (std::isalnum(static_cast<unsigned char>(text[i])) || text[i] == '_' || text[i] == '\'' ||
                                       (text[i] == '.' && i + 1 < text.size() && std::isdigit(static_cast<unsigned char>(text[i + 1])))))
                ++i;
            std::string n = text.substr(b, i - b);
            size_t j = i;
            while (j < text.size() && std::isspace(static_cast<unsigned char>(text[j]))) ++j;
            const bool call = j < text.size() && text[j] == '(' && exprFunctions().count(n);
            if (!call && n != "pi" && std::find(out.begin(), out.end(), n) == out.end()) out.push_back(n);
            continue;
        }
        ++i;
    }
    return out;
}

// ---------------------------------------------------------------- dependencies and validation

namespace {

bool isRefTo(const Graph& g, int before, const std::string& arg)
{
    const auto [base, k] = splitEntry(arg);
    const int at = g.indexOf(base);
    (void)k;
    return at >= 0 && at < before;
}

// The items a step needs (base names), with the names it mentions that are no item before it in `unknown`.
std::vector<std::string> depsOf(const Graph& g, int index, const std::vector<std::string>& args, const std::vector<std::string>& rules,
                                std::vector<std::string>* unknown)
{
    std::vector<std::string> deps;
    auto add = [&](const std::string& n) {
        const std::string base = splitEntry(n).first;
        const int at = g.indexOf(base);
        if (at < 0 || at >= index) {
            if (unknown && std::find(unknown->begin(), unknown->end(), n) == unknown->end()) unknown->push_back(n);
            return;
        }
        if (std::find(deps.begin(), deps.end(), base) == deps.end()) deps.push_back(base);
    };
    for (const std::string& a : args) {
        if (isRefTo(g, index, a) || (validName(splitEntry(a).first) && exprNames(a).size() == 1 && exprNames(a)[0] == a))
            add(a);
        else
            for (const std::string& n : exprNames(a)) add(n);
    }
    for (const std::string& r : rules) {
        const size_t c = r.find(':');
        if (c != std::string::npos) add(r.substr(c + 1));
    }
    return deps;
}

std::vector<std::string> productArgs(const Product& p)
{
    std::vector<std::string> a;
    for (const std::string* s : {&p.on, &p.from, &p.to, &p.arrayCentre, &p.arrayCount, &p.mirror})
        if (!s->empty()) a.push_back(*s);
    if (const size_t c = p.way.find(':'); c != std::string::npos && c + 1 < p.way.size()) a.push_back(p.way.substr(c + 1));  // via:X, along:L
    for (const std::string& o : p.offsets) a.push_back(o);
    return a;
}

}  // namespace

std::vector<std::string> validate(const Graph& g)
{
    std::vector<std::string> problems;
    std::set<std::string> names;
    for (size_t i = 0; i < g.items.size(); ++i) {
        const Item& it = g.items[i];
        if (!validName(it.name)) problems.push_back("'" + it.name + "' is not a usable name (letters, digits, _ and '; not a rule word)");
        if (!names.insert(it.name).second) problems.push_back("two items are named " + it.name);
        const auto [lo, hi] = argCount(it.op);
        if (lo < 0) {
            problems.push_back(it.name + ": no step '" + it.op + "'");
            continue;
        }
        if (int(it.args.size()) < lo || int(it.args.size()) > hi)
            problems.push_back(it.name + ": '" + it.op + "' takes " + (lo == hi ? std::to_string(lo) : std::to_string(lo) + " to " + std::to_string(hi)) +
                               " arguments (" + opInfo(it.op)->form + ")");
        if (it.root()) {
            if (!it.rules.empty()) problems.push_back(it.name + ": a root has no rules");
            continue;
        }
        for (const std::string& r : it.rules)
            if (!isRule(r)) problems.push_back(it.name + ": '" + r + "' is not a rule");
        std::vector<std::string> unknown;
        depsOf(g, int(i), it.args, it.rules, &unknown);
        for (const std::string& u : unknown) {
            const int at = g.indexOf(splitEntry(u).first);
            problems.push_back(it.name + ": " + (at == int(i) ? "refers to itself" : at > int(i) ? u + " comes later (steps use only items before them)" : "no item " + u));
        }
    }
    std::set<std::string> pnames;
    for (const Product& p : g.products) {
        if (!validName(p.name)) problems.push_back("product '" + p.name + "' is not a usable name");
        if (!pnames.insert(p.name).second) problems.push_back("two products are named " + p.name);
        if (p.kind != "arc" && p.kind != "circle" && p.kind != "segment" && p.kind != "loop")
            problems.push_back(p.name + ": no product kind '" + p.kind + "' (arc, circle, segment, loop)");
        if (p.kind == "loop") {  // card 48A: earlier products joined into one closed curve
            if (p.parts.empty()) problems.push_back(p.name + ": a loop of which products?");
            for (const std::string& part : p.parts) {
                const Product* q = nullptr;
                for (const Product& x : g.products) {
                    if (&x == &p) break;
                    if (x.name == part) q = &x;
                }
                if (!q) problems.push_back(p.name + ": no product " + part + " before it");
                else if (q->kind == "loop") problems.push_back(p.name + ": " + part + " is a loop itself");
                else if (std::count(p.parts.begin(), p.parts.end(), part) > 1) problems.push_back(p.name + ": " + part + " is in it twice");
            }
            continue;
        }
        if ((p.kind == "arc" || p.kind == "circle") && p.on.empty()) problems.push_back(p.name + ": which circle?");
        if ((p.kind == "arc" || p.kind == "segment") && (p.from.empty() || p.to.empty())) problems.push_back(p.name + ": from which point to which?");
        if (p.kind == "arc" && p.way != "ccw" && p.way != "cw" && p.way != "short" && p.way != "long" && p.way.rfind("via:", 0) != 0 &&
            p.way.rfind("along:", 0) != 0)
            problems.push_back(p.name + ": an arc goes ccw, cw, short, long, via:POINT or along:LINE");
        if (p.arrayCentre.empty() != p.arrayCount.empty()) problems.push_back(p.name + ": an array needs a centre and a count");
        std::vector<std::string> unknown;
        depsOf(g, int(g.items.size()), productArgs(p), {}, &unknown);
        for (const std::string& u : unknown) problems.push_back(p.name + ": no item " + u);
    }
    return problems;
}

// ---------------------------------------------------------------- working it out

namespace {

struct Candidate {
    Vec2 p;
    double r = 0;  // 0 for a point
};

double graphScale(const Graph& g)
{
    double s = 1;
    for (const Item& it : g.items) {
        if (!it.root()) continue;
        for (const std::string& a : it.args) {
            char* end = nullptr;
            const double v = std::strtod(a.c_str(), &end);
            if (end && *end == 0 && std::isfinite(v)) s = std::max(s, std::fabs(v));
        }
    }
    return s;
}

std::vector<Vec2> meetCC(Vec2 c1, double r1, Vec2 c2, double r2, double tol)
{
    const double d = dist(c1, c2);
    if (d < tol) return {};  // concentric: none or the same circle
    if (d > r1 + r2 + tol || d < std::fabs(r1 - r2) - tol) return {};
    const double a = (d * d + r1 * r1 - r2 * r2) / (2 * d);
    const double h2 = r1 * r1 - a * a;
    const Vec2 u = (c2 - c1) * (1 / d);
    const Vec2 m = c1 + u * a;
    if (h2 <= tol * tol) return {m};
    const double h = std::sqrt(h2);
    return {m + leftNormal(u) * h, m - leftNormal(u) * h};
}

std::vector<Vec2> meetCL(Vec2 c, double r, Vec2 p, Vec2 dir, double tol)
{
    const Vec2 foot = p + dir * dot(c - p, dir);
    const double d = dist(c, foot);
    if (d > r + tol) return {};
    const double h2 = r * r - d * d;
    if (h2 <= tol * tol) return {foot};
    const double h = std::sqrt(h2);
    return {foot + dir * h, foot - dir * h};
}

std::optional<Vec2> meetLL(Vec2 p1, Vec2 d1, Vec2 p2, Vec2 d2)
{
    const double den = cross(d1, d2);
    if (std::fabs(den) < 1e-12) return std::nullopt;
    const double t = cross(p2 - p1, d2) / den;
    return p1 + d1 * t;
}

// A circle, line or point given to `tangent`.
struct Obj {
    bool isLine = false;
    Vec2 c;       // circle centre / point
    double r = 0;  // 0 for a point
    Vec2 n;       // line: unit left normal
    double d = 0;  // line: n·X = d
};

Obj objOf(const Value& v)
{
    Obj o;
    if (v.kind == Value::Kind::Line) {
        o.isLine = true;
        o.n = leftNormal(v.dir);
        o.d = dot(o.n, v.p);
    } else {
        o.c = v.p;
        o.r = v.kind == Value::Kind::Circle ? v.r : 0;
    }
    return o;
}

using V3 = std::array<double, 3>;
double dot3(const V3& a, const V3& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
V3 cross3(const V3& a, const V3& b) { return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]}; }
double mink(const V3& a, const V3& b) { return a[0] * b[0] + a[1] * b[1] - a[2] * b[2]; }

// Circles tangent to three objects (Apollonius): every choice of sign (outside / inside a circle, which side of a line)
// solved as one quadratic, each answer checked against the original conditions.
std::vector<Candidate> apollonius(const std::array<Obj, 3>& o, double scale)
{
    std::vector<Candidate> out;
    const double tol = 1e-7 * scale;
    int signs[3][2];
    int count[3];
    for (int k = 0; k < 3; ++k) {
        if (!o[k].isLine && o[k].r == 0) {
            count[k] = 1;
            signs[k][0] = 1;
        } else {
            count[k] = 2;
            signs[k][0] = 1;
            signs[k][1] = -1;
        }
    }
    for (int a = 0; a < count[0]; ++a)
        for (int b = 0; b < count[1]; ++b)
            for (int c = 0; c < count[2]; ++c) {
                const int s[3] = {signs[0][a], signs[1][b], signs[2][c]};
                // Circle-type: x²+y²-R² + l·u + k = 0, u = (x, y, R). Line-type: a·u = b.
                int base = -1;
                V3 lb{};
                double kb = 0;
                std::vector<std::pair<V3, double>> lin;
                for (int k = 0; k < 3; ++k) {
                    if (o[k].isLine) {
                        lin.push_back({V3{o[k].n.x, o[k].n.y, -double(s[k])}, o[k].d});
                        continue;
                    }
                    const V3 l{-2 * o[k].c.x, -2 * o[k].c.y, -2 * s[k] * o[k].r};
                    const double kk = dot(o[k].c, o[k].c) - o[k].r * o[k].r;
                    if (base < 0) {
                        base = k;
                        lb = l;
                        kb = kk;
                    } else
                        lin.push_back({V3{l[0] - lb[0], l[1] - lb[1], l[2] - lb[2]}, -(kk - kb)});
                }
                std::vector<V3> sols;
                if (base < 0) {  // three lines: one linear system
                    const V3& a1 = lin[0].first;
                    const V3& a2 = lin[1].first;
                    const V3& a3 = lin[2].first;
                    const double det = dot3(a1, cross3(a2, a3));
                    if (std::fabs(det) < 1e-12) continue;
                    V3 u{};
                    const V3 bcol{lin[0].second, lin[1].second, lin[2].second};
                    for (int col = 0; col < 3; ++col) {
                        V3 m1 = a1, m2 = a2, m3 = a3;
                        m1[col] = bcol[0];
                        m2[col] = bcol[1];
                        m3[col] = bcol[2];
                        u[col] = dot3(m1, cross3(m2, m3)) / det;
                    }
                    sols.push_back(u);
                } else {
                    const V3& a1 = lin[0].first;
                    const V3& a2 = lin[1].first;
                    const double b1 = lin[0].second, b2 = lin[1].second;
                    const V3 D = cross3(a1, a2);
                    const double dd = dot3(D, D);
                    if (dd < 1e-18 * (1 + dot3(a1, a1) * dot3(a2, a2))) continue;
                    const double g11 = dot3(a1, a1), g12 = dot3(a1, a2), g22 = dot3(a2, a2);
                    const double den = g11 * g22 - g12 * g12;
                    const double c1 = (b1 * g22 - b2 * g12) / den, c2 = (b2 * g11 - b1 * g12) / den;
                    const V3 P0{c1 * a1[0] + c2 * a2[0], c1 * a1[1] + c2 * a2[1], c1 * a1[2] + c2 * a2[2]};
                    const double A = mink(D, D);
                    const double B = 2 * mink(P0, D) + dot3(lb, D);
                    const double C = mink(P0, P0) + dot3(lb, P0) + kb;
                    std::vector<double> ts;
                    if (std::fabs(A) < 1e-14 * dd) {
                        if (std::fabs(B) > 1e-14) ts.push_back(-C / B);
                    } else {
                        double disc = B * B - 4 * A * C;
                        const double discTol = 1e-12 * (B * B + std::fabs(4 * A * C));
                        if (disc < -discTol) continue;
                        disc = std::max(0.0, disc);
                        const double sq = std::sqrt(disc);
                        // stable roots
                        const double q = -0.5 * (B + (B >= 0 ? sq : -sq));
                        if (q != 0) {
                            ts.push_back(q / A);
                            ts.push_back(C / q);
                        } else
                            ts.push_back(-B / (2 * A));
                    }
                    for (double t : ts) sols.push_back({P0[0] + t * D[0], P0[1] + t * D[1], P0[2] + t * D[2]});
                }
                for (const V3& u : sols) {
                    const double R = u[2];
                    if (!(R > tol) || !std::isfinite(R) || R > 1e6 * scale) continue;
                    const Vec2 X{u[0], u[1]};
                    bool good = true;
                    for (int k = 0; k < 3 && good; ++k) {
                        if (o[k].isLine)
                            good = std::fabs(dot(o[k].n, X) - o[k].d - s[k] * R) < tol * 10;
                        else
                            good = std::fabs(dist(X, o[k].c) - std::fabs(R + s[k] * o[k].r)) < tol * 10;
                    }
                    if (good) out.push_back({X, R});
                }
            }
    return out;
}

// Circles of radius R tangent to two objects: the centres where the objects' offsets by R meet.
std::vector<Candidate> tangentWithRadius(const Obj& a, const Obj& b, double R, double scale)
{
    std::vector<Candidate> out;
    const double tol = 1e-9 * scale;
    auto offsets = [&](const Obj& o) {
        std::vector<Obj> v;
        if (o.isLine) {
            for (int s : {1, -1}) {
                Obj l = o;
                l.d = o.d + s * R;
                v.push_back(l);
            }
        } else if (o.r == 0) {
            Obj c = o;
            c.r = R;
            v.push_back(c);
        } else {
            for (int s : {1, -1}) {
                Obj c = o;
                c.r = std::fabs(R + s * o.r);
                if (c.r > tol) v.push_back(c);
            }
        }
        return v;
    };
    for (const Obj& oa : offsets(a))
        for (const Obj& ob : offsets(b)) {
            std::vector<Vec2> pts;
            if (!oa.isLine && !ob.isLine)
                pts = meetCC(oa.c, oa.r, ob.c, ob.r, tol);
            else if (oa.isLine && ob.isLine) {
                if (auto p = meetLL(oa.n * oa.d, leftNormal(oa.n) * -1, ob.n * ob.d, leftNormal(ob.n) * -1)) pts.push_back(*p);
            } else {
                const Obj& c = oa.isLine ? ob : oa;
                const Obj& l = oa.isLine ? oa : ob;
                pts = meetCL(c.c, c.r, l.n * l.d, leftNormal(l.n) * -1, tol);
            }
            for (const Vec2& p : pts) out.push_back({p, R});
        }
    return out;
}

void dedupe(std::vector<Candidate>& c, double tol)
{
    std::vector<Candidate> out;
    for (const Candidate& x : c) {
        bool dup = false;
        for (const Candidate& y : out)
            if (dist(x.p, y.p) < tol && std::fabs(x.r - y.r) < tol) dup = true;
        if (!dup) out.push_back(x);
    }
    c = std::move(out);
}

}  // namespace

namespace {

class Evaluator {
public:
    explicit Evaluator(const Graph& g) : m_g(g), m_scale(graphScale(g)) {}

    Evaluation run()
    {
        Evaluation e;
        e.last = m_g.last;
        for (size_t i = 0; i < m_g.items.size(); ++i) {
            const Item& it = m_g.items[i];
            ItemResult r = step(int(i), it);
            if (r.status == Status::Ok) {
                e.last[it.name] = r.value;
                for (size_t k = 0; k < r.entries.size(); ++k) e.last[it.name + "." + std::to_string(k)] = r.entries[k];
            } else {
                if (e.firstFailure.empty() && r.status != Status::Blocked) e.firstFailure = it.name;
                auto lv = m_g.last.find(it.name);
                if (lv != m_g.last.end()) {
                    r.value = lv->second;
                    r.stale = true;
                    for (int k = 0;; ++k) {
                        auto le = m_g.last.find(it.name + "." + std::to_string(k));
                        if (le == m_g.last.end()) break;
                        r.entries.push_back(le->second);
                    }
                }
            }
            m_results[it.name] = r;
            e.items.emplace_back(it.name, r);
        }
        for (const Product& p : m_g.products) e.products.push_back(p.kind == "loop" ? loop(p, e) : product(p));
        // card 48A: the pieces of a loop are drawn only as part of it
        for (const Product& p : m_g.products)
            if (p.kind == "loop")
                for (ProductResult& q : e.products)
                    if (std::find(p.parts.begin(), p.parts.end(), q.name) != p.parts.end()) q.curves.clear();
        return e;
    }

private:
    const Graph& m_g;
    double m_scale;
    std::map<std::string, ItemResult> m_results;

    // A value by name ("F", "F.2"), only when ok.
    std::optional<Value> valueOf(const std::string& n) const
    {
        const auto [base, k] = splitEntry(n);
        auto it = m_results.find(base);
        if (it == m_results.end() || it->second.status != Status::Ok) return std::nullopt;
        if (k < 0) return it->second.value;
        if (it->second.entries.empty()) return k == 0 ? std::optional<Value>(it->second.value) : std::nullopt;
        if (k >= int(it->second.entries.size())) return std::nullopt;
        return it->second.entries[size_t(k)];
    }

    // The first upstream step that is not ok (and is not ok because of itself), empty when all are.
    std::string blockerOf(const std::vector<std::string>& deps) const
    {
        for (const std::string& d : deps) {
            auto it = m_results.find(d);
            if (it == m_results.end()) continue;
            if (it->second.status == Status::Blocked) return it->second.blockedBy;
            if (it->second.status != Status::Ok) return d;
        }
        return {};
    }

    ItemResult step(int index, const Item& it)
    {
        ItemResult r;
        std::vector<std::string> unknown;
        const auto deps = depsOf(m_g, index, it.args, it.rules, &unknown);
        const auto [lo, hi] = argCount(it.op);
        if (lo < 0) return error("no step '" + it.op + "'");
        if (int(it.args.size()) < lo || int(it.args.size()) > hi) return error(std::string("takes ") + opInfo(it.op)->form);
        if (!unknown.empty()) return error("no item " + unknown[0] + " before it");
        const std::string blocker = blockerOf(deps);
        if (!blocker.empty()) {
            r.status = Status::Blocked;
            r.blockedBy = blocker;
            r.why = "waits for " + blocker;
            return r;
        }
        std::string why;
        Status st = Status::Ok;
        if (!compute(it, r, why, st)) {
            r.status = st;
            r.why = why;
            r.value = Value{};
            r.entries.clear();
        }
        return r;
    }

    static ItemResult error(const std::string& why)
    {
        ItemResult r;
        r.status = Status::Error;
        r.why = why;
        return r;
    }

    bool number(const std::string& a, double& v, std::string& why)
    {
        auto x = evalExpr(a, [this](const std::string& n) { return valueOf(n); }, &why);
        if (!x) return false;
        v = *x;
        return true;
    }
    bool ref(const std::string& a, Value& v, std::string& why, std::initializer_list<Value::Kind> kinds)
    {
        auto x = valueOf(a);
        if (!x) {
            why = "no value for " + a;
            return false;
        }
        bool okKind = kinds.size() == 0;
        for (auto k : kinds) okKind = okKind || x->kind == k;
        if (!okKind) {
            std::string want;
            for (auto k : kinds) want += std::string(want.empty() ? "" : " or ") + kindName(k);
            why = a + " is a " + kindName(x->kind) + ", not a " + want;
            return false;
        }
        v = *x;
        return true;
    }
    // An argument naming a point, line or circle (not a number item, not an expression).
    bool isGeomRef(const std::string& a) const
    {
        auto v = valueOf(a);
        return v && v->kind != Value::Kind::Number && v->kind != Value::Kind::None;
    }

    // Moves X by a transform given as point and direction maps.
    template <class FP, class FD>
    static Value mapValue(const Value& x, FP fp, FD fd, double rscale = 1)
    {
        Value v = x;
        switch (x.kind) {
        case Value::Kind::Point: v.p = fp(x.p); break;
        case Value::Kind::Line: v.p = fp(x.p); v.dir = unit(fd(x.dir)); break;
        case Value::Kind::Circle: v.p = fp(x.p); v.r = x.r * rscale; break;
        default: break;
        }
        return v;
    }

    bool compute(const Item& it, ItemResult& r, std::string& why, Status& st)
    {
        const auto& a = it.args;
        const double tol = 1e-9 * m_scale;
        st = Status::Error;  // until the arguments are read; geometry that cannot be made is Failed
        using K = Value::Kind;
        auto geomFail = [&](const std::string& w) {
            st = Status::Failed;
            why = w;
            return false;
        };
        if (it.op == "number") {
            double v;
            if (!number(a[0], v, why)) return false;
            r.value = Value::num(v);
            return true;
        }
        if (it.op == "point" || it.op == "xy") {
            double x, y;
            if (!number(a[0], x, why) || !number(a[1], y, why)) return false;
            r.value = Value::point({x, y});
            return true;
        }
        if (it.op == "expr") {
            double v;
            if (!number(a[0], v, why)) return false;
            r.value = Value::num(v);
            return true;
        }
        if (it.op == "polar") {
            Value base;
            if (!ref(a[0], base, why, {K::Point, K::Circle})) return false;
            double d = 0, ang = 0;
            if (base.kind == K::Circle) {
                if (a.size() != 2) return (why = "polar C ANGLE takes a circle and an angle", false);
                d = base.r;
                if (!number(a[1], ang, why)) return false;
            } else {
                if (a.size() != 3) return (why = "polar P DISTANCE ANGLE", false);
                if (!number(a[1], d, why) || !number(a[2], ang, why)) return false;
            }
            const double t = ang * kPi / 180;
            r.value = Value::point({base.p.x + d * std::cos(t), base.p.y + d * std::sin(t)});
            return true;
        }
        if (it.op == "center") {
            Value c;
            if (!ref(a[0], c, why, {K::Circle})) return false;
            r.value = Value::point(c.p);
            return true;
        }
        if (it.op == "divide" || it.op == "mid") {
            Value p, q;
            if (!ref(a[0], p, why, {K::Point}) || !ref(a[1], q, why, {K::Point})) return false;
            double t = 0.5;
            if (it.op == "divide" && !number(a[2], t, why)) return false;
            r.value = Value::point(p.p + (q.p - p.p) * t);
            return true;
        }
        if (it.op == "line") {
            Value p;
            if (!ref(a[0], p, why, {K::Point})) return false;
            if (isGeomRef(a[1])) {
                Value q;
                if (!ref(a[1], q, why, {K::Point})) return false;
                if (dist(p.p, q.p) < tol) return geomFail("the two points are the same: no line through them");
                r.value = Value::line(p.p, q.p - p.p);
            } else {
                double ang;
                if (!number(a[1], ang, why)) return false;
                r.value = Value::line(p.p, {std::cos(ang * kPi / 180), std::sin(ang * kPi / 180)});
            }
            return true;
        }
        if (it.op == "perp" || it.op == "parallel") {
            Value l, p;
            if (!ref(a[0], l, why, {K::Line}) || !ref(a[1], p, why, {K::Point})) return false;
            r.value = Value::line(p.p, it.op == "perp" ? leftNormal(l.dir) : l.dir);
            return true;
        }
        if (it.op == "bisector") {
            if (a.size() == 2) {
                Value l1, l2;
                if (!ref(a[0], l1, why, {K::Line}) || !ref(a[1], l2, why, {K::Line})) return false;
                auto m = meetLL(l1.p, l1.dir, l2.p, l2.dir);
                if (!m) return geomFail("the lines are parallel: no angle to bisect");
                Vec2 d = l1.dir + l2.dir;
                if (len(d) < 1e-12) d = leftNormal(l1.dir);
                r.value = Value::line(*m, d);
                return true;
            }
            Value A, V, B;
            if (!ref(a[0], A, why, {K::Point}) || !ref(a[1], V, why, {K::Point}) || !ref(a[2], B, why, {K::Point})) return false;
            if (dist(A.p, V.p) < tol || dist(B.p, V.p) < tol) return geomFail("a side of the angle has no length");
            Vec2 d = unit(A.p - V.p) + unit(B.p - V.p);
            if (len(d) < 1e-12) d = leftNormal(unit(A.p - V.p)) * -1;  // a straight angle: the perpendicular
            r.value = Value::line(V.p, d);
            return true;
        }
        if (it.op == "mediator") {
            Value p, q;
            if (!ref(a[0], p, why, {K::Point}) || !ref(a[1], q, why, {K::Point})) return false;
            if (dist(p.p, q.p) < tol) return geomFail("the two points are the same");
            r.value = Value::line((p.p + q.p) * 0.5, leftNormal(q.p - p.p));
            return true;
        }
        if (it.op == "circle") {
            Value c;
            if (!ref(a[0], c, why, {K::Point})) return false;
            double rad;
            if (isGeomRef(a[1])) {
                Value q;
                if (!ref(a[1], q, why, {K::Point})) return false;
                rad = dist(c.p, q.p);
            } else if (!number(a[1], rad, why))
                return false;
            if (!(rad > tol)) return geomFail("the radius is " + fmt(rad) + ": no circle");
            r.value = Value::circle(c.p, rad);
            return true;
        }
        if (it.op == "circle3") {
            Value A, B, C;
            if (!ref(a[0], A, why, {K::Point}) || !ref(a[1], B, why, {K::Point}) || !ref(a[2], C, why, {K::Point})) return false;
            auto c = meetLL((A.p + B.p) * 0.5, leftNormal(unit(B.p - A.p)), (B.p + C.p) * 0.5, leftNormal(unit(C.p - B.p)));
            if (!c || dist(A.p, B.p) < tol || dist(B.p, C.p) < tol) return geomFail("the three points are in a line: no circle through them");
            r.value = Value::circle(*c, dist(*c, A.p));
            return true;
        }
        if (it.op == "offset") {
            Value x;
            if (!ref(a[0], x, why, {K::Circle, K::Line})) return false;
            double d;
            if (!number(a[1], d, why)) return false;
            if (x.kind == K::Circle) {
                if (!(x.r + d > tol)) return geomFail("offset by " + fmt(d) + " leaves no circle (radius " + fmt(x.r + d) + ")");
                r.value = Value::circle(x.p, x.r + d);
            } else
                r.value = Value::line(x.p + leftNormal(x.dir) * d, x.dir);
            return true;
        }
        if (it.op == "meet") {
            Value A, B;
            if (!ref(a[0], A, why, {K::Circle, K::Line}) || !ref(a[1], B, why, {K::Circle, K::Line})) return false;
            std::vector<Vec2> pts;
            if (A.kind == K::Line && B.kind == K::Line) {
                auto m = meetLL(A.p, A.dir, B.p, B.dir);
                if (!m) return geomFail(a[0] + " and " + a[1] + " are parallel: they do not meet");
                pts.push_back(*m);
            } else if (A.kind == K::Circle && B.kind == K::Circle) {
                if (dist(A.p, B.p) < tol) return geomFail(a[0] + " and " + a[1] + " are concentric: they do not meet");
                pts = meetCC(A.p, A.r, B.p, B.r, tol);
                if (pts.empty()) {
                    const double d = dist(A.p, B.p);
                    return geomFail(a[0] + " and " + a[1] + " do not meet (" +
                                    (d > A.r + B.r ? "apart by " + fmt(d - A.r - B.r) : "one inside the other by " + fmt(std::fabs(A.r - B.r) - d)) + ")");
                }
            } else {
                const Value& c = A.kind == K::Circle ? A : B;
                const Value& l = A.kind == K::Circle ? B : A;
                pts = meetCL(c.p, c.r, l.p, l.dir, tol);
                if (pts.empty()) return geomFail(a[0] + " and " + a[1] + " do not meet");
            }
            std::vector<Candidate> cands;
            for (const Vec2& p : pts) cands.push_back({p, 0});
            Candidate pick;
            if (!choose(it, cands, pick, r, why)) return geomFail(why);
            r.value = Value::point(pick.p);
            return true;
        }
        if (it.op == "touch") {
            Value A, B;
            if (!ref(a[0], A, why, {K::Circle, K::Line}) || !ref(a[1], B, why, {K::Circle, K::Line})) return false;
            const double ttol = 1e-6 * m_scale;
            if (A.kind == K::Line && B.kind == K::Line) return (why = "two lines do not touch; use meet", false);
            if (A.kind == K::Circle && B.kind == K::Circle) {
                const double d = dist(A.p, B.p);
                if (d < tol) return geomFail(a[0] + " and " + a[1] + " are concentric");
                const Vec2 u = (B.p - A.p) * (1 / d);
                if (std::fabs(d - (A.r + B.r)) < ttol) r.value = Value::point(A.p + u * A.r);
                else if (std::fabs(d - std::fabs(A.r - B.r)) < ttol) r.value = Value::point(A.r >= B.r ? A.p + u * A.r : A.p - u * A.r);
                else
                    return geomFail(a[0] + " and " + a[1] + " do not touch (off by " + fmt(std::min(std::fabs(d - A.r - B.r), std::fabs(d - std::fabs(A.r - B.r)))) + ")");
                return true;
            }
            const Value& c = A.kind == K::Circle ? A : B;
            const Value& l = A.kind == K::Circle ? B : A;
            const Vec2 foot = l.p + l.dir * dot(c.p - l.p, l.dir);
            if (std::fabs(dist(c.p, foot) - c.r) > ttol) return geomFail(a[0] + " and " + a[1] + " do not touch (off by " + fmt(std::fabs(dist(c.p, foot) - c.r)) + ")");
            r.value = Value::point(foot);
            return true;
        }
        if (it.op == "tangent") {
            Value A, B;
            if (!ref(a[0], A, why, {K::Circle, K::Line, K::Point}) || !ref(a[1], B, why, {K::Circle, K::Line, K::Point})) return false;
            std::vector<Candidate> cands;
            if (isGeomRef(a[2])) {
                Value C;
                if (!ref(a[2], C, why, {K::Circle, K::Line, K::Point})) return false;
                cands = apollonius({objOf(A), objOf(B), objOf(C)}, m_scale);
            } else {
                double R;
                if (!number(a[2], R, why)) return false;
                if (!(R > tol)) return geomFail("the radius is " + fmt(R) + ": no circle");
                cands = tangentWithRadius(objOf(A), objOf(B), R, m_scale);
            }
            dedupe(cands, 1e-7 * m_scale);
            if (cands.empty()) return geomFail("no circle is tangent to " + a[0] + ", " + a[1] + " and " + a[2]);
            Candidate pick;
            if (!choose(it, cands, pick, r, why)) return geomFail(why);
            r.value = Value::circle(pick.p, pick.r);
            return true;
        }
        if (it.op == "mirror") {
            Value x, l;
            if (!ref(a[0], x, why, {}) || !ref(a[1], l, why, {K::Line})) return false;
            r.value = mapValue(x, [&](Vec2 p) { return mirrorPoint(p, l.p, l.dir); }, [&](Vec2 d) { return mirrorDir(d, l.dir); });
            return true;
        }
        if (it.op == "rotate") {
            Value x, c;
            double ang;
            if (!ref(a[0], x, why, {}) || !ref(a[1], c, why, {K::Point}) || !number(a[2], ang, why)) return false;
            const double t = ang * kPi / 180;
            r.value = mapValue(x, [&](Vec2 p) { return rotateAbout(p, c.p, t); }, [&](Vec2 d) { return rotateDir(d, t); });
            return true;
        }
        if (it.op == "scale") {
            Value x, c;
            double k;
            if (!ref(a[0], x, why, {}) || !ref(a[1], c, why, {K::Point}) || !number(a[2], k, why)) return false;
            if (!(std::fabs(k) > 1e-12)) return geomFail("a scale of 0");
            r.value = mapValue(x, [&](Vec2 p) { return c.p + (p - c.p) * k; }, [&](Vec2 d) { return d * (k < 0 ? -1 : 1); }, std::fabs(k));
            return true;
        }
        if (it.op == "array") {
            Value x, c;
            double n;
            if (!ref(a[0], x, why, {}) || !ref(a[1], c, why, {K::Point}) || !number(a[2], n, why)) return false;
            const int count = int(std::lround(n));
            if (count < 1 || count > 360) return geomFail("an array of " + fmt(n) + " (1 to 360)");
            double stepDeg = 360.0 / count;
            if (a.size() == 4 && !number(a[3], stepDeg, why)) return false;
            for (int k = 0; k < count; ++k) {
                const double t = k * stepDeg * kPi / 180;
                r.entries.push_back(mapValue(x, [&](Vec2 p) { return rotateAbout(p, c.p, t); }, [&](Vec2 d) { return rotateDir(d, t); }));
            }
            r.value = r.entries[0];
            return true;
        }
        if (it.op == "apex" || it.op == "apexr" || it.op == "arcto" || it.op == "arcend" || it.op == "touching")
            return computeArcSteps(it, r, why, st);  // card 47B
        why = "no step '" + it.op + "'";
        return false;
    }

    // Card 47B: the steps behind the arcs' drag handles: an arc by its ends and rise (apex) or radius (apexr), a tangent
    // arc (arcto) and the direction it arrives in (arcend), a circle about a point tangent to something (touching).
    bool computeArcSteps(const Item& it, ItemResult& r, std::string& why, Status& st)
    {
        const auto& a = it.args;
        const double tol = 1e-9 * m_scale;
        using K = Value::Kind;
        auto geomFail = [&](const std::string& w) {
            st = Status::Failed;
            why = w;
            return false;
        };
        if (it.op == "touching") {
            Value o, x;
            if (!ref(a[0], o, why, {K::Point}) || !ref(a[1], x, why, {K::Circle, K::Line, K::Point})) return false;
            std::vector<Candidate> cands;
            if (x.kind == K::Line) cands.push_back({o.p, std::fabs(cross(x.dir, o.p - x.p))});
            else if (x.kind == K::Point) cands.push_back({o.p, dist(o.p, x.p)});
            else {
                const double d = dist(o.p, x.p);
                cands.push_back({o.p, std::fabs(d - x.r)});
                cands.push_back({o.p, d + x.r});
            }
            std::vector<Candidate> keep;
            for (const Candidate& c : cands)
                if (c.r > tol) keep.push_back(c);
            if (keep.empty()) return geomFail(a[0] + " is on " + a[1] + ": no circle about it touches it");
            Candidate pick;
            if (!choose(it, keep, pick, r, why)) return geomFail(why);
            r.value = Value::circle(pick.p, pick.r);
            return true;
        }
        Value P, Q;
        if (!ref(a[0], P, why, {K::Point})) return false;
        if (it.op == "arcto" || it.op == "arcend") {
            Value L;
            if (!ref(a[1], L, why, {K::Line}) || !ref(a[2], Q, why, {K::Point})) return false;
            if (dist(P.p, Q.p) < tol) return geomFail("the arc's two ends are the same point");
            const Vec2 chord = Q.p - P.p;
            if (it.op == "arcend") {
                r.value = Value::line(Q.p, mirrorDir(L.dir, unit(chord)));  // the start direction mirrored across the chord
                return true;
            }
            const Vec2 n = leftNormal(L.dir);
            const double den = 2 * dot(chord, n);
            if (std::fabs(den) < tol) return geomFail(a[2] + " is on the line " + a[1] + ": the arc would be straight");
            const double t = dot(chord, chord) / den;  // the centre is P + n t, as far from Q as from P
            r.value = Value::circle(P.p + n * t, std::fabs(t));
            return true;
        }
        if (!ref(a[1], Q, why, {K::Point})) return false;
        double v;
        if (!number(a[2], v, why)) return false;
        const double c = dist(P.p, Q.p);
        if (c < tol) return geomFail("the arc's two ends are the same point");
        const Vec2 u = unit(Q.p - P.p), m = (P.p + Q.p) * 0.5, left = leftNormal(u);
        if (it.op == "apex") {
            if (std::fabs(v) < tol) return geomFail("a rise of 0: the arc would be straight");
            r.value = Value::point(m + left * v);
            return true;
        }
        const double R = std::fabs(v), half = c / 2;
        if (R < tol || R < half - tol) return geomFail("a radius of " + fmt(R) + " is less than half the chord (" + fmt(half) + ")");
        const double k = std::sqrt(std::max(0.0, R * R - half * half));
        const double side = v > 0 ? 1 : -1;
        std::vector<Candidate> cands = {{m + left * (side * (R - k)), R - k}, {m + left * (side * (R + k)), R + k}};  // r: the rise
        if (k < tol) cands.pop_back();  // a half circle: one arc
        Candidate pick;
        if (!choose(it, cands, pick, r, why)) return geomFail(why);
        r.value = Value::point(pick.p);
        return true;
    }

    // The rules applied in order: filters keep the solutions that satisfy them, sorters keep the best (and any tied with
    // it). Left more than one: the one nearest the last valid value (said as ambiguous). None left: failed, with the rule.
    bool choose(const Item& it, std::vector<Candidate> cands, Candidate& pick, ItemResult& r, std::string& why)
    {
        r.solutions = int(cands.size());
        const double tol = 1e-7 * m_scale;
        std::string used;
        for (const std::string& rule : it.rules) {
            if (cands.size() <= 1 && rule.find(':') == std::string::npos) continue;  // a sorter has nothing to sort; filters after it still apply
            const size_t c = rule.find(':');
            const std::string key = c == std::string::npos ? rule : rule.substr(0, c);
            const std::string arg = c == std::string::npos ? std::string() : rule.substr(c + 1);
            std::optional<Value> v;
            if (!arg.empty()) {
                v = valueOf(arg);
                if (!v) {
                    why = "rule " + rule + ": no value for " + arg;
                    return false;
                }
            }
            std::vector<Candidate> keep;
            auto filter = [&](auto pred) {
                for (const Candidate& x : cands)
                    if (pred(x)) keep.push_back(x);
            };
            auto best = [&](auto score) {  // smaller is better
                double b = 1e300;
                for (const Candidate& x : cands) b = std::min(b, score(x));
                for (const Candidate& x : cands)
                    if (score(x) <= b + tol) keep.push_back(x);
            };
            if (key == "near" || key == "far") {
                if (v->kind == Value::Kind::Number) {
                    why = "rule " + rule + ": " + arg + " is a number";
                    return false;
                }
                const Vec2 at = v->p;
                if (key == "near") best([&](const Candidate& x) { return dist(x.p, at); });
                else best([&](const Candidate& x) { return -dist(x.p, at); });
            } else if ((key == "left" || key == "right") && !arg.empty()) {
                if (v->kind != Value::Kind::Line) {
                    why = "rule " + rule + ": " + arg + " is not a line";
                    return false;
                }
                const double s = key == "left" ? 1 : -1;
                filter([&](const Candidate& x) { return s * cross(v->dir, x.p - v->p) > tol; });
            } else if (key == "in" || key == "out" || key == "around" || key == "inside" || key == "outside") {
                if (v->kind != Value::Kind::Circle && v->kind != Value::Kind::Point) {
                    why = "rule " + rule + ": " + arg + " is not a circle";
                    return false;
                }
                const double rf = v->kind == Value::Kind::Circle ? v->r : 0;
                const Vec2 cf = v->p;
                if (key == "in" || key == "inside") filter([&](const Candidate& x) { return dist(x.p, cf) + x.r <= rf + 10 * tol; });
                else if (key == "out" || key == "outside") filter([&](const Candidate& x) { return dist(x.p, cf) >= rf + x.r - 10 * tol; });
                else filter([&](const Candidate& x) { return dist(x.p, cf) + rf <= x.r + 10 * tol; });
            } else if (key == "small") best([](const Candidate& x) { return x.r; });
            else if (key == "large") best([](const Candidate& x) { return -x.r; });
            else if (key == "left") best([](const Candidate& x) { return x.p.x; });
            else if (key == "right") best([](const Candidate& x) { return -x.p.x; });
            else if (key == "up") best([](const Candidate& x) { return -x.p.y; });
            else if (key == "down") best([](const Candidate& x) { return x.p.y; });
            else {
                why = "'" + rule + "' is not a rule";
                return false;
            }
            if (keep.empty()) {
                why = "none of the " + std::to_string(r.solutions) + " solution(s) is " + rule + (used.empty() ? "" : " after " + used);
                return false;
            }
            cands = std::move(keep);
            used += (used.empty() ? "" : " ") + rule;
        }
        if (cands.size() > 1) {
            r.ambiguous = true;
            auto lv = m_g.last.find(it.name);
            if (lv != m_g.last.end()) {
                const Value& l = lv->second;
                std::stable_sort(cands.begin(), cands.end(), [&](const Candidate& x, const Candidate& y) {
                    return dist(x.p, l.p) + std::fabs(x.r - l.r) < dist(y.p, l.p) + std::fabs(y.r - l.r);
                });
                r.choice = "nearest the last of " + std::to_string(cands.size()) + " left (add a rule: near:X, left:L ...)";
            } else {
                std::stable_sort(cands.begin(), cands.end(), [&](const Candidate& x, const Candidate& y) {
                    if (std::fabs(x.p.x - y.p.x) > tol) return x.p.x < y.p.x;
                    if (std::fabs(x.p.y - y.p.y) > tol) return x.p.y < y.p.y;
                    return x.r < y.r;
                });
                r.choice = "leftmost of " + std::to_string(cands.size()) + " left (add a rule: near:X, left:L ...)";
            }
        } else
            r.choice = r.solutions > 1 ? used + " of " + std::to_string(r.solutions) : std::string();
        pick = cands.front();
        return true;
    }

    // Card 48A: products joined end to end into one closed curve. Each piece (every curve of the named products, in
    // order) is turned round where it has to be to start where the one before ends.
    ProductResult loop(const Product& p, const Evaluation& e)
    {
        ProductResult pr;
        pr.name = p.name;
        const double tol = 1e-6 * m_scale;
        auto startOf = [](const ProductCurve& c) {
            return c.isArc ? Vec2{c.c.x + c.r * std::cos(c.a0), c.c.y + c.r * std::sin(c.a0)} : c.p0;
        };
        auto endOf = [](const ProductCurve& c) {
            return c.isArc ? Vec2{c.c.x + c.r * std::cos(c.a0 + c.sweep), c.c.y + c.r * std::sin(c.a0 + c.sweep)} : c.p1;
        };
        auto reversed = [](ProductCurve c) {
            if (c.isArc) {
                c.a0 += c.sweep;
                c.sweep = -c.sweep;
            } else
                std::swap(c.p0, c.p1);
            return c;
        };
        std::vector<ProductCurve> pieces;
        for (const std::string& part : p.parts) {
            const ProductResult* q = e.product(part);
            if (!q) {
                pr.status = Status::Error;
                pr.why = "no product " + part;
                return pr;
            }
            if (q->status != Status::Ok) {
                pr.status = Status::Blocked;
                pr.blockedBy = q->blockedBy.empty() ? part : q->blockedBy;
                pr.why = "waits for " + part;
                return pr;
            }
            for (const ProductCurve& c : q->curves) {
                if (c.isArc && c.full) {
                    pr.status = Status::Failed;
                    pr.why = part + " is a whole circle: a loop is made of arcs and segments";
                    return pr;
                }
                pieces.push_back(c);
            }
        }
        if (pieces.empty()) {
            pr.status = Status::Failed;
            pr.why = "nothing to join";
            return pr;
        }
        if (pieces.size() > 1) {  // the first one turned to meet the second
            const Vec2 e0 = endOf(pieces[0]), s0 = startOf(pieces[0]);
            const double toNext = std::min(dist(e0, startOf(pieces[1])), dist(e0, endOf(pieces[1])));
            const double fromStart = std::min(dist(s0, startOf(pieces[1])), dist(s0, endOf(pieces[1])));
            if (fromStart < toNext) pieces[0] = reversed(pieces[0]);
        }
        for (size_t i = 1; i < pieces.size(); ++i) {
            const Vec2 at = endOf(pieces[i - 1]);
            if (dist(at, startOf(pieces[i])) > tol) {
                if (dist(at, endOf(pieces[i])) <= tol) pieces[i] = reversed(pieces[i]);
                else {
                    pr.status = Status::Failed;
                    pr.why = "piece " + std::to_string(i + 1) + " (" + pieces[i].key + ") does not start where " + pieces[i - 1].key + " ends (apart by " +
                             fmt(std::min(dist(at, startOf(pieces[i])), dist(at, endOf(pieces[i])))) + ")";
                    return pr;
                }
            }
        }
        if (const double gap = dist(endOf(pieces.back()), startOf(pieces.front())); gap > tol) {
            pr.status = Status::Failed;
            pr.why = "the loop does not close (apart by " + fmt(gap) + ")";
            return pr;
        }
        ProductCurve c;
        c.key = p.name;
        c.isArc = false;
        c.p0 = c.p1 = startOf(pieces.front());
        c.parts = std::move(pieces);
        pr.curves.push_back(std::move(c));
        return pr;
    }

    ProductResult product(const Product& p)
    {
        ProductResult pr;
        pr.name = p.name;
        std::vector<std::string> unknown;
        const auto deps = depsOf(m_g, int(m_g.items.size()), productArgs(p), {}, &unknown);
        if (!unknown.empty()) {
            pr.status = Status::Error;
            pr.why = "no item " + unknown[0];
            return pr;
        }
        const std::string blocker = blockerOf(deps);
        if (!blocker.empty()) {
            pr.status = Status::Blocked;
            pr.blockedBy = blocker;
            pr.why = "waits for " + blocker;
            return pr;
        }
        std::string why;
        Status st = Status::Error;
        auto bad = [&](Status s, const std::string& w) {
            pr.status = s;
            pr.why = w;
            pr.curves.clear();
            return pr;
        };
        using K = Value::Kind;
        ProductCurve base;
        base.key = p.name;
        const double onTol = 1e-6 * m_scale;
        if (p.kind == "arc" || p.kind == "circle") {
            Value c;
            if (!ref(p.on, c, why, {K::Circle})) return bad(st, why);
            base.isArc = true;
            base.c = c.p;
            base.r = c.r;
            if (p.kind == "circle") {
                base.full = true;
                base.a0 = 0;
                base.sweep = 2 * kPi;
            } else {
                Value P, Q;
                if (!ref(p.from, P, why, {K::Point}) || !ref(p.to, Q, why, {K::Point})) return bad(st, why);
                for (const auto& [nm, v] : {std::pair<std::string, Value>{p.from, P}, {p.to, Q}})
                    if (std::fabs(dist(v.p, c.p) - c.r) > onTol)
                        return bad(Status::Failed, nm + " is not on " + p.on + " (off by " + fmt(std::fabs(dist(v.p, c.p) - c.r)) + ")");
                const double a0 = std::atan2(P.p.y - c.p.y, P.p.x - c.p.x);
                const double a1 = std::atan2(Q.p.y - c.p.y, Q.p.x - c.p.x);
                double s = std::fmod(a1 - a0, 2 * kPi);
                if (s < 0) s += 2 * kPi;
                double sweep = s;
                if (dist(P.p, Q.p) < onTol) sweep = p.way == "cw" ? -2 * kPi : 2 * kPi;  // round to itself: the whole circle
                else {
                    if (p.way.rfind("via:", 0) == 0 || p.way.rfind("along:", 0) == 0) {
                        // card 47B: the arc through a point (its third point or apex), or the one leaving P along a line
                        const bool via = p.way[0] == 'v';
                        const std::string wn = p.way.substr(via ? 4 : 6);
                        Value w;
                        if (!ref(wn, w, why, {via ? K::Point : K::Line})) return bad(st, why);
                        bool ccw;
                        if (via) {
                            double ax = std::fmod(std::atan2(w.p.y - c.p.y, w.p.x - c.p.x) - a0, 2 * kPi);
                            if (ax < 0) ax += 2 * kPi;
                            ccw = ax < s;
                        } else
                            ccw = dot(w.dir, leftNormal(P.p - c.p)) >= 0;
                        sweep = ccw ? s : s - 2 * kPi;
                    } else if (p.way == "cw")
                        sweep = s - 2 * kPi;
                    else if (p.way == "short") sweep = s <= kPi ? s : s - 2 * kPi;
                    else if (p.way == "long") sweep = s > kPi ? s : s - 2 * kPi;
                    if (std::fabs(sweep) < 1e-9) return bad(Status::Failed, "the arc from " + p.from + " to " + p.to + " has no length");
                }
                base.a0 = a0;
                base.sweep = sweep;
                base.full = std::fabs(std::fabs(sweep) - 2 * kPi) < 1e-12;
            }
        } else {
            Value P, Q;
            if (!ref(p.from, P, why, {K::Point}) || !ref(p.to, Q, why, {K::Point})) return bad(st, why);
            if (dist(P.p, Q.p) < onTol) return bad(Status::Failed, "the segment from " + p.from + " to " + p.to + " has no length");
            base.isArc = false;
            base.p0 = P.p;
            base.p1 = Q.p;
        }
        std::vector<ProductCurve> one;
        if (p.offsets.empty() || p.keepCentre) one.push_back(base);
        for (size_t k = 0; k < p.offsets.size(); ++k) {
            double d;
            if (!number(p.offsets[k], d, why)) return bad(Status::Error, why);
            ProductCurve o = base;
            o.key = p.name + "/o" + std::to_string(k + 1);
            if (o.isArc) {
                o.r = base.r + d;
                if (!(o.r > 1e-9 * m_scale)) return bad(Status::Failed, "offset " + p.offsets[k] + " leaves no arc (radius " + fmt(o.r) + ")");
            } else {
                const Vec2 n = leftNormal(unit(base.p1 - base.p0)) * d;
                o.p0 = base.p0 + n;
                o.p1 = base.p1 + n;
            }
            one.push_back(o);
        }
        std::vector<ProductCurve> all = one;
        if (!p.arrayCentre.empty()) {
            Value c;
            double n;
            if (!ref(p.arrayCentre, c, why, {K::Point}) || !number(p.arrayCount, n, why)) return bad(Status::Error, why);
            const int count = int(std::lround(n));
            if (count < 1 || count > 360) return bad(Status::Failed, "an array of " + fmt(n) + " (1 to 360)");
            for (int k = 1; k < count; ++k) {
                const double t = 2 * kPi * k / count;
                for (ProductCurve x : one) {
                    const auto slash = x.key.find('/');
                    x.key = p.name + "#" + std::to_string(k) + (slash == std::string::npos ? "" : x.key.substr(slash));
                    if (x.isArc) {
                        x.c = rotateAbout(x.c, c.p, t);
                        x.a0 += t;
                    } else {
                        x.p0 = rotateAbout(x.p0, c.p, t);
                        x.p1 = rotateAbout(x.p1, c.p, t);
                    }
                    all.push_back(x);
                }
            }
        }
        if (!p.mirror.empty()) {
            Value l;
            if (!ref(p.mirror, l, why, {K::Line})) return bad(Status::Error, why);
            const size_t n = all.size();
            for (size_t k = 0; k < n; ++k) {
                ProductCurve x = all[k];
                x.key += "~m";
                if (x.isArc) {
                    // the mirrored arc runs the other way: its start is the mirror of the old end
                    const Vec2 end{x.c.x + x.r * std::cos(x.a0 + x.sweep), x.c.y + x.r * std::sin(x.a0 + x.sweep)};
                    x.c = mirrorPoint(x.c, l.p, l.dir);
                    const Vec2 me = mirrorPoint(end, l.p, l.dir);
                    x.a0 = std::atan2(me.y - x.c.y, me.x - x.c.x);
                } else {
                    x.p0 = mirrorPoint(x.p0, l.p, l.dir);
                    x.p1 = mirrorPoint(x.p1, l.p, l.dir);
                }
                all.push_back(x);
            }
        }
        pr.curves = std::move(all);
        return pr;
    }
};

}  // namespace

Evaluation evaluate(const Graph& g) { return Evaluator(g).run(); }

// ---------------------------------------------------------------- editing

bool setRoot(Graph& g, const std::string& name, const std::string& value, std::string* why)
{
    Item* it = g.item(name);
    auto no = [&](const std::string& w) {
        if (why) *why = w;
        return false;
    };
    if (!it) return no("no item " + name);
    if (!it->root()) return no(name + " is a step (" + it->op + "), not a root: change its line instead");
    std::string v = value;
    std::replace(v.begin(), v.end(), ',', ' ');
    std::istringstream in(v);
    std::vector<std::string> parts;
    for (std::string t; in >> t;) parts.push_back(t);
    const size_t want = it->op == "number" ? 1 : 2;
    if (parts.size() != want) return no(name + " is a " + it->op + ": give " + (want == 1 ? "a number" : "x,y"));
    for (const std::string& p : parts) {
        char* end = nullptr;
        const double d = std::strtod(p.c_str(), &end);
        if (!end || *end || !std::isfinite(d)) return no("'" + p + "' is not a number");
    }
    it->args = parts;
    return true;
}

namespace {

std::vector<std::string> words(const std::string& s)
{
    std::istringstream in(s);
    std::vector<std::string> w;
    for (std::string t; in >> t;) w.push_back(t);
    return w;
}

std::string trim(const std::string& s)
{
    const size_t b = s.find_first_not_of(" \t\r\n");
    if (b == std::string::npos) return {};
    const size_t e = s.find_last_not_of(" \t\r\n");
    return s.substr(b, e - b + 1);
}

std::vector<std::string> splitComma(const std::string& s)
{
    std::vector<std::string> out;
    std::string cur;
    int depth = 0;
    for (char ch : s) {
        if (ch == '(') ++depth;
        if (ch == ')') --depth;
        if (ch == ',' && depth == 0) {
            out.push_back(cur);
            cur.clear();
        } else
            cur += ch;
    }
    if (!cur.empty()) out.push_back(cur);
    return out;
}

// One line read: an item or a product (or nothing: blank, comment).
struct LineRead {
    std::optional<Item> item;
    std::optional<Product> product;
};

bool readLine(const std::string& raw, LineRead& out, std::string& why)
{
    std::string line = raw, note;
    const size_t hash = line.find('#');
    if (hash != std::string::npos) {
        note = trim(line.substr(hash + 1));
        line = line.substr(0, hash);
    }
    line = trim(line);
    if (line.empty()) return true;
    const size_t eq = line.find('=');
    const size_t colon = line.find(':');
    if (colon != std::string::npos && (eq == std::string::npos || colon < eq) && colon > 0 &&
        line.find_first_of(" \t") > colon) {  // "name: kind ..."
        Product p;
        p.name = trim(line.substr(0, colon));
        auto w = words(line.substr(colon + 1));
        if (w.empty()) return (why = p.name + ": what kind of product (arc, circle, segment)?", false);
        p.kind = w[0];
        size_t i = 1;
        auto next = [&](std::string& s) {
            if (i >= w.size()) return false;
            s = w[i++];
            return true;
        };
        if (p.kind == "loop") {  // card 48A
            while (i < w.size()) p.parts.push_back(w[i++]);
            out.product = p;
            return true;
        }
        if (p.kind == "arc" || p.kind == "circle") next(p.on);
        if (p.kind == "arc" || p.kind == "segment") {
            if (i < w.size() && w[i] == "from") ++i;
            next(p.from);
            if (i < w.size() && w[i] == "to") ++i;
            next(p.to);
        }
        while (i < w.size()) {
            const std::string& t = w[i++];
            if (t == "ccw" || t == "cw" || t == "short" || t == "long" || ((t.rfind("via:", 0) == 0 || t.rfind("along:", 0) == 0) && t.back() != ':'))
                p.way = t;
            else if (t == "array") {
                if (!next(p.arrayCentre) || !next(p.arrayCount)) return (why = p.name + ": array CENTRE COUNT", false);
            } else if (t == "mirror") {
                if (!next(p.mirror)) return (why = p.name + ": mirror LINE", false);
            } else if (t == "offsets" || t == "offset") {
                std::string list;
                if (!next(list)) return (why = p.name + ": offsets A,B,...", false);
                p.offsets = splitComma(list);
            } else if (t == "nocentre" || t == "nocenter")
                p.keepCentre = false;
            else
                return (why = p.name + ": '" + t + "' is not understood (ccw cw short long via:X along:L, array C N, mirror L, offsets a,b, nocentre)", false);
        }
        out.product = p;
        return true;
    }
    if (eq == std::string::npos) return (why = "'" + line + "': write NAME = step ... or NAME: product ...", false);
    Item it;
    it.name = trim(line.substr(0, eq));
    it.note = note;
    auto w = words(line.substr(eq + 1));
    if (w.empty()) return (why = it.name + ": which step?", false);
    it.op = w[0];
    for (size_t i = 1; i < w.size(); ++i) (isRule(w[i]) && it.op != "number" && it.op != "point" ? it.rules : it.args).push_back(w[i]);
    if (it.op == "point" && it.args.size() == 1 && it.args[0].find(',') != std::string::npos) {  // "point 10,20"
        auto xy = splitComma(it.args[0]);
        it.args = xy;
    }
    out.item = it;
    return true;
}

}  // namespace

bool putLine(Graph& g, const std::string& line, std::string* why)
{
    LineRead lr;
    std::string w;
    if (!readLine(line, lr, w)) {
        if (why) *why = w;
        return false;
    }
    if (!lr.item && !lr.product) {
        if (why) *why = "nothing to add";
        return false;
    }
    Graph next = g;
    if (lr.item) {
        if (Item* old = next.item(lr.item->name)) *old = *lr.item;
        else next.items.push_back(*lr.item);
    } else {
        bool found = false;
        for (Product& p : next.products)
            if (p.name == lr.product->name) {
                p = *lr.product;
                found = true;
            }
        if (!found) next.products.push_back(*lr.product);
    }
    const auto problems = validate(next);
    if (!problems.empty()) {
        if (why) *why = problems.front();
        return false;
    }
    g = std::move(next);
    return true;
}

bool removeNamed(Graph& g, const std::string& name, std::vector<std::string>* removed)
{
    std::set<std::string> gone;
    bool any = false;
    for (size_t i = 0; i < g.products.size(); ++i)
        if (g.products[i].name == name) {
            g.products.erase(g.products.begin() + long(i));
            if (removed) removed->push_back(name);
            return true;
        }
    if (g.indexOf(name) < 0) return false;
    gone.insert(name);
    std::vector<Item> keep;
    for (size_t i = 0; i < g.items.size(); ++i) {
        const Item& it = g.items[i];
        bool drop = gone.count(it.name) > 0;
        if (!drop) {
            // the step's mentions, base names only
            std::vector<std::string> mentions;
            for (const std::string& a : it.args)
                for (const std::string& n : exprNames(a)) mentions.push_back(splitEntry(n).first);
            for (const std::string& r : it.rules)
                if (auto c = r.find(':'); c != std::string::npos) mentions.push_back(splitEntry(r.substr(c + 1)).first);
            for (const std::string& m : mentions) drop = drop || gone.count(m) > 0;
        }
        if (drop) {
            gone.insert(it.name);
            any = true;
            if (removed) removed->push_back(it.name);
        } else
            keep.push_back(it);
    }
    g.items = std::move(keep);
    std::vector<Product> pk;
    for (const Product& p : g.products) {
        bool drop = false;
        for (const std::string& a : productArgs(p))
            for (const std::string& n : exprNames(a)) drop = drop || gone.count(splitEntry(n).first) > 0;
        if (drop) {
            if (removed) removed->push_back(p.name);
        } else
            pk.push_back(p);
    }
    g.products = std::move(pk);
    for (auto it = g.last.begin(); it != g.last.end();)
        it = gone.count(splitEntry(it->first).first) ? g.last.erase(it) : std::next(it);
    return any;
}

// ---------------------------------------------------------------- text form

std::string itemLine(const Item& it)
{
    std::string s = it.name + " = " + it.op;
    for (const std::string& a : it.args) s += " " + a;
    for (const std::string& r : it.rules) s += " " + r;
    if (!it.note.empty()) s += "  # " + it.note;
    return s;
}

std::string productLine(const Product& p)
{
    std::string s = p.name + ": " + p.kind;
    if (p.kind == "loop") {  // card 48A
        for (const std::string& part : p.parts) s += " " + part;
        return s;
    }
    if (p.kind != "segment") s += " " + p.on;
    if (p.kind != "circle") s += " from " + p.from + " to " + p.to;
    if (p.kind == "arc") s += " " + p.way;
    if (!p.arrayCentre.empty()) s += " array " + p.arrayCentre + " " + p.arrayCount;
    if (!p.mirror.empty()) s += " mirror " + p.mirror;
    if (!p.offsets.empty()) {
        s += " offsets ";
        for (size_t i = 0; i < p.offsets.size(); ++i) s += (i ? "," : "") + p.offsets[i];
        if (!p.keepCentre) s += " nocentre";
    }
    return s;
}

std::string toText(const Graph& g)
{
    std::string s;
    for (const Item& it : g.items) s += itemLine(it) + "\n";
    for (const Product& p : g.products) s += productLine(p) + "\n";
    return s;
}

std::optional<Graph> fromText(const std::string& text, const std::string& name, std::string* why)
{
    Graph g;
    g.name = name;
    std::istringstream in(text);
    int lineNo = 0;
    for (std::string line; std::getline(in, line);) {
        ++lineNo;
        // ';' also separates lines (one-line graphs typed on a command line)
        for (const std::string& part : [&] {
                 std::vector<std::string> v;
                 std::string cur;
                 for (char ch : line) {
                     if (ch == ';') {
                         v.push_back(cur);
                         cur.clear();
                     } else
                         cur += ch;
                 }
                 v.push_back(cur);
                 return v;
             }()) {
            LineRead lr;
            std::string w;
            if (!readLine(part, lr, w)) {
                if (why) *why = "line " + std::to_string(lineNo) + ": " + w;
                return std::nullopt;
            }
            if (lr.item) g.items.push_back(*lr.item);
            if (lr.product) g.products.push_back(*lr.product);
        }
    }
    const auto problems = validate(g);
    if (!problems.empty()) {
        if (why) *why = problems.front();
        return std::nullopt;
    }
    return g;
}

// ---------------------------------------------------------------- JSON

namespace {

json::Value strArray(const std::vector<std::string>& v)
{
    json::Value a = json::Value::array();
    for (const std::string& s : v) a.push(json::Value::string(s));
    return a;
}
std::vector<std::string> readStrings(const json::Value* v)
{
    std::vector<std::string> out;
    if (v && v->isArray())
        for (const json::Value& x : v->items)
            if (x.isString()) out.push_back(x.s);
            else if (x.isNumber()) out.push_back(fmt(x.n));
    return out;
}
json::Value nums(std::initializer_list<double> v)
{
    json::Value a = json::Value::array();
    for (double d : v) a.push(json::Value::number(std::fabs(d) < 1e-300 ? 0 : d));
    return a;
}
json::Value valueJson(const Value& v)
{
    json::Value o = json::Value::object();
    switch (v.kind) {
    case Value::Kind::Number: o.set("n", json::Value::number(v.number)); break;
    case Value::Kind::Point: o.set("p", nums({v.p.x, v.p.y})); break;
    case Value::Kind::Line: o.set("l", nums({v.p.x, v.p.y, v.dir.x, v.dir.y})); break;
    case Value::Kind::Circle: o.set("c", nums({v.p.x, v.p.y, v.r})); break;
    default: break;
    }
    return o;
}
std::optional<Value> valueFromJson(const json::Value& o)
{
    auto arr = [&](const char* k, size_t n) -> std::vector<double> {
        const json::Value* a = o.get(k);
        if (!a || !a->isArray() || a->items.size() != n) return {};
        std::vector<double> d;
        for (const auto& x : a->items) d.push_back(x.n);
        return d;
    };
    if (const json::Value* n = o.get("n"); n && n->isNumber()) return Value::num(n->n);
    if (auto d = arr("p", 2); !d.empty()) return Value::point({d[0], d[1]});
    if (auto d = arr("l", 4); !d.empty()) return Value::line({d[0], d[1]}, {d[2], d[3]});
    if (auto d = arr("c", 3); !d.empty()) return Value::circle({d[0], d[1]}, d[2]);
    return std::nullopt;
}
json::Value point3(const ON_3dPoint& p) { return nums({p.x, p.y, p.z}); }
json::Value vec3(const ON_3dVector& p) { return nums({p.x, p.y, p.z}); }
bool read3(const json::Value* a, double out[3])
{
    if (!a || !a->isArray() || a->items.size() != 3) return false;
    for (int i = 0; i < 3; ++i) out[i] = a->items[size_t(i)].n;
    return true;
}

}  // namespace

json::Value toJson(const Graph& g, bool withLast)
{
    json::Value o = json::Value::object();
    o.set("version", json::Value::number(1));
    o.set("name", json::Value::string(g.name));
    json::Value pl = json::Value::object();
    pl.set("origin", point3(g.plane.origin));
    pl.set("x", vec3(g.plane.xaxis));
    pl.set("y", vec3(g.plane.yaxis));
    o.set("plane", pl);
    json::Value items = json::Value::array();
    for (const Item& it : g.items) {
        json::Value x = json::Value::object();
        x.set("name", json::Value::string(it.name));
        x.set("op", json::Value::string(it.op));
        x.set("args", strArray(it.args));
        if (!it.rules.empty()) x.set("rules", strArray(it.rules));
        if (!it.note.empty()) x.set("note", json::Value::string(it.note));
        items.push(x);
    }
    o.set("items", items);
    json::Value prods = json::Value::array();
    for (const Product& p : g.products) {
        json::Value x = json::Value::object();
        x.set("name", json::Value::string(p.name));
        x.set("kind", json::Value::string(p.kind));
        if (!p.on.empty()) x.set("on", json::Value::string(p.on));
        if (!p.from.empty()) x.set("from", json::Value::string(p.from));
        if (!p.to.empty()) x.set("to", json::Value::string(p.to));
        if (p.kind == "arc") x.set("way", json::Value::string(p.way));
        if (!p.offsets.empty()) {
            x.set("offsets", strArray(p.offsets));
            if (!p.keepCentre) x.set("centre", json::Value::boolean(false));
        }
        if (!p.arrayCentre.empty()) {
            json::Value a = json::Value::object();
            a.set("centre", json::Value::string(p.arrayCentre));
            a.set("count", json::Value::string(p.arrayCount));
            x.set("array", a);
        }
        if (!p.mirror.empty()) x.set("mirror", json::Value::string(p.mirror));
        if (!p.parts.empty()) x.set("parts", strArray(p.parts));  // card 48A: a loop
        prods.push(x);
    }
    o.set("products", prods);
    if (withLast && !g.last.empty()) {
        json::Value l = json::Value::object();
        for (const auto& [k, v] : g.last) l.set(k, valueJson(v));
        o.set("last", l);
    }
    return o;
}

std::optional<Graph> fromJson(const json::Value& v, std::string* why)
{
    auto no = [&](const std::string& w) -> std::optional<Graph> {
        if (why) *why = w;
        return std::nullopt;
    };
    if (!v.isObject()) return no("a tracery graph is a JSON object");
    Graph g;
    g.name = v.str("name");
    if (const json::Value* pl = v.get("plane")) {
        double o[3], x[3], y[3];
        if (read3(pl->get("origin"), o) && read3(pl->get("x"), x) && read3(pl->get("y"), y)) {
            g.plane = ON_Plane(ON_3dPoint(o[0], o[1], o[2]), ON_3dVector(x[0], x[1], x[2]), ON_3dVector(y[0], y[1], y[2]));
            if (!g.plane.IsValid()) g.plane = ON_xy_plane;
        }
    }
    if (const json::Value* items = v.get("items"); items && items->isArray())
        for (const json::Value& x : items->items) {
            Item it;
            it.name = x.str("name");
            it.op = x.str("op");
            it.args = readStrings(x.get("args"));
            it.rules = readStrings(x.get("rules"));
            it.note = x.str("note");
            g.items.push_back(it);
        }
    if (const json::Value* prods = v.get("products"); prods && prods->isArray())
        for (const json::Value& x : prods->items) {
            Product p;
            p.name = x.str("name");
            p.kind = x.str("kind", "arc");
            p.on = x.str("on");
            p.from = x.str("from");
            p.to = x.str("to");
            p.way = x.str("way", "ccw");
            p.offsets = readStrings(x.get("offsets"));
            p.keepCentre = x.flag("centre", true);
            if (const json::Value* a = x.get("array")) {
                p.arrayCentre = a->str("centre");
                p.arrayCount = a->str("count");
                if (p.arrayCount.empty() && a->get("count") && a->get("count")->isNumber()) p.arrayCount = fmt(a->num("count"));
            }
            p.mirror = x.str("mirror");
            p.parts = readStrings(x.get("parts"));  // card 48A: a loop
            g.products.push_back(p);
        }
    if (const json::Value* l = v.get("last"); l && l->isObject())
        for (const auto& [k, x] : l->fields)
            if (auto val = valueFromJson(x)) g.last[k] = *val;
    const auto problems = validate(g);
    if (!problems.empty()) return no(problems.front());
    return g;
}

json::Value evaluationJson(const Graph& g, const Evaluation& e)
{
    json::Value o = json::Value::object();
    o.set("name", json::Value::string(g.name));
    o.set("ok", json::Value::boolean(e.ok()));
    if (!e.ok()) o.set("first_failure", json::Value::string(e.firstFailure));
    json::Value items = json::Value::array();
    for (size_t i = 0; i < e.items.size(); ++i) {
        const auto& [name, r] = e.items[i];
        json::Value x = json::Value::object();
        x.set("name", json::Value::string(name));
        if (i < g.items.size()) {
            x.set("line", json::Value::string(itemLine(g.items[i])));
            x.set("root", json::Value::boolean(g.items[i].root()));
        }
        x.set("status", json::Value::string(statusName(r.status)));
        if (!r.why.empty()) x.set("why", json::Value::string(r.why));
        if (r.value.kind != Value::Kind::None) {
            x.set("kind", json::Value::string(kindName(r.value.kind)));
            x.set("value", valueJson(r.value));
        }
        if (r.stale) x.set("stale", json::Value::boolean(true));
        if (r.entries.size() > 1) {
            json::Value en = json::Value::array();
            for (const Value& v : r.entries) en.push(valueJson(v));
            x.set("entries", en);
        }
        if (r.solutions > 1) x.set("solutions", json::Value::number(r.solutions));
        if (!r.choice.empty()) x.set("choice", json::Value::string(r.choice));
        if (r.ambiguous) x.set("ambiguous", json::Value::boolean(true));
        items.push(x);
    }
    o.set("items", items);
    json::Value prods = json::Value::array();
    for (size_t i = 0; i < e.products.size(); ++i) {
        const ProductResult& p = e.products[i];
        json::Value x = json::Value::object();
        x.set("name", json::Value::string(p.name));
        if (i < g.products.size()) x.set("line", json::Value::string(productLine(g.products[i])));
        x.set("status", json::Value::string(statusName(p.status)));
        if (!p.why.empty()) x.set("why", json::Value::string(p.why));
        json::Value cs = json::Value::array();
        std::function<json::Value(const ProductCurve&)> curveJson = [&](const ProductCurve& c) {
            json::Value y = json::Value::object();
            y.set("key", json::Value::string(c.key));
            if (!c.parts.empty()) {  // card 48A: a loop
                y.set("kind", json::Value::string("loop"));
                json::Value ps = json::Value::array();
                for (const ProductCurve& q : c.parts) ps.push(curveJson(q));
                y.set("parts", ps);
            } else if (c.isArc) {
                y.set("kind", json::Value::string(c.full ? "circle" : "arc"));
                y.set("centre", nums({c.c.x, c.c.y}));
                y.set("radius", json::Value::number(c.r));
                if (!c.full) {
                    y.set("start_deg", json::Value::number(c.a0 * 180 / kPi));
                    y.set("sweep_deg", json::Value::number(c.sweep * 180 / kPi));
                }
            } else {
                y.set("kind", json::Value::string("segment"));
                y.set("from", nums({c.p0.x, c.p0.y}));
                y.set("to", nums({c.p1.x, c.p1.y}));
            }
            return y;
        };
        for (const ProductCurve& c : p.curves) cs.push(curveJson(c));
        x.set("curves", cs);
        prods.push(x);
    }
    o.set("products", prods);
    return o;
}

// ---------------------------------------------------------------- output

ON_NurbsCurve toNurbs(const Graph& g, const ProductCurve& c)
{
    ON_NurbsCurve nc;
    if (!c.parts.empty()) {  // card 48A: a loop, one closed curve (pieces met exactly)
        ON_PolyCurve pc;
        ON_3dPoint start = ON_3dPoint::UnsetPoint;
        for (size_t i = 0; i < c.parts.size(); ++i) {
            ON_NurbsCurve* piece = new ON_NurbsCurve(toNurbs(g, c.parts[i]));
            if (i == 0) start = piece->PointAtStart();
            else piece->SetStartPoint(pc.PointAtEnd());
            if (i + 1 == c.parts.size()) piece->SetEndPoint(start);
            pc.Append(piece);
        }
        pc.GetNurbForm(nc);
        return nc;
    }
    if (c.isArc) {
        const ON_Plane pl(g.plane.PointAt(c.c.x, c.c.y), g.plane.xaxis, g.plane.yaxis);
        const ON_Circle circle(pl, c.r);
        if (c.full) {
            // start where the arc starts
            ON_Arc arc(circle, ON_Interval(c.a0, c.a0 + 2 * kPi));
            ON_ArcCurve(arc).GetNurbForm(nc);
            if (c.sweep < 0) nc.Reverse();
            return nc;
        }
        const double lo = std::min(c.a0, c.a0 + c.sweep), hi = std::max(c.a0, c.a0 + c.sweep);
        ON_Arc arc(circle, ON_Interval(lo, hi));
        ON_ArcCurve(arc).GetNurbForm(nc);
        if (c.sweep < 0) nc.Reverse();
        return nc;
    }
    ON_LineCurve(g.plane.PointAt(c.p0.x, c.p0.y), g.plane.PointAt(c.p1.x, c.p1.y)).GetNurbForm(nc);
    return nc;
}

std::string drawingSvg(const Graph& g, const Evaluation& e, int size, bool construction)
{
    (void)g;
    // the extent: points, circles, product curves
    double x0 = 1e300, y0 = 1e300, x1 = -1e300, y1 = -1e300;
    auto grow = [&](Vec2 p, double r = 0) {
        x0 = std::min(x0, p.x - r);
        y0 = std::min(y0, p.y - r);
        x1 = std::max(x1, p.x + r);
        y1 = std::max(y1, p.y + r);
    };
    auto each = [&](auto fn) {
        for (const auto& [name, r] : e.items) {
            if (r.entries.size() > 1)
                for (size_t k = 0; k < r.entries.size(); ++k) fn(name + "." + std::to_string(k), r, r.entries[k], k == 0);
            else
                fn(name, r, r.value, true);
        }
    };
    each([&](const std::string&, const ItemResult&, const Value& v, bool) {
        if (v.kind == Value::Kind::Point) grow(v.p);
        if (v.kind == Value::Kind::Circle) grow(v.p, v.r);
    });
    for (const ProductResult& p : e.products)
        for (const ProductCurve& c : p.curves) {
            if (c.isArc) grow(c.c, c.r);
            else {
                grow(c.p0);
                grow(c.p1);
            }
            for (const ProductCurve& q : c.parts) {  // card 48A: a loop's pieces
                if (q.isArc) grow(q.c, q.r);
                else {
                    grow(q.p0);
                    grow(q.p1);
                }
            }
        }
    if (x0 > x1) {
        x0 = y0 = -1;
        x1 = y1 = 1;
    }
    const double w = std::max(x1 - x0, y1 - y0) * 1.12 + 1e-9;
    const double cx = (x0 + x1) / 2, cy = (y0 + y1) / 2;
    const double s = size / w;
    auto X = [&](double x) { return size / 2.0 + (x - cx) * s; };
    auto Y = [&](double y) { return size / 2.0 - (y - cy) * s; };
    std::ostringstream o;
    o.setf(std::ios::fixed);
    o.precision(2);
    o << "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"" << size << "\" height=\"" << size << "\" viewBox=\"0 0 " << size << " " << size
      << "\">\n<rect width=\"100%\" height=\"100%\" fill=\"#fbfaf6\"/>\n";
    auto colour = [&](const ItemResult& r) {
        return r.status == Status::Ok ? "#8a8578" : r.status == Status::Blocked ? "#c9c6bd" : "#d23c2a";
    };
    if (construction) {
        each([&](const std::string&, const ItemResult& r, const Value& v, bool) {
            if (v.kind == Value::Kind::Circle)
                o << "<circle cx=\"" << X(v.p.x) << "\" cy=\"" << Y(v.p.y) << "\" r=\"" << v.r * s << "\" fill=\"none\" stroke=\"" << colour(r)
                  << "\" stroke-width=\"0.7\" stroke-dasharray=\"4 3\"/>\n";
            if (v.kind == Value::Kind::Line) {
                const double L = w;
                const Vec2 a = v.p - v.dir * L * 2, b = v.p + v.dir * L * 2;
                o << "<line x1=\"" << X(a.x) << "\" y1=\"" << Y(a.y) << "\" x2=\"" << X(b.x) << "\" y2=\"" << Y(b.y) << "\" stroke=\"" << colour(r)
                  << "\" stroke-width=\"0.5\" stroke-dasharray=\"7 3 1 3\"/>\n";
            }
        });
    }
    std::vector<ProductCurve> drawn;  // card 48A: a loop drawn as its pieces
    for (const ProductResult& p : e.products)
        for (const ProductCurve& c : p.curves) {
            if (c.parts.empty()) drawn.push_back(c);
            for (const ProductCurve& q : c.parts) drawn.push_back(q);
        }
    for (const ProductCurve& c : drawn) {
            const bool centre = c.key.find("/o") == std::string::npos;
            const char* stroke = "#1d1b18";
            const double sw = centre ? 2.2 : 1.2;
            if (c.isArc && c.full)
                o << "<circle cx=\"" << X(c.c.x) << "\" cy=\"" << Y(c.c.y) << "\" r=\"" << c.r * s << "\" fill=\"none\" stroke=\"" << stroke
                  << "\" stroke-width=\"" << sw << "\"/>\n";
            else if (c.isArc) {
                const Vec2 a{c.c.x + c.r * std::cos(c.a0), c.c.y + c.r * std::sin(c.a0)};
                const Vec2 b{c.c.x + c.r * std::cos(c.a0 + c.sweep), c.c.y + c.r * std::sin(c.a0 + c.sweep)};
                const int large = std::fabs(c.sweep) > kPi ? 1 : 0;
                const int sweepFlag = c.sweep > 0 ? 0 : 1;  // y is flipped
                o << "<path d=\"M " << X(a.x) << " " << Y(a.y) << " A " << c.r * s << " " << c.r * s << " 0 " << large << " " << sweepFlag << " "
                  << X(b.x) << " " << Y(b.y) << "\" fill=\"none\" stroke=\"" << stroke << "\" stroke-width=\"" << sw << "\" stroke-linecap=\"round\"/>\n";
            } else
                o << "<line x1=\"" << X(c.p0.x) << "\" y1=\"" << Y(c.p0.y) << "\" x2=\"" << X(c.p1.x) << "\" y2=\"" << Y(c.p1.y) << "\" stroke=\"" << stroke
                  << "\" stroke-width=\"" << sw << "\" stroke-linecap=\"round\"/>\n";
        }
    if (construction) {
        each([&](const std::string& name, const ItemResult& r, const Value& v, bool) {
            Vec2 at;
            if (v.kind == Value::Kind::Point) at = v.p;
            else if (v.kind == Value::Kind::Circle) at = v.p;
            else return;
            const char* col = r.status == Status::Ok ? "#3a3833" : colour(r);
            if (v.kind == Value::Kind::Circle)
                o << "<path d=\"M " << X(at.x) - 4 << " " << Y(at.y) << " h 8 M " << X(at.x) << " " << Y(at.y) - 4 << " v 8\" stroke=\"" << col
                  << "\" stroke-width=\"0.8\"/>\n";
            else
                o << "<circle cx=\"" << X(at.x) << "\" cy=\"" << Y(at.y) << "\" r=\"2\" fill=\"" << col << "\"/>\n";
            if (v.kind == Value::Kind::Circle) at = at + Vec2{v.r * 0.7071, v.r * 0.7071};  // a circle named on its rim
            o << "<text x=\"" << X(at.x) + 4 << "\" y=\"" << Y(at.y) - 4 << "\" font-family=\"Georgia, serif\" font-style=\"italic\" font-size=\"11\" fill=\""
              << col << "\">" << name << "</text>\n";
        });
    }
    o << "</svg>\n";
    return o.str();
}

// ---------------------------------------------------------------- examples

std::vector<std::string> exampleNames() { return {"trefoil", "foils", "pointed"}; }

std::optional<Graph> example(const std::string& name)
{
    std::string text;
    if (name == "trefoil" || name == "foils") {
        text = std::string(name == "trefoil" ? "n = number 3  # foils\n" : "n = number 6  # foils\n") +
               "R = number 100  # the outer circle's radius\n"
               "w = number 6  # bar width\n"
               "O = point 0 0\n"
               "Outer = circle O R\n"
               "A = polar O R 90  # the top of the circle\n"
               "Axis = line O A\n"
               "M1 = rotate Axis O -180/n  # the lines between the foils\n"
               "M2 = rotate Axis O 180/n\n"
               "F = tangent Outer M1 M2 in:Outer near:A  # the top foil: inside the circle, touching both lines\n"
               "Fs = array F O n\n"
               "T = touch Fs.0 Fs.1  # where the top foil touches its left neighbour\n"
               "T' = mirror T Axis\n"
               "outer: circle Outer offsets -w/2,w/2 nocentre\n"
               "foil: arc Fs.0 from T' to T long array O n offsets -w/2,w/2\n";
    } else if (name == "pointed") {
        text = "b = number 100  # the span\n"
               "A = point 0 0\n"
               "B = xy b 0\n"
               "CA = circle A b\n"
               "CB = circle B b\n"
               "Apex = meet CA CB up  # equilateral: the arcs struck from each springing\n"
               "west: arc CB from A to Apex short\n"
               "east: arc CA from Apex to B short\n"
               "base: segment A B\n";
    } else
        return std::nullopt;
    auto g = fromText(text, name);
    return g;
}

}  // namespace dn::tracery
