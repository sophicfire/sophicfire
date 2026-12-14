// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 47F (docs/commands/tracery.md section 17): the four-stage spec and the relations, for AI clients.
#include "core/TraceryAi.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <map>
#include <numeric>
#include <set>
#include <sstream>

#include "core/Document.h"
#include "core/TraceryDesign.h"
#include "core/TraceryDoc.h"
#include "core/TraceryPattern.h"
#include "core/TraceryPlate.h"
#include "core/TracerySolid.h"
#include "core/nodes/Json.h"

namespace dn::tracery {

namespace {

constexpr double kPi = 3.14159265358979323846;

double dist(Vec2 a, Vec2 b) { return std::hypot(a.x - b.x, a.y - b.y); }

std::string num(double v)
{
    std::ostringstream o;
    o.precision(6);
    o << v;
    return o.str();
}

std::optional<Value> valueOf(const Evaluation& e, const std::string& n)
{
    const size_t dot = n.find('.');
    const ItemResult* r = e.item(n.substr(0, dot));
    if (!r) return std::nullopt;
    if (dot != std::string::npos) {
        const int k = std::atoi(n.c_str() + dot + 1);
        if (k >= 0 && size_t(k) < r->entries.size()) return r->entries[size_t(k)];
        return std::nullopt;
    }
    return r->entries.size() > 1 ? r->entries[0] : r->value;
}

// How far circle `a` is from touching `b` (a circle, line or point), and how it touches.
std::pair<double, std::string> touchError(const Value& a, const Value& b)
{
    if (b.kind == Value::Kind::Circle) {
        const double d = dist(a.p, b.p);
        const double ext = std::fabs(d - (a.r + b.r)), inn = std::fabs(d - std::fabs(a.r - b.r));
        return ext <= inn ? std::make_pair(ext, std::string("external")) : std::make_pair(inn, std::string("internal"));
    }
    if (b.kind == Value::Kind::Line) {
        const double t = (a.p.x - b.p.x) * b.dir.x + (a.p.y - b.p.y) * b.dir.y;
        const Vec2 foot{b.p.x + b.dir.x * t, b.p.y + b.dir.y * t};
        return {std::fabs(dist(a.p, foot) - a.r), "line"};
    }
    if (b.kind == Value::Kind::Point) return {std::fabs(dist(a.p, b.p) - a.r), "point"};
    return {0, ""};
}

std::vector<ProductCurve> rotated(const std::vector<ProductCurve>& v, const Affine2& t)
{
    std::vector<ProductCurve> o;
    o.reserve(v.size());
    for (const ProductCurve& c : v) o.push_back(transformCurve(c, t));
    return o;
}

// The largest distance of a's sample points from b (and back).
double setDeviation(const std::vector<ProductCurve>& a, const std::vector<ProductCurve>& b)
{
    double worst = 0;
    auto one = [&](const std::vector<ProductCurve>& x, const std::vector<ProductCurve>& y) {
        for (const ProductCurve& c : x)
            for (int k = 0; k <= 4; ++k) {
                const Vec2 p = c.isArc ? Vec2{c.c.x + c.r * std::cos(c.a0 + c.sweep * k / 4), c.c.y + c.r * std::sin(c.a0 + c.sweep * k / 4)}
                                       : Vec2{c.p0.x + (c.p1.x - c.p0.x) * k / 4, c.p0.y + (c.p1.y - c.p0.y) * k / 4};
                double best = 1e300;
                for (const ProductCurve& d : y) best = std::min(best, distanceToCurve(d, p));
                worst = std::max(worst, best);
            }
    };
    one(a, b);
    one(b, a);
    return worst;
}

Affine2 mirrorAcross(Vec2 c, double theta)
{
    // across the line through c at angle theta: move c to the origin, turn the line onto x, flip y, back
    return Affine2::translation(-c.x, -c.y).then(Affine2::rotation(-theta)).then(Affine2::mirrorY()).then(Affine2::rotation(theta)).then(
        Affine2::translation(c.x, c.y));
}

void flattenFaces(const std::vector<RegionFace>& faces, std::vector<BarLoop>& loops)
{
    for (const RegionFace& f : faces) {
        loops.push_back(f.outer);
        for (const BarLoop& h : f.holes) loops.push_back(h);
    }
}

double rootValue(const Graph& g, const std::string& n, double dflt)
{
    const Item* it = g.item(n);
    if (!it || it->op != "number" || it->args.empty()) return dflt;
    char* end = nullptr;
    const double v = std::strtod(it->args[0].c_str(), &end);
    return end != it->args[0].c_str() ? v : dflt;
}

// ---- what a name stands for, and what lies downstream of it
struct Chain {
    std::string graph;
    bool design = false;
    std::string pattern, solid;              // the name's own (when it is one or comes from one)
    std::string solidSource;                 // the solid's source (a design or a pattern)
    std::vector<std::string> patterns, solids;  // everything made from the graph (downstream)
    std::string why;
};

Chain chainOf(const Document& doc, const std::string& name)
{
    Chain c;
    if (auto s = loadSolid(doc, name)) {
        c.solid = name;
        c.solidSource = s->first;
        if (auto p = loadPattern(doc, s->first)) c.pattern = s->first, c.graph = p->cell;
        else c.graph = s->first;
    } else if (auto p = loadPattern(doc, name)) {
        c.pattern = name;
        c.graph = p->cell;
    } else if (loadGraph(doc, name)) {
        c.graph = name;
    } else {
        c.why = "no tracery graph, design, pattern or solid named " + name;
        return c;
    }
    if (!loadGraph(doc, c.graph)) {
        c.why = name + ": its graph " + c.graph + " is not there";
        return c;
    }
    c.design = barsOf(doc, c.graph) != 0;
    for (const std::string& p : patternNames(doc))
        if (auto s = loadPattern(doc, p); s && s->cell == c.graph) c.patterns.push_back(p);
    for (const std::string& s : solidNames(doc))
        if (auto l = loadSolid(doc, s)) {
            const bool fromGraph = l->first == c.graph;
            const bool fromPattern = std::find(c.patterns.begin(), c.patterns.end(), l->first) != c.patterns.end();
            if (fromGraph || fromPattern) c.solids.push_back(s);
        }
    return c;
}

// Each stage's objects' geometry, as one number (to tell what was made again).
std::map<std::string, ON__UINT32> stageCrcs(const Document& doc, const Chain& c)
{
    std::map<std::string, ON__UINT32> out;
    auto crc = [&](const std::vector<ObjectId>& ids) {
        ON__UINT32 v = 0;
        for (ObjectId id : ids)
            if (const Object* o = doc.find(id); o && o->geometry) v = o->geometry->DataCRC(v + ON__UINT32(id));
        return v;
    };
    std::vector<ObjectId> g;
    for (const auto& [id, k] : productObjects(doc, c.graph)) g.push_back(id);
    out["graph:" + c.graph] = crc(g);
    if (c.design) out["design:" + c.graph] = crc({barsOf(doc, c.graph)});
    for (const std::string& p : c.patterns) {
        std::vector<ObjectId> ids;
        for (const auto& [id, k] : patternObjects(doc, p)) ids.push_back(id);
        out["pattern:" + p] = crc(ids);
    }
    for (const std::string& s : c.solids) out["solid:" + s] = crc({solidObject(doc, s)});
    return out;
}

json::Value strings(const std::vector<std::string>& v)
{
    json::Value a = json::Value::array();
    for (const std::string& s : v) a.push(json::Value::string(s));
    return a;
}

json::Value designJson(const MotifSpec& s)
{
    using json::Value;
    Value o = Value::object();
    for (const auto& [k, v] : specValues(s)) {
        if (k == "frame") o.set(k, Value::string(s.frame));
        else if (k == "motif") o.set(k, Value::string(s.motif));
        else if (k == "arch") o.set(k, Value::string(s.arch));
        else if (k == "cusps") o.set(k, Value::boolean(s.cusps));
        else o.set(k, Value::number(v));
    }
    return o;
}

}  // namespace

// ---------------------------------------------------------------- relations

std::vector<TangencyCheck> checkTangencies(const Graph& g, const Evaluation& e, double tol)
{
    std::vector<TangencyCheck> out;
    for (const Item& it : g.items) {
        const ItemResult* r = e.item(it.name);
        if (!r || r->status != Status::Ok) continue;
        if (it.op == "touch" && it.args.size() >= 2) {
            auto a = valueOf(e, it.args[0]), b = valueOf(e, it.args[1]);
            if (!a || !b || a->kind != Value::Kind::Circle) continue;
            const auto [err, kind] = touchError(*a, *b);
            out.push_back({it.name, it.args[0] + " and " + it.args[1], kind, err, err <= tol});
        } else if ((it.op == "tangent" || it.op == "touching") && r->value.kind == Value::Kind::Circle) {
            for (size_t k = it.op == "touching" ? 1 : 0; k < std::min<size_t>(it.args.size(), 3); ++k) {
                auto b = valueOf(e, it.args[k]);
                if (!b || b->kind == Value::Kind::Number) continue;  // a radius
                const auto [err, kind] = touchError(r->value, *b);
                out.push_back({it.name, it.args[k], kind, err, err <= tol});
            }
        } else if (it.op == "arcto" && it.args.size() >= 3 && r->value.kind == Value::Kind::Circle) {
            auto p = valueOf(e, it.args[0]), l = valueOf(e, it.args[1]);
            if (!p || !l || p->kind != Value::Kind::Point || l->kind != Value::Kind::Line) continue;
            // tangent at P to L's direction: the radius to P square to it
            const double rx = p->p.x - r->value.p.x, ry = p->p.y - r->value.p.y;
            const double err = std::fabs(rx * l->dir.x + ry * l->dir.y);
            out.push_back({it.name, it.args[1] + " at " + it.args[0], "line", err, err <= tol});
        }
    }
    return out;
}

SymmetryCheck checkSymmetry(const Graph& g, const Evaluation& e, double tol)
{
    SymmetryCheck s;
    const std::vector<ProductCurve> sk = skeletonOf(e);
    if (sk.empty()) return s;
    // the centre: the products' array centre when they have one, else the middle of the centre lines
    // the order the products claim for the whole: every centre line product an array about one centre (or circles
    // round it); a product that is not (a window's lights) makes no claim for the whole
    bool centred = false, claimable = true;
    std::vector<int> counts;
    for (const Product& p : g.products) {
        if (p.name.rfind("c_", 0) == 0) continue;
        if (!p.arrayCentre.empty() && !p.arrayCount.empty()) {
            auto c = valueOf(e, p.arrayCentre);
            auto n = evalExpr(p.arrayCount, [&](const std::string& nm) { return valueOf(e, nm); });
            if (!c || c->kind != Value::Kind::Point || !n) {
                claimable = false;
                counts.push_back(0);
                continue;
            }
            if (!centred) s.centre = c->p, centred = true;
            else if (dist(c->p, s.centre) > tol) claimable = false;
            counts.push_back(int(std::lround(*n)));
        } else
            counts.push_back(-1);  // looked at once the centre is known
    }
    if (centred && claimable) {
        size_t k = 0;
        for (const Product& p : g.products) {
            if (p.name.rfind("c_", 0) == 0) continue;
            if (counts[k++] >= 0) continue;
            const ProductResult* pr = e.product(p.name);
            if (!pr) continue;
            for (const ProductCurve& c : pr->curves)
                if (!(c.isArc && c.full && dist(c.c, s.centre) <= tol)) claimable = false;
        }
        int gcd = 0;
        for (int n : counts)
            if (n > 0) gcd = std::gcd(gcd, n);
        if (claimable && gcd > 1) s.claimed = gcd;
    }
    if (!centred) {
        const Box2 b = boxOf(sk);
        s.centre = {(b.x0 + b.x1) / 2, (b.y0 + b.y1) / 2};
    }
    for (int n = 24; n >= 2; --n)
        if (setDeviation(sk, rotated(sk, Affine2::rotation(2 * kPi / n, s.centre))) <= tol) {
            s.order = n;
            break;
        }
    if (s.claimed > 1) {
        s.error = setDeviation(sk, rotated(sk, Affine2::rotation(2 * kPi / s.claimed, s.centre)));
        s.holds = s.error <= tol;
    }
    // mirror axes: through the centre and each curve's centre or middle, and their perpendiculars, and x and y
    std::vector<double> cand = {0, kPi / 2};
    for (const ProductCurve& c : sk) {
        const Vec2 m = c.isArc ? (c.full || dist(c.c, s.centre) > tol ? c.c
                                                                       : Vec2{c.c.x + c.r * std::cos(c.a0 + c.sweep / 2), c.c.y + c.r * std::sin(c.a0 + c.sweep / 2)})
                               : Vec2{(c.p0.x + c.p1.x) / 2, (c.p0.y + c.p1.y) / 2};
        if (dist(m, s.centre) > tol) cand.push_back(std::atan2(m.y - s.centre.y, m.x - s.centre.x));
    }
    if (cand.size() > 64) cand.resize(64);
    // the axes of a dihedral group lie every 180/n degrees: from the first candidate, the half steps between too
    if (s.order > 1) {
        const std::vector<double> bases = cand.size() > 2 ? std::vector<double>{cand[0], cand[2]} : std::vector<double>{cand[0]};
        for (double b : bases)
            for (int k = 1; k < 2 * s.order; ++k) cand.push_back(b + k * kPi / (2 * s.order));
    }
    std::vector<double> axes;
    for (double a0 : cand)
        for (double a : {a0, a0 + kPi / 2}) {
            a = std::fmod(a, kPi);
            if (a < 0) a += kPi;
            bool seen = false;
            for (double b : axes) seen = seen || std::fabs(b - a) < 1e-6 || std::fabs(std::fabs(b - a) - kPi) < 1e-6;
            if (seen) continue;
            if (setDeviation(sk, rotated(sk, mirrorAcross(s.centre, a))) <= tol) axes.push_back(a);
            if (axes.size() >= 48) break;
        }
    s.mirrors = int(axes.size());
    return s;
}

BarCheck checkBars(const std::vector<ProductCurve>& sk, const std::vector<double>& hw, const std::vector<BarLoop>& loops, double tol, bool flush)
{
    BarCheck b;
    if (sk.empty() || loops.empty() || hw.size() != sk.size()) return b;
    for (double h : hw) b.width = std::max(b.width, 2 * h);
    double lo = 1e300, hi = -1e300;
    const int per = loops.size() > 400 ? 4 : 10;
    for (const BarLoop& l : loops)
        for (const ProductCurve& c : l.edges)
            for (int k = 1; k < per; ++k) {  // inside each edge (the corners are mitres)
                const double t = double(k) / per;
                const Vec2 p = c.isArc ? Vec2{c.c.x + c.r * std::cos(c.a0 + c.sweep * t), c.c.y + c.r * std::sin(c.a0 + c.sweep * t)}
                                       : Vec2{c.p0.x + (c.p1.x - c.p0.x) * t, c.p0.y + (c.p1.y - c.p0.y) * t};
                double dev = 1e300;
                size_t which = 0;
                for (size_t i = 0; i < sk.size(); ++i) {
                    const double d = distanceToCurve(sk[i], p) - hw[i];
                    if (d < dev) dev = d, which = i;
                }
                (void)which;
                lo = std::min(lo, dev), hi = std::max(hi, dev);
                ++b.samples;
            }
    if (b.samples == 0) return b;
    b.narrowest = b.width + 2 * std::min(0.0, lo);
    b.worst = std::max(0.0, -lo);
    b.wider = flush ? 0.0 : std::max(0.0, hi);
    // an edge closer to its centre line than the half width makes the bar too thin: that fails. One farther off (where an
    // opening too small for the bar was used up, a mitre's corner, Cut's flush edge) only leaves the bar wider: said
    b.holds = lo >= -tol;
    return b;
}

json::Value relationsCall(const Document& doc, const std::string& name0, double tol, std::string& why, ObjectId id)
{
    using json::Value;
    std::string name = name0;
    if (name.empty() && id) name = traceryNameOf(doc, id);
    if (name.empty()) {
        why = id ? "object " + std::to_string(id) + " is not part of a tracery graph, design, pattern or solid" : "say which tracery (a graph, design, pattern or solid)";
        return Value();
    }
    const Chain c = chainOf(doc, name);
    if (!c.why.empty()) {
        why = c.why;
        return Value();
    }
    auto g = loadGraph(doc, c.graph);
    const Evaluation e = evaluate(*g);
    if (!(tol > 0)) tol = 10 * doc.absoluteTolerance();
    Value o = Value::object();
    o.set("name", Value::string(name));
    o.set("kind", Value::string(!c.solid.empty() ? "solid" : !c.pattern.empty() ? "pattern" : c.design ? "design" : "graph"));
    o.set("graph", Value::string(c.graph));
    o.set("tol", Value::number(tol));
    std::ostringstream sum;
    bool all = e.ok();
    if (!e.ok()) sum << "step " << e.firstFailure << " failed; ";
    // tangency
    const std::vector<TangencyCheck> tc = checkTangencies(*g, e, tol);
    Value t = Value::object();
    int holding = 0;
    double worst = 0;
    Value steps = Value::array();
    for (const TangencyCheck& x : tc) {
        holding += x.holds ? 1 : 0;
        worst = std::max(worst, x.error);
        Value r = Value::object();
        r.set("step", Value::string(x.step));
        r.set("with", Value::string(x.with));
        r.set("kind", Value::string(x.kind));
        r.set("error", Value::number(x.error));
        r.set("holds", Value::boolean(x.holds));
        steps.push(r);
    }
    t.set("count", Value::number(double(tc.size())));
    t.set("holding", Value::number(holding));
    t.set("worst", Value::number(worst));
    t.set("holds", Value::boolean(holding == int(tc.size())));
    t.set("steps", steps);
    o.set("tangency", t);
    all = all && holding == int(tc.size());
    sum << "tangency: " << holding << " of " << tc.size() << " hold (worst " << num(worst) << ")";
    // symmetry
    const SymmetryCheck sy = checkSymmetry(*g, e, tol);
    Value s = Value::object();
    s.set("centre", Value::array({Value::number(sy.centre.x), Value::number(sy.centre.y)}));
    s.set("order", Value::number(sy.order));
    s.set("claimed", Value::number(sy.claimed));
    s.set("mirrors", Value::number(sy.mirrors));
    s.set("group", Value::string((sy.mirrors > 0 ? "D" : "C") + std::to_string(sy.order)));
    s.set("error", Value::number(sy.error));
    s.set("holds", Value::boolean(sy.holds));
    o.set("symmetry", s);
    all = all && sy.holds;
    sum << "; symmetry " << (sy.mirrors > 0 ? "D" : "C") << sy.order;
    if (sy.claimed > 1) sum << " (claimed " << sy.claimed << (sy.holds ? ", holds" : ", does NOT hold: off by " + num(sy.error)) << ")";
    if (sy.mirrors > 0) sum << ", " << sy.mirrors << " mirror axes";
    // bars: of the name's own source (a solid's source, the pattern, the design), or a plain graph's root w
    const std::string srcName = !c.solid.empty() ? c.solidSource : !c.pattern.empty() ? c.pattern : c.design ? c.graph : "";
    BarCheck bc;
    bool haveBars = false;
    if (!srcName.empty()) {
        const SolidSource src = solidSource(doc, srcName);
        if (src.ok()) {
            std::vector<BarLoop> loops;
            flattenFaces(sourceFaces(src), loops);
            bc = checkBars(src.skeleton, src.halfWidths, loops, tol, src.flush);
            haveBars = bc.samples > 0;
            if (c.design && srcName == c.graph) {
                std::string w;
                BarRegions r;
                makeBars(*g, e, doc.absoluteTolerance(), w, &r);
                bc.vanished = r.vanished;
            }
        }
    } else if (const double w = rootValue(*g, "w", 0); w > 0) {
        const std::vector<ProductCurve> sk = skeletonOf(e);
        const BarRegions r = trimBars(sk, w, 1);
        if (r.ok()) {
            std::vector<BarLoop> loops = r.outer;
            if (!r.openings.empty()) loops.insert(loops.end(), r.openings[0].begin(), r.openings[0].end());
            bc = checkBars(sk, std::vector<double>(sk.size(), w / 2), loops, tol);
            bc.vanished = r.vanished;
            haveBars = bc.samples > 0;
        }
    }
    if (haveBars) {
        Value b = Value::object();
        b.set("width", Value::number(bc.width));
        b.set("narrowest", Value::number(bc.narrowest));
        b.set("worst", Value::number(bc.worst));
        b.set("wider", Value::number(bc.wider));
        b.set("samples", Value::number(bc.samples));
        b.set("vanished", Value::number(bc.vanished));
        b.set("holds", Value::boolean(bc.holds));
        o.set("bars", b);
        all = all && bc.holds;
        sum << "; bars " << num(bc.width) << " wide: " << (bc.holds ? "hold" : "do NOT hold") << " (narrowest " << num(bc.narrowest);
        if (bc.wider > tol) sum << "; wider by up to " << num(2 * bc.wider) << " where an edge was used up";
        sum << ")";
        if (bc.vanished) sum << ", " << bc.vanished << " openings too small for the bar";
    } else
        sum << "; no bars to check";
    o.set("holds", Value::boolean(all));
    o.set("summary", Value::string(sum.str()));
    return o;
}

// ---------------------------------------------------------------- the four-stage spec

json::Value specJson(const Document& doc, const std::string& name, std::string& why)
{
    using json::Value;
    const Chain c = chainOf(doc, name);
    if (!c.why.empty()) {
        why = c.why;
        return Value();
    }
    auto g = loadGraph(doc, c.graph);
    const Evaluation e = evaluate(*g);
    Value o = Value::object();
    o.set("name", Value::string(name));
    std::vector<std::string> chain = {c.graph};
    if (c.design) chain.push_back("design");
    if (!c.pattern.empty()) chain.push_back(c.pattern);
    if (!c.solid.empty()) chain.push_back(c.solid);
    o.set("chain", strings(chain));
    Value gv = Value::object();
    gv.set("name", Value::string(c.graph));
    gv.set("ok", Value::boolean(e.ok()));
    if (!e.ok()) gv.set("first_failure", Value::string(e.firstFailure));
    Value roots = Value::object();
    for (const Item& it : g->items)
        if (it.root()) {
            if (it.op == "number" && !it.args.empty()) roots.set(it.name, Value::number(std::atof(it.args[0].c_str())));
            else if (it.args.size() >= 2) roots.set(it.name, Value::array({Value::number(std::atof(it.args[0].c_str())), Value::number(std::atof(it.args[1].c_str()))}));
        }
    gv.set("roots", roots);
    gv.set("steps", Value::number(double(g->items.size())));
    gv.set("products", Value::number(double(g->products.size())));
    gv.set("text", Value::string(toText(*g)));
    o.set("graph", gv);
    if (c.design)
        if (auto sp = specOf(*g)) o.set("design", designJson(*sp));
    if (!c.pattern.empty())
        if (auto p = loadPattern(doc, c.pattern)) {
            Value pv = patternJson(*p);
            pv.set("name", Value::string(c.pattern));
            o.set("pattern", pv);
        }
    if (!c.solid.empty())
        if (auto s = loadSolid(doc, c.solid)) {
            Value sv = solidJson(s->second);
            sv.set("name", Value::string(c.solid));
            sv.set("source", Value::string(s->first));
            o.set("solid", sv);
        }
    Value down = Value::object();
    down.set("patterns", strings(c.patterns));
    down.set("solids", strings(c.solids));
    o.set("downstream", down);
    return o;
}

json::Value setSpecCall(Document& doc, const std::string& name, const json::Value& data, std::string& why)
{
    using json::Value;
    const Chain c = chainOf(doc, name);
    if (!c.why.empty()) {
        why = c.why;
        return Value();
    }
    if (!data.isObject()) {
        why = "setSpec takes {roots, lines, design, pattern | field | cut | map, solid}";
        return Value();
    }
    std::vector<std::string> changed;
    for (const auto& [k, v] : data.fields)
        if (k != "roots" && k != "lines" && k != "design" && k != "pattern" && k != "field" && k != "cut" && k != "map" && k != "solid") {
            why = "setSpec: no stage '" + k + "' (roots, lines, design, pattern, field, cut, map, solid)";
            return Value();
        }
    // read and check everything before changing anything
    auto g = loadGraph(doc, c.graph);
    bool graphChanged = false;
    if (const Value* r = data.get("roots"); r && r->isObject())
        for (const auto& [k, v] : r->fields) {
            std::string text;
            if (v.isNumber()) text = num(v.n);
            else if (v.isArray() && v.items.size() == 2) text = num(v.items[0].n) + "," + num(v.items[1].n);
            else if (v.isString()) text = v.s;
            if (!setRoot(*g, k, text, &why)) return Value();
            changed.push_back("roots." + k);
            graphChanged = true;
        }
    if (const Value* l = data.get("lines"); l && l->isArray())
        for (const Value& x : l->items) {
            if (!x.isString() || !putLine(*g, x.s, &why)) {
                if (why.empty()) why = "lines are step or product lines (text)";
                return Value();
            }
            changed.push_back("lines: " + x.s);
            graphChanged = true;
        }
    if (const Value* d = data.get("design"); d && d->isObject()) {
        auto sp = specOf(*g);
        if (!c.design || !sp) {
            why = c.graph + " is not a motif design (design values belong to designs made by Tracery)";
            return Value();
        }
        MotifSpec s = *sp;
        for (const auto& [k, v] : d->fields) {
            double x = v.n;
            if (v.isBool()) x = v.b ? 1 : 0;
            if (v.isString()) {
                const std::vector<std::string>* names = k == "frame" ? &frameNames() : k == "motif" ? &motifNames() : k == "arch" ? &archNames() : nullptr;
                if (!names || std::find(names->begin(), names->end(), v.s) == names->end()) {
                    why = "design." + k + ": '" + v.s + "' is not one of its words";
                    return Value();
                }
                x = double(std::find(names->begin(), names->end(), v.s) - names->begin());
            }
            if (!setSpecValue(s, k, x)) {
                why = "design: no value '" + k + "' (frame, motif, count, size, height, jambs, arch, lights, bar, layers, cusps, depth, levels, hub)";
                return Value();
            }
            changed.push_back("design." + k);
        }
        if (auto problems = checkSpec(s); !problems.empty()) {
            why = "design: " + problems.front();
            return Value();
        }
        if (structureKey(s) != structureKey(*sp)) {
            auto g2 = motifGraph(s, g->name, &why);
            if (!g2) return Value();
            g2->plane = g->plane;
            g2->last = g->last;
            *g = *g2;
        } else
            for (const auto& [k, v] : specRoots(s))
                if (g->item(k)) setRoot(*g, k, num(v));
        graphChanged = true;
    }
    std::optional<PatternSpec> pat;
    for (const char* k : {"pattern", "field", "cut", "map"})
        if (const Value* p = data.get(k)) {
            if (c.pattern.empty()) {
                why = std::string(k) + ": " + name + " is not a pattern (name the pattern or a solid grown from one)";
                return Value();
            }
            if (!pat) pat = loadPattern(doc, c.pattern);
            Value wrapped = Value::object();
            if (std::string(k) == "pattern") wrapped = *p;
            else if (std::string(k) == "map" && p->isString()) wrapped.set("map", *p);
            else if (std::string(k) == "map" && p->isObject()) {
                wrapped = *p;
                if (const Value* m = p->get("mode")) wrapped.set("map", *m);
            } else
                wrapped.set(k, *p);
            auto next = patternFromJson(wrapped, *pat, &why);
            if (!next) return Value();
            pat = next;
            if (p->isObject())
                for (const auto& [f, v] : p->fields) changed.push_back(std::string(k) + "." + f);
            else
                changed.push_back(k);
        }
    std::optional<std::pair<std::string, SolidSpec>> sol;
    if (const Value* s = data.get("solid")) {
        if (c.solid.empty()) {
            why = "solid: " + name + " is not a solid (name the solid)";
            return Value();
        }
        sol = loadSolid(doc, c.solid);
        if (const Value* src = s->get("source"); src && src->isString()) sol->first = src->s;
        auto next = solidFromJson(*s, sol->second, &why);
        if (!next) return Value();
        sol->second = *next;
        for (const auto& [f, v] : s->fields) changed.push_back("solid." + f);
    }
    if (changed.empty()) {
        why = "setSpec: nothing to change";
        return Value();
    }
    const auto before = stageCrcs(doc, c);
    doc.beginUndo("tracery spec");
    std::string fail;
    if (graphChanged) {
        const ApplyResult a = applyGraph(doc, *g, "tracery spec");
        if (!a.eval.ok()) fail = "step " + a.eval.firstFailure + " failed (its last valid value kept)";
    }
    if (pat) {
        const PatternApplied a = applyPattern(doc, c.pattern, *pat, "tracery spec");
        if (!a.ok) fail = a.summary;
    }
    if (sol) {
        const SolidApplied a = applySolid(doc, c.solid, sol->first, sol->second, "tracery spec");
        if (!a.ok) fail = a.summary;
    }
    doc.endUndo();  // the step end hooks make the rest downstream again
    const auto after = stageCrcs(doc, chainOf(doc, name));
    Value o = Value::object();
    o.set("changed", strings(changed));
    std::vector<std::string> re, kept;
    for (const auto& [k, v] : before) {
        auto it = after.find(k);
        (it == after.end() || it->second != v ? re : kept).push_back(k);
    }
    o.set("recomputed", strings(re));
    o.set("kept", strings(kept));
    if (!fail.empty()) o.set("warning", Value::string(fail));
    std::string w;
    o.set("spec", specJson(doc, name, w));
    return o;
}

}  // namespace dn::tracery
