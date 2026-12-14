// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 47F (docs/commands/tracery.md section 17): the construction plate and its replay. Our own drawing rules (see
// TraceryPlate.h); plain SVG text, no library.
#include "core/TraceryPlate.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <set>
#include <sstream>

#include "core/Document.h"
#include "core/TraceryDesign.h"
#include "core/TraceryDoc.h"
#include "core/TraceryPattern.h"
#include "core/TracerySolid.h"
#include "core/nodes/Json.h"

namespace dn::tracery {

namespace {

constexpr double kPi = 3.14159265358979323846;

Vec2 add(Vec2 a, Vec2 b) { return {a.x + b.x, a.y + b.y}; }
Vec2 sub(Vec2 a, Vec2 b) { return {a.x - b.x, a.y - b.y}; }
Vec2 mul(Vec2 a, double s) { return {a.x * s, a.y * s}; }
double dot(Vec2 a, Vec2 b) { return a.x * b.x + a.y * b.y; }
double len(Vec2 a) { return std::hypot(a.x, a.y); }
double dist(Vec2 a, Vec2 b) { return len(sub(a, b)); }
Vec2 polarAt(Vec2 c, double r, double a) { return {c.x + r * std::cos(a), c.y + r * std::sin(a)}; }
double wrap(double a)
{
    a = std::fmod(a, 2 * kPi);
    return a < 0 ? a + 2 * kPi : a;
}

std::string esc(const std::string& s)
{
    std::string o;
    for (char c : s) {
        if (c == '&') o += "&amp;";
        else if (c == '<') o += "&lt;";
        else if (c == '>') o += "&gt;";
        else if (c == '"') o += "&quot;";
        else o += c;
    }
    return o;
}

std::string userString(const Object& o, const std::string& key)
{
    for (const auto& [k, v] : o.userStrings)
        if (k == key) return v;
    return {};
}

// ---- colours and weights (an engraved plate: warm paper, black ink, the construction in a fine red)
const char* kPaper = "#f5f0e3";
const char* kInk = "#1f1b16";
const char* kRed = "#b4462e";
const char* kRedNow = "#d6331b";
const char* kFaint = "#8c8577";

struct Box {
    double x0 = 1e300, y0 = 1e300, x1 = -1e300, y1 = -1e300;
    bool valid() const { return x0 <= x1 && y0 <= y1; }
    void grow(Vec2 p, double r = 0)
    {
        x0 = std::min(x0, p.x - r), y0 = std::min(y0, p.y - r), x1 = std::max(x1, p.x + r), y1 = std::max(y1, p.y + r);
    }
    void grow(const ProductCurve& c)
    {
        if (!c.parts.empty()) {
            for (const ProductCurve& q : c.parts) grow(q);
            return;
        }
        if (!c.isArc) {
            grow(c.p0), grow(c.p1);
            return;
        }
        if (c.full) {
            grow(c.c, c.r);
            return;
        }
        grow(polarAt(c.c, c.r, c.a0)), grow(polarAt(c.c, c.r, c.a0 + c.sweep));
        for (int k = -4; k <= 4; ++k) {  // the arc's extreme points it passes
            const double a = k * kPi / 2;
            const double t = c.sweep > 0 ? wrap(a - c.a0) : wrap(c.a0 - a);
            if (t <= std::fabs(c.sweep)) grow(polarAt(c.c, c.r, a));
        }
    }
    void grow(const BarLoop& l)
    {
        for (const ProductCurve& c : l.edges) grow(c);
    }
    double w() const { return x1 - x0; }
    double h() const { return y1 - y0; }
    Vec2 mid() const { return {(x0 + x1) / 2, (y0 + y1) / 2}; }
};

// A panel: world to pixels.
struct View {
    double ox = 0, oy = 0, size = 600;  // the panel's corner and size in pixels
    Vec2 c;
    double s = 1;
    double X(double x) const { return ox + size / 2 + (x - c.x) * s; }
    double Y(double y) const { return oy + size / 2 - (y - c.y) * s; }
    double X(Vec2 p) const { return X(p.x); }
    double Y(Vec2 p) const { return Y(p.y); }
    double worldW() const { return size / s; }
    bool insideWorld(Vec2 p, double pad = 0) const
    {
        const double h = size / s / 2 + pad;
        return std::fabs(p.x - c.x) <= h && std::fabs(p.y - c.y) <= h;
    }
};
View viewOf(const Box& b, double ox, double oy, double size, double margin)
{
    View v;
    v.ox = ox, v.oy = oy, v.size = size;
    if (!b.valid()) {
        v.c = {0, 0};
        v.s = size / 2;
        return v;
    }
    v.c = b.mid();
    v.s = size / (std::max(b.w(), b.h()) * (1 + 2 * margin) + 1e-9);
    return v;
}

struct Out {
    std::ostringstream o;
    Out()
    {
        o.setf(std::ios::fixed);
        o.precision(2);
    }
};

void arcPath(std::ostringstream& o, const View& v, Vec2 c, double r, double a0, double sweep, bool move = true)
{
    // in pieces of at most half a turn, so long arcs and whole circles draw too
    const int n = std::max(1, int(std::ceil(std::fabs(sweep) / (kPi * 0.9))));
    const Vec2 a = polarAt(c, r, a0);
    if (move) o << "M " << v.X(a) << " " << v.Y(a) << " ";
    for (int k = 1; k <= n; ++k) {
        const Vec2 b = polarAt(c, r, a0 + sweep * k / n);
        o << "A " << r * v.s << " " << r * v.s << " 0 0 " << (sweep > 0 ? 0 : 1) << " " << v.X(b) << " " << v.Y(b) << " ";
    }
}

void curvePath(std::ostringstream& o, const View& v, const ProductCurve& c, bool move = true)
{
    if (!c.parts.empty()) {
        bool first = move;
        for (const ProductCurve& q : c.parts) curvePath(o, v, q, first), first = false;
        return;
    }
    if (c.isArc) {
        arcPath(o, v, c.c, c.r, c.full ? 0 : c.a0, c.full ? 2 * kPi : c.sweep, move);
        return;
    }
    if (move) o << "M " << v.X(c.p0) << " " << v.Y(c.p0) << " ";
    o << "L " << v.X(c.p1) << " " << v.Y(c.p1) << " ";
}

void loopPath(std::ostringstream& o, const View& v, const BarLoop& l)
{
    bool first = true;
    for (const ProductCurve& c : l.edges) curvePath(o, v, c, first), first = false;
    o << "Z ";
}

bool isConstructionProduct(const std::string& n) { return n.rfind("c_", 0) == 0; }

// ---- the finished sheets
void flatten(const std::vector<RegionFace>& faces, std::vector<BarLoop>& loops)
{
    for (const RegionFace& f : faces) {
        loops.push_back(f.outer);
        for (const BarLoop& h : f.holes) loops.push_back(h);
    }
}

PlateSheet sheetOfRegions(const BarRegions& r)
{
    PlateSheet s;
    if (!r.ok()) return s;
    s.loops = r.outer;
    if (!r.openings.empty()) s.loops.insert(s.loops.end(), r.openings[0].begin(), r.openings[0].end());
    for (size_t k = 1; k < r.openings.size(); ++k) {
        std::vector<BarLoop> t = r.outer;
        t.insert(t.end(), r.openings[k].begin(), r.openings[k].end());
        s.tones.push_back(std::move(t));
    }
    return s;
}

std::string num(double v)
{
    std::ostringstream o;
    o.precision(4);
    o << v;
    return o.str();
}

double rootNumber(const Graph& g, const std::string& n, double dflt)
{
    const Item* it = g.item(n);
    if (!it || it->op != "number" || it->args.empty()) return dflt;
    char* end = nullptr;
    const double v = std::strtod(it->args[0].c_str(), &end);
    return end && end != it->args[0].c_str() ? v : dflt;
}

// A solid's sheet: its source's faces, and for steps its rings (each centre line's half width less k·a).
PlateSheet solidSheet(const SolidSource& src, const SolidSpec& spec)
{
    PlateSheet s;
    flatten(sourceFaces(src), s.loops);
    std::ostringstream cap;
    cap << "solid: " << spec.method;
    if (spec.method == "steps" && !src.flush && !src.skeleton.empty()) {
        const int steps = spec.steps > 0 ? spec.steps : std::max(2, src.layers);
        double minHalf = 1e300;
        for (double h : src.halfWidths) minHalf = std::min(minHalf, h);
        const double a = spec.stepWidth > 0 ? spec.stepWidth : minHalf / steps;
        for (int k = 1; k < steps; ++k) {
            std::vector<double> hw = src.halfWidths;
            for (double& h : hw) h = std::max(h - k * a, 1e-6);
            const BarRegions r = trimBars(src.skeleton, hw, 1);
            if (!r.ok() || r.openings.empty()) break;
            std::vector<BarLoop> t = r.outer;
            t.insert(t.end(), r.openings[0].begin(), r.openings[0].end());
            s.tones.push_back(std::move(t));
        }
        cap << ", " << steps << " rings " << num(a) << " apart";
    } else if (spec.method == "sweep") {
        s.ridges = src.skeleton;
        cap << ", section " << spec.section;
    } else if (spec.method == "sdf") {
        s.ridges = src.skeleton;
        cap << ", " << spec.profile;
    }
    if (spec.height > 0) cap << ", height " << num(spec.height);
    if (!src.mapped.empty()) cap << " (drawn flat; bent " << src.mapped << " onto its surface)";
    s.caption = cap.str();
    return s;
}

void addGraph(PlateSource& p, const Graph& g, const Document* doc)
{
    p.graph = g;
    p.eval = evaluate(g);
    std::string w;
    BarRegions r;
    if (doc && barsOf(*doc, g.name)) {
        makeBars(g, p.eval, doc->absoluteTolerance(), w, &r);
        p.bars = sheetOfRegions(r);
        p.kind = "design";
    } else if (g.item("w")) {
        const double bw = rootNumber(g, "w", 0);
        const std::vector<ProductCurve> sk = skeletonOf(p.eval);
        if (bw > 0 && !sk.empty()) p.bars = sheetOfRegions(trimBars(sk, bw, std::max(1, int(rootNumber(g, "layers", 1)))));
    }
    if (!p.bars.empty()) p.bars.caption = "bars " + num(rootNumber(g, "w", 0)) + " wide";
}

}  // namespace

PlateSource plateSource(const Graph& g)
{
    PlateSource p;
    p.name = g.name;
    addGraph(p, g, nullptr);
    return p;
}

std::string traceryNameOf(const Document& doc, ObjectId id)
{
    const Object* o = doc.find(id);
    if (!o) return {};
    if (std::string s = userString(*o, kSolidKey); !s.empty()) return s;
    if (std::string s = userString(*o, kPatternKey); !s.empty()) return s.substr(0, s.find('|'));
    if (std::string s = userString(*o, kBarsKey); !s.empty()) return s;
    if (std::string s = userString(*o, kObjectKey); !s.empty()) return s.substr(0, s.find('|'));
    return {};
}

std::optional<PlateSource> plateSource(const Document& doc, ObjectId id, std::string& why)
{
    const std::string n = traceryNameOf(doc, id);
    if (n.empty()) {
        why = "object " + std::to_string(id) + " is not part of a tracery graph, design, pattern or solid";
        return std::nullopt;
    }
    return plateSource(doc, n, why);
}

std::optional<PlateSource> plateSource(const Document& doc, const std::string& name, std::string& why)
{
    PlateSource p;
    p.name = name;
    if (auto g = loadGraph(doc, name)) {
        addGraph(p, *g, &doc);
        if (p.kind != "design") p.kind = "graph";
        return p;
    }
    if (auto ps = loadPattern(doc, name)) {
        auto cell = loadGraph(doc, ps->cell);
        if (!cell) {
            why = "pattern " + name + ": its cell " + ps->cell + " is not there";
            return std::nullopt;
        }
        addGraph(p, *cell, &doc);
        p.kind = "pattern";
        p.patternName = name;
        const SolidSource src = solidSource(doc, name);
        if (src.ok()) flatten(sourceFaces(src), p.pattern.loops);
        std::ostringstream cap;
        cap << "pattern: " << ps->field.symmetry;
        if (ps->field.symmetry == "wallpaper") cap << " " << ps->field.group;
        else if (ps->field.symmetry == "rotation") cap << (ps->field.mirror ? " D" : " C") << ps->field.count;
        if (ps->cut.mode != "none") cap << ", cut " << ps->cut.mode;
        if (ps->map != "none") cap << ", mapped " << ps->map << " (drawn flat)";
        p.pattern.caption = cap.str();
        return p;
    }
    if (auto sd = loadSolid(doc, name)) {
        auto base = plateSource(doc, sd->first, why);
        if (!base) return std::nullopt;
        p = *base;
        p.name = name;
        p.kind = "solid";
        p.solidName = name;
        const SolidSource src = solidSource(doc, sd->first);
        if (src.ok()) p.solid = solidSheet(src, sd->second);
        return p;
    }
    why = "no tracery graph, design, pattern or solid named " + name;
    return std::nullopt;
}

// ---------------------------------------------------------------- letters and stages

namespace {

struct Mark {
    std::string name;   // the item (and entry: "Fs.2")
    std::string label;  // its letters ("" none)
    Vec2 at;
    bool centre = false;  // a circle's centre (else a point)
    bool found = false;   // a centre found by tangency (*) rather than struck about a point (+)
    int item = 0;
};

std::string upperLetters(int k)
{
    std::string s(1, char('A' + k % 26));
    if (k >= 26) s += std::to_string(k / 26);
    return s;
}
std::string lowerLetters(int k)
{
    std::string s(1, char('a' + k % 26));
    if (k >= 26) s += std::to_string(k / 26);
    return s;
}

// Every point and circle centre the plate marks, in the graph's order, lettered (a place lettered once keeps its
// letter: a centre that is a named point is that point).
std::vector<Mark> marksOf(const PlateSource& src, bool letters)
{
    std::vector<Mark> out;
    int up = 0, low = 0;
    const double eps = 1e-7 * std::max(1.0, [&] {
        Box b;
        for (const auto& [n, r] : src.eval.items)
            if (r.value.kind == Value::Kind::Point) b.grow(r.value.p);
        return b.valid() ? std::max(b.w(), b.h()) : 1.0;
    }());
    auto lettered = [&](Vec2 p) -> const Mark* {
        for (const Mark& m : out)
            if (!m.label.empty() && dist(m.at, p) < eps) return &m;
        return nullptr;
    };
    for (size_t i = 0; i < src.eval.items.size(); ++i) {
        const auto& [name, r] = src.eval.items[i];
        const Item* it = src.graph.item(name);
        if (!it) continue;
        const bool array = r.entries.size() > 1;
        const size_t count = array ? r.entries.size() : 1;
        for (size_t k = 0; k < count; ++k) {
            const Value& v = array ? r.entries[k] : r.value;
            const std::string nm = array ? name + "." + std::to_string(k) : name;
            if (v.kind == Value::Kind::Point) {
                Mark m{nm, "", v.p, false, false, int(i)};
                if (k == 0 && !lettered(v.p)) m.label = letters ? upperLetters(up++) : name;
                out.push_back(m);
            } else if (v.kind == Value::Kind::Circle) {
                Mark m{nm, "", v.p, true, false, int(i)};
                const Mark* at = lettered(v.p);
                m.found = !(at && !at->centre);  // struck about a lettered point: +
                if (k == 0 && !at) m.label = letters ? lowerLetters(low++) : name;
                out.push_back(m);
            }
        }
    }
    return out;
}

bool drawnValue(const Value& v) { return v.kind == Value::Kind::Point || v.kind == Value::Kind::Line || v.kind == Value::Kind::Circle; }

}  // namespace

std::vector<std::pair<std::string, std::string>> plateLetters(const PlateSource& src)
{
    std::vector<std::pair<std::string, std::string>> out;
    for (const Mark& m : marksOf(src, true))
        if (!m.label.empty()) out.push_back({m.name, m.label});
    return out;
}

std::vector<PlateStage> plateStages(const PlateSource& src)
{
    std::vector<PlateStage> st;
    std::map<std::string, std::string> labelOf;
    for (const Mark& m : marksOf(src, true))
        if (!m.label.empty()) labelOf[m.name.substr(0, m.name.find('.'))] = m.label;
    PlateStage given;
    given.kind = "given";
    std::ostringstream gl;
    bool first = true;
    for (const Item& it : src.graph.items)
        if (it.root()) {
            gl << (first ? "" : ", ") << it.name << " = " << (it.args.empty() ? std::string() : it.args[0]);
            if (it.op == "point" && it.args.size() > 1) gl << " " << it.args[1];
            first = false;
        }
    given.line = first ? "nothing given" : gl.str();
    st.push_back(given);
    int last = -1;
    for (size_t i = 0; i < src.graph.items.size(); ++i) {
        const Item& it = src.graph.items[i];
        if (it.root()) continue;
        const ItemResult* r = src.eval.item(it.name);
        if (!r || !drawnValue(r->entries.size() > 1 ? r->entries[0] : r->value)) continue;  // numbers worked out: in the legend
        PlateStage s;
        s.kind = "step";
        s.name = it.name;
        auto l = labelOf.find(it.name);
        if (l != labelOf.end()) s.label = l->second;
        Item bare = it;
        bare.note.clear();  // the note goes in `note`
        s.line = itemLine(bare);
        s.note = it.note;
        s.item = int(i);
        last = int(i);
        st.push_back(s);
    }
    last = int(src.graph.items.size()) - 1;
    for (size_t j = 0; j < src.graph.products.size(); ++j) {
        const Product& p = src.graph.products[j];
        PlateStage s;
        s.kind = "product";
        s.name = p.name;
        s.line = productLine(p);
        s.item = last;
        s.product = int(j);
        st.push_back(s);
    }
    const int lastProduct = int(src.graph.products.size()) - 1;
    auto stage = [&](const char* kind, const PlateSheet& sh, const std::string& name) {
        if (sh.empty()) return;
        PlateStage s;
        s.kind = kind;
        s.name = name;
        s.line = sh.caption;
        s.item = last;
        s.product = lastProduct;
        st.push_back(s);
    };
    stage("bars", src.bars, src.graph.name);
    stage("pattern", src.pattern, src.patternName);
    stage("solid", src.solid, src.solidName);
    return st;
}

// ---------------------------------------------------------------- drawing

namespace {

struct Contact {
    Vec2 centre, at;  // a circle's centre and where it touches
    int item = 0;
};

// Where each circle found by tangency touches what it was made tangent to (entry 0 of arrays only), and the touch steps.
std::vector<Contact> contactsOf(const PlateSource& src)
{
    std::vector<Contact> out;
    auto valueOf = [&](const std::string& n) -> std::optional<Value> {
        const std::string base = n.substr(0, n.find('.'));
        const ItemResult* r = src.eval.item(base);
        if (!r) return std::nullopt;
        if (n.find('.') != std::string::npos) {
            const int k = std::atoi(n.c_str() + n.find('.') + 1);
            if (k >= 0 && size_t(k) < r->entries.size()) return r->entries[size_t(k)];
            return std::nullopt;
        }
        return r->entries.size() > 1 ? r->entries[0] : r->value;
    };
    for (size_t i = 0; i < src.graph.items.size(); ++i) {
        const Item& it = src.graph.items[i];
        const ItemResult* r = src.eval.item(it.name);
        if (!r || r->status != Status::Ok) continue;
        if (it.op == "touch" && it.args.size() >= 2 && r->value.kind == Value::Kind::Point) {
            for (int k = 0; k < 2; ++k)
                if (auto c = valueOf(it.args[size_t(k)]); c && c->kind == Value::Kind::Circle && dist(c->p, r->value.p) > 1e-9)
                    out.push_back({c->p, r->value.p, int(i)});
            continue;
        }
        if ((it.op == "tangent" || it.op == "touching") && r->value.kind == Value::Kind::Circle) {
            const Value& me = r->value;
            for (size_t a = it.op == "touching" ? 1 : 0; a < std::min<size_t>(it.args.size(), 3); ++a) {
                auto o = valueOf(it.args[a]);
                if (!o) continue;
                if (o->kind == Value::Kind::Circle) {
                    const Vec2 d = sub(o->p, me.p);
                    const double L = len(d);
                    if (L < 1e-12) continue;
                    const Vec2 u = mul(d, 1 / L);
                    // inside the other (or round it): the contact on the side away; outside: towards it
                    const bool external = std::fabs(L - (o->r + me.r)) < std::fabs(L - std::fabs(o->r - me.r));
                    Vec2 at = external ? add(me.p, mul(u, me.r)) : (o->r > me.r ? sub(me.p, mul(u, me.r)) : add(me.p, mul(u, me.r)));
                    out.push_back({me.p, at, int(i)});
                } else if (o->kind == Value::Kind::Line) {
                    const Vec2 rel = sub(me.p, o->p);
                    const Vec2 foot = add(o->p, mul(o->dir, dot(rel, o->dir)));
                    if (std::fabs(dist(foot, me.p) - me.r) < 1e-6 * std::max(1.0, me.r)) out.push_back({me.p, foot, int(i)});
                }
            }
        }
    }
    return out;
}

// Merged angle intervals [a, b] (b > a, b - a <= 2π) on a circle.
std::vector<std::pair<double, double>> mergeIntervals(std::vector<std::pair<double, double>> v)
{
    for (auto& [a, b] : v) {
        const double w = std::min(b - a, 2 * kPi);
        a = wrap(a);
        b = a + w;
    }
    std::sort(v.begin(), v.end());
    std::vector<std::pair<double, double>> out;
    for (const auto& iv : v) {
        if (!out.empty() && iv.first <= out.back().second) out.back().second = std::max(out.back().second, iv.second);
        else out.push_back(iv);
    }
    // the last running past 2π into the first
    if (out.size() > 1 && out.back().second - 2 * kPi >= out.front().first) {
        out.front().first = out.back().first - 2 * kPi;
        out.front().second = std::max(out.front().second, out.back().second - 2 * kPi);
        out.pop_back();
        out.front().first = out.front().first;
    }
    for (auto& iv : out)
        if (iv.second - iv.first >= 2 * kPi - 1e-9) iv = {0, 2 * kPi};
    return out;
}

struct Label {
    double x0, y0, x1, y1;
};

class Plate {
public:
    Plate(const PlateSource& s, const PlateOptions& o) : src(s), opt(o) {}

    std::string svg()
    {
        const std::vector<PlateStage> stages = plateStages(src);
        const int si = opt.stage < 0 || opt.stage >= int(stages.size()) ? -1 : opt.stage;
        const PlateStage* now = si >= 0 ? &stages[size_t(si)] : nullptr;
        const int W = std::clamp(opt.width, 400, 6000);
        const double m = W * 0.03;
        const int panels = (opt.construction ? 1 : 0) + (opt.finished ? 1 : 0);
        const double P = panels == 2 ? (W - 3 * m) / 2 : W - 2 * m;
        const double top = m + 34;
        // the legend: the lettered marks' steps, in two columns
        std::vector<std::string> legend = legendLines();
        const int cols = W >= 900 ? 2 : 1;
        const int shown = std::min<int>(int(legend.size()), 48);
        const int rows = opt.legend ? (shown + cols - 1) / cols + (int(legend.size()) > shown ? 1 : 0) : 0;
        const double captionH = 30;
        const double H = top + P + captionH + (rows > 0 ? 22 + rows * 15.5 : 0) + m * 0.6;
        Out out;
        auto& o = out.o;
        o << "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"" << W << "\" height=\"" << int(std::ceil(H)) << "\" viewBox=\"0 0 " << W << " "
          << int(std::ceil(H)) << "\">\n";
        // explicit sizes and no clip paths, percentages or paint order: Qt's SVG renderer (SVG Tiny) draws it the same as a browser
        o << "<rect x=\"0\" y=\"0\" width=\"" << W << "\" height=\"" << std::ceil(H) << "\" fill=\"" << kPaper << "\"/>\n";
        std::vector<std::array<double, 3>> panelsAt;  // x, y, size: masked round afterwards (what runs over the edge is covered)
        const std::string title = opt.title.empty() ? src.name : opt.title;
        double x = m;
        if (opt.construction) {
            construction(o, x, top, P, now);
            panelsAt.push_back({x, top, P});
            x += P + m;
        }
        if (opt.finished) {
            finished(o, x, top, P, now);
            panelsAt.push_back({x, top, P});
        }
        // the paper laid again round the figures, so nothing drawn runs over their edges
        auto paper = [&](double x0, double y0, double x1, double y1) {
            if (x1 > x0 && y1 > y0)
                o << "<rect x=\"" << x0 << "\" y=\"" << y0 << "\" width=\"" << x1 - x0 << "\" height=\"" << y1 - y0 << "\" fill=\"" << kPaper << "\"/>\n";
        };
        paper(0, 0, W, top);
        paper(0, top + P, W, H + 1);
        double edge = 0;
        for (const auto& pa : panelsAt) {
            paper(edge, top, pa[0], top + P);
            edge = pa[0] + pa[2];
        }
        paper(edge, top, W, top + P);
        for (const auto& pa : panelsAt)
            o << "<rect x=\"" << pa[0] << "\" y=\"" << pa[1] << "\" width=\"" << pa[2] << "\" height=\"" << pa[2] << "\" fill=\"none\" stroke=\"" << kInk
              << "\" stroke-width=\"0.5\"/>\n";
        // a ruled border, as the plates have
        o << "<rect x=\"" << m * 0.45 << "\" y=\"" << m * 0.45 << "\" width=\"" << W - m * 0.9 << "\" height=\"" << H - m * 0.9
          << "\" fill=\"none\" stroke=\"" << kInk << "\" stroke-width=\"0.9\"/>\n";
        o << "<rect x=\"" << m * 0.45 + 4 << "\" y=\"" << m * 0.45 + 4 << "\" width=\"" << W - m * 0.9 - 8 << "\" height=\"" << H - m * 0.9 - 8
          << "\" fill=\"none\" stroke=\"" << kInk << "\" stroke-width=\"0.35\"/>\n";
        o << "<text x=\"" << W / 2.0 << "\" y=\"" << m + 14 << "\" text-anchor=\"middle\" font-family=\"Georgia, 'Times New Roman', serif\" "
          << "font-size=\"17\" letter-spacing=\"3\" fill=\"" << kInk << "\">" << esc(upper(title)) << "</text>\n";
        x = m;
        if (opt.construction) {
            figureTitle(o, x, top, P, "Fig. 1", "Construction");
            x += P + m;
        }
        if (opt.finished) figureTitle(o, x, top, P, opt.construction ? "Fig. 2" : "Fig. 1", finishedWord(now));
        if (opt.finished) finishedCaption(o, x, top, P, now);
        // the caption: the stage replayed, or what the plate shows
        std::string cap;
        if (now) {
            std::ostringstream c;
            c << (now->kind == "given" ? std::string("Given") : now->kind == "step" ? "Step" : now->kind == "product" ? "Drawn" : capital(now->kind)) << " "
              << si + 1 << " of " << stages.size() << ":  ";
            if (!now->label.empty() && opt.letters) c << now->label << "  ";
            c << now->line;
            if (!now->note.empty()) c << "  — " << now->note;
            cap = c.str();
        } else {
            std::ostringstream c;
            c << stages.size() << " stages: " << (stages.size() > 1 ? stages.size() - 1 : 0) << " after the givens";
            int failed = 0;
            for (const auto& [n, r] : src.eval.items) failed += r.status == Status::Failed || r.status == Status::Error ? 1 : 0;
            if (failed) c << "; " << failed << " step(s) failed (" << src.eval.firstFailure << ")";
            cap = c.str();
        }
        o << "<text x=\"" << m << "\" y=\"" << top + P + 21 << "\" font-family=\"Georgia, serif\" font-size=\"12.5\" fill=\"" << kInk << "\">"
          << esc(clip(cap, size_t(W / 6.6))) << "</text>\n";
        if (rows > 0) {
            const double ly = top + P + captionH + 14;
            o << "<line x1=\"" << m << "\" y1=\"" << ly - 9 << "\" x2=\"" << W - m << "\" y2=\"" << ly - 9 << "\" stroke=\"" << kInk
              << "\" stroke-width=\"0.4\"/>\n";
            const double colW = (W - 2 * m) / cols;
            const int perCol = (shown + cols - 1) / cols;
            for (int k = 0; k < shown; ++k) {
                const int c = k / std::max(1, perCol), r = k % std::max(1, perCol);
                const std::string& l = legend[size_t(k)];
                const size_t tab = l.find('\t');
                const double lx = m + c * colW, lyk = ly + 6 + r * 15.5;
                if (tab != std::string::npos)
                    o << "<text x=\"" << lx << "\" y=\"" << lyk << "\" font-family=\"Georgia, serif\" font-style=\"italic\" font-weight=\"bold\" font-size=\"11.5\" fill=\""
                      << kInk << "\">" << esc(l.substr(0, tab)) << "</text>\n";
                o << "<text x=\"" << lx + (tab != std::string::npos ? (tab > 3 ? 46 : 22) : 0) << "\" y=\"" << lyk << "\" font-family=\"Georgia, serif\" font-size=\"11.5\" fill=\""
                  << kInk << "\">" << esc(clip(tab != std::string::npos ? l.substr(tab + 1) : l, size_t(colW / 6.4))) << "</text>\n";
            }
            if (int(legend.size()) > shown)
                o << "<text x=\"" << m << "\" y=\"" << ly + 6 + perCol * 15.5 << "\" font-family=\"Georgia, serif\" font-style=\"italic\" font-size=\"11\" fill=\""
                  << kFaint << "\">… and " << legend.size() - size_t(shown) << " more (dn.tracery.plate lists every letter)</text>\n";
        }
        o << "</svg>\n";
        return o.str();
    }

private:
    const PlateSource& src;
    PlateOptions opt;
    std::vector<Label> placed;

    static std::string upper(std::string s)
    {
        for (char& c : s) c = char(std::toupper(static_cast<unsigned char>(c)));
        return s;
    }
    static std::string capital(std::string s)
    {
        if (!s.empty()) s[0] = char(std::toupper(static_cast<unsigned char>(s[0])));
        return s;
    }
    static std::string clip(const std::string& s, size_t n)
    {
        if (s.size() <= n) return s;
        size_t k = n;
        while (k > 0 && (static_cast<unsigned char>(s[k]) & 0xC0) == 0x80) --k;  // not inside a UTF-8 character
        return s.substr(0, k) + "…";
    }

    const char* finishedWord(const PlateStage* now) const
    {
        const std::string k = now ? now->kind : !src.solid.empty() ? "solid" : !src.pattern.empty() ? "pattern" : "bars";
        if (k == "solid") return "Solid";
        if (k == "pattern") return "Pattern";
        return "Tracery";
    }

    void figureTitle(std::ostringstream& o, double x, double top, double P, const char* fig, const char* what)
    {
        o << "<text x=\"" << x + P / 2 << "\" y=\"" << top - 8 << "\" text-anchor=\"middle\" font-family=\"Georgia, serif\" font-style=\"italic\" "
          << "font-size=\"13\" fill=\"" << kInk << "\">" << fig << "  ·  " << what << "</text>\n";
    }

    std::vector<std::string> legendLines() const
    {
        std::vector<std::string> out;
        // the givens on one line
        std::ostringstream g;
        bool first = true;
        for (const Item& it : src.graph.items)
            if (it.op == "number" && !it.args.empty() && it.name.find('_') == std::string::npos) {
                g << (first ? "" : ",  ") << it.name << " = " << it.args[0];
                first = false;
            }
        if (!first) out.push_back("Given\t" + g.str());
        for (const Mark& m : marksOf(src, opt.letters)) {
            if (m.label.empty()) continue;
            const Item* it = src.graph.item(m.name.substr(0, m.name.find('.')));
            if (!it) continue;
            // "a  centre of F = tangent Outer M1 M2 in:Outer near:A  — the top foil ..." (the step's own line, its note after)
            Item bare = *it;
            bare.note.clear();
            std::string l = m.label + "\t" + (m.centre ? "centre of " : "") + itemLine(bare);
            if (opt.letters && m.label == it->name && !m.centre) l = m.label + "\t" + itemLine(bare).substr(it->name.size() + 3);  // "A = ..." -> "A  ..."
            if (!it->note.empty()) l += "  — " + it->note;
            out.push_back(l);
        }
        return out;
    }

    bool itemVisible(int i, const PlateStage* now) const
    {
        if (!now) return true;
        const Item& it = src.graph.items[size_t(i)];
        if (it.root()) return true;
        return i <= now->item;
    }
    bool productVisible(int j, const PlateStage* now) const { return !now || j <= now->product; }

    // ---- the construction figure
    Box constructionBox() const
    {
        Box sk;
        for (const ProductResult& p : src.eval.products)
            if (!isConstructionProduct(p.name))
                for (const ProductCurve& c : p.curves)
                    sk.grow(c);  // the offsets too: a ring drawn only as its bar (nocentre) is part of the figure
        Box b = sk;
        std::vector<Vec2> pts;
        std::vector<std::pair<Vec2, double>> circles;
        for (const auto& [n, r] : src.eval.items) {
            const size_t cnt = r.entries.size() > 1 ? r.entries.size() : 1;
            for (size_t k = 0; k < cnt; ++k) {
                const Value& v = r.entries.size() > 1 ? r.entries[k] : r.value;
                if (v.kind == Value::Kind::Point) pts.push_back(v.p);
                if (v.kind == Value::Kind::Circle) circles.push_back({v.p, v.r});
            }
        }
        if (!b.valid()) {  // nothing drawn: the points, then the circles
            for (Vec2 p : pts) b.grow(p);
            if (!b.valid())
                for (const auto& [c, r] : circles) b.grow(c, r);
            if (!b.valid()) b.grow({0, 0}, 1);
            if (b.w() < 1e-9 && b.h() < 1e-9) b.grow(b.mid(), 1);
            return b;
        }
        // points near the drawing (a construction point far off is left to the clip), then the circles that fit in it
        const double S = std::max(b.w(), b.h());
        const Vec2 c = b.mid();
        for (Vec2 p : pts)
            if (std::fabs(p.x - c.x) <= 0.8 * S && std::fabs(p.y - c.y) <= 0.8 * S) b.grow(p);
        const double S2 = std::max(b.w(), b.h());
        for (const auto& [cc, r] : circles)
            if (2 * r <= 1.05 * S2 && std::fabs(cc.x - c.x) <= 0.6 * S2 && std::fabs(cc.y - c.y) <= 0.6 * S2) b.grow(cc, r);
        return b;
    }

    void construction(std::ostringstream& o, double ox, double oy, double P, const PlateStage* now)
    {
        const View v = viewOf(constructionBox(), ox, oy, P, 0.07);
        placed.clear();
        o << "<rect x=\"" << ox << "\" y=\"" << oy << "\" width=\"" << P << "\" height=\"" << P << "\" fill=\"none\" stroke=\"" << kInk
          << "\" stroke-width=\"0.5\"/>\n";
        o << "<g>\n";
        const double eps = 1e-6 * v.worldW();
        // Where each construction circle and line is used: the points found with it (a step naming it, its value on it),
        // the points of contact of the tangencies it takes part in, and the product curves drawn on it. A big circle is
        // drawn only there (a compass stroke through each such point, the arcs drawn on it), as a plate shows it.
        const std::vector<Contact> contacts = contactsOf(src);
        std::map<std::string, std::vector<Vec2>> usedAt;
        auto pointsOf = [](const ItemResult& r) {
            std::vector<Vec2> v;
            if (r.entries.size() > 1) {
                for (const Value& e : r.entries)
                    if (e.kind == Value::Kind::Point) v.push_back(e.p);
            } else if (r.value.kind == Value::Kind::Point)
                v.push_back(r.value.p);
            return v;
        };
        for (size_t i = 0; i < src.eval.items.size(); ++i) {
            if (!itemVisible(int(i), now)) continue;
            const Item& it = src.graph.items[i];
            const std::vector<Vec2> found = pointsOf(src.eval.items[i].second);
            for (const std::string& a : it.args) {
                auto& u = usedAt[a];
                u.insert(u.end(), found.begin(), found.end());
                if (a.find('.') == std::string::npos) {  // the array's name alone is its entry 0
                    auto& u0 = usedAt[a + ".0"];
                    u0.insert(u0.end(), found.begin(), found.end());
                }
            }
        }
        for (const Contact& c : contacts) {
            if (!itemVisible(c.item, now)) continue;
            const Item& it = src.graph.items[size_t(c.item)];
            usedAt[it.name].push_back(c.at);
            for (const std::string& a : it.args) usedAt[a].push_back(c.at), usedAt[a + ".0"].push_back(c.at);
        }
        std::vector<ProductCurve> drawn;  // product curves visible (centre lines and construction products)
        for (size_t j = 0; j < src.eval.products.size(); ++j) {
            if (!productVisible(int(j), now) || isConstructionProduct(src.eval.products[j].name)) continue;  // the inked ones: construction circles are not a use
            for (const ProductCurve& c : src.eval.products[j].curves) {
                if (c.key.find("/o") != std::string::npos) continue;
                if (!c.parts.empty())
                    for (const ProductCurve& q : c.parts) drawn.push_back(q);
                else
                    drawn.push_back(c);
            }
        }
        std::vector<Vec2> segEnds;  // the ends of segments drawn (they mark where a line is used)
        for (const ProductCurve& c : drawn)
            if (!c.isArc) segEnds.push_back(c.p0), segEnds.push_back(c.p1);
        const double strokePx = P * 0.05;  // the half length of a compass stroke through a point on a big circle
        auto circleStroke = [&](const std::string& name, Vec2 c, double r, bool current, bool faint) {
            const char* col = current ? kRedNow : faint ? kFaint : kRed;
            const double sw = current ? 1.25 : 0.7;
            const char* dash = "6 3.5";
            const bool small = 2 * r * v.s <= P * 0.3 && v.insideWorld(c, r * 0.1);
            if (small || current || r * v.s < 3) {  // the step that strikes it shows it whole
                o << "<circle cx=\"" << v.X(c) << "\" cy=\"" << v.Y(c) << "\" r=\"" << r * v.s << "\" fill=\"none\" stroke=\"" << col
                  << "\" stroke-width=\"" << sw << "\" stroke-dasharray=\"" << dash << "\"" << (current && !small ? " stroke-opacity=\"0.55\"" : "") << "/>\n";
                return;
            }
            std::vector<std::pair<double, double>> iv;
            const double half = std::min(kPi, strokePx / (r * v.s));
            auto it = usedAt.find(name);
            if (it != usedAt.end())
                for (Vec2 p : it->second)
                    if (std::fabs(dist(p, c) - r) < eps * 10 + 1e-9 * r && v.insideWorld(p, v.worldW() * 0.05)) {
                        const double a = std::atan2(p.y - c.y, p.x - c.x);
                        iv.push_back({a - half, a + half});
                    }
            for (const ProductCurve& q : drawn)
                if (q.isArc && dist(q.c, c) < eps * 10 && std::fabs(q.r - r) < eps * 10) {
                    if (q.full) iv.push_back({0, 2 * kPi});
                    else {
                        const double a0 = q.sweep > 0 ? q.a0 : q.a0 + q.sweep;
                        iv.push_back({a0 - half * 0.6, a0 + std::fabs(q.sweep) + half * 0.6});
                    }
                }
            if (iv.empty()) {  // not used in view: a faint whole (clipped), so the step is not lost
                o << "<circle cx=\"" << v.X(c) << "\" cy=\"" << v.Y(c) << "\" r=\"" << r * v.s << "\" fill=\"none\" stroke=\"" << col
                  << "\" stroke-opacity=\"0.35\" stroke-width=\"0.5\" stroke-dasharray=\"" << dash << "\"/>\n";
                return;
            }
            for (const auto& [a, b] : mergeIntervals(iv)) {
                o << "<path d=\"";
                arcPath(o, v, c, r, a, b - a);
                o << "\" fill=\"none\" stroke=\"" << col << "\" stroke-width=\"" << sw << "\" stroke-dasharray=\"" << dash << "\"/>\n";
            }
        };
        auto lineStroke = [&](const std::string& name, Vec2 p, Vec2 d, bool current) {
            double t0 = 1e300, t1 = -1e300;
            auto take = [&](Vec2 q) {
                const Vec2 rel = sub(q, p);
                const double t = dot(rel, d);
                if (len(sub(rel, mul(d, t))) < eps * 10 && v.insideWorld(q, v.worldW() * 0.05)) t0 = std::min(t0, t), t1 = std::max(t1, t);
            };
            if (auto it = usedAt.find(name); it != usedAt.end())
                for (Vec2 q : it->second) take(q);
            for (Vec2 q : segEnds) take(q);
            for (const auto& [n, r] : src.eval.items)  // the points it was drawn through
                if (const Item* li = src.graph.item(name); li && std::find(li->args.begin(), li->args.end(), n) != li->args.end())
                    if (r.value.kind == Value::Kind::Point) take(r.value.p);
            const double ext = v.worldW() * 0.06;
            if (t0 > t1) t0 = -v.worldW() * 2, t1 = v.worldW() * 2;  // nothing on it: across the figure
            else if (t1 - t0 < 1e-12) t0 -= ext * 2, t1 += ext * 2;
            else t0 -= ext, t1 += ext;
            const Vec2 a = add(p, mul(d, t0)), b = add(p, mul(d, t1));
            o << "<line x1=\"" << v.X(a) << "\" y1=\"" << v.Y(a) << "\" x2=\"" << v.X(b) << "\" y2=\"" << v.Y(b) << "\" stroke=\""
              << (current ? kRedNow : kRed) << "\" stroke-width=\"" << (current ? 1.1 : 0.6) << "\" stroke-dasharray=\"9 3 1.5 3\"/>\n";
        };
        // 1. the construction circles and lines
        for (size_t i = 0; i < src.eval.items.size(); ++i) {
            if (!itemVisible(int(i), now)) continue;
            const std::string& name = src.eval.items[i].first;
            const ItemResult& r = src.eval.items[i].second;
            const bool current = now && now->kind == "step" && now->item == int(i);
            const bool bad = r.status != Status::Ok;
            const bool array = r.entries.size() > 1;
            const size_t cnt = array ? r.entries.size() : 1;
            for (size_t k = 0; k < cnt; ++k) {
                const Value& val = array ? r.entries[k] : r.value;
                const std::string nm = array ? name + "." + std::to_string(k) : name;
                if (val.kind == Value::Kind::Circle) circleStroke(nm, val.p, val.r, current, bad);
                if (val.kind == Value::Kind::Line) lineStroke(nm, val.p, val.dir, current);
            }
        }
        // 2. construction products (c_...): dashed as construction; centre lines in fine ink
        for (size_t j = 0; j < src.eval.products.size(); ++j) {
            if (!productVisible(int(j), now)) continue;
            const ProductResult& pr = src.eval.products[j];
            const bool constr = isConstructionProduct(pr.name);
            const bool current = now && now->kind == "product" && now->product == int(j);
            const std::string on = j < src.graph.products.size() ? src.graph.products[j].on : std::string();
            for (const ProductCurve& c : pr.curves) {
                if (c.key.find("/o") != std::string::npos) {  // a bar's edges: drawn only for a product without its centre line
                    if (j < src.graph.products.size() && !src.graph.products[j].keepCentre) {
                        o << "<path d=\"";
                        curvePath(o, v, c);
                        o << "\" fill=\"none\" stroke=\"" << kInk << "\" stroke-width=\"0.9\"/>\n";
                    }
                    continue;
                }
                if (constr && c.isArc && c.full) {
                    circleStroke(on, c.c, c.r, current, false);
                    continue;
                }
                o << "<path d=\"";
                curvePath(o, v, c);
                if (constr)
                    o << "\" fill=\"none\" stroke=\"" << (current ? kRedNow : kRed) << "\" stroke-width=\"0.7\" stroke-dasharray=\"6 3.5\"/>\n";
                else
                    o << "\" fill=\"none\" stroke=\"" << (current ? kRedNow : kInk) << "\" stroke-width=\"" << (current ? 2.0 : 1.35)
                      << "\" stroke-linecap=\"round\" stroke-linejoin=\"round\"/>\n";
            }
        }
        // 3. radius lines through the points of contact, with arrows
        for (const Contact& c : contacts) {
            if (!itemVisible(c.item, now)) continue;
            const double L = dist(c.centre, c.at) * v.s;
            if (L < 12) continue;
            const bool current = now && now->kind == "step" && now->item == c.item;
            arrow(o, v.X(c.centre), v.Y(c.centre), v.X(c.at), v.Y(c.at), current ? kRedNow : kInk, current ? 0.9 : 0.55);
        }
        // 4. the marks: centres + / *, points, letters
        const std::vector<Mark> marks = marksOf(src, opt.letters);
        for (const Mark& mk : marks) {
            if (!itemVisible(mk.item, now) || !v.insideWorld(mk.at)) continue;
            const ItemResult& r = src.eval.items[size_t(mk.item)].second;
            if (r.status != Status::Ok && !r.stale) continue;
            const bool current = now && now->kind == "step" && now->item == mk.item;
            const char* col = current ? kRedNow : kInk;
            const double X = v.X(mk.at), Y = v.Y(mk.at);
            if (mk.centre) {
                const double s = current ? 5 : 4;
                if (mk.found) {  // *: found by tangency or through points
                    o << "<path d=\"";
                    for (int k = 0; k < 3; ++k) {
                        const double a = kPi / 2 + k * kPi / 3;
                        o << "M " << X - s * std::cos(a) << " " << Y - s * std::sin(a) << " L " << X + s * std::cos(a) << " " << Y + s * std::sin(a) << " ";
                    }
                    o << "\" stroke=\"" << col << "\" stroke-width=\"0.8\"/>\n";
                } else
                    o << "<path d=\"M " << X - s << " " << Y << " h " << 2 * s << " M " << X << " " << Y - s << " v " << 2 * s << "\" stroke=\"" << col
                      << "\" stroke-width=\"0.8\"/>\n";
            } else
                o << "<circle cx=\"" << X << "\" cy=\"" << Y << "\" r=\"" << (current ? 2.4 : 1.7) << "\" fill=\"" << col << "\"/>\n";
            placed.push_back({X - 3, Y - 3, X + 3, Y + 3});
        }
        for (const Mark& mk : marks) {
            if (mk.label.empty() || !itemVisible(mk.item, now) || !v.insideWorld(mk.at)) continue;
            const bool current = now && now->kind == "step" && now->item == mk.item;
            label(o, v, mk.at, mk.label, current, mk.centre ? 13 : 14.5, v.c);
        }
        o << "</g>\n";
    }

    void arrow(std::ostringstream& o, double x0, double y0, double x1, double y1, const char* col, double sw)
    {
        const double dx = x1 - x0, dy = y1 - y0, L = std::hypot(dx, dy);
        const double ux = dx / L, uy = dy / L;
        const double ah = 7, aw = 2.4;
        o << "<line x1=\"" << x0 << "\" y1=\"" << y0 << "\" x2=\"" << x1 - ux * ah * 0.8 << "\" y2=\"" << y1 - uy * ah * 0.8 << "\" stroke=\"" << col
          << "\" stroke-width=\"" << sw << "\"/>\n";
        o << "<path d=\"M " << x1 << " " << y1 << " L " << x1 - ux * ah - uy * aw << " " << y1 - uy * ah + ux * aw << " L " << x1 - ux * ah + uy * aw
          << " " << y1 - uy * ah - ux * aw << " Z\" fill=\"" << col << "\"/>\n";
    }

    // A letter beside its point, away from the figure's middle, where it overlaps nothing placed yet.
    void label(std::ostringstream& o, const View& v, Vec2 at, const std::string& text, bool current, double size, Vec2 middle)
    {
        const double X = v.X(at), Y = v.Y(at);
        const double w = size * 0.55 * double(text.size()) + 2, h = size * 0.8;
        double bx = X - v.X(middle), by = Y - v.Y(middle);
        double base = std::atan2(by, bx);
        if (std::hypot(bx, by) < 1) base = -kPi / 4;
        const double gap = 5;
        double best = 1e300, lx = X + gap, ly = Y - gap;
        for (int k = 0; k < 16; ++k) {
            const double a = base + (k % 2 ? 1 : -1) * ((k + 1) / 2) * kPi / 8;
            const double r = gap + 0.5 * std::max(w, h);
            const double cx = X + r * std::cos(a), cy = Y + r * std::sin(a);
            const Label L{cx - w / 2, cy - h / 2, cx + w / 2, cy + h / 2};
            double hit = 0;
            for (const Label& q : placed) {
                const double ix = std::min(L.x1, q.x1) - std::max(L.x0, q.x0), iy = std::min(L.y1, q.y1) - std::max(L.y0, q.y0);
                if (ix > 0 && iy > 0) hit += ix * iy;
            }
            const double score = hit * 10 + k;
            if (score < best) best = score, lx = cx, ly = cy;
            if (hit == 0) break;
        }
        placed.push_back({lx - w / 2, ly - h / 2, lx + w / 2, ly + h / 2});
        for (int pass = 0; pass < 2; ++pass)  // a paper halo first, then the letter (Qt's SVG has no paint-order)
            o << "<text x=\"" << lx << "\" y=\"" << ly + h * 0.38 << "\" text-anchor=\"middle\" font-family=\"Georgia, 'Times New Roman', serif\" "
              << "font-style=\"italic\" font-size=\"" << size << "\"" << (current ? " font-weight=\"bold\"" : "") << " fill=\"" << (current ? kRedNow : kInk)
              << "\"" << (pass == 0 ? std::string(" stroke=\"") + kPaper + "\" stroke-width=\"3\" class=\"halo\"" : std::string(" class=\"letter\"")) << ">"
              << esc(text) << "</text>\n";
    }

    // ---- the finished figure
    void sheet(std::ostringstream& o, const View& v, const PlateSheet& sh, double opacity)
    {
        if (sh.empty()) return;
        const int T = int(sh.tones.size());
        o << "<path fill-rule=\"evenodd\" fill=\"" << (T > 0 ? "#6f655a" : kInk) << "\" fill-opacity=\"" << opacity << "\" stroke=\"" << kInk
          << "\" stroke-opacity=\"" << opacity << "\" stroke-width=\"0.6\" d=\"";
        for (const BarLoop& l : sh.loops) loopPath(o, v, l);
        o << "\"/>\n";
        for (int k = 0; k < T; ++k) {
            // from a mid tone to ink: each band set in stands higher
            const double t = double(k + 1) / T;
            const int g = int(111 - t * (111 - 31));
            char col[16];
            std::snprintf(col, sizeof col, "#%02x%02x%02x", g, std::max(0, g - 8), std::max(0, g - 16));
            o << "<path fill-rule=\"evenodd\" fill=\"" << col << "\" fill-opacity=\"" << opacity << "\" stroke=\"" << kPaper << "\" stroke-opacity=\""
              << 0.55 * opacity << "\" stroke-width=\"0.5\" d=\"";
            for (const BarLoop& l : sh.tones[size_t(k)]) loopPath(o, v, l);
            o << "\"/>\n";
        }
        for (const ProductCurve& c : sh.ridges) {  // a round wire's crest catches the light
            o << "<path d=\"";
            curvePath(o, v, c);
            o << "\" fill=\"none\" stroke=\"" << kPaper << "\" stroke-opacity=\"" << 0.55 * opacity << "\" stroke-width=\"" << std::max(0.6, 0.06 * P(v))
              << "\" stroke-linecap=\"round\"/>\n";
        }
    }
    static double P(const View& v) { return v.size / 100; }

    Box sheetBox(const PlateSheet& sh) const
    {
        Box b;
        for (const BarLoop& l : sh.loops) b.grow(l);
        return b;
    }
    Box productsBox() const
    {
        Box b;
        for (const ProductResult& p : src.eval.products)
            if (!isConstructionProduct(p.name))
                for (const ProductCurve& c : p.curves) b.grow(c);
        return b;
    }

    void inkProducts(std::ostringstream& o, const View& v, int upto, double opacity)
    {
        for (size_t j = 0; j < src.eval.products.size(); ++j) {
            if (upto >= 0 && int(j) > upto) continue;
            const ProductResult& pr = src.eval.products[j];
            if (isConstructionProduct(pr.name)) continue;
            for (const ProductCurve& c : pr.curves) {
                const bool centre = c.key.find("/o") == std::string::npos;
                o << "<path d=\"";
                curvePath(o, v, c);
                o << "\" fill=\"none\" stroke=\"" << kInk << "\" stroke-opacity=\"" << opacity << "\" stroke-width=\"" << (centre ? 0.8 : 1.6)
                  << "\"" << (centre ? " stroke-dasharray=\"5 3\"" : "") << " stroke-linecap=\"round\"/>\n";
            }
        }
    }

    void finished(std::ostringstream& o, double ox, double oy, double Psz, const PlateStage* now)
    {
        o << "<rect x=\"" << ox << "\" y=\"" << oy << "\" width=\"" << Psz << "\" height=\"" << Psz << "\" fill=\"none\" stroke=\"" << kInk
          << "\" stroke-width=\"0.5\"/>\n";
        o << "<g>\n";
        const std::string k = now ? now->kind : !src.solid.empty() ? "solid" : !src.pattern.empty() ? "pattern" : "bars";
        const PlateSheet* sh = k == "solid" ? &src.solid : k == "pattern" ? &src.pattern : &src.bars;
        if (k == "solid" || k == "pattern") {
            const View v = viewOf(sheetBox(*sh), ox, oy, Psz, 0.05);
            sheet(o, v, *sh, 1.0);
        } else {
            // the design's own view: its bars, or its products
            Box b = sheetBox(src.bars);
            if (!b.valid()) b = productsBox();
            const View v = viewOf(b, ox, oy, Psz, 0.06);
            if (k == "bars") {
                if (!src.bars.empty()) sheet(o, v, src.bars, 1.0);
                else inkProducts(o, v, -1, 1.0);
            } else {
                // stages before the bars: the aim faint, the products drawn so far in ink
                if (!src.bars.empty()) sheet(o, v, src.bars, 0.09);
                else inkProducts(o, v, -1, 0.12);
                if (now && now->product >= 0) inkProducts(o, v, now->product, 1.0);
            }
        }
        o << "</g>\n";
    }

    void finishedCaption(std::ostringstream& o, double ox, double oy, double Psz, const PlateStage* now)
    {
        const std::string k = now ? now->kind : !src.solid.empty() ? "solid" : !src.pattern.empty() ? "pattern" : "bars";
        const PlateSheet* sh = k == "solid" ? &src.solid : k == "pattern" ? &src.pattern : &src.bars;
        if (!sh->caption.empty() && (k == "solid" || k == "pattern" || k == "bars"))
            o << "<text x=\"" << ox + Psz - 8 << "\" y=\"" << oy + Psz + 16 << "\" text-anchor=\"end\" font-family=\"Georgia, serif\" font-style=\"italic\" "
              << "font-size=\"11.5\" fill=\"" << kInk << "\">" << esc(sh->caption) << "</text>\n";
    }
};

}  // namespace

std::string plateSvg(const PlateSource& src, const PlateOptions& o)
{
    Plate p(src, o);
    return p.svg();
}

json::Value plateCall(const Document& doc, const std::string& name, const json::Value& data, std::string& why)
{
    using json::Value;
    std::optional<PlateSource> src;
    if (const Value* id = data.get("id"); id && id->isNumber()) src = plateSource(doc, ObjectId(id->n), why);
    else src = plateSource(doc, name, why);
    if (!src) return Value();
    PlateOptions o;
    o.stage = int(data.num("stage", -1));
    o.letters = data.flag("letters", true);
    o.legend = data.flag("legend", true);
    o.width = int(data.num("width", 1400));
    const std::string panels = data.str("panels", "both");
    o.construction = panels != "finished";
    o.finished = panels != "construction";
    const std::vector<PlateStage> stages = plateStages(*src);
    Value r = Value::object();
    r.set("name", Value::string(src->name));
    r.set("kind", Value::string(src->kind));
    r.set("graph", Value::string(src->graph.name));
    r.set("count", Value::number(double(stages.size())));
    Value st = Value::array();
    for (size_t i = 0; i < stages.size(); ++i) {
        const PlateStage& s = stages[i];
        Value x = Value::object();
        x.set("index", Value::number(double(i)));
        x.set("kind", Value::string(s.kind));
        if (!s.name.empty()) x.set("name", Value::string(s.name));
        if (!s.label.empty()) x.set("label", Value::string(s.label));
        x.set("line", Value::string(s.line));
        if (!s.note.empty()) x.set("note", Value::string(s.note));
        st.push(x);
    }
    r.set("stages", st);
    Value lt = Value::object();
    for (const auto& [n, l] : plateLetters(*src)) lt.set(l, Value::string(n));
    r.set("letters", lt);
    r.set("svg", Value::string(plateSvg(*src, o)));
    if (data.flag("frames", false)) {
        Value fr = Value::array();
        for (size_t i = 0; i < stages.size(); ++i) {
            PlateOptions f = o;
            f.stage = int(i);
            fr.push(Value::string(plateSvg(*src, f)));
        }
        r.set("frames", fr);
    }
    if (const std::string path = data.str("path"); !path.empty()) {
        if (path.size() < 4 || path.substr(path.size() - 4) != ".svg") {
            why = "path: the plate is written as .svg here (the TraceryDrawing command writes .png too)";
            return Value();
        }
        FILE* f = std::fopen(path.c_str(), "wb");
        if (!f) {
            why = "could not write " + path;
            return Value();
        }
        const std::string s = r.get("svg")->s;
        std::fwrite(s.data(), 1, s.size(), f);
        std::fclose(f);
        r.set("path", Value::string(path));
    }
    return r;
}

}  // namespace dn::tracery
